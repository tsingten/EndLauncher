#include "mods_service.h"

#include <Windows.h>
#include <wininet.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <ctime>
#include <cstdio>
#include <functional>
#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include <nlohmann/json.hpp>

#pragma comment(lib, "wininet.lib")

using json = nlohmann::json;

namespace
{
	constexpr int kEndfieldGameId = 21842;
	constexpr size_t kExpectedEntriesPerPage = 24;
	constexpr long long kCatalogPageRefreshIntervalSeconds = 5LL * 60LL;
	constexpr wchar_t kUserAgent[] = L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/136.0.0.0 Safari/537.36 EndLauncher/1.0";
	constexpr wchar_t kJsonAcceptHeader[] = L"Accept: application/json\r\nCache-Control: no-cache\r\nPragma: no-cache\r\n";
	constexpr wchar_t kBinaryAcceptHeader[] = L"Accept: */*\r\nCache-Control: no-cache\r\nPragma: no-cache\r\n";

	struct InternetHandle
	{
		HINTERNET value = nullptr;

		InternetHandle() = default;
		explicit InternetHandle(HINTERNET handle) : value(handle) {}
		InternetHandle(const InternetHandle&) = delete;
		InternetHandle& operator=(const InternetHandle&) = delete;

		InternetHandle(InternetHandle&& other) noexcept : value(other.value)
		{
			other.value = nullptr;
		}

		InternetHandle& operator=(InternetHandle&& other) noexcept
		{
			if (this != &other)
			{
				Reset();
				value = other.value;
				other.value = nullptr;
			}
			return *this;
		}

		~InternetHandle()
		{
			Reset();
		}

		void Reset()
		{
			if (value != nullptr)
			{
				InternetCloseHandle(value);
				value = nullptr;
			}
		}

		operator HINTERNET() const
		{
			return value;
		}
	};

	struct ModDetailPayload
	{
		std::string name;
		std::string submitterName;
		std::string rootCategoryName;
		std::string leafCategoryName;
		std::string profileUrl;
		std::string previewImageUrl;
		std::string previewFileName;
		long long likeCount = 0;
		long long viewCount = 0;
		long long dateAddedUnix = 0;
		bool isNsfw = false;
	};

	struct ModFilePayload
	{
		int fileId = 0;
		std::string fileName;
		std::string downloadUrl;
		long long fileSizeBytes = 0;
		long long downloadCount = 0;
		long long dateAddedUnix = 0;
	};

	struct ModLoaderReleaseAsset
	{
		std::string versionTag;
		std::string assetName;
		std::string downloadUrl;
	};

	struct ProcessExecutionResult
	{
		DWORD exitCode = 0;
		std::string output;
	};

	std::wstring Utf8ToWide(std::string_view utf8Text)
	{
		if (utf8Text.empty())
		{
			return {};
		}

		const int wideLength = MultiByteToWideChar(CP_UTF8, 0, utf8Text.data(), static_cast<int>(utf8Text.size()), nullptr, 0);
		if (wideLength <= 0)
		{
			return {};
		}

		std::wstring wideText(static_cast<size_t>(wideLength), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, utf8Text.data(), static_cast<int>(utf8Text.size()), wideText.data(), wideLength);
		return wideText;
	}

	std::string WideToUtf8(std::wstring_view wideText)
	{
		if (wideText.empty())
		{
			return {};
		}

		const int utf8Length = WideCharToMultiByte(CP_UTF8, 0, wideText.data(), static_cast<int>(wideText.size()), nullptr, 0, nullptr, nullptr);
		if (utf8Length <= 0)
		{
			return {};
		}

		std::string utf8(static_cast<size_t>(utf8Length), '\0');
		WideCharToMultiByte(CP_UTF8, 0, wideText.data(), static_cast<int>(wideText.size()), utf8.data(), utf8Length, nullptr, nullptr);
		return utf8;
	}

	std::string GetSystemErrorMessage(DWORD errorCode)
	{
		wchar_t* messageBuffer = nullptr;
		const DWORD written = FormatMessageW(
			FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
			nullptr,
			errorCode,
			0,
			reinterpret_cast<LPWSTR>(&messageBuffer),
			0,
			nullptr);

		std::wstring message = (written > 0 && messageBuffer != nullptr)
			? std::wstring(messageBuffer, messageBuffer + written)
			: L"Unknown WinINet error";

		if (messageBuffer != nullptr)
		{
			LocalFree(messageBuffer);
		}

		while (!message.empty() && (message.back() == L'\r' || message.back() == L'\n' || message.back() == L' '))
		{
			message.pop_back();
		}

		return WideToUtf8(message);
	}

	std::string GetLastInternetError(const char* context)
	{
		char buffer[256] = {};
		sprintf_s(buffer, "%s failed: %s", context, GetSystemErrorMessage(GetLastError()).c_str());
		return buffer;
	}

	std::optional<long long> QueryContentLength(HINTERNET request)
	{
		wchar_t buffer[64] = {};
		DWORD bufferSize = sizeof(buffer);
		if (!HttpQueryInfoW(request, HTTP_QUERY_CONTENT_LENGTH, buffer, &bufferSize, nullptr))
		{
			return std::nullopt;
		}

		const long long contentLength = _wtoll(buffer);
		return contentLength > 0 ? std::optional<long long>(contentLength) : std::nullopt;
	}

	std::vector<unsigned char> ReadUrlBytes(const std::wstring& url, const wchar_t* headers)
	{
		InternetHandle internet(InternetOpenW(kUserAgent, INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0));
		if (internet.value == nullptr)
		{
			throw std::runtime_error(GetLastInternetError("InternetOpenW"));
		}

		DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_PRAGMA_NOCACHE;
		if (url.rfind(L"https://", 0) == 0)
		{
			flags |= INTERNET_FLAG_SECURE;
		}

		const DWORD headerLength = headers == nullptr ? 0u : static_cast<DWORD>(wcslen(headers));
		InternetHandle request(InternetOpenUrlW(internet, url.c_str(), headers, headerLength, flags, 0));
		if (request.value == nullptr)
		{
			throw std::runtime_error(GetLastInternetError("InternetOpenUrlW"));
		}

		DWORD statusCode = 0;
		DWORD statusCodeLength = sizeof(statusCode);
		if (HttpQueryInfoW(request, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &statusCode, &statusCodeLength, nullptr) && statusCode >= 400)
		{
			char buffer[96] = {};
			sprintf_s(buffer, "HTTP request failed with status %lu", statusCode);
			throw std::runtime_error(buffer);
		}

		std::vector<unsigned char> bytes;
		std::array<unsigned char, 8192> chunk{};
		for (;;)
		{
			DWORD bytesRead = 0;
			if (!InternetReadFile(request, chunk.data(), static_cast<DWORD>(chunk.size()), &bytesRead))
			{
				throw std::runtime_error(GetLastInternetError("InternetReadFile"));
			}

			if (bytesRead == 0)
			{
				break;
			}

			bytes.insert(bytes.end(), chunk.begin(), chunk.begin() + bytesRead);
		}

		return bytes;
	}

	std::string ReadUrlText(const std::wstring& url)
	{
		const std::vector<unsigned char> bytes = ReadUrlBytes(url, kJsonAcceptHeader);
		return std::string(bytes.begin(), bytes.end());
	}

	void DownloadUrlToFile(const std::wstring& url, const std::filesystem::path& destination, const std::function<void(long long, long long)>& progressCallback = {})
	{
		InternetHandle internet(InternetOpenW(kUserAgent, INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0));
		if (internet.value == nullptr)
		{
			throw std::runtime_error(GetLastInternetError("InternetOpenW"));
		}

		DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_PRAGMA_NOCACHE;
		if (url.rfind(L"https://", 0) == 0)
		{
			flags |= INTERNET_FLAG_SECURE;
		}

		const DWORD headerLength = static_cast<DWORD>(wcslen(kBinaryAcceptHeader));
		InternetHandle request(InternetOpenUrlW(internet, url.c_str(), kBinaryAcceptHeader, headerLength, flags, 0));
		if (request.value == nullptr)
		{
			throw std::runtime_error(GetLastInternetError("InternetOpenUrlW"));
		}

		DWORD statusCode = 0;
		DWORD statusCodeLength = sizeof(statusCode);
		if (HttpQueryInfoW(request, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &statusCode, &statusCodeLength, nullptr) && statusCode >= 400)
		{
			char buffer[96] = {};
			sprintf_s(buffer, "HTTP request failed with status %lu", statusCode);
			throw std::runtime_error(buffer);
		}

		const long long totalBytes = QueryContentLength(request).value_or(0);
		std::error_code errorCode;
		std::filesystem::create_directories(destination.parent_path(), errorCode);

		const std::filesystem::path tempPath = destination.parent_path() / (destination.filename().wstring() + L".part");
		std::ofstream output(tempPath, std::ios::binary | std::ios::trunc);
		if (!output.is_open())
		{
			throw std::runtime_error("Unable to create destination file");
		}

		if (progressCallback)
		{
			progressCallback(0, totalBytes);
		}

		std::array<unsigned char, 65536> chunk{};
		long long downloadedBytes = 0;
		for (;;)
		{
			DWORD bytesRead = 0;
			if (!InternetReadFile(request, chunk.data(), static_cast<DWORD>(chunk.size()), &bytesRead))
			{
				output.close();
				std::filesystem::remove(tempPath, errorCode);
				throw std::runtime_error(GetLastInternetError("InternetReadFile"));
			}

			if (bytesRead == 0)
			{
				break;
			}

			output.write(reinterpret_cast<const char*>(chunk.data()), static_cast<std::streamsize>(bytesRead));
			if (!output.good())
			{
				output.close();
				std::filesystem::remove(tempPath, errorCode);
				throw std::runtime_error("Unable to write downloaded file");
			}

			downloadedBytes += static_cast<long long>(bytesRead);
			if (progressCallback)
			{
				progressCallback(downloadedBytes, totalBytes);
			}
		}
		output.close();

		std::filesystem::rename(tempPath, destination, errorCode);
		if (errorCode)
		{
			std::filesystem::copy_file(tempPath, destination, std::filesystem::copy_options::overwrite_existing, errorCode);
			std::filesystem::remove(tempPath, errorCode);
			if (errorCode)
			{
				throw std::runtime_error("Unable to move downloaded file into place");
			}
		}
	}

	std::wstring EscapePowerShellSingleQuotedLiteral(std::wstring value)
	{
		size_t offset = 0;
		while ((offset = value.find(L'\'', offset)) != std::wstring::npos)
		{
			value.insert(offset, 1, L'\'');
			offset += 2;
		}

		return value;
	}

	std::wstring EscapeCommandLineArgument(std::wstring_view argument)
	{
		if (argument.empty())
		{
			return L"\"\"";
		}

		if (argument.find_first_of(L" \t\n\v\"") == std::wstring_view::npos)
		{
			return std::wstring(argument);
		}

		std::wstring escaped;
		escaped.reserve(argument.size() + 2);
		escaped.push_back(L'"');

		size_t backslashCount = 0;
		for (const wchar_t character : argument)
		{
			if (character == L'\\')
			{
				++backslashCount;
				continue;
			}

			if (character == L'"')
			{
				escaped.append((backslashCount * 2) + 1, L'\\');
				escaped.push_back(L'"');
				backslashCount = 0;
				continue;
			}

			if (backslashCount > 0)
			{
				escaped.append(backslashCount, L'\\');
				backslashCount = 0;
			}

			escaped.push_back(character);
		}

		if (backslashCount > 0)
		{
			escaped.append(backslashCount * 2, L'\\');
		}

		escaped.push_back(L'"');
		return escaped;
	}

	std::string ToLowerAscii(std::string value)
	{
		for (char& character : value)
		{
			character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
		}

		return value;
	}

	std::filesystem::path FindExecutableOnPath(const wchar_t* executableName)
	{
		wchar_t buffer[MAX_PATH] = {};
		const DWORD length = SearchPathW(nullptr, executableName, nullptr, MAX_PATH, buffer, nullptr);
		if (length == 0 || length >= MAX_PATH)
		{
			return {};
		}

		return std::filesystem::path(buffer);
	}

	std::filesystem::path ResolveSevenZipCliPath()
	{
		if (std::filesystem::path path = FindExecutableOnPath(L"7z.exe"); !path.empty())
		{
			return path;
		}
		if (std::filesystem::path path = FindExecutableOnPath(L"7za.exe"); !path.empty())
		{
			return path;
		}
		if (std::filesystem::path path = FindExecutableOnPath(L"7zr.exe"); !path.empty())
		{
			return path;
		}

		constexpr std::array<const wchar_t*, 6> kCommonSevenZipCliPaths = {
			L"C:\\Program Files\\7-Zip\\7z.exe",
			L"C:\\Program Files\\7-Zip\\7za.exe",
			L"C:\\Program Files\\7-Zip\\7zr.exe",
			L"C:\\Program Files (x86)\\7-Zip\\7z.exe",
			L"C:\\Program Files (x86)\\7-Zip\\7za.exe",
			L"C:\\Program Files (x86)\\7-Zip\\7zr.exe"
		};

		std::error_code errorCode;
		for (const wchar_t* candidate : kCommonSevenZipCliPaths)
		{
			if (std::filesystem::exists(candidate, errorCode))
			{
				return std::filesystem::path(candidate);
			}
			errorCode.clear();
		}

		return {};
	}

	std::filesystem::path ResolveSevenZipGuiPath()
	{
		if (std::filesystem::path path = FindExecutableOnPath(L"7zG.exe"); !path.empty())
		{
			return path;
		}

		constexpr std::array<const wchar_t*, 2> kCommonSevenZipGuiPaths = {
			L"C:\\Program Files\\7-Zip\\7zG.exe",
			L"C:\\Program Files (x86)\\7-Zip\\7zG.exe"
		};

		std::error_code errorCode;
		for (const wchar_t* candidate : kCommonSevenZipGuiPaths)
		{
			if (std::filesystem::exists(candidate, errorCode))
			{
				return std::filesystem::path(candidate);
			}
			errorCode.clear();
		}

		return {};
	}

	std::filesystem::path CreateTemporaryCapturePath()
	{
		wchar_t tempDirectory[MAX_PATH] = {};
		const DWORD tempDirectoryLength = GetTempPathW(MAX_PATH, tempDirectory);
		if (tempDirectoryLength == 0 || tempDirectoryLength >= MAX_PATH)
		{
			throw std::runtime_error("Unable to resolve a temporary directory for archive extraction output");
		}

		wchar_t tempFile[MAX_PATH] = {};
		if (GetTempFileNameW(tempDirectory, L"ELX", 0, tempFile) == 0)
		{
			throw std::runtime_error(GetLastInternetError("GetTempFileNameW"));
		}

		return std::filesystem::path(tempFile);
	}

	std::string ReadFileText(const std::filesystem::path& path)
	{
		std::ifstream input(path, std::ios::binary);
		if (!input.is_open())
		{
			return {};
		}

		std::ostringstream stream;
		stream << input.rdbuf();
		return stream.str();
	}

