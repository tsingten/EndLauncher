#include "switch_service.h"

#include <Windows.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <system_error>

#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace
{
	constexpr wchar_t kGlobalEndfieldSdkDirectoryName[] = L"sdk_data_e64e200fc9f5ea3996533c6a5d5c026e";
	constexpr DWORD kProcessExitWaitMs = 5000;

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

		std::string utf8Text(static_cast<size_t>(utf8Length), '\0');
		WideCharToMultiByte(CP_UTF8, 0, wideText.data(), static_cast<int>(wideText.size()), utf8Text.data(), utf8Length, nullptr, nullptr);
		return utf8Text;
	}

	std::filesystem::path ResolveEnvironmentPath(const wchar_t* variableName)
	{
		const DWORD requiredLength = GetEnvironmentVariableW(variableName, nullptr, 0);
		if (requiredLength == 0)
		{
			return {};
		}

		std::wstring value(static_cast<size_t>(requiredLength), L'\0');
		const DWORD writtenLength = GetEnvironmentVariableW(variableName, value.data(), requiredLength);
		if (writtenLength == 0)
		{
			return {};
		}

		value.resize(static_cast<size_t>(writtenLength));
		return value;
	}

	std::string GetWin32ErrorMessage(DWORD errorCode)
	{
		wchar_t* messageBuffer = nullptr;
		const DWORD messageLength = FormatMessageW(
			FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
			nullptr,
			errorCode,
			MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
			reinterpret_cast<LPWSTR>(&messageBuffer),
			0,
			nullptr);

		std::wstring message = (messageLength == 0 || messageBuffer == nullptr)
			? (L"Win32 error " + std::to_wstring(errorCode))
			: std::wstring(messageBuffer, messageLength);
		if (messageBuffer != nullptr)
		{
			LocalFree(messageBuffer);
		}

		while (!message.empty() && (message.back() == L'\r' || message.back() == L'\n' || message.back() == L' ' || message.back() == L'\t'))
		{
			message.pop_back();
		}

		return WideToUtf8(message);
	}

	std::string NarrowPath(const std::filesystem::path& path)
	{
		return WideToUtf8(path.wstring());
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

	json& EnsureObject(json& node, const char* key)
	{
		if (!node.is_object())
		{
			node = json::object();
		}

		json& child = node[key];
		if (!child.is_object())
		{
			child = json::object();
		}

		return child;
	}

	json& EnsureArray(json& node, const char* key)
	{
		if (!node.is_object())
		{
			node = json::object();
		}

		json& child = node[key];
		if (!child.is_array())
		{
			child = json::array();
		}

		return child;
	}

	void EnsureStringArrayContains(json& arrayNode, std::string_view value)
	{
		if (!arrayNode.is_array())
		{
			arrayNode = json::array();
		}

		for (const json& item : arrayNode)
		{
			if (item.is_string() && item.get_ref<const std::string&>() == value)
			{
				return;
			}
		}

		arrayNode.push_back(std::string(value));
	}

	void EnsureBooleanValue(json& node, const char* key, bool value)
	{
		const auto it = node.find(key);
		if (it == node.end() || !it->is_boolean())
		{
			node[key] = value;
		}
	}

	void EnsureIntegerValue(json& node, const char* key, long long value)
	{
		const auto it = node.find(key);
		if (it == node.end() || !(it->is_number_integer() || it->is_number_unsigned()))
		{
			node[key] = value;
		}
	}

	void EnsureStringValue(json& node, const char* key, std::string_view value)
	{
		const auto it = node.find(key);
		if (it == node.end() || !it->is_string())
		{
			node[key] = std::string(value);
		}
	}

	std::string ChannelLabel(SwitchChannelKind channel)
	{
		switch (channel)
		{
		case SwitchChannelKind::OfficialCn:
			return "CN";
		case SwitchChannelKind::BilibiliCn:
			return "BIL";
		case SwitchChannelKind::Global:
			return "EN";
		case SwitchChannelKind::GooglePlay:
			return "GP";
		default:
			return "UNK";
		}
	}

	std::wstring PayloadDirectoryName(SwitchChannelKind channel)
	{
		switch (channel)
		{
		case SwitchChannelKind::OfficialCn:
			return L"EndOfficial";
		case SwitchChannelKind::BilibiliCn:
			return L"EndBilibili";
		case SwitchChannelKind::Global:
			return L"EndGlobal";
		case SwitchChannelKind::GooglePlay:
			return L"EndPlay";
		default:
			return {};
		}
	}

	bool UsesGlobalSdkStore(SwitchChannelKind channel)
	{
		return channel == SwitchChannelKind::Global || channel == SwitchChannelKind::GooglePlay;
	}

	bool IsNullProfile(std::string_view profileCode)
	{
		return profileCode == "NU";
	}

	std::filesystem::path ResolveEndfieldSdkRoot()
	{
		const std::filesystem::path userProfile = ResolveEnvironmentPath(L"USERPROFILE");
		if (userProfile.empty())
		{
			return {};
		}

		return userProfile / "AppData" / "LocalLow" / "Hypergryph" / "Endfield";
	}

	std::optional<std::filesystem::path> FindOfficialSdkDirectory()
	{
		const std::filesystem::path sdkRoot = ResolveEndfieldSdkRoot();
		if (sdkRoot.empty())
		{
			return std::nullopt;
		}

		std::error_code errorCode;
		if (!std::filesystem::exists(sdkRoot, errorCode))
		{
			return std::nullopt;
		}

		for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(sdkRoot, errorCode))
		{
			if (errorCode)
			{
				break;
			}

			if (!entry.is_directory(errorCode))
			{
				continue;
			}

			const std::wstring fileName = entry.path().filename().wstring();
			if (fileName.rfind(L"sdk_data_", 0) != 0)
			{
				continue;
			}
			if (_wcsicmp(fileName.c_str(), kGlobalEndfieldSdkDirectoryName) == 0)
			{
				continue;
			}

			return entry.path();
		}

		return std::nullopt;
	}

	std::filesystem::path ResolveGlobalSdkDirectory()
	{
		const std::filesystem::path sdkRoot = ResolveEndfieldSdkRoot();
		if (sdkRoot.empty())
		{
			return {};
		}

		return sdkRoot / kGlobalEndfieldSdkDirectoryName;
	}

	std::optional<std::filesystem::path> ResolveExistingSdkDirectory(SwitchChannelKind channel)
	{
		if (UsesGlobalSdkStore(channel))
		{
			const std::filesystem::path globalDir = ResolveGlobalSdkDirectory();
			std::error_code errorCode;
			if (globalDir.empty() || !std::filesystem::exists(globalDir, errorCode))
			{
				return std::nullopt;
			}
			return globalDir;
		}

		return FindOfficialSdkDirectory();
	}

	std::filesystem::path ResolveBackupRoot(const std::filesystem::path& switchDataRoot, SwitchChannelKind channel)
	{
		return UsesGlobalSdkStore(channel)
			? (switchDataRoot / "GlobalEndAccountBackups")
			: (switchDataRoot / "EndAccountBackups");
	}

	std::filesystem::path ResolveProfileBackupDirectory(const std::filesystem::path& switchDataRoot, SwitchChannelKind channel, std::string_view profileCode)
	{
		return ResolveBackupRoot(switchDataRoot, channel) / Utf8ToWide(profileCode);
	}

	void RemoveDirectoryIfExists(const std::filesystem::path& path)
	{
		std::error_code errorCode;
		if (!path.empty() && std::filesystem::exists(path, errorCode))
		{
			std::filesystem::remove_all(path, errorCode);
			if (errorCode)
			{
				throw std::runtime_error("Unable to remove directory: " + NarrowPath(path) + " // " + errorCode.message());
			}
		}
	}

	void CopyFileWithRetry(const std::filesystem::path& sourcePath, const std::filesystem::path& destinationPath, int maxRetries = 3)
	{
		for (int attempt = 0; attempt < maxRetries; ++attempt)
		{
			std::error_code errorCode;
			std::filesystem::copy_file(sourcePath, destinationPath, std::filesystem::copy_options::overwrite_existing, errorCode);
			if (!errorCode)
			{
				return;
			}

			if (attempt + 1 >= maxRetries)
			{
				throw std::runtime_error("Unable to copy file: " + NarrowPath(sourcePath) + " -> " + NarrowPath(destinationPath) + " // " + errorCode.message());
			}

			Sleep(250);
		}
	}

	void CopyDirectoryRecursive(const std::filesystem::path& sourceDirectory, const std::filesystem::path& targetDirectory)
	{
		std::error_code errorCode;
		if (!std::filesystem::exists(sourceDirectory, errorCode))
		{
			throw std::runtime_error("Source directory does not exist: " + NarrowPath(sourceDirectory));
		}

		std::filesystem::create_directories(targetDirectory, errorCode);
		if (errorCode)
		{
			throw std::runtime_error("Unable to create directory: " + NarrowPath(targetDirectory) + " // " + errorCode.message());
		}

		for (const std::filesystem::directory_entry& entry : std::filesystem::recursive_directory_iterator(sourceDirectory, errorCode))
		{
			if (errorCode)
			{
				throw std::runtime_error("Unable to enumerate directory: " + NarrowPath(sourceDirectory) + " // " + errorCode.message());
			}

			const std::filesystem::path relativePath = std::filesystem::relative(entry.path(), sourceDirectory, errorCode);
			if (errorCode)
			{
				throw std::runtime_error("Unable to resolve relative payload path: " + NarrowPath(entry.path()) + " // " + errorCode.message());
			}

			const std::filesystem::path destinationPath = targetDirectory / relativePath;
			if (entry.is_directory(errorCode))
			{
				std::filesystem::create_directories(destinationPath, errorCode);
				if (errorCode)
				{
					throw std::runtime_error("Unable to create directory: " + NarrowPath(destinationPath) + " // " + errorCode.message());
				}
				continue;
			}

			std::filesystem::create_directories(destinationPath.parent_path(), errorCode);
			if (errorCode)
			{
				throw std::runtime_error("Unable to create directory: " + NarrowPath(destinationPath.parent_path()) + " // " + errorCode.message());
			}

			CopyFileWithRetry(entry.path(), destinationPath);
		}
	}

	bool ArePathsOnSameVolume(const std::filesystem::path& firstPath, const std::filesystem::path& secondPath)
	{
		const std::wstring firstRoot = std::filesystem::absolute(firstPath).root_name().wstring();
		const std::wstring secondRoot = std::filesystem::absolute(secondPath).root_name().wstring();
		return !firstRoot.empty() && !_wcsicmp(firstRoot.c_str(), secondRoot.c_str());
	}

	bool DeployPayloadDirectory(const std::filesystem::path& payloadDirectory, const std::filesystem::path& targetDirectory)
	{
		std::error_code errorCode;
		if (!std::filesystem::exists(payloadDirectory, errorCode))
		{
			throw std::runtime_error("Channel payload directory not found: " + NarrowPath(payloadDirectory));
		}

		const bool useHardLinks = ArePathsOnSameVolume(payloadDirectory, targetDirectory);
		std::filesystem::create_directories(targetDirectory, errorCode);
		if (errorCode)
		{
			throw std::runtime_error("Unable to prepare game directory: " + NarrowPath(targetDirectory) + " // " + errorCode.message());
		}

		for (const std::filesystem::directory_entry& entry : std::filesystem::recursive_directory_iterator(payloadDirectory, errorCode))
		{
			if (errorCode)
			{
				throw std::runtime_error("Unable to enumerate payload directory: " + NarrowPath(payloadDirectory) + " // " + errorCode.message());
			}

			const std::filesystem::path relativePath = std::filesystem::relative(entry.path(), payloadDirectory, errorCode);
			if (errorCode)
			{
				throw std::runtime_error("Unable to resolve relative payload path: " + NarrowPath(entry.path()) + " // " + errorCode.message());
			}

			const std::filesystem::path destinationPath = targetDirectory / relativePath;
			if (entry.is_directory(errorCode))
			{
				std::filesystem::create_directories(destinationPath, errorCode);
				if (errorCode)
				{
					throw std::runtime_error("Unable to create target directory: " + NarrowPath(destinationPath) + " // " + errorCode.message());
				}
				continue;
			}

			std::filesystem::create_directories(destinationPath.parent_path(), errorCode);
			if (errorCode)
			{
				throw std::runtime_error("Unable to create target directory: " + NarrowPath(destinationPath.parent_path()) + " // " + errorCode.message());
			}

			RemoveDirectoryIfExists(destinationPath);
			std::filesystem::remove(destinationPath, errorCode);
			errorCode.clear();

			if (useHardLinks)
			{
				if (CreateHardLinkW(destinationPath.c_str(), entry.path().c_str(), nullptr) != FALSE)
				{
					continue;
				}
			}

			CopyFileWithRetry(entry.path(), destinationPath);
		}

		return useHardLinks;
	}

	void BackupSdkDirectory(const std::filesystem::path& sdkDirectory, const std::filesystem::path& targetBackupDirectory)
	{
		if (sdkDirectory.empty())
		{
			throw std::runtime_error("No active sdk_data directory was found for backup");
		}

		RemoveDirectoryIfExists(targetBackupDirectory);
		CopyDirectoryRecursive(sdkDirectory, targetBackupDirectory);
	}

	void RestoreSdkDirectory(const std::filesystem::path& backupDirectory, SwitchChannelKind channel)
	{
		if (backupDirectory.empty())
		{
			throw std::runtime_error("Account backup path is empty");
		}

		std::error_code errorCode;
		if (!std::filesystem::exists(backupDirectory, errorCode))
		{
			throw std::runtime_error("Account backup not found: " + NarrowPath(backupDirectory));
		}

		const std::filesystem::path sdkRoot = ResolveEndfieldSdkRoot();
		if (sdkRoot.empty())
		{
			throw std::runtime_error("Unable to resolve the Endfield LocalLow directory");
		}

		std::filesystem::create_directories(sdkRoot, errorCode);
		if (errorCode)
		{
			throw std::runtime_error("Unable to create sdk root directory: " + NarrowPath(sdkRoot) + " // " + errorCode.message());
		}

		std::filesystem::path sdkDirectory;
		if (UsesGlobalSdkStore(channel))
		{
			sdkDirectory = ResolveGlobalSdkDirectory();
		}
		else
		{
			const std::optional<std::filesystem::path> existingSdkDirectory = FindOfficialSdkDirectory();
			if (!existingSdkDirectory.has_value())
			{
				throw std::runtime_error("No official sdk_data_* directory was found. Launch the selected channel once before restoring accounts.");
			}
			sdkDirectory = *existingSdkDirectory;
		}

		RemoveDirectoryIfExists(sdkDirectory);
		CopyDirectoryRecursive(backupDirectory, sdkDirectory);
	}

	void ClearSdkDirectory(SwitchChannelKind channel)
	{
		if (UsesGlobalSdkStore(channel))
		{
			RemoveDirectoryIfExists(ResolveGlobalSdkDirectory());
			return;
		}

		if (const std::optional<std::filesystem::path> officialSdkDirectory = FindOfficialSdkDirectory(); officialSdkDirectory.has_value())
		{
			RemoveDirectoryIfExists(*officialSdkDirectory);
		}
	}

	void KillProcessesByImageName(const wchar_t* imageName)
	{
		HANDLE snapshotHandle = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
		if (snapshotHandle == INVALID_HANDLE_VALUE)
		{
			return;
		}

		PROCESSENTRY32W processEntry{};
		processEntry.dwSize = sizeof(processEntry);
		if (Process32FirstW(snapshotHandle, &processEntry) == FALSE)
		{
			CloseHandle(snapshotHandle);
			return;
		}

		do
		{
			if (_wcsicmp(processEntry.szExeFile, imageName) != 0)
			{
				continue;
			}

			HANDLE processHandle = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, processEntry.th32ProcessID);
			if (processHandle == nullptr)
			{
				continue;
			}

			TerminateProcess(processHandle, 0);
			WaitForSingleObject(processHandle, kProcessExitWaitMs);
			CloseHandle(processHandle);
		} while (Process32NextW(snapshotHandle, &processEntry) != FALSE);

		CloseHandle(snapshotHandle);
	}

	void StopEndfieldProcesses()
	{
		KillProcessesByImageName(L"PlatformProcess.exe");
		KillProcessesByImageName(L"Endfield.exe");
		Sleep(600);
	}

	std::wstring NormalizeLaunchArguments(std::wstring arguments)
	{
		for (wchar_t& character : arguments)
		{
			if (character == L'\r' || character == L'\n' || character == L'\t')
			{
				character = L' ';
			}
		}

		const auto first = arguments.find_first_not_of(L' ');
		if (first == std::wstring::npos)
		{
			return {};
		}

		const auto last = arguments.find_last_not_of(L' ');
		return arguments.substr(first, last - first + 1);
	}

	long long CurrentUnixTimestamp()
	{
		using namespace std::chrono;
		return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
	}

	std::wstring BuildLaunchCommandLine(const std::filesystem::path& executablePath, const std::wstring& arguments)
	{
		std::wstring commandLine = L"\"" + executablePath.wstring() + L"\"";
		const std::wstring normalizedArguments = NormalizeLaunchArguments(arguments);
		if (!normalizedArguments.empty())
		{
			commandLine += L" ";
			commandLine += normalizedArguments;
		}

		return commandLine;
	}

	std::filesystem::path ResolveXxmiLauncherConfigPath(const std::filesystem::path& launcherExecutablePath)
	{
		std::error_code errorCode;
		const std::filesystem::path resolvedLauncherPath = std::filesystem::weakly_canonical(launcherExecutablePath, errorCode);
		const std::filesystem::path effectiveLauncherPath = errorCode ? launcherExecutablePath : resolvedLauncherPath;
		if (effectiveLauncherPath.empty())
		{
			return {};
		}

		std::filesystem::path fallbackConfigPath;
		std::filesystem::path currentPath = effectiveLauncherPath.parent_path();
		while (!currentPath.empty())
		{
			const std::filesystem::path candidatePath = currentPath / "XXMI Launcher Config.json";
			errorCode.clear();
			if (std::filesystem::exists(candidatePath, errorCode))
			{
				return candidatePath;
			}

			errorCode.clear();
			if (fallbackConfigPath.empty() && std::filesystem::is_directory(currentPath / "Resources", errorCode))
			{
				fallbackConfigPath = candidatePath;
			}

			const std::filesystem::path parentPath = currentPath.parent_path();
			if (parentPath.empty() || parentPath == currentPath)
			{
				break;
			}

			currentPath = parentPath;
		}

		if (!fallbackConfigPath.empty())
		{
			return fallbackConfigPath;
		}

		const std::filesystem::path appData = ResolveEnvironmentPath(L"APPDATA");
		return appData.empty() ? std::filesystem::path{} : (appData / "XXMI Launcher" / "XXMI Launcher Config.json");
	}

	bool UpdateXxmiLauncherConfig(
		const std::filesystem::path& configPath,
		const std::filesystem::path& modLoaderInstallPath,
		const std::filesystem::path& gameExecutablePath,
		const std::wstring& launchArguments,
		std::string& errorMessage)
	{
		if (configPath.empty())
		{
			errorMessage = "Unable to resolve XXMI Launcher Config.json path";
			return false;
		}

		std::error_code errorCode;
		if (modLoaderInstallPath.empty() || !std::filesystem::exists(modLoaderInstallPath, errorCode))
		{
			errorMessage = "Configured mod loader target is missing: " + NarrowPath(modLoaderInstallPath);
			return false;
		}

		errorCode.clear();
		if (gameExecutablePath.empty() || !std::filesystem::exists(gameExecutablePath, errorCode))
		{
			errorMessage = "Game executable path is invalid: " + NarrowPath(gameExecutablePath);
			return false;
		}

		json config = LoadJsonFile(configPath);
		if (!config.is_object())
		{
			config = json::object();
		}

		json& launcher = EnsureObject(config, "Launcher");
		launcher["active_importer"] = "EFMI";
		json& enabledImporters = EnsureArray(launcher, "enabled_importers");
		EnsureStringArrayContains(enabledImporters, "EFMI");

		json& importers = EnsureObject(config, "Importers");
		json& efmi = EnsureObject(importers, "EFMI");
		json& importer = EnsureObject(efmi, "Importer");
		json& migoto = EnsureObject(efmi, "Migoto");

		importer["game_exe_names"] = json::array({ "Endfield.exe" });
		importer["game_folder_names"] = json::array({ "EndField Game" });
		importer["game_folder_children"] = json::array({ "Endfield_Data" });
		importer["importer_folder"] = NarrowPath(modLoaderInstallPath);
		importer["game_folder"] = NarrowPath(gameExecutablePath.parent_path());
		importer["use_launch_options"] = true;
		importer["launch_options"] = WideToUtf8(NormalizeLaunchArguments(launchArguments));
		importer["process_start_method"] = "Native";
		importer["process_timeout"] = 60;
		importer["custom_launch_enabled"] = false;
		importer["custom_launch"] = "";
		importer["custom_launch_signature"] = "";
		importer["custom_launch_inject_mode"] = "Inject";
		EnsureBooleanValue(importer, "overwrite_ini", true);
		EnsureBooleanValue(importer, "configure_game", true);
		if (!importer.contains("deployed_migoto_signatures") || !importer["deployed_migoto_signatures"].is_object())
		{
			importer["deployed_migoto_signatures"] = json::object();
		}

		json& d3dxIni = EnsureObject(importer, "d3dx_ini");
		json& core = EnsureObject(d3dxIni, "core");
		json& loader = EnsureObject(core, "Loader");
		loader["loader"] = "XXMI Launcher.exe";

		json& enforceRendering = EnsureObject(d3dxIni, "enforce_rendering");
		json& rendering = EnsureObject(enforceRendering, "Rendering");
		EnsureIntegerValue(rendering, "texture_hash", 0);
		EnsureIntegerValue(rendering, "track_texture_updates", 0);
		EnsureIntegerValue(rendering, "track_region_hashes", 1);
		EnsureIntegerValue(rendering, "track_implicit_index_buffers", 1);
		EnsureIntegerValue(rendering, "allow_buffer_resize", 0);

		json& callsLogging = EnsureObject(d3dxIni, "calls_logging");
		json& callsLoggingSection = EnsureObject(callsLogging, "Logging");
		json& callsValues = EnsureObject(callsLoggingSection, "calls");
		EnsureIntegerValue(callsValues, "on", 1);
		EnsureIntegerValue(callsValues, "off", 0);

		json& debugLogging = EnsureObject(d3dxIni, "debug_logging");
		json& debugLoggingSection = EnsureObject(debugLogging, "Logging");
		json& debugValues = EnsureObject(debugLoggingSection, "debug");
		EnsureIntegerValue(debugValues, "on", 1);
		EnsureIntegerValue(debugValues, "off", 0);

		json& muteWarnings = EnsureObject(d3dxIni, "mute_warnings");
		json& muteWarningsSection = EnsureObject(muteWarnings, "Logging");
		json& warningValues = EnsureObject(muteWarningsSection, "show_warnings");
		EnsureIntegerValue(warningValues, "on", 0);
		EnsureIntegerValue(warningValues, "off", 1);

		json& enableHunting = EnsureObject(d3dxIni, "enable_hunting");
		json& enableHuntingSection = EnsureObject(enableHunting, "Hunting");
		json& huntingValues = EnsureObject(enableHuntingSection, "hunting");
		EnsureIntegerValue(huntingValues, "on", 2);
		EnsureIntegerValue(huntingValues, "off", 0);

		json& dumpShaders = EnsureObject(d3dxIni, "dump_shaders");
		json& dumpShadersSection = EnsureObject(dumpShaders, "Hunting");
		json& markingActions = EnsureObject(dumpShadersSection, "marking_actions");
		EnsureStringValue(markingActions, "on", "clipboard hlsl asm regex");
		EnsureStringValue(markingActions, "off", "clipboard");

		EnsureBooleanValue(migoto, "enforce_rendering", true);
		EnsureBooleanValue(migoto, "enable_hunting", false);
		EnsureBooleanValue(migoto, "dump_shaders", false);
		EnsureBooleanValue(migoto, "mute_warnings", true);
		EnsureBooleanValue(migoto, "calls_logging", false);
		EnsureBooleanValue(migoto, "debug_logging", false);
		EnsureBooleanValue(migoto, "unsafe_mode", false);
		EnsureStringValue(migoto, "unsafe_mode_signature", "");

		if (!SaveJsonFile(configPath, config))
		{
			errorMessage = "Unable to write XXMI Launcher config: " + NarrowPath(configPath);
			return false;
		}

		return true;
	}

	bool LaunchXxmiLauncherProcess(const std::filesystem::path& launcherExecutablePath, std::string& errorMessage)
	{
		std::error_code errorCode;
		const std::filesystem::path resolvedPath = std::filesystem::weakly_canonical(launcherExecutablePath, errorCode);
		const std::filesystem::path effectiveLauncherPath = errorCode ? launcherExecutablePath : resolvedPath;
		if (effectiveLauncherPath.empty() || !std::filesystem::exists(effectiveLauncherPath, errorCode))
		{
			errorMessage = "XXMI Launcher executable is missing: " + NarrowPath(launcherExecutablePath);
			return false;
		}

		const HINSTANCE result = ShellExecuteW(
			nullptr,
			L"open",
			effectiveLauncherPath.c_str(),
			L"--nogui --xxmi EFMI",
			effectiveLauncherPath.parent_path().c_str(),
			SW_SHOWNORMAL);
		if (reinterpret_cast<INT_PTR>(result) <= 32)
		{
			errorMessage = "Failed to start XXMI Launcher // code " + std::to_string(reinterpret_cast<INT_PTR>(result));
			return false;
		}

		return true;
	}

	bool InjectDllIntoProcess(HANDLE processHandle, const std::filesystem::path& dllPath, DWORD timeoutMs, std::string& errorMessage)
	{
		if (processHandle == nullptr || processHandle == INVALID_HANDLE_VALUE)
		{
			errorMessage = "Invalid process handle for DLL injection";
			return false;
		}

		std::error_code errorCode;
		const std::filesystem::path resolvedPath = std::filesystem::weakly_canonical(dllPath, errorCode);
		const std::filesystem::path effectiveDllPath = errorCode ? dllPath : resolvedPath;
		if (effectiveDllPath.empty() || !std::filesystem::exists(effectiveDllPath, errorCode))
		{
			errorMessage = "Missing injected DLL: " + NarrowPath(dllPath);
			return false;
		}

		const std::wstring wideDllPath = effectiveDllPath.wstring();
		const SIZE_T allocationSize = (wideDllPath.size() + 1) * sizeof(wchar_t);
		LPVOID remoteBuffer = VirtualAllocEx(processHandle, nullptr, allocationSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
		if (remoteBuffer == nullptr)
		{
			errorMessage = "VirtualAllocEx failed // " + GetWin32ErrorMessage(GetLastError());
			return false;
		}

		auto releaseRemoteBuffer = [&]()
		{
			if (remoteBuffer != nullptr)
			{
				VirtualFreeEx(processHandle, remoteBuffer, 0, MEM_RELEASE);
				remoteBuffer = nullptr;
			}
		};

		SIZE_T bytesWritten = 0;
		if (!WriteProcessMemory(processHandle, remoteBuffer, wideDllPath.c_str(), allocationSize, &bytesWritten) || bytesWritten != allocationSize)
		{
			errorMessage = "WriteProcessMemory failed // " + GetWin32ErrorMessage(GetLastError());
			releaseRemoteBuffer();
			return false;
		}

		const HMODULE kernel32Module = GetModuleHandleW(L"kernel32.dll");
		if (kernel32Module == nullptr)
		{
			errorMessage = "GetModuleHandleW(kernel32.dll) failed // " + GetWin32ErrorMessage(GetLastError());
			releaseRemoteBuffer();
			return false;
		}

		const FARPROC loadLibraryAddress = GetProcAddress(kernel32Module, "LoadLibraryW");
		if (loadLibraryAddress == nullptr)
		{
			errorMessage = "GetProcAddress(LoadLibraryW) failed // " + GetWin32ErrorMessage(GetLastError());
			releaseRemoteBuffer();
			return false;
		}

		HANDLE remoteThread = CreateRemoteThread(
			processHandle,
			nullptr,
			0,
			reinterpret_cast<LPTHREAD_START_ROUTINE>(loadLibraryAddress),
			remoteBuffer,
			0,
			nullptr);
		if (remoteThread == nullptr)
		{
			errorMessage = "CreateRemoteThread failed // " + GetWin32ErrorMessage(GetLastError());
			releaseRemoteBuffer();
			return false;
		}

		const DWORD waitResult = WaitForSingleObject(remoteThread, timeoutMs);
		if (waitResult != WAIT_OBJECT_0)
		{
			errorMessage = waitResult == WAIT_TIMEOUT
				? "DLL injection timed out"
				: ("WaitForSingleObject failed // " + GetWin32ErrorMessage(GetLastError()));
			CloseHandle(remoteThread);
			releaseRemoteBuffer();
			return false;
		}

		DWORD remoteModuleHandle = 0;
		if (!GetExitCodeThread(remoteThread, &remoteModuleHandle))
		{
			errorMessage = "GetExitCodeThread failed // " + GetWin32ErrorMessage(GetLastError());
			CloseHandle(remoteThread);
			releaseRemoteBuffer();
			return false;
		}

		CloseHandle(remoteThread);
		releaseRemoteBuffer();
		if (remoteModuleHandle == 0)
		{
			errorMessage = "LoadLibraryW failed inside target process for " + NarrowPath(effectiveDllPath);
			return false;
		}

		return true;
	}

	bool LaunchGameProcess(
		const std::filesystem::path& executablePath,
		const std::wstring& arguments,
		const std::filesystem::path& xxmiLauncherExecutablePath,
		const std::filesystem::path& modLoaderInstallPath,
		std::string& errorMessage)
	{
		if (xxmiLauncherExecutablePath.empty())
		{
			const std::wstring normalizedArguments = NormalizeLaunchArguments(arguments);
			const HINSTANCE result = ShellExecuteW(
				nullptr,
				L"open",
				executablePath.c_str(),
				normalizedArguments.empty() ? nullptr : normalizedArguments.c_str(),
				executablePath.parent_path().c_str(),
				SW_SHOWNORMAL);
			if (reinterpret_cast<INT_PTR>(result) <= 32)
			{
				errorMessage = "ShellExecuteW failed // code " + std::to_string(reinterpret_cast<INT_PTR>(result));
				return false;
			}

			return true;
		}

		const std::filesystem::path configPath = ResolveXxmiLauncherConfigPath(xxmiLauncherExecutablePath);
		if (!UpdateXxmiLauncherConfig(configPath, modLoaderInstallPath, executablePath, arguments, errorMessage))
		{
			return false;
		}

		return LaunchXxmiLauncherProcess(xxmiLauncherExecutablePath, errorMessage);
	}
}