	std::string TrimAsciiWhitespace(std::string value)
	{
		while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())))
		{
			value.erase(value.begin());
		}

		while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())))
		{
			value.pop_back();
		}

		return value;
	}

	std::string ExtractLastOutputLine(std::string output)
	{
		std::istringstream stream(std::move(output));
		std::string line;
		std::string lastLine;
		while (std::getline(stream, line))
		{
			line = TrimAsciiWhitespace(line);
			if (!line.empty())
			{
				lastLine = std::move(line);
			}
		}

		return lastLine;
	}

	bool OutputIndicatesEncryptedArchive(std::string_view output)
	{
		const std::string lowercase = ToLowerAscii(std::string(output));
		return lowercase.find("wrong password") != std::string::npos
			|| lowercase.find("password") != std::string::npos
			|| lowercase.find("encrypted") != std::string::npos;
	}

	ProcessExecutionResult RunProcess(const std::filesystem::path& executablePath, const std::wstring& arguments, bool hideWindow, bool captureOutput)
	{
		ProcessExecutionResult result;
		std::filesystem::path capturePath;
		HANDLE captureHandle = nullptr;

		if (captureOutput)
		{
			capturePath = CreateTemporaryCapturePath();
			SECURITY_ATTRIBUTES securityAttributes{};
			securityAttributes.nLength = sizeof(securityAttributes);
			securityAttributes.bInheritHandle = TRUE;
			captureHandle = CreateFileW(
				capturePath.c_str(),
				GENERIC_WRITE,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				&securityAttributes,
				CREATE_ALWAYS,
				FILE_ATTRIBUTE_TEMPORARY,
				nullptr);
			if (captureHandle == INVALID_HANDLE_VALUE)
			{
				throw std::runtime_error(GetLastInternetError("CreateFileW"));
			}
		}

		STARTUPINFOW startupInfo{};
		startupInfo.cb = sizeof(startupInfo);
		if (captureOutput)
		{
			startupInfo.dwFlags |= STARTF_USESTDHANDLES;
			startupInfo.hStdOutput = captureHandle;
			startupInfo.hStdError = captureHandle;
			HANDLE stdInput = GetStdHandle(STD_INPUT_HANDLE);
			startupInfo.hStdInput = stdInput == INVALID_HANDLE_VALUE ? nullptr : stdInput;
		}
		if (!hideWindow)
		{
			startupInfo.dwFlags |= STARTF_USESHOWWINDOW;
			startupInfo.wShowWindow = SW_SHOWNORMAL;
		}

		PROCESS_INFORMATION processInfo{};
		std::wstring commandLine = EscapeCommandLineArgument(executablePath.wstring());
		if (!arguments.empty())
		{
			commandLine += L" ";
			commandLine += arguments;
		}

		const BOOL created = CreateProcessW(
			executablePath.c_str(),
			commandLine.data(),
			nullptr,
			nullptr,
			captureOutput ? TRUE : FALSE,
			hideWindow ? CREATE_NO_WINDOW : 0u,
			nullptr,
			nullptr,
			&startupInfo,
			&processInfo);

		if (captureHandle != nullptr)
		{
			CloseHandle(captureHandle);
			captureHandle = nullptr;
		}

		if (!created)
		{
			std::error_code errorCode;
			if (!capturePath.empty())
			{
				std::filesystem::remove(capturePath, errorCode);
			}
			throw std::runtime_error(GetLastInternetError("CreateProcessW"));
		}

		WaitForSingleObject(processInfo.hProcess, INFINITE);
		GetExitCodeProcess(processInfo.hProcess, &result.exitCode);
		CloseHandle(processInfo.hThread);
		CloseHandle(processInfo.hProcess);

		if (captureOutput)
		{
			result.output = ReadFileText(capturePath);
			std::error_code errorCode;
			std::filesystem::remove(capturePath, errorCode);
		}

		return result;
	}

	void ExpandArchiveWithPowerShell(const std::filesystem::path& archivePath, const std::filesystem::path& destinationPath)
	{
		std::error_code errorCode;
		std::filesystem::create_directories(destinationPath, errorCode);

		const std::wstring powershellPath = L"C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe";
		const std::wstring archiveLiteral = EscapePowerShellSingleQuotedLiteral(archivePath.wstring());
		const std::wstring destinationLiteral = EscapePowerShellSingleQuotedLiteral(destinationPath.wstring());
		std::wstring commandLine = L"\"" + powershellPath + L"\" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"Expand-Archive -LiteralPath '" + archiveLiteral + L"' -DestinationPath '" + destinationLiteral + L"' -Force\"";

		STARTUPINFOW startupInfo{};
		startupInfo.cb = sizeof(startupInfo);
		PROCESS_INFORMATION processInfo{};
		if (!CreateProcessW(powershellPath.c_str(), commandLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startupInfo, &processInfo))
		{
			throw std::runtime_error(GetLastInternetError("CreateProcessW"));
		}

		WaitForSingleObject(processInfo.hProcess, INFINITE);
		DWORD exitCode = 0;
		GetExitCodeProcess(processInfo.hProcess, &exitCode);
		CloseHandle(processInfo.hThread);
		CloseHandle(processInfo.hProcess);
		if (exitCode != 0)
		{
			throw std::runtime_error("Expand-Archive failed");
		}
	}

	void CopyDllPayloadIntoDirectory(const std::filesystem::path& sourceDirectory, const std::filesystem::path& destinationDirectory)
	{
		std::error_code errorCode;
		std::filesystem::create_directories(destinationDirectory, errorCode);
		if (errorCode)
		{
			throw std::runtime_error("Unable to prepare target directory for XXMI libraries");
		}

		size_t copiedCount = 0;
		for (std::filesystem::recursive_directory_iterator iterator(sourceDirectory, std::filesystem::directory_options::skip_permission_denied, errorCode), end;
			iterator != end;
			iterator.increment(errorCode))
		{
			if (errorCode)
			{
				errorCode.clear();
				continue;
			}

			const std::filesystem::directory_entry& entry = *iterator;
			if (!entry.is_regular_file(errorCode))
			{
				if (errorCode)
				{
					errorCode.clear();
				}
				continue;
			}

			if (ToLowerAscii(WideToUtf8(entry.path().extension().wstring())) != ".dll")
			{
				continue;
			}

			const std::filesystem::path destinationPath = destinationDirectory / entry.path().filename();
			errorCode.clear();
			std::filesystem::copy_file(entry.path(), destinationPath, std::filesystem::copy_options::overwrite_existing, errorCode);
			if (errorCode)
			{
				throw std::runtime_error("Unable to copy XXMI library into target folder: " + WideToUtf8(entry.path().filename().wstring()));
			}

			++copiedCount;
		}

		if (copiedCount == 0)
		{
			throw std::runtime_error("XXMI libs package did not contain any DLL payloads");
		}
	}

	void CopyDirectoryContents(const std::filesystem::path& sourceDirectory, const std::filesystem::path& destinationDirectory)
	{
		std::error_code errorCode;
		std::filesystem::create_directories(destinationDirectory, errorCode);
		if (errorCode)
		{
			throw std::runtime_error("Unable to prepare destination directory for XXMI package files");
		}

		for (std::filesystem::recursive_directory_iterator iterator(sourceDirectory, std::filesystem::directory_options::skip_permission_denied, errorCode), end;
			iterator != end;
			iterator.increment(errorCode))
		{
			if (errorCode)
			{
				errorCode.clear();
				continue;
			}

			const std::filesystem::directory_entry& entry = *iterator;
			const std::filesystem::path relativePath = std::filesystem::relative(entry.path(), sourceDirectory, errorCode);
			if (errorCode)
			{
				errorCode.clear();
				continue;
			}

			const std::filesystem::path destinationPath = destinationDirectory / relativePath;
			if (entry.is_directory(errorCode))
			{
				errorCode.clear();
				std::filesystem::create_directories(destinationPath, errorCode);
				if (errorCode)
				{
					throw std::runtime_error("Unable to create XXMI package subdirectory: " + WideToUtf8(destinationPath.wstring()));
				}
				continue;
			}

			if (!entry.is_regular_file(errorCode))
			{
				if (errorCode)
				{
					errorCode.clear();
				}
				continue;
			}

			errorCode.clear();
			std::filesystem::create_directories(destinationPath.parent_path(), errorCode);
			if (errorCode)
			{
				throw std::runtime_error("Unable to prepare XXMI package file path: " + WideToUtf8(destinationPath.parent_path().wstring()));
			}

			errorCode.clear();
			std::filesystem::copy_file(entry.path(), destinationPath, std::filesystem::copy_options::overwrite_existing, errorCode);
			if (errorCode)
			{
				throw std::runtime_error("Unable to copy XXMI package file: " + WideToUtf8(entry.path().filename().wstring()));
			}
		}
	}

	void ExpandArchiveWithSevenZip(const std::filesystem::path& archivePath, const std::filesystem::path& destinationPath)
	{
		const std::filesystem::path sevenZipCliPath = ResolveSevenZipCliPath();
		if (sevenZipCliPath.empty())
		{
			throw std::runtime_error("7-Zip is required to extract non-ZIP mod archives");
		}

		std::error_code errorCode;
		std::filesystem::create_directories(destinationPath, errorCode);

		const std::wstring arguments =
			L"x -y -aoa -bso1 -bse1 -o" + EscapeCommandLineArgument(destinationPath.wstring()) +
			L" " + EscapeCommandLineArgument(archivePath.wstring());
		const ProcessExecutionResult cliResult = RunProcess(sevenZipCliPath, arguments, true, true);
		if (cliResult.exitCode == 0)
		{
			return;
		}

		if (OutputIndicatesEncryptedArchive(cliResult.output))
		{
			const std::filesystem::path sevenZipGuiPath = ResolveSevenZipGuiPath();
			if (sevenZipGuiPath.empty())
			{
				throw std::runtime_error("Archive is encrypted // install 7-Zip GUI to enter the extraction password manually");
			}

			const ProcessExecutionResult guiResult = RunProcess(sevenZipGuiPath, arguments, false, false);
			if (guiResult.exitCode == 0)
			{
				return;
			}

			throw std::runtime_error("Encrypted archive extraction was cancelled or failed");
		}

		const std::string detail = ExtractLastOutputLine(cliResult.output);
		throw std::runtime_error(detail.empty()
			? "7-Zip extraction failed"
			: ("7-Zip extraction failed: " + detail));
	}

	bool IsZipArchivePath(const std::filesystem::path& archivePath);

	void ExtractArchive(const std::filesystem::path& archivePath, const std::filesystem::path& destinationPath)
	{
		if (!ResolveSevenZipCliPath().empty())
		{
			ExpandArchiveWithSevenZip(archivePath, destinationPath);
			return;
		}

		if (IsZipArchivePath(archivePath))
		{
			ExpandArchiveWithPowerShell(archivePath, destinationPath);
			return;
		}

		throw std::runtime_error("Unsupported archive format // install 7-Zip to enable generic archive extraction");
	}

	std::string JsonStringOr(const json& node, const char* key, std::string defaultValue = {})
	{
		const auto it = node.find(key);
		if (it == node.end() || it->is_null())
		{
			return defaultValue;
		}

		if (it->is_string())
		{
			return it->get<std::string>();
		}

		return defaultValue;
	}

	long long JsonIntegerOr(const json& node, const char* key, long long defaultValue = 0)
	{
		const auto it = node.find(key);
		if (it == node.end() || it->is_null())
		{
			return defaultValue;
		}

		if (it->is_number_integer() || it->is_number_unsigned())
		{
			return it->get<long long>();
		}

		return defaultValue;
	}

	bool JsonBoolOr(const json& node, const char* key, bool defaultValue = false)
	{
		const auto it = node.find(key);
		if (it == node.end() || it->is_null())
		{
			return defaultValue;
		}

		if (it->is_boolean())
		{
			return it->get<bool>();
		}

		if (it->is_number_integer() || it->is_number_unsigned())
		{
			return it->get<long long>() != 0;
		}

		return defaultValue;
	}

	std::string SanitizeFileName(std::string_view value)
	{
		std::string result;
		result.reserve(value.size());
		for (const char character : value)
		{
			const unsigned char current = static_cast<unsigned char>(character);
			if (current < 32 || character == '<' || character == '>' || character == ':' || character == '"' || character == '/' || character == '\\' || character == '|' || character == '?' || character == '*')
			{
				result.push_back('_');
			}
			else
			{
				result.push_back(character);
			}
		}

		return result.empty() ? std::string("asset.bin") : result;
	}

	std::string JoinUrl(const std::string& baseUrl, const std::string& fileName)
	{
		if (baseUrl.empty() || fileName.empty())
		{
			return {};
		}

		return baseUrl + "/" + fileName;
	}

	std::string BuildFallbackProfileUrl(int modId)
	{
		return "https://gamebanana.com/mods/" + std::to_string(modId);
	}

	std::string NormalizeProfileUrl(std::string value, int modId)
	{
		if (value.empty())
		{
			return BuildFallbackProfileUrl(modId);
		}

		if (value.rfind("https://", 0) == 0 || value.rfind("http://", 0) == 0)
		{
			return value;
		}

		if (value.rfind("//", 0) == 0)
		{
			return "https:" + value;
		}

		if (value.front() == '/')
		{
			return "https://gamebanana.com" + value;
		}

		return "https://gamebanana.com/" + value;
	}

	std::filesystem::path GetCatalogPagePath(const std::filesystem::path& pageCachePath, int pageIndex)
	{
		return pageCachePath / ("page_" + std::to_string((std::max)(1, pageIndex)) + ".json");
	}

	int DetectCachedPageCount(const std::filesystem::path& pageCachePath)
	{
		std::error_code errorCode;
		int cachedPageCount = 0;
		for (int pageIndex = 1;; ++pageIndex)
		{
			if (!std::filesystem::exists(GetCatalogPagePath(pageCachePath, pageIndex), errorCode))
			{
				break;
			}

			cachedPageCount = pageIndex;
		}

		return cachedPageCount;
	}

	std::optional<long long> LoadCatalogPageCachedAtUnix(const std::filesystem::path& pageCachePath, int pageIndex)
	{
		std::ifstream input(GetCatalogPagePath(pageCachePath, pageIndex), std::ios::binary);
		if (!input.is_open())
		{
			return std::nullopt;
		}

		const json payload = json::parse(input, nullptr, false);
		if (payload.is_discarded())
		{
			return std::nullopt;
		}

		const long long cachedAtUnix = JsonIntegerOr(payload, "cachedAtUnix", 0);
		return cachedAtUnix > 0 ? std::optional<long long>(cachedAtUnix) : std::nullopt;
	}

	void TrimCatalogPagesAfter(const std::filesystem::path& pageCachePath, int lastPageIndex, std::unordered_map<int, long long>* cacheTimestamps)
	{
		std::error_code errorCode;
		for (int pageIndex = (std::max)(1, lastPageIndex + 1);; ++pageIndex)
		{
			const std::filesystem::path pagePath = GetCatalogPagePath(pageCachePath, pageIndex);
			if (!std::filesystem::exists(pagePath, errorCode))
			{
				break;
			}

			std::filesystem::remove(pagePath, errorCode);
			if (cacheTimestamps != nullptr)
			{
				cacheTimestamps->erase(pageIndex);
			}
			errorCode.clear();
		}
	}

	bool IsCatalogPageRefreshDue(const std::unordered_map<int, long long>& cacheTimestamps, int pageIndex, long long nowUnix)
	{
		const auto cacheIt = cacheTimestamps.find(pageIndex);
		if (cacheIt == cacheTimestamps.end() || cacheIt->second <= 0)
		{
			return true;
		}

		return nowUnix - cacheIt->second >= kCatalogPageRefreshIntervalSeconds;
	}

	void AppendWorkshopFilterKey(std::vector<std::string>& destination, std::unordered_set<std::string>& seen, std::string value)
	{
		if (value.empty())
		{
			value = "UNCATEGORIZED";
		}

		if (seen.insert(value).second)
		{
			destination.push_back(std::move(value));
		}
	}

	bool ContainsCatalogTextInsensitive(std::string_view haystack, std::string_view needle)
	{
		if (needle.empty())
		{
			return true;
		}

		const auto matchIt = std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(), [](char left, char right)
		{
			return std::tolower(static_cast<unsigned char>(left)) == std::tolower(static_cast<unsigned char>(right));
		});

		return matchIt != haystack.end();
	}

	std::filesystem::path GetModLoaderMarkerPath(const std::filesystem::path& installPath)
	{
		return installPath / ".endlauncher-efmi.json";
	}

	std::filesystem::path GetModInstallMarkerPath(const std::filesystem::path& downloadPath, int modId)
	{
		return downloadPath / ("mod_" + std::to_string(modId) + ".json");
	}

	bool DirectoryExists(const std::filesystem::path& directoryPath)
	{
		std::error_code errorCode;
		return !directoryPath.empty() && std::filesystem::exists(directoryPath, errorCode) && std::filesystem::is_directory(directoryPath, errorCode);
	}

	std::filesystem::path ResolveModLoaderRootFromManagedPath(const std::filesystem::path& installPath)
	{
		if (installPath.empty())
		{
			return {};
		}

		const std::filesystem::path parentPath = installPath.parent_path();
		const std::wstring folderName = parentPath.filename().wstring();
		if (folderName == L"Mods" || folderName == L"Mods.disabled")
		{
			return parentPath.parent_path();
		}

		return {};
	}

	std::filesystem::path GetDisabledModsDirectory(const std::filesystem::path& modLoaderInstallPath)
	{
		return modLoaderInstallPath / L"Mods.disabled";
	}

	std::filesystem::path BuildModInstallDirectoryPath(const std::filesystem::path& modLoaderInstallPath, const std::filesystem::path& archivePath, int modId)
	{
		std::filesystem::path directoryName = archivePath.stem();
		if (directoryName.empty())
		{
			directoryName = Utf8ToWide("mod_" + std::to_string(modId));
		}

		return modLoaderInstallPath / L"Mods" / directoryName;
	}

	std::filesystem::path BuildManagedModInstallDirectoryPath(const std::filesystem::path& modLoaderInstallPath, const std::filesystem::path& installDirectoryName, int modId)
	{
		std::filesystem::path directoryName = installDirectoryName;
		if (directoryName.empty())
		{
			directoryName = Utf8ToWide("mod_" + std::to_string(modId));
		}

		return modLoaderInstallPath / L"Mods" / directoryName;
	}

	std::filesystem::path BuildDisabledModInstallDirectoryPath(const std::filesystem::path& modLoaderInstallPath, const std::filesystem::path& installDirectoryName, int modId)
	{
		std::filesystem::path directoryName = installDirectoryName;
		if (directoryName.empty())
		{
			directoryName = Utf8ToWide("mod_" + std::to_string(modId));
		}

		return GetDisabledModsDirectory(modLoaderInstallPath) / directoryName;
	}

	void PrepareEmptyDirectory(const std::filesystem::path& directoryPath)
	{
		std::error_code errorCode;
		std::filesystem::remove_all(directoryPath, errorCode);
		if (errorCode)
		{
			throw std::runtime_error("Unable to clear previous mod install directory");
		}

		std::filesystem::create_directories(directoryPath, errorCode);
		if (errorCode)
		{
			throw std::runtime_error("Unable to create mod install directory");
		}
	}

	json LoadJsonFile(const std::filesystem::path& path)
	{
		std::ifstream input(path, std::ios::binary);
		if (!input.is_open())
		{
			return json();
		}

		return json::parse(input, nullptr, false);
	}

	bool SaveJsonFile(const std::filesystem::path& destinationPath, const json& payload)
	{
		std::error_code errorCode;
		std::filesystem::create_directories(destinationPath.parent_path(), errorCode);
		if (errorCode)
		{
			return false;
		}

		const std::filesystem::path tempPath = destinationPath.parent_path() / (destinationPath.filename().wstring() + L".part");
		std::ofstream output(tempPath, std::ios::binary | std::ios::trunc);
		if (!output.is_open())
		{
			return false;
		}

		output << payload.dump(2);
		output.close();
		std::filesystem::rename(tempPath, destinationPath, errorCode);
		if (!errorCode)
		{
			return true;
		}

		errorCode.clear();
		std::filesystem::copy_file(tempPath, destinationPath, std::filesystem::copy_options::overwrite_existing, errorCode);
		std::filesystem::remove(tempPath, errorCode);
		return !errorCode;
	}

	long long ComputeDirectorySize(const std::filesystem::path& directoryPath)
	{
		if (!DirectoryExists(directoryPath))
		{
			return 0;
		}

		long long totalBytes = 0;
		std::error_code errorCode;
		for (std::filesystem::recursive_directory_iterator iterator(directoryPath, std::filesystem::directory_options::skip_permission_denied, errorCode), end;
			iterator != end;
			iterator.increment(errorCode))
		{
			if (errorCode)
			{
				errorCode.clear();
				continue;
			}

			const std::filesystem::directory_entry& entry = *iterator;
			if (entry.is_regular_file(errorCode))
			{
				totalBytes += static_cast<long long>(entry.file_size(errorCode));
			}
			if (errorCode)
			{
				errorCode.clear();
			}
		}

		return totalBytes;
	}

	std::string GuessVersionLabel(std::string_view fileName)
	{
		for (size_t index = 0; index + 1 < fileName.size(); ++index)
		{
			const char current = fileName[index];
			const char next = fileName[index + 1];
			if ((current == 'v' || current == 'V') && std::isdigit(static_cast<unsigned char>(next)))
			{
				size_t endIndex = index + 2;
				while (endIndex < fileName.size())
				{
					const char versionCharacter = fileName[endIndex];
					if (!(std::isalnum(static_cast<unsigned char>(versionCharacter)) || versionCharacter == '.'))
					{
						break;
					}
					++endIndex;
				}

				return std::string(fileName.substr(index, endIndex - index));
			}
		}

		return {};
	}

	std::string BuildInstalledTagLabel(std::string_view rootCategoryName, std::string_view leafCategoryName)
	{
		if (!leafCategoryName.empty())
		{
			return std::string(leafCategoryName);
		}

		if (!rootCategoryName.empty())
		{
			return std::string(rootCategoryName);
		}

		return "GENERAL";
	}

	json BuildInstalledMarkerPayload(const ModsInstalledEntry& entry)
	{
		json marker;
		marker["modId"] = entry.modId;
		marker["modName"] = entry.name;
		marker["submitterName"] = entry.submitterName;
		marker["latestFileId"] = entry.latestFileId;
		marker["latestFileName"] = entry.archiveFileName;
		marker["profileUrl"] = entry.profileUrl;
		marker["archiveFile"] = entry.archiveFileName;
		marker["archivePath"] = entry.archivePath.empty() ? std::string() : WideToUtf8(entry.archivePath.wstring());
		marker["archiveSizeBytes"] = entry.archiveSizeBytes;
		marker["payloadSizeBytes"] = entry.payloadSizeBytes;
		marker["downloadedAtUnix"] = entry.downloadedAtUnix;
		marker["installedAtUnix"] = entry.installedAtUnix;
		marker["lastAppliedAtUnix"] = entry.lastAppliedAtUnix;
		marker["rootCategoryName"] = entry.rootCategoryName;
		marker["leafCategoryName"] = entry.leafCategoryName;
		marker["tagLabel"] = entry.tagLabel;
		marker["versionLabel"] = entry.versionLabel;
		marker["enabled"] = entry.enabled;
		marker["appliedEnabled"] = entry.appliedEnabled;
		marker["installTargetPath"] = entry.installTargetPath.empty() ? std::string() : WideToUtf8(entry.installTargetPath.wstring());
		marker["currentInstallPath"] = entry.currentInstallPath.empty() ? std::string() : WideToUtf8(entry.currentInstallPath.wstring());
		const std::filesystem::path installDirectoryName = !entry.installTargetPath.empty()
			? entry.installTargetPath.filename()
			: entry.currentInstallPath.filename();
		marker["installDirectoryName"] = installDirectoryName.empty() ? std::string() : WideToUtf8(installDirectoryName.wstring());
		return marker;
	}

	bool SaveInstalledMarkerFile(const std::filesystem::path& downloadPath, const ModsInstalledEntry& entry)
	{
		return SaveJsonFile(GetModInstallMarkerPath(downloadPath, entry.modId), BuildInstalledMarkerPayload(entry));
	}

	bool MovePathWithFallback(const std::filesystem::path& sourcePath, const std::filesystem::path& destinationPath)
	{
		if (sourcePath.empty() || destinationPath.empty() || sourcePath == destinationPath)
		{
			return !sourcePath.empty() && !destinationPath.empty();
		}

		std::error_code errorCode;
		std::filesystem::create_directories(destinationPath.parent_path(), errorCode);
		if (errorCode)
		{
			return false;
		}

		errorCode.clear();
		std::filesystem::rename(sourcePath, destinationPath, errorCode);
		if (!errorCode)
		{
			return true;
		}

		errorCode.clear();
		std::filesystem::remove_all(destinationPath, errorCode);
		errorCode.clear();
		std::filesystem::copy(sourcePath, destinationPath, std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, errorCode);
		if (errorCode)
		{
			errorCode.clear();
			std::filesystem::remove_all(destinationPath, errorCode);
			return false;
		}

		errorCode.clear();
		std::filesystem::remove_all(sourcePath, errorCode);
		return !errorCode;
	}

	std::optional<std::filesystem::path> LoadInstalledModPath(const std::filesystem::path& downloadPath, int modId, const std::filesystem::path& preferredModLoaderRoot = {})
	{
		const json marker = LoadJsonFile(GetModInstallMarkerPath(downloadPath, modId));
		if (!marker.is_object())
		{
			return std::nullopt;
		}

		const std::string installedPathUtf8 = JsonStringOr(marker, "currentInstallPath", JsonStringOr(marker, "installTargetPath"));
		if (installedPathUtf8.empty())
		{
			const std::string fallbackPathUtf8 = JsonStringOr(marker, "installTargetPath");
			if (fallbackPathUtf8.empty())
			{
				return std::nullopt;
			}
		}

		const std::filesystem::path installTargetPath = Utf8ToWide(JsonStringOr(marker, "installTargetPath"));
		const std::filesystem::path installedPath = Utf8ToWide(installedPathUtf8.empty() ? JsonStringOr(marker, "installTargetPath") : installedPathUtf8);
		const std::string installDirectoryNameUtf8 = JsonStringOr(marker, "installDirectoryName");
		const std::filesystem::path installDirectoryPath = installDirectoryNameUtf8.empty()
			? std::filesystem::path(installTargetPath.filename())
			: std::filesystem::path(Utf8ToWide(installDirectoryNameUtf8));

		if (!preferredModLoaderRoot.empty())
		{
			const std::filesystem::path reboundActivePath = BuildManagedModInstallDirectoryPath(preferredModLoaderRoot, installDirectoryPath, modId);
			if (DirectoryExists(reboundActivePath))
			{
				return reboundActivePath;
			}

			const std::filesystem::path reboundDisabledPath = BuildDisabledModInstallDirectoryPath(preferredModLoaderRoot, installDirectoryPath, modId);
			if (DirectoryExists(reboundDisabledPath))
			{
				return reboundDisabledPath;
			}

			return std::nullopt;
		}

		if (DirectoryExists(installedPath))
		{
			return installedPath;
		}

		if (DirectoryExists(installTargetPath))
		{
			return installTargetPath;
		}

		const std::filesystem::path modLoaderRoot = !installTargetPath.empty()
			? ResolveModLoaderRootFromManagedPath(installTargetPath)
			: ResolveModLoaderRootFromManagedPath(installedPath);
		if (modLoaderRoot.empty())
		{
			return std::nullopt;
		}

		const std::filesystem::path disabledPath = BuildDisabledModInstallDirectoryPath(
			modLoaderRoot,
			installDirectoryPath,
			modId);
		if (DirectoryExists(disabledPath))
		{
			return disabledPath;
		}

		return std::nullopt;
	}

	bool IsZipArchivePath(const std::filesystem::path& archivePath)
	{
		std::string extension = WideToUtf8(archivePath.extension().wstring());
		for (char& character : extension)
		{
			character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
		}

		return extension == ".zip";
	}

	std::filesystem::path FindFileRecursively(const std::filesystem::path& rootPath, const wchar_t* fileName)
	{
		if (fileName == nullptr || *fileName == L'\0')
		{
			return {};
		}

		std::error_code errorCode;
		if (!std::filesystem::exists(rootPath, errorCode))
		{
			return {};
		}

		for (std::filesystem::recursive_directory_iterator iterator(rootPath, std::filesystem::directory_options::skip_permission_denied, errorCode), end;
			iterator != end;
			iterator.increment(errorCode))
		{
			if (errorCode)
			{
				errorCode.clear();
				continue;
			}

			const std::filesystem::directory_entry& entry = *iterator;
			if (!entry.is_regular_file(errorCode))
			{
				if (errorCode)
				{
					errorCode.clear();
				}
				continue;
			}

			if (_wcsicmp(entry.path().filename().c_str(), fileName) == 0)
			{
				return entry.path();
			}
		}

		return {};
	}

	ModLoaderReleaseAsset FetchLatestGitHubReleaseAsset(const wchar_t* latestReleaseUrl, std::string_view preferredArchiveToken, std::string_view releaseLabel)
	{
		const json payload = json::parse(ReadUrlText(latestReleaseUrl));
		if (!payload.is_object())
		{
			throw std::runtime_error("GitHub latest release payload is invalid");
		}

		ModLoaderReleaseAsset result;
		result.versionTag = JsonStringOr(payload, "tag_name");
		std::optional<ModLoaderReleaseAsset> fallbackAsset;
		if (const auto assetsIt = payload.find("assets"); assetsIt != payload.end() && assetsIt->is_array())
		{
			for (const json& assetNode : *assetsIt)
			{
				const std::string assetName = JsonStringOr(assetNode, "name");
				const std::string downloadUrl = JsonStringOr(assetNode, "browser_download_url");
				if (assetName.empty() || downloadUrl.empty())
				{
					continue;
				}

				const bool isZipArchive = std::string_view(assetName).ends_with(".zip");
				const bool isSourceArchive = assetName.find("Source code") != std::string::npos;
				if (!isZipArchive || isSourceArchive)
				{
					continue;
				}

				if (!fallbackAsset.has_value())
				{
					fallbackAsset = { result.versionTag, assetName, downloadUrl };
				}

				if (!preferredArchiveToken.empty() && assetName.find(preferredArchiveToken) != std::string::npos)
				{
					result.assetName = assetName;
					result.downloadUrl = downloadUrl;
					return result;
				}
			}
		}

		if (fallbackAsset.has_value())
		{
			return *fallbackAsset;
		}

		throw std::runtime_error("Unable to locate " + std::string(releaseLabel) + " release archive");
	}

	ModLoaderReleaseAsset FetchLatestGitHubReleaseAssetByName(const wchar_t* latestReleaseUrl, std::string_view assetFileName, std::string_view releaseLabel)
	{
		const json payload = json::parse(ReadUrlText(latestReleaseUrl));
		if (!payload.is_object())
		{
			throw std::runtime_error("GitHub latest release payload is invalid");
		}

		ModLoaderReleaseAsset result;
		result.versionTag = JsonStringOr(payload, "tag_name");
		if (const auto assetsIt = payload.find("assets"); assetsIt != payload.end() && assetsIt->is_array())
		{
			for (const json& assetNode : *assetsIt)
			{
				const std::string assetName = JsonStringOr(assetNode, "name");
				const std::string downloadUrl = JsonStringOr(assetNode, "browser_download_url");
				if (assetName.empty() || downloadUrl.empty())
				{
					continue;
				}

				if (assetName == assetFileName)
				{
					result.assetName = assetName;
					result.downloadUrl = downloadUrl;
					return result;
				}
			}
		}

		throw std::runtime_error("Unable to locate " + std::string(releaseLabel) + " asset: " + std::string(assetFileName));
	}

	ModLoaderReleaseAsset FetchLatestModLoaderReleaseAsset()
	{
		return FetchLatestGitHubReleaseAsset(
			L"https://api.github.com/repos/SpectrumQT/EFMI-Package/releases/latest",
			"EFMI-PACKAGE",
			"EFMI");
	}

	ModLoaderReleaseAsset FetchLatestModLoaderLibsReleaseAsset()
	{
		return FetchLatestGitHubReleaseAsset(
			L"https://api.github.com/repos/SpectrumQT/XXMI-Libs-Package/releases/latest",
			"XXMI-PACKAGE",
			"XXMI libs");
	}

	ModLoaderReleaseAsset FetchLatestModLoaderLibsManifestAsset()
	{
		return FetchLatestGitHubReleaseAssetByName(
			L"https://api.github.com/repos/SpectrumQT/XXMI-Libs-Package/releases/latest",
			"Manifest.json",
			"XXMI libs manifest");
	}

	ModLoaderReleaseAsset FetchLatestXxmiLauncherReleaseAsset()
	{
		return FetchLatestGitHubReleaseAsset(
			L"https://api.github.com/repos/SpectrumQT/XXMI-Launcher/releases/latest",
			"Portable",
			"XXMI Launcher");
	}

	json SerializeCatalogEntry(const ModsCatalogEntry& entry)
	{
		json node;
		node["modId"] = entry.modId;
		node["latestFileId"] = entry.latestFileId;
		node["name"] = entry.name;
		node["submitterName"] = entry.submitterName;
		node["rootCategoryName"] = entry.rootCategoryName;
		node["leafCategoryName"] = entry.leafCategoryName;
		node["profileUrl"] = entry.profileUrl;
		node["previewImageUrl"] = entry.previewImageUrl;
		node["previewCacheFile"] = entry.previewCachePath.empty() ? std::string() : WideToUtf8(entry.previewCachePath.filename().wstring());
		node["latestFileName"] = entry.latestFileName;
		node["latestDownloadUrl"] = entry.latestDownloadUrl;
		node["latestFileSizeBytes"] = entry.latestFileSizeBytes;
		node["latestFileDownloadCount"] = entry.latestFileDownloadCount;
		node["likeCount"] = entry.likeCount;
		node["viewCount"] = entry.viewCount;
		node["dateAddedUnix"] = entry.dateAddedUnix;
		node["isNsfw"] = entry.isNsfw;
		return node;
	}

	bool SaveCatalogPage(const std::filesystem::path& pageCachePath, int pageIndex, const std::vector<ModsCatalogEntry>& entries)
	{
		std::error_code errorCode;
		std::filesystem::create_directories(pageCachePath, errorCode);
		if (errorCode)
		{
			return false;
		}

		json payload;
		payload["pageIndex"] = pageIndex;
		payload["cachedAtUnix"] = static_cast<long long>(std::time(nullptr));
		payload["entries"] = json::array();
		for (const ModsCatalogEntry& entry : entries)
		{
			payload["entries"].push_back(SerializeCatalogEntry(entry));
		}

		const std::filesystem::path destinationPath = GetCatalogPagePath(pageCachePath, pageIndex);
		const std::filesystem::path tempPath = destinationPath.parent_path() / (destinationPath.filename().wstring() + L".part");
		std::ofstream output(tempPath, std::ios::binary | std::ios::trunc);
		if (!output.is_open())
		{
			return false;
		}

		output << payload.dump(2);
		output.close();
		std::filesystem::rename(tempPath, destinationPath, errorCode);
		if (!errorCode)
		{
			return true;
		}

		errorCode.clear();
		std::filesystem::copy_file(tempPath, destinationPath, std::filesystem::copy_options::overwrite_existing, errorCode);
		std::filesystem::remove(tempPath, errorCode);
		return !errorCode;
	}

	bool LoadCatalogPage(const std::filesystem::path& pageCachePath, const std::filesystem::path& coverCachePath, const std::filesystem::path& downloadPath, const std::filesystem::path& preferredModLoaderRoot, int pageIndex, std::vector<ModsCatalogEntry>* outEntries, long long* outCachedAtUnix = nullptr)
	{
		if (outEntries == nullptr)
		{
			return false;
		}

		if (outCachedAtUnix != nullptr)
		{
			*outCachedAtUnix = 0;
		}

		std::ifstream input(GetCatalogPagePath(pageCachePath, pageIndex), std::ios::binary);
		if (!input.is_open())
		{
			return false;
		}

		json payload = json::parse(input, nullptr, false);
		if (payload.is_discarded())
		{
			return false;
		}

		if (outCachedAtUnix != nullptr)
		{
			*outCachedAtUnix = JsonIntegerOr(payload, "cachedAtUnix", 0);
		}

		const auto entriesIt = payload.find("entries");
		if (entriesIt == payload.end() || !entriesIt->is_array())
		{
			return false;
		}

		std::vector<ModsCatalogEntry> entries;
		entries.reserve(entriesIt->size());
		std::error_code errorCode;
		for (const json& node : *entriesIt)
		{
			ModsCatalogEntry entry;
			entry.modId = node.value("modId", 0);
			entry.latestFileId = node.value("latestFileId", 0);
			entry.name = JsonStringOr(node, "name");
			entry.submitterName = JsonStringOr(node, "submitterName");
			entry.rootCategoryName = JsonStringOr(node, "rootCategoryName");
			entry.leafCategoryName = JsonStringOr(node, "leafCategoryName");
			entry.profileUrl = NormalizeProfileUrl(JsonStringOr(node, "profileUrl"), entry.modId);
			entry.previewImageUrl = JsonStringOr(node, "previewImageUrl");
			entry.latestFileName = JsonStringOr(node, "latestFileName");
			entry.latestDownloadUrl = JsonStringOr(node, "latestDownloadUrl");
			entry.latestFileSizeBytes = JsonIntegerOr(node, "latestFileSizeBytes");
			entry.latestFileDownloadCount = JsonIntegerOr(node, "latestFileDownloadCount");
			entry.likeCount = JsonIntegerOr(node, "likeCount");
			entry.viewCount = JsonIntegerOr(node, "viewCount");
			entry.dateAddedUnix = JsonIntegerOr(node, "dateAddedUnix");
			entry.isNsfw = node.value("isNsfw", false);

			const std::string previewCacheFile = JsonStringOr(node, "previewCacheFile");
			if (!previewCacheFile.empty())
			{
				entry.previewCachePath = coverCachePath / Utf8ToWide(previewCacheFile);
				entry.previewCached = std::filesystem::exists(entry.previewCachePath, errorCode);
			}

			if (const std::optional<std::filesystem::path> installedPath = LoadInstalledModPath(downloadPath, entry.modId, preferredModLoaderRoot); installedPath.has_value())
			{
				entry.downloadedFilePath = *installedPath;
				entry.downloadState = ModsDownloadState::Downloaded;
			}
			else if (!entry.latestFileName.empty())
			{
				entry.downloadedFilePath = downloadPath / Utf8ToWide(SanitizeFileName(entry.latestFileName));
				entry.downloadState = ModsDownloadState::Available;
			}

			entries.push_back(std::move(entry));
		}

		*outEntries = std::move(entries);
		return true;
	}

	std::string NormalizeWorkshopFilterKey(std::string_view value)
	{
		return value.empty() ? std::string("UNCATEGORIZED") : std::string(value);
	}

	bool CatalogEntryMatchesWorkshopFilter(const ModsCatalogEntry& entry, std::string_view filterKey, std::string_view query)
	{
		if (!filterKey.empty() && NormalizeWorkshopFilterKey(entry.rootCategoryName) != filterKey)
		{
			return false;
		}

		return ContainsCatalogTextInsensitive(entry.rootCategoryName, query)
			|| ContainsCatalogTextInsensitive(entry.leafCategoryName, query)
			|| ContainsCatalogTextInsensitive(entry.submitterName, query)
			|| ContainsCatalogTextInsensitive(entry.name, query);
	}

	template <typename Callback>
	bool ForEachCachedCatalogEntry(
		const std::filesystem::path& pageCachePath,
		const std::filesystem::path& coverCachePath,
		const std::filesystem::path& downloadPath,
		const std::filesystem::path& preferredModLoaderRoot,
		int cachedPageCount,
		int currentPageIndex,
		const std::vector<ModsCatalogEntry>& currentEntries,
		Callback&& callback)
	{
		std::unordered_set<int> seen;
		bool injectedCurrentEntries = false;

		auto visitEntries = [&](const std::vector<ModsCatalogEntry>& entries)
		{
			for (const ModsCatalogEntry& entry : entries)
			{
				if (entry.modId != 0 && !seen.insert(entry.modId).second)
				{
					continue;
				}

				if (!callback(entry))
				{
					return false;
				}
			}

			return true;
		};

		if (cachedPageCount <= 0)
		{
			return visitEntries(currentEntries);
		}

		for (int pageIndex = 1; pageIndex <= cachedPageCount; ++pageIndex)
		{
			if (pageIndex == currentPageIndex && !currentEntries.empty())
			{
				if (!visitEntries(currentEntries))
				{
					return false;
				}
				injectedCurrentEntries = true;
				continue;
			}

			std::vector<ModsCatalogEntry> pageEntries;
			if (!LoadCatalogPage(pageCachePath, coverCachePath, downloadPath, preferredModLoaderRoot, pageIndex, &pageEntries))
			{
				continue;
			}

			if (!visitEntries(pageEntries))
			{
				return false;
			}
		}

		if (!injectedCurrentEntries)
		{
			if (!visitEntries(currentEntries))
			{
				return false;
			}
		}

		return true;
	}

	std::vector<std::string> CollectWorkshopFilterKeys(
		const std::filesystem::path& pageCachePath,
		const std::filesystem::path& coverCachePath,
		const std::filesystem::path& downloadPath,
		const std::filesystem::path& preferredModLoaderRoot,
		int cachedPageCount,
		int currentPageIndex,
		const std::vector<ModsCatalogEntry>& currentEntries)
	{
		std::vector<std::string> filterKeys;
		std::unordered_set<std::string> seen;
		ForEachCachedCatalogEntry(pageCachePath, coverCachePath, downloadPath, preferredModLoaderRoot, cachedPageCount, currentPageIndex, currentEntries,
			[&](const ModsCatalogEntry& entry)
			{
				AppendWorkshopFilterKey(filterKeys, seen, entry.rootCategoryName);
				return true;
			});
		return filterKeys;
	}

	ModsCatalogEntry* FindCatalogEntryById(std::vector<ModsCatalogEntry>& entries, int modId)
	{
		auto entryIt = std::find_if(entries.begin(), entries.end(), [modId](const ModsCatalogEntry& entry)
		{
			return entry.modId == modId;
		});

		return entryIt == entries.end() ? nullptr : &(*entryIt);
	}

	const ModsCatalogEntry* FindCatalogEntryById(const std::vector<ModsCatalogEntry>& entries, int modId)
	{
		auto entryIt = std::find_if(entries.begin(), entries.end(), [modId](const ModsCatalogEntry& entry)
		{
			return entry.modId == modId;
		});

		return entryIt == entries.end() ? nullptr : &(*entryIt);
	}

	std::optional<ModsCatalogEntry> FindCachedCatalogEntry(
		const std::filesystem::path& pageCachePath,
		const std::filesystem::path& coverCachePath,
		const std::filesystem::path& downloadPath,
		const std::filesystem::path& preferredModLoaderRoot,
		int cachedPageCount,
		int currentPageIndex,
		const std::vector<ModsCatalogEntry>& currentEntries,
		int modId)
	{
		if (const ModsCatalogEntry* currentEntry = FindCatalogEntryById(currentEntries, modId); currentEntry != nullptr)
		{
			return *currentEntry;
		}

		std::optional<ModsCatalogEntry> foundEntry;
		ForEachCachedCatalogEntry(pageCachePath, coverCachePath, downloadPath, preferredModLoaderRoot, cachedPageCount, currentPageIndex, currentEntries,
			[&](const ModsCatalogEntry& entry)
			{
				if (entry.modId != modId)
				{
					return true;
				}

				foundEntry = entry;
				return false;
			});
		return foundEntry;
	}

	ModsCatalogPageSlice BuildFilteredCatalogPageSlice(
		const std::filesystem::path& pageCachePath,
		const std::filesystem::path& coverCachePath,
		const std::filesystem::path& downloadPath,
		const std::filesystem::path& preferredModLoaderRoot,
		int cachedPageCount,
		int currentPageIndex,
		const std::vector<ModsCatalogEntry>& currentEntries,
		bool isDownloading,
		int activeDownloadModId,
		std::string_view filterKey,
		std::string_view query,
		int requestedPageIndex,
		size_t pageSize)
	{
		ModsCatalogPageSlice slice;
		slice.pageIndex = (std::max)(1, requestedPageIndex);
		const size_t resolvedPageSize = (std::max)(pageSize, static_cast<size_t>(1));
		const size_t firstMatchIndex = static_cast<size_t>(slice.pageIndex - 1) * resolvedPageSize;
		const size_t lastMatchIndex = firstMatchIndex + resolvedPageSize;
		slice.entries.reserve(resolvedPageSize);

		size_t matchedCount = 0;
		ForEachCachedCatalogEntry(pageCachePath, coverCachePath, downloadPath, preferredModLoaderRoot, cachedPageCount, currentPageIndex, currentEntries,
			[&](const ModsCatalogEntry& entry)
			{
				if (!CatalogEntryMatchesWorkshopFilter(entry, filterKey, query))
				{
					return true;
				}

				if (matchedCount >= firstMatchIndex && matchedCount < lastMatchIndex)
				{
					ModsCatalogEntry pageEntry = entry;
					if (isDownloading && activeDownloadModId == pageEntry.modId)
					{
						pageEntry.downloadState = ModsDownloadState::Downloading;
						pageEntry.downloadError.clear();
					}
					slice.entries.push_back(std::move(pageEntry));
				}

				++matchedCount;
				return true;
			});

		slice.totalMatchCount = matchedCount;
		slice.pageCount = (std::max)(1, static_cast<int>((matchedCount + resolvedPageSize - 1) / resolvedPageSize));
		return slice;
	}

	std::string FormatTimestamp(std::time_t timestamp)
	{
		std::tm timeInfo{};
		if (localtime_s(&timeInfo, &timestamp) != 0)
		{
			return {};
		}

		char buffer[32] = {};
		strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M", &timeInfo);
		return buffer;
	}

	std::vector<int> FetchLatestModIds(int pageIndex)
	{
		wchar_t url[256] = {};
		swprintf_s(url, L"https://api.gamebanana.com/Core/List/New?gameid=%d&itemtype=Mod&format=json&page=%d", kEndfieldGameId, pageIndex);

		const json payload = json::parse(ReadUrlText(url));
		std::vector<int> ids;
		if (!payload.is_array())
		{
			return ids;
		}

		for (const json& item : payload)
		{
			if (item.is_array() && item.size() >= 2 && item[0].is_string() && item[1].is_number_integer() && item[0].get<std::string>() == "Mod")
			{
				ids.push_back(item[1].get<int>());
			}
		}

		return ids;
	}

	ModDetailPayload FetchModDetail(int modId)
	{
		wchar_t url[512] = {};
		swprintf_s(
			url,
			L"https://gamebanana.com/apiv11/Mod/%d?_csvProperties=_sName,_aPreviewMedia,_aSubmitter,_aCategory,_aRootCategory,_sProfileUrl,_tsDateAdded,_nLikeCount,_nViewCount,_bIsNsfw",
			modId);

		const json payload = json::parse(ReadUrlText(url));
		ModDetailPayload detail;
		detail.name = JsonStringOr(payload, "_sName");
		detail.profileUrl = JsonStringOr(payload, "_sProfileUrl");
		detail.likeCount = JsonIntegerOr(payload, "_nLikeCount");
		detail.viewCount = JsonIntegerOr(payload, "_nViewCount");
		detail.dateAddedUnix = JsonIntegerOr(payload, "_tsDateAdded");
		detail.isNsfw = payload.value("_bIsNsfw", false);

		if (const auto submitterIt = payload.find("_aSubmitter"); submitterIt != payload.end() && submitterIt->is_object())
		{
			detail.submitterName = JsonStringOr(*submitterIt, "_sName");
		}

		if (const auto rootCategoryIt = payload.find("_aRootCategory"); rootCategoryIt != payload.end() && rootCategoryIt->is_object())
		{
			detail.rootCategoryName = JsonStringOr(*rootCategoryIt, "_sName");
		}

		if (const auto categoryIt = payload.find("_aCategory"); categoryIt != payload.end() && categoryIt->is_object())
		{
			detail.leafCategoryName = JsonStringOr(*categoryIt, "_sName");
		}

		if (const auto mediaIt = payload.find("_aPreviewMedia"); mediaIt != payload.end() && mediaIt->is_object())
		{
			if (const auto imagesIt = mediaIt->find("_aImages"); imagesIt != mediaIt->end() && imagesIt->is_array() && !imagesIt->empty())
			{
				const json& firstImage = (*imagesIt)[0];
				const std::string baseUrl = JsonStringOr(firstImage, "_sBaseUrl");
				const std::string preferredFile = JsonStringOr(firstImage, "_sFile530", JsonStringOr(firstImage, "_sFile"));
				detail.previewImageUrl = JoinUrl(baseUrl, preferredFile);
				detail.previewFileName = preferredFile;
			}
		}

		return detail;
	}

	std::optional<ModFilePayload> FetchLatestFile(int modId)
	{
		wchar_t url[256] = {};
		swprintf_s(url, L"https://gamebanana.com/apiv11/Mod/%d/Files", modId);

		const json payload = json::parse(ReadUrlText(url));
		if (!payload.is_array() || payload.empty())
		{
			return std::nullopt;
		}

		const json* latest = nullptr;
		for (const json& fileNode : payload)
		{
			if (!fileNode.is_object() || fileNode.value("_bIsArchived", false))
			{
				continue;
			}

			if (latest == nullptr || JsonIntegerOr(fileNode, "_tsDateAdded") > JsonIntegerOr(*latest, "_tsDateAdded"))
			{
				latest = &fileNode;
			}
		}

		if (latest == nullptr)
		{
			return std::nullopt;
		}

		ModFilePayload file;
		file.fileId = static_cast<int>(JsonIntegerOr(*latest, "_idRow"));
		file.fileName = JsonStringOr(*latest, "_sFile");
		file.downloadUrl = JsonStringOr(*latest, "_sDownloadUrl");
		file.fileSizeBytes = JsonIntegerOr(*latest, "_nFilesize");
		file.downloadCount = JsonIntegerOr(*latest, "_nDownloadCount");
		file.dateAddedUnix = JsonIntegerOr(*latest, "_tsDateAdded");
		return file;
	}
}

ModsService::ModsService(std::filesystem::path rootCachePath)
	: m_rootCachePath(std::move(rootCachePath))
	, m_coverCachePath(m_rootCachePath / "covers")
	, m_downloadPath(m_rootCachePath / "downloads")
	, m_pageCachePath(m_rootCachePath / "pages")
	, m_modLoaderStatePath(m_rootCachePath / "mod-loader-state.json")
{
	m_snapshot.cacheDirectory = m_coverCachePath;
	m_snapshot.downloadDirectory = m_downloadPath;
	m_snapshot.currentPageIndex = 1;
	std::error_code errorCode;
	std::filesystem::create_directories(m_coverCachePath, errorCode);
	std::filesystem::create_directories(m_downloadPath, errorCode);
	std::filesystem::create_directories(m_pageCachePath, errorCode);
	std::filesystem::create_directories(m_rootCachePath / "mod-loader", errorCode);
	m_snapshot.cacheReady = !errorCode;
	m_snapshot.cachedPageCount = DetectCachedPageCount(m_pageCachePath);
	for (int pageIndex = 1; pageIndex <= m_snapshot.cachedPageCount; ++pageIndex)
	{
		if (const std::optional<long long> cachedAtUnix = LoadCatalogPageCachedAtUnix(m_pageCachePath, pageIndex); cachedAtUnix.has_value())
		{
			m_pageCacheTimestamps[pageIndex] = *cachedAtUnix;
		}
	}
	LoadCachedPageLocked(m_requestedPageIndex);
	LoadModLoaderStateLocked();
	ReloadInstalledModsLocked();
	if (!m_snapshot.hasLoaded)
	{
		m_snapshot.statusMessage = "Awaiting GameBanana sync";
	}
}