SwitchService::SwitchService(std::filesystem::path workspaceRoot)
	: m_workspaceRoot(std::move(workspaceRoot))
{
	const std::filesystem::path localAppData = ResolveEnvironmentPath(L"LOCALAPPDATA");
	m_switchDataRoot = localAppData.empty() ? (m_workspaceRoot / "switch-data") : (localAppData / "EndLauncher");
}

SwitchService::~SwitchService()
{
	if (m_operationTask.valid())
	{
		m_operationTask.wait();
	}
}

void SwitchService::Poll()
{
	std::lock_guard lock(m_mutex);
	if (!m_busy || !m_operationTask.valid())
	{
		return;
	}

	if (m_operationTask.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
	{
		return;
	}

	m_completedResult = m_operationTask.get();
	m_busy = false;
	if (m_completedResult.has_value())
	{
		m_statusMessage = m_completedResult->succeeded ? m_completedResult->statusMessage : m_completedResult->errorMessage;
	}
}

bool SwitchService::IsBusy() const
{
	std::lock_guard lock(m_mutex);
	return m_busy;
}

std::string SwitchService::GetStatusMessage() const
{
	std::lock_guard lock(m_mutex);
	return m_statusMessage;
}

std::optional<SwitchOperationResult> SwitchService::TakeCompletedResult()
{
	std::lock_guard lock(m_mutex);
	std::optional<SwitchOperationResult> result = std::move(m_completedResult);
	m_completedResult.reset();
	return result;
}

bool SwitchService::QueueApply(SwitchApplyRequest request)
{
	std::lock_guard lock(m_mutex);
	if (m_busy)
	{
		return false;
	}

	m_busy = true;
	m_completedResult.reset();
	m_statusMessage = request.launchAfterApply ? "preparing launch..." : "applying switch...";
	m_operationTask = std::async(std::launch::async, [this, request = std::move(request)]() mutable
	{
		return ExecuteApply(std::move(request));
	});
	return true;
}

bool SwitchService::QueueCaptureCurrentAccount(SwitchCaptureRequest request)
{
	std::lock_guard lock(m_mutex);
	if (m_busy)
	{
		return false;
	}

	m_busy = true;
	m_completedResult.reset();
	m_statusMessage = "capturing current account...";
	m_operationTask = std::async(std::launch::async, [this, request = std::move(request)]() mutable
	{
		return ExecuteCapture(std::move(request));
	});
	return true;
}

bool SwitchService::HasAccountBackup(SwitchChannelKind channel, std::string_view profileCode) const
{
	const std::filesystem::path backupDirectory = ResolveProfileBackupDirectory(m_switchDataRoot, channel, profileCode);
	std::error_code errorCode;
	return !backupDirectory.empty() && std::filesystem::exists(backupDirectory, errorCode);
}

bool SwitchService::DeleteAccountBackups(std::string_view profileCode)
{
	if (profileCode.empty() || IsNullProfile(profileCode))
	{
		return false;
	}

	std::lock_guard lock(m_mutex);
	if (m_busy)
	{
		return false;
	}

	bool removedAny = false;
	for (const std::filesystem::path& backupDirectory : {
		ResolveProfileBackupDirectory(m_switchDataRoot, SwitchChannelKind::OfficialCn, profileCode),
		ResolveProfileBackupDirectory(m_switchDataRoot, SwitchChannelKind::Global, profileCode) })
	{
		std::error_code errorCode;
		if (!backupDirectory.empty() && std::filesystem::exists(backupDirectory, errorCode))
		{
			std::filesystem::remove_all(backupDirectory, errorCode);
			removedAny = !errorCode || removedAny;
		}
	}

	return removedAny;
}

SwitchOperationResult SwitchService::ExecuteApply(SwitchApplyRequest request)
{
	SwitchOperationResult result;
	result.targetChannel = request.targetChannel;
	result.targetChannelIndex = request.targetChannelIndex;
	result.targetProfileIndex = request.targetProfileIndex;
	result.targetProfileCode = request.targetProfileCode;

	try
	{
		std::error_code errorCode;
		if (request.gameExecutablePath.empty() || !std::filesystem::exists(request.gameExecutablePath, errorCode))
		{
			throw std::runtime_error("Game executable path is invalid or missing");
		}

		const bool channelGroupChanged = UsesGlobalSdkStore(request.activeChannel) != UsesGlobalSdkStore(request.targetChannel);
		const bool needsChannelChange = request.targetChannel != request.activeChannel;
		const bool needsAccountRestore = request.targetProfileCode != request.activeProfileCode || channelGroupChanged;
		const std::filesystem::path targetBackupDirectory = ResolveProfileBackupDirectory(m_switchDataRoot, request.targetChannel, request.targetProfileCode);

		if (!needsChannelChange && !needsAccountRestore)
		{
			if (!request.launchAfterApply)
			{
				result.succeeded = true;
				result.statusMessage = "Selection already active";
				result.logEntries.push_back("switch verified // no pending route changes");
				return result;
			}
		}

		if (needsChannelChange || needsAccountRestore)
		{
			SetBusyStatus("stopping running client...");
			StopEndfieldProcesses();
		}

		if (needsAccountRestore && !IsNullProfile(request.targetProfileCode) && !std::filesystem::exists(targetBackupDirectory, errorCode))
		{
			throw std::runtime_error("No saved account snapshot for profile " + request.targetProfileCode + " in " + ChannelLabel(request.targetChannel) + " channel storage");
		}

		if (needsAccountRestore && !request.activeProfileCode.empty() && !IsNullProfile(request.activeProfileCode))
		{
			if (const std::optional<std::filesystem::path> activeSdkDirectory = ResolveExistingSdkDirectory(request.activeChannel); activeSdkDirectory.has_value())
			{
				SetBusyStatus("saving current account snapshot...");
				BackupSdkDirectory(*activeSdkDirectory, ResolveProfileBackupDirectory(m_switchDataRoot, request.activeChannel, request.activeProfileCode));
				result.capturedAtUnix = CurrentUnixTimestamp();
				result.capturedProfileCodes.push_back(request.activeProfileCode);
				result.logEntries.push_back("account snapshot saved // " + request.activeProfileCode);
			}
		}

		if (needsChannelChange)
		{
			SetBusyStatus("deploying channel payload...");
			const std::filesystem::path payloadDirectory = m_workspaceRoot / "load" / PayloadDirectoryName(request.targetChannel);
			if (!std::filesystem::exists(payloadDirectory, errorCode))
			{
				throw std::runtime_error("Missing payload directory: " + NarrowPath(payloadDirectory));
			}

			result.usedHardLinks = DeployPayloadDirectory(payloadDirectory, request.gameExecutablePath.parent_path());
			result.channelChanged = true;
			result.logEntries.push_back(
				"channel payload applied // " + ChannelLabel(request.targetChannel)
				+ (result.usedHardLinks ? " // hardlink" : " // file copy"));
		}

		if (needsAccountRestore)
		{

			if (IsNullProfile(request.targetProfileCode))
			{
				SetBusyStatus("clearing cached account session...");
				ClearSdkDirectory(request.targetChannel);
				result.accountChanged = true;
				result.clearedAccountData = true;
				result.logEntries.push_back("account cache cleared // null operator");
			}
			else
			{
				SetBusyStatus("restoring account snapshot...");
				RestoreSdkDirectory(targetBackupDirectory, request.targetChannel);
				result.accountChanged = true;
				result.logEntries.push_back("account restored // " + request.targetProfileCode);
			}
		}

		if (request.launchAfterApply)
		{
			const bool useXxmiLaunch = !request.xxmiLauncherExecutablePath.empty();
			SetBusyStatus(useXxmiLaunch ? "launching Endfield through XXMI Launcher..." : "launching Endfield...");
			std::string launchError;
			if (!LaunchGameProcess(request.gameExecutablePath, request.launchArguments, request.xxmiLauncherExecutablePath, request.modLoaderInstallPath, launchError))
			{
				throw std::runtime_error(launchError.empty() ? "Failed to launch Endfield" : launchError);
			}

			result.launched = true;
			result.logEntries.push_back(
				"launch started // " + ChannelLabel(request.targetChannel) + " + " + request.targetProfileCode
				+ (useXxmiLaunch ? " // XXMI Launcher --nogui --xxmi EFMI" : ""));
		}

		result.succeeded = true;
		result.updateActiveSelection = needsChannelChange || needsAccountRestore;
		result.statusMessage = request.launchAfterApply ? "Launch dispatched" : "Switch applied";
		SetBusyStatus(result.statusMessage);
		return result;
	}
	catch (const std::exception& exception)
	{
		result.errorMessage = exception.what();
		result.statusMessage = result.errorMessage;
		result.logEntries.push_back("switch failed // " + result.errorMessage);
		SetBusyStatus(result.errorMessage);
		return result;
	}
}

SwitchOperationResult SwitchService::ExecuteCapture(SwitchCaptureRequest request)
{
	SwitchOperationResult result;
	result.targetChannel = request.channel;
	result.targetProfileCode = request.profileCode;

	try
	{
		if (request.profileCode.empty() || IsNullProfile(request.profileCode))
		{
			throw std::runtime_error("NULL-OPERATOR cannot store account snapshots");
		}

		const std::optional<std::filesystem::path> sdkDirectory = ResolveExistingSdkDirectory(request.channel);
		if (!sdkDirectory.has_value())
		{
			throw std::runtime_error("No sdk_data directory was found. Sign into the selected channel once before capturing the account.");
		}

		SetBusyStatus("capturing current account snapshot...");
		BackupSdkDirectory(*sdkDirectory, ResolveProfileBackupDirectory(m_switchDataRoot, request.channel, request.profileCode));
		result.succeeded = true;
		result.capturedCurrentAccount = true;
		result.capturedAtUnix = CurrentUnixTimestamp();
		result.capturedProfileCodes.push_back(request.profileCode);
		result.statusMessage = "Account snapshot saved";
		result.logEntries.push_back("account snapshot saved // " + request.profileCode + " // " + ChannelLabel(request.channel));
		SetBusyStatus(result.statusMessage);
		return result;
	}
	catch (const std::exception& exception)
	{
		result.errorMessage = exception.what();
		result.statusMessage = result.errorMessage;
		result.logEntries.push_back("account capture failed // " + result.errorMessage);
		SetBusyStatus(result.errorMessage);
		return result;
	}
}

void SwitchService::SetBusyStatus(std::string status)
{
	std::lock_guard lock(m_mutex);
	m_statusMessage = std::move(status);
}