ModsService::~ModsService()
{
	if (m_refreshTask.valid())
	{
		m_refreshTask.get();
	}

	if (m_downloadTask.valid())
	{
		m_downloadTask.get();
	}

	if (m_modLoaderTask.valid())
	{
		m_modLoaderTask.get();
	}
}

void ModsService::Poll()
{
	bool refreshCompleted = false;
	if (m_refreshTask.valid() && m_refreshTask.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
	{
		m_refreshTask.get();
		refreshCompleted = true;
	}

	if (m_downloadTask.valid() && m_downloadTask.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
	{
		m_downloadTask.get();
	}

	if (m_modLoaderTask.valid() && m_modLoaderTask.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
	{
		m_modLoaderTask.get();
	}

	if (refreshCompleted)
	{
		std::lock_guard<std::mutex> guard(m_mutex);
		TryScheduleRefreshLocked(false);
	}
}

void ModsService::EnsureRefresh()
{
	std::lock_guard<std::mutex> guard(m_mutex);
	TryScheduleRefreshLocked(false);
}

void ModsService::ForceRefresh()
{
	std::lock_guard<std::mutex> guard(m_mutex);
	ReloadInstalledModsLocked();
	m_forcedRefreshPageIndex = m_requestedPageIndex;
	TryScheduleRefreshLocked(true);
}

void ModsService::SetActivePage(int pageIndex)
{
	std::lock_guard<std::mutex> guard(m_mutex);
	pageIndex = (std::max)(1, pageIndex);
	if (m_knownLastPageIndex > 0)
	{
		pageIndex = (std::min)(pageIndex, m_knownLastPageIndex);
	}

	m_requestedPageIndex = pageIndex;
	LoadCachedPageLocked(pageIndex);
	TryScheduleRefreshLocked(false);
}

void ModsService::SetModLoaderInstallPath(std::filesystem::path installPath)
{
	std::lock_guard<std::mutex> guard(m_mutex);
	m_snapshot.modLoaderInstallPath = std::move(installPath);
	m_snapshot.modLoaderInstallPathLabel = m_snapshot.modLoaderInstallPath.empty()
		? std::string()
		: WideToUtf8(m_snapshot.modLoaderInstallPath.wstring());
	m_snapshot.modLoaderLastError.clear();
	RefreshModLoaderInstalledLocked();
	SaveModLoaderStateLocked();
	ReloadInstalledModsLocked();
}

void ModsService::InstallModLoader()
{
	std::lock_guard<std::mutex> guard(m_mutex);
	if (m_snapshot.isInstallingModLoader || m_snapshot.modLoaderInstallPath.empty())
	{
		return;
	}

	m_snapshot.isInstallingModLoader = true;
	m_snapshot.modLoaderInstallProgress = 0.0f;
	m_snapshot.modLoaderInstallReceivedBytes = 0;
	m_snapshot.modLoaderInstallTotalBytes = 0;
	m_snapshot.modLoaderLastError.clear();
	m_snapshot.modLoaderStatusMessage = "Fetching latest EFMI release";
	const std::filesystem::path installPath = m_snapshot.modLoaderInstallPath;
	m_modLoaderTask = std::async(std::launch::async, [this, installPath]()
	{
		InstallModLoaderWorker(installPath);
	});
}

void ModsService::RequestDownload(int modId)
{
	std::lock_guard<std::mutex> guard(m_mutex);
	if (!m_snapshot.modLoaderInstalled || m_snapshot.modLoaderInstallPath.empty())
	{
		m_snapshot.modLoaderStatusMessage = "Install EFMI loader before installing mods";
		m_snapshot.statusMessage = "Install EFMI loader before downloading mods";
		return;
	}

	if (m_snapshot.isDownloading)
	{
		if (m_snapshot.activeDownloadModId != modId)
		{
			m_snapshot.statusMessage = "Another mod install is already in progress";
		}
		return;
	}

	const std::optional<ModsCatalogEntry> sourceEntry = FindCachedCatalogEntry(
		m_pageCachePath,
		m_coverCachePath,
		m_downloadPath,
		m_snapshot.modLoaderInstallPath,
		m_snapshot.cachedPageCount,
		m_snapshot.currentPageIndex,
		m_snapshot.entries,
		modId);

	if (!sourceEntry.has_value() || sourceEntry->latestDownloadUrl.empty() || sourceEntry->latestFileName.empty())
	{
		return;
	}

	if (ModsCatalogEntry* currentEntry = FindCatalogEntryById(m_snapshot.entries, modId); currentEntry != nullptr)
	{
		currentEntry->downloadState = ModsDownloadState::Downloading;
		currentEntry->downloadError.clear();
	}
	m_snapshot.isDownloading = true;
	m_snapshot.activeDownloadModId = modId;
	m_snapshot.activeDownloadProgress = 0.0f;
	m_snapshot.activeDownloadReceivedBytes = 0;
	m_snapshot.activeDownloadTotalBytes = sourceEntry->latestFileSizeBytes;
	m_snapshot.statusMessage = "Downloading " + sourceEntry->name;
	m_snapshot.lastError.clear();
	m_downloadTask = std::async(std::launch::async, [this, modId]()
	{
		DownloadWorker(modId);
	});
}

void ModsService::SetInstalledModEnabled(int modId, bool enabled)
{
	std::lock_guard<std::mutex> guard(m_mutex);
	auto installedIt = std::find_if(m_snapshot.installedMods.begin(), m_snapshot.installedMods.end(), [modId](const ModsInstalledEntry& entry)
	{
		return entry.modId == modId;
	});

	if (installedIt == m_snapshot.installedMods.end() || installedIt->enabled == enabled)
	{
		return;
	}

	if (installedIt->missingPayload)
	{
		m_snapshot.lastError = "Selected mod payload is missing // delete the stale record or redownload the mod";
		m_snapshot.statusMessage = "Mod payload missing";
		return;
	}

	const bool previousEnabled = installedIt->enabled;
	installedIt->enabled = enabled;
	installedIt->hasPendingApply = installedIt->enabled != installedIt->appliedEnabled;
	if (!SaveInstalledMarkerFile(m_downloadPath, *installedIt))
	{
		installedIt->enabled = previousEnabled;
		installedIt->hasPendingApply = installedIt->enabled != installedIt->appliedEnabled;
		m_snapshot.lastError = "Unable to persist mod toggle state";
		return;
	}

	m_snapshot.lastError.clear();
	m_snapshot.statusMessage = std::string(enabled ? "Queued enable for " : "Queued disable for ") + installedIt->name;
	RecomputeDerivedLocked();
}

void ModsService::ApplyLoadout()
{
	std::lock_guard<std::mutex> guard(m_mutex);
	if (m_snapshot.installedMods.empty())
	{
		return;
	}

	const long long appliedAtUnix = static_cast<long long>(std::time(nullptr));
	size_t appliedCount = 0;
	size_t skippedCount = 0;
	for (ModsInstalledEntry& entry : m_snapshot.installedMods)
	{
		if (!entry.hasPendingApply)
		{
			continue;
		}

		if (entry.missingPayload)
		{
			++skippedCount;
			continue;
		}

		const std::filesystem::path modLoaderRoot = !m_snapshot.modLoaderInstallPath.empty()
			? m_snapshot.modLoaderInstallPath
			: ResolveModLoaderRootFromManagedPath(!entry.currentInstallPath.empty() ? entry.currentInstallPath : entry.installTargetPath);
		const std::filesystem::path installDirectoryName = !entry.installTargetPath.empty()
			? entry.installTargetPath.filename()
			: entry.currentInstallPath.filename();
		const std::filesystem::path sourcePath = !entry.currentInstallPath.empty() ? entry.currentInstallPath : entry.installTargetPath;
		const std::filesystem::path destinationPath = entry.enabled
			? entry.installTargetPath
			: BuildDisabledModInstallDirectoryPath(modLoaderRoot, installDirectoryName, entry.modId);

		if (modLoaderRoot.empty() || sourcePath.empty() || destinationPath.empty() || !DirectoryExists(sourcePath))
		{
			entry.missingPayload = true;
			++skippedCount;
			continue;
		}

		if (sourcePath != destinationPath && !MovePathWithFallback(sourcePath, destinationPath))
		{
			++skippedCount;
			continue;
		}

		entry.currentInstallPath = destinationPath;
		entry.appliedEnabled = entry.enabled;
		entry.hasPendingApply = false;
		entry.missingPayload = !DirectoryExists(destinationPath);
		entry.lastAppliedAtUnix = appliedAtUnix;
		entry.payloadSizeBytes = entry.payloadSizeBytes > 0 ? entry.payloadSizeBytes : ComputeDirectorySize(destinationPath);
		SaveInstalledMarkerFile(m_downloadPath, entry);
		++appliedCount;
	}

	ReloadInstalledModsLocked();
	m_snapshot.lastError = skippedCount > 0 ? (std::to_string(skippedCount) + " modules require audit before they can be applied") : std::string();
	m_snapshot.statusMessage = appliedCount > 0
		? ("Loadout applied // " + std::to_string(appliedCount) + " module" + (appliedCount == 1 ? std::string() : std::string("s")) + " updated")
		: (skippedCount > 0 ? "Loadout apply skipped // missing payload detected" : "Loadout already synchronized");
	RecomputeDerivedLocked();
}

void ModsService::RemoveInstalledMod(int modId)
{
	std::lock_guard<std::mutex> guard(m_mutex);
	auto installedIt = std::find_if(m_snapshot.installedMods.begin(), m_snapshot.installedMods.end(), [modId](const ModsInstalledEntry& entry)
	{
		return entry.modId == modId;
	});

	if (installedIt == m_snapshot.installedMods.end())
	{
		std::error_code markerError;
		std::filesystem::remove(GetModInstallMarkerPath(m_downloadPath, modId), markerError);
		ReloadInstalledModsLocked();
		RecomputeDerivedLocked();
		return;
	}

	const std::string removedName = installedIt->name;
	const std::filesystem::path currentInstallPath = installedIt->currentInstallPath;
	const std::filesystem::path installTargetPath = installedIt->installTargetPath;
	const std::filesystem::path modLoaderRoot = !m_snapshot.modLoaderInstallPath.empty()
		? m_snapshot.modLoaderInstallPath
		: ResolveModLoaderRootFromManagedPath(!currentInstallPath.empty() ? currentInstallPath : installTargetPath);
	const std::filesystem::path installDirectoryName = !installTargetPath.empty()
		? installTargetPath.filename()
		: currentInstallPath.filename();
	const std::filesystem::path disabledInstallPath = modLoaderRoot.empty()
		? std::filesystem::path()
		: BuildDisabledModInstallDirectoryPath(modLoaderRoot, installDirectoryName, modId);

	std::error_code errorCode;
	if (DirectoryExists(currentInstallPath))
	{
		std::filesystem::remove_all(currentInstallPath, errorCode);
	}
	if (!installTargetPath.empty() && installTargetPath != currentInstallPath && DirectoryExists(installTargetPath))
	{
		errorCode.clear();
		std::filesystem::remove_all(installTargetPath, errorCode);
	}
	if (!disabledInstallPath.empty() && disabledInstallPath != currentInstallPath && disabledInstallPath != installTargetPath && DirectoryExists(disabledInstallPath))
	{
		errorCode.clear();
		std::filesystem::remove_all(disabledInstallPath, errorCode);
	}
	if (!installedIt->archivePath.empty() && std::filesystem::exists(installedIt->archivePath, errorCode))
	{
		errorCode.clear();
		std::filesystem::remove(installedIt->archivePath, errorCode);
	}

	errorCode.clear();
	std::filesystem::remove(GetModInstallMarkerPath(m_downloadPath, modId), errorCode);
	ReloadInstalledModsLocked();
	m_snapshot.lastError.clear();
	m_snapshot.statusMessage = removedName.empty()
		? "Removed local mod payload"
		: ("Removed " + removedName + " from local mod storage");
	RecomputeDerivedLocked();
}

ModsCatalogSnapshot ModsService::GetSnapshot() const
{
	std::lock_guard<std::mutex> guard(m_mutex);
	return m_snapshot;
}

ModsCatalogPageSlice ModsService::GetFilteredCatalogPage(std::string_view filterKey, std::string_view query, int pageIndex, size_t pageSize) const
{
	std::filesystem::path pageCachePath;
	std::filesystem::path coverCachePath;
	std::filesystem::path downloadPath;
	std::filesystem::path preferredModLoaderRoot;
	std::vector<ModsCatalogEntry> currentEntries;
	int cachedPageCount = 0;
	int currentPageIndex = 1;
	bool isDownloading = false;
	int activeDownloadModId = 0;
	{
		std::lock_guard<std::mutex> guard(m_mutex);
		pageCachePath = m_pageCachePath;
		coverCachePath = m_coverCachePath;
		downloadPath = m_downloadPath;
		preferredModLoaderRoot = m_snapshot.modLoaderInstallPath;
		currentEntries = m_snapshot.entries;
		cachedPageCount = m_snapshot.cachedPageCount;
		currentPageIndex = m_snapshot.currentPageIndex;
		isDownloading = m_snapshot.isDownloading;
		activeDownloadModId = m_snapshot.activeDownloadModId;
	}

	ModsCatalogPageSlice slice = BuildFilteredCatalogPageSlice(
		pageCachePath,
		coverCachePath,
		downloadPath,
		preferredModLoaderRoot,
		cachedPageCount,
		currentPageIndex,
		currentEntries,
		isDownloading,
		activeDownloadModId,
		filterKey,
		query,
		pageIndex,
		pageSize);
	if (slice.pageIndex > slice.pageCount)
	{
		slice = BuildFilteredCatalogPageSlice(
			pageCachePath,
			coverCachePath,
			downloadPath,
			preferredModLoaderRoot,
			cachedPageCount,
			currentPageIndex,
			currentEntries,
			isDownloading,
			activeDownloadModId,
			filterKey,
			query,
			slice.pageCount,
			pageSize);
	}

	return slice;
}

void ModsService::LoadModLoaderStateLocked()
{
	m_snapshot.modLoaderInstallPath.clear();
	m_snapshot.xxmiLauncherExecutablePath.clear();
	m_snapshot.modLoaderInstallPathLabel.clear();
	m_snapshot.modLoaderVersionLabel.clear();
	m_snapshot.modLoaderAssetName.clear();
	m_snapshot.modLoaderLastError.clear();
	m_snapshot.isInstallingModLoader = false;
	m_snapshot.modLoaderInstallProgress = 0.0f;
	m_snapshot.modLoaderInstallReceivedBytes = 0;
	m_snapshot.modLoaderInstallTotalBytes = 0;

	const json state = LoadJsonFile(m_modLoaderStatePath);
	if (state.is_object())
	{
		const std::string installPathUtf8 = JsonStringOr(state, "installPath");
		if (!installPathUtf8.empty())
		{
			m_snapshot.modLoaderInstallPath = Utf8ToWide(installPathUtf8);
			m_snapshot.modLoaderInstallPathLabel = installPathUtf8;
		}

		m_snapshot.modLoaderVersionLabel = JsonStringOr(state, "version");
		m_snapshot.modLoaderAssetName = JsonStringOr(state, "assetName");

		const std::string xxmiLauncherExecutablePath = JsonStringOr(state, "xxmiLauncherExecutablePath");
		if (!xxmiLauncherExecutablePath.empty())
		{
			m_snapshot.xxmiLauncherExecutablePath = Utf8ToWide(xxmiLauncherExecutablePath);
		}
	}

	RefreshModLoaderInstalledLocked();
}

void ModsService::SaveModLoaderStateLocked() const
{
	json state;
	state["installPath"] = m_snapshot.modLoaderInstallPath.empty() ? std::string() : WideToUtf8(m_snapshot.modLoaderInstallPath.wstring());
	state["xxmiLauncherExecutablePath"] = m_snapshot.xxmiLauncherExecutablePath.empty() ? std::string() : WideToUtf8(m_snapshot.xxmiLauncherExecutablePath.wstring());
	state["version"] = m_snapshot.modLoaderVersionLabel;
	state["assetName"] = m_snapshot.modLoaderAssetName;
	SaveJsonFile(m_modLoaderStatePath, state);
}

void ModsService::RefreshModLoaderInstalledLocked()
{
	m_snapshot.modLoaderInstalled = false;
	m_snapshot.xxmiLauncherExecutablePath.clear();
	if (m_snapshot.modLoaderInstallPath.empty())
	{
		m_snapshot.modLoaderStatusMessage = "Mod loader target not configured";
		return;
	}

	m_snapshot.modLoaderInstallPathLabel = WideToUtf8(m_snapshot.modLoaderInstallPath.wstring());
	std::error_code errorCode;
	if (!std::filesystem::exists(m_snapshot.modLoaderInstallPath, errorCode))
	{
		m_snapshot.modLoaderStatusMessage = "Mod loader target missing";
		return;
	}

	const json marker = LoadJsonFile(GetModLoaderMarkerPath(m_snapshot.modLoaderInstallPath));
	if (!marker.is_object())
	{
		m_snapshot.modLoaderStatusMessage = "Mod loader not installed";
		return;
	}

	const std::string versionLabel = JsonStringOr(marker, "version");
	if (!versionLabel.empty())
	{
		m_snapshot.modLoaderVersionLabel = versionLabel;
	}

	const std::string assetName = JsonStringOr(marker, "assetName");
	if (!assetName.empty())
	{
		m_snapshot.modLoaderAssetName = assetName;
	}

	const std::string xxmiLauncherExecutablePath = JsonStringOr(marker, "xxmiLauncherExecutablePath");
	if (!xxmiLauncherExecutablePath.empty())
	{
		m_snapshot.xxmiLauncherExecutablePath = Utf8ToWide(xxmiLauncherExecutablePath);
	}
	if (m_snapshot.xxmiLauncherExecutablePath.empty())
	{
		m_snapshot.xxmiLauncherExecutablePath = FindFileRecursively(m_rootCachePath / "xxmi-launcher" / "app", L"XXMI Launcher.exe");
	}

	m_snapshot.modLoaderInstalled = true;
	m_snapshot.modLoaderStatusMessage = m_snapshot.modLoaderVersionLabel.empty()
		? std::string("Mod loader installed")
		: ("Mod loader installed // " + m_snapshot.modLoaderVersionLabel);
}

void ModsService::ReloadInstalledModsLocked()
{
	m_snapshot.installedMods.clear();
	std::error_code errorCode;
	if (!std::filesystem::exists(m_downloadPath, errorCode))
	{
		RecomputeDerivedLocked();
		return;
	}

	for (std::filesystem::directory_iterator iterator(m_downloadPath, errorCode), end; iterator != end; iterator.increment(errorCode))
	{
		if (errorCode)
		{
			errorCode.clear();
			continue;
		}

		const std::filesystem::directory_entry& markerFile = *iterator;
		if (!markerFile.is_regular_file(errorCode) || markerFile.path().extension() != L".json")
		{
			continue;
		}

		const std::string markerName = WideToUtf8(markerFile.path().filename().wstring());
		if (!markerName.starts_with("mod_"))
		{
			continue;
		}

		const json marker = LoadJsonFile(markerFile.path());
		if (!marker.is_object())
		{
			continue;
		}

		ModsInstalledEntry installed;
		installed.modId = static_cast<int>(JsonIntegerOr(marker, "modId", 0));
		if (installed.modId <= 0)
		{
			continue;
		}

		installed.latestFileId = static_cast<int>(JsonIntegerOr(marker, "latestFileId", 0));
		installed.name = JsonStringOr(marker, "modName");
		installed.submitterName = JsonStringOr(marker, "submitterName");
		installed.rootCategoryName = JsonStringOr(marker, "rootCategoryName");
		installed.leafCategoryName = JsonStringOr(marker, "leafCategoryName");
		installed.tagLabel = JsonStringOr(marker, "tagLabel", BuildInstalledTagLabel(installed.rootCategoryName, installed.leafCategoryName));
		installed.versionLabel = JsonStringOr(marker, "versionLabel", GuessVersionLabel(JsonStringOr(marker, "latestFileName")));
		installed.profileUrl = JsonStringOr(marker, "profileUrl");
		installed.archiveFileName = JsonStringOr(marker, "archiveFile", JsonStringOr(marker, "latestFileName"));
		installed.archivePath = Utf8ToWide(JsonStringOr(marker, "archivePath"));
		if (installed.archivePath.empty() && !installed.archiveFileName.empty())
		{
			installed.archivePath = m_downloadPath / Utf8ToWide(SanitizeFileName(installed.archiveFileName));
		}
		installed.installTargetPath = Utf8ToWide(JsonStringOr(marker, "installTargetPath"));
		installed.currentInstallPath = Utf8ToWide(JsonStringOr(marker, "currentInstallPath"));
		installed.archiveSizeBytes = JsonIntegerOr(marker, "archiveSizeBytes", 0);
		installed.payloadSizeBytes = JsonIntegerOr(marker, "payloadSizeBytes", 0);
		installed.downloadedAtUnix = JsonIntegerOr(marker, "downloadedAtUnix", JsonIntegerOr(marker, "installedAtUnix", 0));
		installed.installedAtUnix = JsonIntegerOr(marker, "installedAtUnix", installed.downloadedAtUnix);
		installed.lastAppliedAtUnix = JsonIntegerOr(marker, "lastAppliedAtUnix", installed.installedAtUnix);
		installed.enabled = JsonBoolOr(marker, "enabled", true);
		installed.appliedEnabled = JsonBoolOr(marker, "appliedEnabled", installed.enabled);

		const std::string installDirectoryNameUtf8 = JsonStringOr(marker, "installDirectoryName");
		const std::filesystem::path installDirectoryName = installDirectoryNameUtf8.empty()
			? std::filesystem::path(!installed.installTargetPath.empty() ? installed.installTargetPath.filename() : installed.currentInstallPath.filename())
			: std::filesystem::path(Utf8ToWide(installDirectoryNameUtf8));
		const std::filesystem::path markerModLoaderRoot = ResolveModLoaderRootFromManagedPath(!installed.installTargetPath.empty() ? installed.installTargetPath : installed.currentInstallPath);
		const bool hasTargetOverride = !m_snapshot.modLoaderInstallPath.empty();
		const std::filesystem::path modLoaderRoot = hasTargetOverride
			? m_snapshot.modLoaderInstallPath
			: markerModLoaderRoot;
		const std::filesystem::path activeInstallPath = modLoaderRoot.empty()
			? installed.installTargetPath
			: BuildManagedModInstallDirectoryPath(modLoaderRoot, installDirectoryName, installed.modId);
		const std::filesystem::path disabledInstallPath = modLoaderRoot.empty()
			? std::filesystem::path()
			: BuildDisabledModInstallDirectoryPath(modLoaderRoot, installDirectoryName, installed.modId);

		const bool activeExists = DirectoryExists(activeInstallPath);
		const bool currentExists = !hasTargetOverride && DirectoryExists(installed.currentInstallPath);
		const bool disabledExists = DirectoryExists(disabledInstallPath);
		if (hasTargetOverride)
		{
			installed.installTargetPath = activeInstallPath;
			if (activeExists)
			{
				installed.currentInstallPath = activeInstallPath;
				installed.appliedEnabled = true;
			}
			else if (disabledExists)
			{
				installed.currentInstallPath = disabledInstallPath;
				installed.appliedEnabled = false;
			}
			else
			{
				if (!markerModLoaderRoot.empty() && markerModLoaderRoot != modLoaderRoot)
				{
					continue;
				}
				installed.currentInstallPath.clear();
			}
		}
		else if (currentExists)
		{
			installed.appliedEnabled = installed.currentInstallPath == installed.installTargetPath;
		}
		else if (activeExists)
		{
			installed.currentInstallPath = activeInstallPath;
			installed.installTargetPath = activeInstallPath;
			installed.appliedEnabled = true;
		}
		else if (disabledExists)
		{
			installed.currentInstallPath = disabledInstallPath;
			installed.installTargetPath = activeInstallPath;
			installed.appliedEnabled = false;
		}

		installed.missingPayload = !DirectoryExists(installed.currentInstallPath);
		installed.archivePresent = !installed.archivePath.empty() && std::filesystem::exists(installed.archivePath, errorCode);
		if (installed.archivePresent && installed.archiveSizeBytes <= 0)
		{
			installed.archiveSizeBytes = static_cast<long long>(std::filesystem::file_size(installed.archivePath, errorCode));
		}
		if (!installed.missingPayload && installed.payloadSizeBytes <= 0)
		{
			installed.payloadSizeBytes = ComputeDirectorySize(installed.currentInstallPath);
		}
		installed.hasPendingApply = installed.enabled != installed.appliedEnabled;
		if (installed.name.empty())
		{
			installed.name = !installDirectoryName.empty() ? WideToUtf8(installDirectoryName.wstring()) : ("MOD_" + std::to_string(installed.modId));
		}
		if (installed.versionLabel.empty())
		{
			installed.versionLabel = "--";
		}

		m_snapshot.installedMods.push_back(std::move(installed));
	}

	std::sort(m_snapshot.installedMods.begin(), m_snapshot.installedMods.end(), [](const ModsInstalledEntry& left, const ModsInstalledEntry& right)
	{
		if (left.enabled != right.enabled)
		{
			return left.enabled && !right.enabled;
		}

		if (left.missingPayload != right.missingPayload)
		{
			return !left.missingPayload && right.missingPayload;
		}

		if (left.installedAtUnix != right.installedAtUnix)
		{
			return left.installedAtUnix > right.installedAtUnix;
		}

		return left.name < right.name;
	});

	for (ModsCatalogEntry& entry : m_snapshot.entries)
	{
		auto installedIt = std::find_if(m_snapshot.installedMods.begin(), m_snapshot.installedMods.end(), [&entry](const ModsInstalledEntry& installed)
		{
			return installed.modId == entry.modId;
		});

		const bool installedAvailable = installedIt != m_snapshot.installedMods.end() && !installedIt->missingPayload;
		if (installedAvailable)
		{
			entry.downloadedFilePath = installedIt->currentInstallPath;
			if (!(m_snapshot.isDownloading && m_snapshot.activeDownloadModId == entry.modId))
			{
				entry.downloadState = ModsDownloadState::Downloaded;
				entry.downloadError.clear();
			}
		}
		else if (!(m_snapshot.isDownloading && m_snapshot.activeDownloadModId == entry.modId) && entry.downloadState == ModsDownloadState::Downloaded)
		{
			entry.downloadedFilePath.clear();
			entry.downloadState = ModsDownloadState::Available;
		}
	}

	RecomputeDerivedLocked();
}

void ModsService::BeginRefreshLocked(int pageIndex)
{
	m_activeRefreshPageIndex = pageIndex;
	m_snapshot.isRefreshing = true;
	m_snapshot.lastError.clear();
	m_snapshot.statusMessage = (pageIndex == m_requestedPageIndex)
		? ("Syncing GameBanana page " + std::to_string(pageIndex))
		: ("Background indexing GameBanana page " + std::to_string(pageIndex));
	m_refreshTask = std::async(std::launch::async, [this, pageIndex]()
	{
		RefreshWorker(pageIndex);
	});
}

bool ModsService::TryScheduleRefreshLocked(bool forceRequestedPage)
{
	if (m_snapshot.isRefreshing)
	{
		return false;
	}

	const long long nowUnix = static_cast<long long>(std::time(nullptr));
	const bool forceCurrentPage = forceRequestedPage || m_forcedRefreshPageIndex == m_requestedPageIndex;
	auto shouldRefreshPage = [&](int pageIndex, bool forcePage) -> bool
	{
		if (pageIndex < 1)
		{
			return false;
		}

		if (m_knownLastPageIndex > 0 && pageIndex > m_knownLastPageIndex)
		{
			return false;
		}

		if (forcePage && pageIndex == m_requestedPageIndex)
		{
			return true;
		}

		return IsCatalogPageRefreshDue(m_pageCacheTimestamps, pageIndex, nowUnix);
	};

	int nextPageIndex = 0;
	if (shouldRefreshPage(m_requestedPageIndex, forceCurrentPage))
	{
		nextPageIndex = m_requestedPageIndex;
	}
	else
	{
		auto findPrefetchPage = [&](int startPage, int endPage) -> int
		{
			for (int candidatePageIndex = startPage; candidatePageIndex <= endPage; ++candidatePageIndex)
			{
				if (candidatePageIndex == m_requestedPageIndex)
				{
					continue;
				}

				if (shouldRefreshPage(candidatePageIndex, false))
				{
					return candidatePageIndex;
				}
			}

			return 0;
		};

		const int prefetchStartPage = (std::max)(1, m_prefetchCursorPageIndex);
		const int prefetchEndPage = m_knownLastPageIndex > 0
			? m_knownLastPageIndex
			: (std::max)(prefetchStartPage, m_snapshot.cachedPageCount + 1);
		nextPageIndex = findPrefetchPage(prefetchStartPage, prefetchEndPage);
		if (nextPageIndex == 0 && m_knownLastPageIndex > 0 && prefetchStartPage > 1)
		{
			nextPageIndex = findPrefetchPage(1, prefetchStartPage - 1);
		}
	}

	if (nextPageIndex == 0)
	{
		return false;
	}

	if (nextPageIndex != m_requestedPageIndex || nextPageIndex == m_prefetchCursorPageIndex)
	{
		m_prefetchCursorPageIndex = nextPageIndex + 1;
	}

	if (m_knownLastPageIndex > 0 && m_prefetchCursorPageIndex > m_knownLastPageIndex + 1)
	{
		m_prefetchCursorPageIndex = 1;
	}

	if (nextPageIndex == m_requestedPageIndex)
	{
		m_forcedRefreshPageIndex = 0;
	}

	BeginRefreshLocked(nextPageIndex);
	return true;
}

void ModsService::RefreshWorker(int pageIndex)
{
	try
	{
		struct PreviewDownloadJob
		{
			size_t entryIndex = 0;
			std::wstring imageUrl;
			std::filesystem::path destinationPath;
		};

		std::unordered_map<int, ModsCatalogEntry> previousEntries;
		std::filesystem::path preferredModLoaderRoot;
		{
			std::lock_guard<std::mutex> guard(m_mutex);
			preferredModLoaderRoot = m_snapshot.modLoaderInstallPath;
			for (const ModsCatalogEntry& entry : m_snapshot.entries)
			{
				previousEntries.emplace(entry.modId, entry);
			}
		}

		std::error_code errorCode;
		std::filesystem::create_directories(m_coverCachePath, errorCode);
		std::filesystem::create_directories(m_downloadPath, errorCode);
		std::filesystem::create_directories(m_pageCachePath, errorCode);
		const bool cacheReady = !errorCode;

		const std::vector<int> modIds = FetchLatestModIds(pageIndex);
		if (modIds.empty())
		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_knownLastPageIndex = pageIndex > 1 ? pageIndex - 1 : 1;
			TrimCatalogPagesAfter(m_pageCachePath, m_knownLastPageIndex, &m_pageCacheTimestamps);
			if (m_prefetchCursorPageIndex > m_knownLastPageIndex + 1)
			{
				m_prefetchCursorPageIndex = 1;
			}
			m_activeRefreshPageIndex = 0;
			if (m_requestedPageIndex > m_knownLastPageIndex)
			{
				m_requestedPageIndex = m_knownLastPageIndex;
				LoadCachedPageLocked(m_requestedPageIndex);
			}

			m_snapshot.cachedPageCount = DetectCachedPageCount(m_pageCachePath);
			m_snapshot.knownLastPageIndex = m_knownLastPageIndex;
			m_snapshot.cacheReady = cacheReady;
			m_snapshot.isRefreshing = false;
			m_snapshot.lastError.clear();
			m_snapshot.statusMessage = m_knownLastPageIndex > 0
				? ("Reached final GameBanana page // last page " + std::to_string(m_knownLastPageIndex))
				: "No live mods returned from GameBanana";
			return;
		}

		const long long refreshedAtUnix = static_cast<long long>(std::time(nullptr));
		std::vector<ModsCatalogEntry> entries;
		entries.reserve((std::max)(modIds.size(), kExpectedEntriesPerPage));
		std::vector<PreviewDownloadJob> previewJobs;
		previewJobs.reserve(entries.capacity());

		auto publishEntries = [&](const std::string& statusMessage, const std::string& lastUpdatedLabel)
		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_snapshot.cacheDirectory = m_coverCachePath;
			m_snapshot.downloadDirectory = m_downloadPath;
			m_snapshot.cacheReady = cacheReady;
			m_snapshot.cachedPageCount = DetectCachedPageCount(m_pageCachePath);
			m_snapshot.knownLastPageIndex = m_knownLastPageIndex;
			if (m_requestedPageIndex == pageIndex)
			{
				m_snapshot.entries = entries;
				m_snapshot.currentPageIndex = pageIndex;
				m_snapshot.hasLoaded = !m_snapshot.entries.empty();
				m_snapshot.statusMessage = statusMessage;
				m_snapshot.lastUpdatedLabel = lastUpdatedLabel;
				m_snapshot.lastError.clear();
				RecomputeDerivedLocked();
			}
		};

		for (const int modId : modIds)
		{
			try
			{
				const ModDetailPayload detail = FetchModDetail(modId);
				const std::optional<ModFilePayload> latestFile = FetchLatestFile(modId);
				if (!latestFile.has_value() || detail.name.empty())
				{
					continue;
				}

				ModsCatalogEntry entry;
				entry.modId = modId;
				entry.latestFileId = latestFile->fileId;
				entry.name = detail.name;
				entry.submitterName = detail.submitterName;
				entry.rootCategoryName = detail.rootCategoryName;
				entry.leafCategoryName = detail.leafCategoryName;
				entry.profileUrl = NormalizeProfileUrl(detail.profileUrl, modId);
				entry.previewImageUrl = detail.previewImageUrl;
				entry.latestFileName = latestFile->fileName;
				entry.latestDownloadUrl = latestFile->downloadUrl;
				entry.latestFileSizeBytes = latestFile->fileSizeBytes;
				entry.latestFileDownloadCount = latestFile->downloadCount;
				entry.likeCount = detail.likeCount;
				entry.viewCount = detail.viewCount;
				entry.dateAddedUnix = detail.dateAddedUnix;
				entry.isNsfw = detail.isNsfw;

				if (!detail.previewImageUrl.empty() && !detail.previewFileName.empty())
				{
					entry.previewCachePath = m_coverCachePath / Utf8ToWide(std::to_string(modId) + "_" + SanitizeFileName(detail.previewFileName));
					entry.previewCached = std::filesystem::exists(entry.previewCachePath, errorCode);
				}

				if (const std::optional<std::filesystem::path> installedPath = LoadInstalledModPath(m_downloadPath, modId, preferredModLoaderRoot); installedPath.has_value())
				{
					entry.downloadedFilePath = *installedPath;
					entry.downloadState = ModsDownloadState::Downloaded;
				}
				else
				{
					entry.downloadedFilePath = m_downloadPath / Utf8ToWide(SanitizeFileName(latestFile->fileName));
					entry.downloadState = ModsDownloadState::Available;
				}

				if (const auto previousIt = previousEntries.find(modId); previousIt != previousEntries.end())
				{
					if (previousIt->second.downloadState == ModsDownloadState::Downloading)
					{
						entry.downloadState = ModsDownloadState::Downloading;
					}
					else if (previousIt->second.downloadState == ModsDownloadState::Failed && entry.downloadState != ModsDownloadState::Downloaded)
					{
						entry.downloadState = ModsDownloadState::Failed;
						entry.downloadError = previousIt->second.downloadError;
					}
				}

				const size_t entryIndex = entries.size();
				entries.push_back(std::move(entry));
				if (!entries.back().previewCached && !detail.previewImageUrl.empty() && !entries.back().previewCachePath.empty())
				{
					previewJobs.push_back({ entryIndex, Utf8ToWide(detail.previewImageUrl), entries.back().previewCachePath });
				}
			}
			catch (...)
			{
				continue;
			}
		}

		const bool savedPage = SaveCatalogPage(m_pageCachePath, pageIndex, entries);
		{
			std::lock_guard<std::mutex> guard(m_mutex);
			if (savedPage)
			{
				m_pageCacheTimestamps[pageIndex] = refreshedAtUnix;
			}
			m_snapshot.cachedPageCount = DetectCachedPageCount(m_pageCachePath);
			m_snapshot.knownLastPageIndex = m_knownLastPageIndex;
		}
		publishEntries(
			"PAGE " + std::to_string(pageIndex) + " READY // " + std::to_string(entries.size()) + " MODS INDEXED",
			FormatTimestamp(static_cast<std::time_t>(refreshedAtUnix)));

		for (size_t previewIndex = 0; previewIndex < previewJobs.size(); ++previewIndex)
		{
			PreviewDownloadJob& previewJob = previewJobs[previewIndex];
			try
			{
				if (!std::filesystem::exists(previewJob.destinationPath, errorCode))
				{
					DownloadUrlToFile(previewJob.imageUrl, previewJob.destinationPath);
				}

				entries[previewJob.entryIndex].previewCached = std::filesystem::exists(previewJob.destinationPath, errorCode);
			}
			catch (...)
			{
				entries[previewJob.entryIndex].previewCached = false;
			}

			publishEntries(
				"PAGE " + std::to_string(pageIndex)
				+ " READY // CACHING PREVIEWS "
				+ std::to_string(previewIndex + 1)
				+ "/"
				+ std::to_string(previewJobs.size()),
				FormatTimestamp(std::time(nullptr)));
		}

		std::lock_guard<std::mutex> guard(m_mutex);
		m_activeRefreshPageIndex = 0;
		m_snapshot.cacheDirectory = m_coverCachePath;
		m_snapshot.downloadDirectory = m_downloadPath;
		m_snapshot.cacheReady = cacheReady;
		m_snapshot.cachedPageCount = DetectCachedPageCount(m_pageCachePath);
		m_snapshot.knownLastPageIndex = m_knownLastPageIndex;
		m_snapshot.isRefreshing = false;
		m_snapshot.lastError.clear();
		if (m_requestedPageIndex == pageIndex)
		{
			m_snapshot.entries = std::move(entries);
			m_snapshot.currentPageIndex = pageIndex;
			m_snapshot.hasLoaded = !m_snapshot.entries.empty();
			m_snapshot.lastUpdatedLabel = FormatTimestamp(std::time(nullptr));
			m_snapshot.statusMessage = m_snapshot.entries.empty()
				? ("No mods available on page " + std::to_string(pageIndex))
				: ("Page " + std::to_string(pageIndex) + " ready // " + std::to_string(m_snapshot.entries.size()) + " mods hydrated");
			RecomputeDerivedLocked();
		}
	}
	catch (const std::exception& exception)
	{
		std::lock_guard<std::mutex> guard(m_mutex);
		m_activeRefreshPageIndex = 0;
		m_snapshot.isRefreshing = false;
		m_snapshot.lastError = exception.what();
		m_snapshot.statusMessage = "GameBanana sync failed";
	}
}

void ModsService::LoadCachedPageLocked(int pageIndex)
{
	std::vector<ModsCatalogEntry> cachedEntries;
	long long cachedAtUnix = 0;
	const bool loaded = LoadCatalogPage(m_pageCachePath, m_coverCachePath, m_downloadPath, m_snapshot.modLoaderInstallPath, pageIndex, &cachedEntries, &cachedAtUnix);
	m_snapshot.currentPageIndex = pageIndex;
	m_snapshot.cachedPageCount = DetectCachedPageCount(m_pageCachePath);
	m_snapshot.knownLastPageIndex = m_knownLastPageIndex;
	m_snapshot.cacheDirectory = m_coverCachePath;
	m_snapshot.downloadDirectory = m_downloadPath;
	m_snapshot.lastError.clear();
	if (loaded)
	{
		if (cachedAtUnix > 0)
		{
			m_pageCacheTimestamps[pageIndex] = cachedAtUnix;
			m_snapshot.lastUpdatedLabel = FormatTimestamp(static_cast<std::time_t>(cachedAtUnix));
		}
		else
		{
			m_pageCacheTimestamps.erase(pageIndex);
			m_snapshot.lastUpdatedLabel.clear();
		}

		m_snapshot.entries = std::move(cachedEntries);
		m_snapshot.hasLoaded = !m_snapshot.entries.empty();
		m_snapshot.statusMessage = "Loaded cached page " + std::to_string(pageIndex);
	}
	else
	{
		m_pageCacheTimestamps.erase(pageIndex);
		m_snapshot.entries.clear();
		m_snapshot.hasLoaded = false;
		m_snapshot.lastUpdatedLabel.clear();
		m_snapshot.statusMessage = "Loading GameBanana page " + std::to_string(pageIndex);
	}

	RecomputeDerivedLocked();
}

void ModsService::DownloadWorker(int modId)
{
	try
	{
		std::wstring downloadUrl;
		std::filesystem::path archivePath;
		std::filesystem::path installTargetPath;
		std::string entryName;
		std::string submitterName;
		std::string rootCategoryName;
		std::string leafCategoryName;
		std::string archiveDisplayName;
		std::string profileUrl;
		std::string versionLabel;
		int latestFileId = 0;
		long long latestFileSizeBytes = 0;
		{
			std::lock_guard<std::mutex> guard(m_mutex);
			const std::optional<ModsCatalogEntry> entryIt = FindCachedCatalogEntry(
				m_pageCachePath,
				m_coverCachePath,
				m_downloadPath,
				m_snapshot.modLoaderInstallPath,
				m_snapshot.cachedPageCount,
				m_snapshot.currentPageIndex,
				m_snapshot.entries,
				modId);

			if (!entryIt.has_value())
			{
				return;
			}

			if (!m_snapshot.modLoaderInstalled || m_snapshot.modLoaderInstallPath.empty())
			{
				throw std::runtime_error("Install EFMI loader before downloading mods");
			}

			downloadUrl = Utf8ToWide(entryIt->latestDownloadUrl);
			archivePath = m_downloadPath / Utf8ToWide(SanitizeFileName(entryIt->latestFileName));
			installTargetPath = BuildModInstallDirectoryPath(m_snapshot.modLoaderInstallPath, archivePath, modId);
			entryName = entryIt->name;
			submitterName = entryIt->submitterName;
			rootCategoryName = entryIt->rootCategoryName;
			leafCategoryName = entryIt->leafCategoryName;
			archiveDisplayName = entryIt->latestFileName;
			profileUrl = entryIt->profileUrl;
			versionLabel = GuessVersionLabel(entryIt->latestFileName);
			latestFileId = entryIt->latestFileId;
			latestFileSizeBytes = entryIt->latestFileSizeBytes;
		}

		DownloadUrlToFile(downloadUrl, archivePath, [this, modId, entryName](long long receivedBytes, long long totalBytes)
		{
			std::lock_guard<std::mutex> guard(m_mutex);
			if (m_snapshot.activeDownloadModId != modId)
			{
				return;
			}

			m_snapshot.activeDownloadReceivedBytes = receivedBytes;
			m_snapshot.activeDownloadTotalBytes = totalBytes > 0 ? totalBytes : m_snapshot.activeDownloadTotalBytes;
			if (m_snapshot.activeDownloadTotalBytes > 0)
			{
				m_snapshot.activeDownloadProgress = (std::clamp)(static_cast<float>(receivedBytes) / static_cast<float>(m_snapshot.activeDownloadTotalBytes), 0.0f, 1.0f);
				m_snapshot.statusMessage = "Downloading " + entryName + " // " + std::to_string(static_cast<int>(m_snapshot.activeDownloadProgress * 100.0f)) + "%";
			}
			else
			{
				m_snapshot.statusMessage = "Downloading " + entryName;
			}
		});

		const long long downloadedAtUnix = static_cast<long long>(std::time(nullptr));

		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_snapshot.statusMessage = "Extracting " + entryName + " into " + WideToUtf8(installTargetPath.filename().wstring());
		}

		PrepareEmptyDirectory(installTargetPath);

		ExtractArchive(archivePath, installTargetPath);

		std::error_code fileSizeError;
		const long long archiveSizeBytes = static_cast<long long>(std::filesystem::file_size(archivePath, fileSizeError));
		const long long payloadSizeBytes = ComputeDirectorySize(installTargetPath);
		const long long installedAtUnix = static_cast<long long>(std::time(nullptr));

		json marker;
		marker["modId"] = modId;
		marker["modName"] = entryName;
		marker["submitterName"] = submitterName;
		marker["latestFileId"] = latestFileId;
		marker["latestFileName"] = archiveDisplayName;
		marker["profileUrl"] = profileUrl;
		marker["archiveFile"] = WideToUtf8(archivePath.filename().wstring());
		marker["archivePath"] = WideToUtf8(archivePath.wstring());
		marker["archiveSizeBytes"] = fileSizeError ? latestFileSizeBytes : archiveSizeBytes;
		marker["declaredFileSizeBytes"] = latestFileSizeBytes;
		marker["payloadSizeBytes"] = payloadSizeBytes;
		marker["downloadedAtUnix"] = downloadedAtUnix;
		marker["lastAppliedAtUnix"] = installedAtUnix;
		marker["enabled"] = true;
		marker["appliedEnabled"] = true;
		marker["rootCategoryName"] = rootCategoryName;
		marker["leafCategoryName"] = leafCategoryName;
		marker["tagLabel"] = BuildInstalledTagLabel(rootCategoryName, leafCategoryName);
		marker["versionLabel"] = versionLabel;
		marker["installDirectoryName"] = WideToUtf8(installTargetPath.filename().wstring());
		marker["installTargetPath"] = WideToUtf8(installTargetPath.wstring());
		marker["currentInstallPath"] = WideToUtf8(installTargetPath.wstring());
		marker["installedAtUnix"] = installedAtUnix;
		if (!SaveJsonFile(GetModInstallMarkerPath(m_downloadPath, modId), marker))
		{
			throw std::runtime_error("Unable to persist installed mod marker");
		}

		std::lock_guard<std::mutex> guard(m_mutex);
		m_snapshot.isDownloading = false;
		m_snapshot.activeDownloadModId = 0;
		m_snapshot.activeDownloadProgress = 0.0f;
		m_snapshot.activeDownloadReceivedBytes = 0;
		m_snapshot.activeDownloadTotalBytes = 0;
		m_snapshot.statusMessage = "Mod installed into " + WideToUtf8(installTargetPath.filename().wstring());
		m_snapshot.lastError.clear();
		ReloadInstalledModsLocked();
	}
	catch (const std::exception& exception)
	{
		std::lock_guard<std::mutex> guard(m_mutex);
		if (ModsCatalogEntry* currentEntry = FindCatalogEntryById(m_snapshot.entries, modId); currentEntry != nullptr)
		{
			currentEntry->downloadState = ModsDownloadState::Failed;
			currentEntry->downloadError = exception.what();
		}

		m_snapshot.isDownloading = false;
		m_snapshot.activeDownloadModId = 0;
		m_snapshot.activeDownloadProgress = 0.0f;
		m_snapshot.activeDownloadReceivedBytes = 0;
		m_snapshot.activeDownloadTotalBytes = 0;
		m_snapshot.lastError = exception.what();
		m_snapshot.statusMessage = "Download failed";
		RecomputeDerivedLocked();
	}
}

void ModsService::InstallModLoaderWorker(std::filesystem::path installPath)
{
	const std::filesystem::path libsExtractPath = m_rootCachePath / "mod-loader" / L"xxmi-libs-extract";
	const std::filesystem::path xxmiLauncherRootPath = m_rootCachePath / "xxmi-launcher";
	const std::filesystem::path xxmiLauncherInstallPath = xxmiLauncherRootPath / "app";
	const std::filesystem::path xxmiLauncherPackagePath = xxmiLauncherInstallPath / "Resources" / "Packages" / "XXMI";
	try
	{
		const ModLoaderReleaseAsset releaseAsset = FetchLatestModLoaderReleaseAsset();
		const ModLoaderReleaseAsset libsReleaseAsset = FetchLatestModLoaderLibsReleaseAsset();
		const ModLoaderReleaseAsset libsManifestAsset = FetchLatestModLoaderLibsManifestAsset();
		const ModLoaderReleaseAsset xxmiLauncherReleaseAsset = FetchLatestXxmiLauncherReleaseAsset();
		const std::filesystem::path archivePath = m_rootCachePath / "mod-loader" / Utf8ToWide(SanitizeFileName(releaseAsset.assetName));
		const std::filesystem::path libsArchivePath = m_rootCachePath / "mod-loader" / Utf8ToWide(SanitizeFileName(libsReleaseAsset.assetName));
		const std::filesystem::path libsManifestPath = m_rootCachePath / "mod-loader" / Utf8ToWide("XXMI-Manifest-" + libsReleaseAsset.versionTag + ".json");
		const std::filesystem::path xxmiLauncherArchivePath = xxmiLauncherRootPath / Utf8ToWide(SanitizeFileName(xxmiLauncherReleaseAsset.assetName));
		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_snapshot.modLoaderInstallPath = installPath;
			m_snapshot.modLoaderInstallPathLabel = WideToUtf8(installPath.wstring());
			m_snapshot.modLoaderVersionLabel = releaseAsset.versionTag;
			m_snapshot.modLoaderAssetName = releaseAsset.assetName;
			m_snapshot.modLoaderStatusMessage = "Downloading " + releaseAsset.assetName;
			SaveModLoaderStateLocked();
		}

		DownloadUrlToFile(Utf8ToWide(releaseAsset.downloadUrl), archivePath, [this, assetName = releaseAsset.assetName](long long receivedBytes, long long totalBytes)
		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_snapshot.modLoaderInstallReceivedBytes = receivedBytes;
			m_snapshot.modLoaderInstallTotalBytes = totalBytes > 0 ? totalBytes : m_snapshot.modLoaderInstallTotalBytes;
			if (m_snapshot.modLoaderInstallTotalBytes > 0)
			{
				m_snapshot.modLoaderInstallProgress = (std::clamp)(static_cast<float>(receivedBytes) / static_cast<float>(m_snapshot.modLoaderInstallTotalBytes), 0.0f, 1.0f);
				m_snapshot.modLoaderStatusMessage = "Downloading " + assetName + " // " + std::to_string(static_cast<int>(m_snapshot.modLoaderInstallProgress * 100.0f)) + "%";
			}
			else
			{
				m_snapshot.modLoaderStatusMessage = "Downloading " + assetName;
			}
		});

		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_snapshot.modLoaderStatusMessage = "Extracting " + releaseAsset.assetName;
		}

		ExtractArchive(archivePath, installPath);

		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_snapshot.modLoaderInstallProgress = 0.0f;
			m_snapshot.modLoaderInstallReceivedBytes = 0;
			m_snapshot.modLoaderInstallTotalBytes = 0;
			m_snapshot.modLoaderStatusMessage = "Downloading " + libsReleaseAsset.assetName;
		}

		DownloadUrlToFile(Utf8ToWide(libsReleaseAsset.downloadUrl), libsArchivePath, [this, assetName = libsReleaseAsset.assetName](long long receivedBytes, long long totalBytes)
		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_snapshot.modLoaderInstallReceivedBytes = receivedBytes;
			m_snapshot.modLoaderInstallTotalBytes = totalBytes > 0 ? totalBytes : m_snapshot.modLoaderInstallTotalBytes;
			if (m_snapshot.modLoaderInstallTotalBytes > 0)
			{
				m_snapshot.modLoaderInstallProgress = (std::clamp)(static_cast<float>(receivedBytes) / static_cast<float>(m_snapshot.modLoaderInstallTotalBytes), 0.0f, 1.0f);
				m_snapshot.modLoaderStatusMessage = "Downloading " + assetName + " // " + std::to_string(static_cast<int>(m_snapshot.modLoaderInstallProgress * 100.0f)) + "%";
			}
			else
			{
				m_snapshot.modLoaderStatusMessage = "Downloading " + assetName;
			}
		});

		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_snapshot.modLoaderStatusMessage = "Extracting " + libsReleaseAsset.assetName + " DLL payload";
		}

		PrepareEmptyDirectory(libsExtractPath);
		ExtractArchive(libsArchivePath, libsExtractPath);
		CopyDllPayloadIntoDirectory(libsExtractPath, installPath);

		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_snapshot.modLoaderInstallProgress = 0.0f;
			m_snapshot.modLoaderInstallReceivedBytes = 0;
			m_snapshot.modLoaderInstallTotalBytes = 0;
			m_snapshot.modLoaderStatusMessage = "Downloading " + xxmiLauncherReleaseAsset.assetName;
		}

		DownloadUrlToFile(Utf8ToWide(xxmiLauncherReleaseAsset.downloadUrl), xxmiLauncherArchivePath, [this, assetName = xxmiLauncherReleaseAsset.assetName](long long receivedBytes, long long totalBytes)
		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_snapshot.modLoaderInstallReceivedBytes = receivedBytes;
			m_snapshot.modLoaderInstallTotalBytes = totalBytes > 0 ? totalBytes : m_snapshot.modLoaderInstallTotalBytes;
			if (m_snapshot.modLoaderInstallTotalBytes > 0)
			{
				m_snapshot.modLoaderInstallProgress = (std::clamp)(static_cast<float>(receivedBytes) / static_cast<float>(m_snapshot.modLoaderInstallTotalBytes), 0.0f, 1.0f);
				m_snapshot.modLoaderStatusMessage = "Downloading " + assetName + " // " + std::to_string(static_cast<int>(m_snapshot.modLoaderInstallProgress * 100.0f)) + "%";
			}
			else
			{
				m_snapshot.modLoaderStatusMessage = "Downloading " + assetName;
			}
		});

		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_snapshot.modLoaderStatusMessage = "Extracting " + xxmiLauncherReleaseAsset.assetName;
		}

		PrepareEmptyDirectory(xxmiLauncherInstallPath);
		ExtractArchive(xxmiLauncherArchivePath, xxmiLauncherInstallPath);
		const std::filesystem::path xxmiLauncherExecutablePath = FindFileRecursively(xxmiLauncherInstallPath, L"XXMI Launcher.exe");
		if (xxmiLauncherExecutablePath.empty())
		{
			throw std::runtime_error("XXMI Launcher executable was not found after extraction");
		}

		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_snapshot.modLoaderStatusMessage = "Preparing XXMI Launcher package files";
		}

		PrepareEmptyDirectory(xxmiLauncherPackagePath);
		CopyDirectoryContents(libsExtractPath, xxmiLauncherPackagePath);
		DownloadUrlToFile(Utf8ToWide(libsManifestAsset.downloadUrl), libsManifestPath);
		{
			std::error_code manifestError;
			std::filesystem::copy_file(libsManifestPath, xxmiLauncherPackagePath / L"Manifest.json", std::filesystem::copy_options::overwrite_existing, manifestError);
			if (manifestError)
			{
				throw std::runtime_error("Unable to copy XXMI package manifest into launcher resources");
			}
		}
		{
			std::error_code cleanupError;
			std::filesystem::remove_all(libsExtractPath, cleanupError);
		}

		{
			std::lock_guard<std::mutex> guard(m_mutex);
			m_snapshot.xxmiLauncherExecutablePath = xxmiLauncherExecutablePath;
		}

		json marker;
		marker["version"] = releaseAsset.versionTag;
		marker["assetName"] = releaseAsset.assetName;
		marker["libsVersion"] = libsReleaseAsset.versionTag;
		marker["libsAssetName"] = libsReleaseAsset.assetName;
		marker["xxmiManifestAssetName"] = libsManifestAsset.assetName;
		marker["xxmiLauncherVersion"] = xxmiLauncherReleaseAsset.versionTag;
		marker["xxmiLauncherAssetName"] = xxmiLauncherReleaseAsset.assetName;
		marker["xxmiLauncherExecutablePath"] = WideToUtf8(xxmiLauncherExecutablePath.wstring());
		marker["installedAtUnix"] = static_cast<long long>(std::time(nullptr));
		if (!SaveJsonFile(GetModLoaderMarkerPath(installPath), marker))
		{
			throw std::runtime_error("Unable to persist mod loader marker");
		}

		std::lock_guard<std::mutex> guard(m_mutex);
		m_snapshot.isInstallingModLoader = false;
		m_snapshot.modLoaderInstallProgress = 1.0f;
		m_snapshot.modLoaderInstallReceivedBytes = m_snapshot.modLoaderInstallTotalBytes;
		m_snapshot.modLoaderLastError.clear();
		RefreshModLoaderInstalledLocked();
		m_snapshot.modLoaderStatusMessage = m_snapshot.modLoaderInstalled
			? ("EFMI loader + XXMI libs + XXMI Launcher ready // " + releaseAsset.versionTag + " + " + libsReleaseAsset.versionTag + " + " + xxmiLauncherReleaseAsset.versionTag)
			: std::string("EFMI loader install complete");
		SaveModLoaderStateLocked();
	}
	catch (const std::exception& exception)
	{
		std::error_code cleanupError;
		std::filesystem::remove_all(libsExtractPath, cleanupError);
		std::filesystem::remove_all(xxmiLauncherInstallPath, cleanupError);
		std::lock_guard<std::mutex> guard(m_mutex);
		m_snapshot.isInstallingModLoader = false;
		m_snapshot.modLoaderLastError = exception.what();
		RefreshModLoaderInstalledLocked();
		m_snapshot.modLoaderStatusMessage = "Mod loader install failed";
	}
}

void ModsService::RecomputeDerivedLocked()
{
	m_snapshot.previewCachedCount = 0;
	m_snapshot.downloadedCount = 0;
	m_snapshot.installedModCount = m_snapshot.installedMods.size();
	m_snapshot.workshopFilterKeys = CollectWorkshopFilterKeys(
		m_pageCachePath,
		m_coverCachePath,
		m_downloadPath,
		m_snapshot.modLoaderInstallPath,
		m_snapshot.cachedPageCount,
		m_snapshot.currentPageIndex,
		m_snapshot.entries);
	m_snapshot.enabledInstalledModCount = 0;
	m_snapshot.warningInstalledModCount = 0;
	m_snapshot.pendingLoadoutChangeCount = 0;
	m_snapshot.activeInstalledSizeBytes = 0;
	m_snapshot.totalInstalledSizeBytes = 0;
	for (ModsCatalogEntry& entry : m_snapshot.entries)
	{
		if (m_snapshot.isDownloading && m_snapshot.activeDownloadModId == entry.modId)
		{
			entry.downloadState = ModsDownloadState::Downloading;
		}

		if (entry.previewCached)
		{
			++m_snapshot.previewCachedCount;
		}

		if (entry.downloadState == ModsDownloadState::Downloaded)
		{
			++m_snapshot.downloadedCount;
		}
	}

	for (const ModsInstalledEntry& entry : m_snapshot.installedMods)
	{
		if (entry.enabled && !entry.missingPayload)
		{
			++m_snapshot.enabledInstalledModCount;
			m_snapshot.activeInstalledSizeBytes += entry.payloadSizeBytes;
		}

		if (!entry.missingPayload)
		{
			m_snapshot.totalInstalledSizeBytes += entry.payloadSizeBytes;
		}
		if (entry.archivePresent)
		{
			m_snapshot.totalInstalledSizeBytes += entry.archiveSizeBytes;
		}

		if (entry.hasPendingApply)
		{
			++m_snapshot.pendingLoadoutChangeCount;
		}

		if (entry.missingPayload || entry.hasPendingApply || !entry.archivePresent)
		{
			++m_snapshot.warningInstalledModCount;
		}
	}

	m_snapshot.hasPendingLoadoutChanges = m_snapshot.pendingLoadoutChangeCount > 0;
}