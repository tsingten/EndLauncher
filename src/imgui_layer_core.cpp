#include "imgui_layer_internal.h"

#include <wininet.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string_view>

#include <nlohmann/json.hpp>

#include <imgui_internal.h>
#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>

using namespace imgui_layer::detail;
using json = nlohmann::json;

#pragma comment(lib, "wininet.lib")

namespace
{
	constexpr float kPageTransitionDurationSeconds = 0.22f;
	constexpr float kSidebarHighlightLerpSpeed = 14.0f;
	constexpr wchar_t kGithubReleaseFeedUrl[] = L"https://api.github.com/repos/tsingten/EndLauncher/releases?per_page=3";
	constexpr char kGithubReleasePageUrl[] = "https://github.com/tsingten/EndLauncher/releases/";
	constexpr wchar_t kGithubUserAgent[] = L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/136.0.0.0 Safari/537.36 EndLauncher/1.0";
	constexpr wchar_t kGithubJsonAcceptHeader[] = L"Accept: application/vnd.github+json\r\nCache-Control: no-cache\r\nPragma: no-cache\r\n";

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
	};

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

	std::string ReadUrlText(const std::wstring& url, const wchar_t* headers)
	{
		InternetHandle internet(InternetOpenW(kGithubUserAgent, INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0));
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
		InternetHandle request(InternetOpenUrlW(internet.value, url.c_str(), headers, headerLength, flags, 0));
		if (request.value == nullptr)
		{
			throw std::runtime_error(GetLastInternetError("InternetOpenUrlW"));
		}

		DWORD statusCode = 0;
		DWORD statusCodeLength = sizeof(statusCode);
		if (HttpQueryInfoW(request.value, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &statusCode, &statusCodeLength, nullptr) && statusCode >= 400)
		{
			char buffer[96] = {};
			sprintf_s(buffer, "HTTP request failed with status %lu", statusCode);
			throw std::runtime_error(buffer);
		}

		std::string text;
		std::array<char, 8192> chunk{};
		for (;;)
		{
			DWORD bytesRead = 0;
			if (!InternetReadFile(request.value, chunk.data(), static_cast<DWORD>(chunk.size()), &bytesRead))
			{
				throw std::runtime_error(GetLastInternetError("InternetReadFile"));
			}

			if (bytesRead == 0)
			{
				break;
			}

			text.append(chunk.data(), bytesRead);
		}

		return text;
	}

	std::string CollapseWhitespace(std::string_view text)
	{
		std::string collapsed;
		collapsed.reserve(text.size());
		bool lastWasWhitespace = true;
		for (char ch : text)
		{
			const unsigned char value = static_cast<unsigned char>(ch);
			if (std::isspace(value) != 0)
			{
				if (!lastWasWhitespace)
				{
					collapsed.push_back(' ');
					lastWasWhitespace = true;
				}
				continue;
			}

			collapsed.push_back(ch);
			lastWasWhitespace = false;
		}

		if (!collapsed.empty() && collapsed.back() == ' ')
		{
			collapsed.pop_back();
		}

		return collapsed;
	}

	size_t ClampUtf8PrefixLength(std::string_view text, size_t maxBytes)
	{
		if (text.size() <= maxBytes)
		{
			return text.size();
		}

		size_t prefixLength = maxBytes;
		while (prefixLength > 0 && (static_cast<unsigned char>(text[prefixLength]) & 0xC0u) == 0x80u)
		{
			--prefixLength;
		}
		return prefixLength;
	}

	std::string BuildReleaseExcerpt(std::string_view releaseBody, size_t maxBytes = 190)
	{
		const std::string collapsed = CollapseWhitespace(releaseBody);
		if (collapsed.empty())
		{
			return "No release notes published yet.";
		}

		if (collapsed.size() <= maxBytes)
		{
			return collapsed;
		}

		const size_t safePrefixLength = ClampUtf8PrefixLength(collapsed, maxBytes > 3 ? maxBytes - 3 : maxBytes);
		return collapsed.substr(0, safePrefixLength) + "...";
	}

	std::string BuildReleaseDateLabel(std::string_view publishedAt)
	{
		return publishedAt.size() >= 10
			? std::string(publishedAt.substr(0, 10))
			: std::string("LIVE");
	}

	float ClampUnit(float value)
	{
		return (std::clamp)(value, 0.0f, 1.0f);
	}

	float EaseInOutCubic(float value)
	{
		const float t = ClampUnit(value);
		return t < 0.5f
			? (4.0f * t * t * t)
			: (1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f);
	}

	bool HasLaunchArgumentToken(std::wstring_view arguments, std::wstring_view token)
	{
		size_t cursor = 0;
		while (cursor < arguments.size())
		{
			while (cursor < arguments.size() && iswspace(arguments[cursor]))
			{
				++cursor;
			}

			const size_t tokenStart = cursor;
			while (cursor < arguments.size() && !iswspace(arguments[cursor]))
			{
				++cursor;
			}

			if (tokenStart < cursor)
			{
				const std::wstring_view currentToken = arguments.substr(tokenStart, cursor - tokenStart);
				if (_wcsicmp(std::wstring(currentToken).c_str(), std::wstring(token).c_str()) == 0)
				{
					return true;
				}
			}
		}

		return false;
	}

	std::wstring AppendLaunchArgumentToken(std::wstring arguments, std::wstring_view token)
	{
		if (token.empty() || HasLaunchArgumentToken(arguments, token))
		{
			return arguments;
		}

		if (!arguments.empty() && !iswspace(arguments.back()))
		{
			arguments.push_back(L' ');
		}

		arguments.append(token);
		return arguments;
	}

	template <size_t N>
	void CopyTextToArray(std::array<char, N>& destination, std::string_view source)
	{
		strncpy_s(destination.data(), destination.size(), std::string(source).c_str(), _TRUNCATE);
	}

	std::filesystem::path ResolveExecutableDirectory()
	{
		wchar_t buffer[MAX_PATH] = {};
		const DWORD length = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
		if (length == 0 || length >= std::size(buffer))
		{
			return {};
		}

		return std::filesystem::path(buffer).parent_path();
	}

	std::filesystem::path FindLocaleFile(std::string_view localeCode, const std::filesystem::path& basePath)
	{
		const std::array<std::filesystem::path, 2> roots = {
			basePath,
			ResolveExecutableDirectory()
		};

		for (const std::filesystem::path& root : roots)
		{
			if (root.empty())
			{
				continue;
			}

			std::filesystem::path current = root;
			for (;;)
			{
				const std::filesystem::path candidate = current / "assets" / "locales" / (std::string(localeCode) + ".json");
				std::error_code errorCode;
				if (std::filesystem::exists(candidate, errorCode) && !errorCode)
				{
					return candidate;
				}

				const std::filesystem::path parent = current.parent_path();
				if (parent.empty() || parent == current)
				{
					break;
				}
				current = parent;
			}
		}

		return {};
	}

	int ResolvePageIndex(int selectedSidebarIndex)
	{
		if (selectedSidebarIndex == kSidebarModsIndex)
		{
			return kPageMods;
		}

		if (selectedSidebarIndex == kSidebarManagementIndex)
		{
			return kPageManagement;
		}

		if (selectedSidebarIndex == kSidebarSwitchIndex)
		{
			return kPageSwitch;
		}

		if (selectedSidebarIndex == kSidebarConfigIndex)
		{
			return kPageConfig;
		}

		return kPageLaunch;
	}

	const char* ResolveSidebarLabel(int selectedSidebarIndex)
	{
		switch (selectedSidebarIndex)
		{
		case 0: return "LAUNCH";
		case 1: return "MODS";
		case 2: return "MANAGEMENT";
		case 3: return "SWITCH";
		case 4: return "CONFIG";
		default: return "LAUNCH";
		}
	}

	const char* ResolveSidebarCode(int selectedSidebarIndex)
	{
		switch (selectedSidebarIndex)
		{
		case 0: return "M.01";
		case 1: return "M.02";
		case 2: return "M.03";
		case 3: return "M.04";
		case 4: return "M.05";
		default: return "M.01";
		}
	}

	bool WriteIntSetting(const char* section, const char* key, int value, const char* path)
	{
		char buffer[32] = {};
		sprintf_s(buffer, "%d", value);
		return WritePrivateProfileStringA(section, key, buffer, path) != FALSE;
	}

	bool WriteLongLongSetting(const char* section, const char* key, long long value, const char* path)
	{
		char buffer[64] = {};
		sprintf_s(buffer, "%lld", value);
		return WritePrivateProfileStringA(section, key, buffer, path) != FALSE;
	}

	std::string ReadIniString(const char* section, const char* key, const char* path)
	{
		char buffer[512] = {};
		GetPrivateProfileStringA(section, key, "", buffer, static_cast<DWORD>(std::size(buffer)), path);
		return buffer;
	}

	long long ReadLongLongSetting(const char* section, const char* key, long long defaultValue, const char* path)
	{
		const std::string text = ReadIniString(section, key, path);
		if (text.empty())
		{
			return defaultValue;
		}

		char* parseEnd = nullptr;
		const long long parsedValue = _strtoi64(text.c_str(), &parseEnd, 10);
		return (parseEnd != nullptr && *parseEnd == '\0') ? parsedValue : defaultValue;
	}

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

	SwitchChannelKind ResolveSwitchChannelKind(int index)
	{
		switch (index)
		{
		case 1:
			return SwitchChannelKind::BilibiliCn;
		case 2:
			return SwitchChannelKind::Global;
		case 3:
			return SwitchChannelKind::GooglePlay;
		case 0:
		default:
			return SwitchChannelKind::OfficialCn;
		}
	}

	float ResolveFontScale(HWND windowHandle)
	{
		const float dpiScale = ImGui_ImplWin32_GetDpiScaleForHwnd(windowHandle);
		float resolutionScale = 1.0f;
		MONITORINFO monitorInfo{};
		monitorInfo.cbSize = sizeof(monitorInfo);
		if (GetMonitorInfoW(MonitorFromWindow(windowHandle, MONITOR_DEFAULTTONEAREST), &monitorInfo))
		{
			const float monitorHeight = static_cast<float>(monitorInfo.rcMonitor.bottom - monitorInfo.rcMonitor.top);
			resolutionScale = std::sqrt((std::max)(1.0f, monitorHeight / 1440.0f));
		}

		return (std::clamp)((std::max)(dpiScale, resolutionScale), 1.0f, 1.35f);
	}

	void ComputeCenteredCropUv(const ImVec2& sourceSize, const ImVec2& targetSize, ImVec2* outUv0, ImVec2* outUv1)
	{
		if (outUv0 == nullptr || outUv1 == nullptr)
		{
			return;
		}

		*outUv0 = ImVec2(0.0f, 0.0f);
		*outUv1 = ImVec2(1.0f, 1.0f);
		if (sourceSize.x <= 0.0f || sourceSize.y <= 0.0f || targetSize.x <= 0.0f || targetSize.y <= 0.0f)
		{
			return;
		}

		const float sourceAspect = sourceSize.x / sourceSize.y;
		const float targetAspect = targetSize.x / targetSize.y;
		if (sourceAspect > targetAspect)
		{
			const float visibleWidth = targetAspect / sourceAspect;
			const float inset = (1.0f - visibleWidth) * 0.5f;
			outUv0->x = inset;
			outUv1->x = 1.0f - inset;
		}
		else if (sourceAspect < targetAspect)
		{
			const float visibleHeight = sourceAspect / targetAspect;
			const float inset = (1.0f - visibleHeight) * 0.5f;
			outUv0->y = inset;
			outUv1->y = 1.0f - inset;
		}
	}
}

bool ImGuiLayer::Initialize(HWND windowHandle, ID3D11Device* device, ID3D11DeviceContext* deviceContext)
{
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	m_windowHandle = windowHandle;
	m_device = device;
	m_launchDockBuilt = false;
	m_modsDockBuilt = false;
	m_managementDockBuilt = false;
	m_switchDockBuilt = false;
	m_configDockBuilt = false;
	m_activePageIndex = kPageLaunch;
	m_launchReleasePayloadTask = {};
	m_launchReleaseEntries.clear();
	m_launchReleaseError.clear();
	m_launchReleaseLoading = false;
	m_launchReleaseRequested = false;

	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
	io.ConfigWindowsMoveFromTitleBarOnly = true;
	io.ConfigDpiScaleFonts = false;
	io.IniFilename = nullptr;
	ApplyFontScale(ResolveFontScale(windowHandle));

	if (!ImGui_ImplWin32_Init(windowHandle))
	{
		ImGui::DestroyContext();
		return false;
	}

	if (!ImGui_ImplDX11_Init(device, deviceContext))
	{
		ImGui_ImplWin32_Shutdown();
		ImGui::DestroyContext();
		return false;
	}

	ImGui::StyleColorsDark();
	ImGuiStyle& style = ImGui::GetStyle();
	style.FontScaleDpi = 1.0f;
	style.WindowRounding = 0.0f;
	style.ChildRounding = 0.0f;
	style.FrameRounding = 0.0f;
	style.PopupRounding = 0.0f;
	style.ScrollbarRounding = 0.0f;
	style.GrabRounding = 0.0f;
	style.TabRounding = 0.0f;
	style.WindowBorderSize = 1.0f;
	style.ChildBorderSize = 1.0f;
	style.FrameBorderSize = 0.0f;
	style.Colors[ImGuiCol_WindowBg] = kMainBackground;
	style.Colors[ImGuiCol_ChildBg] = kWorkspaceBackground;
	style.Colors[ImGuiCol_Border] = kDividerColor;
	style.Colors[ImGuiCol_TitleBg] = kMainBackground;
	style.Colors[ImGuiCol_TitleBgActive] = kMainBackground;
	style.Colors[ImGuiCol_DockingEmptyBg] = kWorkspaceBackground;
	style.Colors[ImGuiCol_Separator] = kDividerColor;
	style.Colors[ImGuiCol_SeparatorHovered] = WithAlpha(kAccentOrange, 0.42f);
	style.Colors[ImGuiCol_SeparatorActive] = kAccentOrange;
	style.Colors[ImGuiCol_Tab] = kPanelBackground;
	style.Colors[ImGuiCol_TabHovered] = kHoverGray;
	style.Colors[ImGuiCol_TabActive] = kHoverGray;
	style.Colors[ImGuiCol_TabUnfocused] = kPanelBackground;
	style.Colors[ImGuiCol_TabUnfocusedActive] = kPanelBackground;
	style.Colors[ImGuiCol_Button] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
	style.Colors[ImGuiCol_ButtonHovered] = kHoverGray;
	style.Colors[ImGuiCol_ButtonActive] = kHoverGray;
	style.Colors[ImGuiCol_ResizeGrip] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
	style.Colors[ImGuiCol_ResizeGripHovered] = WithAlpha(kAccentOrange, 0.32f);
	style.Colors[ImGuiCol_ResizeGripActive] = WithAlpha(kAccentOrange, 0.62f);
	style.Colors[ImGuiCol_DockingPreview] = WithAlpha(kAccentOrange, 0.28f);

	if (!LoadFonts())
	{
		Shutdown();
		return false;
	}

	std::error_code errorCode;
	m_basePath = std::filesystem::current_path(errorCode);
	if (errorCode)
	{
		m_basePath.clear();
	}
	const std::filesystem::path effectiveBasePath = m_basePath.empty() ? std::filesystem::path(".") : m_basePath;
	m_imguiIniPath = (effectiveBasePath / "endlauncher-layout.ini").string();
	m_configIniPath = (effectiveBasePath / "endlauncher-config.ini").string();

	m_hasSavedLayout = std::filesystem::exists(m_imguiIniPath, errorCode);
	m_modsService = std::make_unique<ModsService>(effectiveBasePath / "mods-cache");
	m_switchService = std::make_unique<SwitchService>(effectiveBasePath);
	if (m_hasSavedLayout)
	{
		ImGui::LoadIniSettingsFromDisk(m_imguiIniPath.c_str());
	}

	return LoadConfigState();
}

void ImGuiLayer::Shutdown()
{
	if (ImGui::GetCurrentContext() == nullptr)
	{
		return;
	}

	SaveLayoutState();
	SaveSwitchState(m_switchState);
	ReleaseModsPreviewTextures();
	m_switchService.reset();
	m_modsService.reset();
	ImGui_ImplDX11_Shutdown();
	ImGui_ImplWin32_Shutdown();
	ImGui::DestroyContext();
	m_windowHandle = nullptr;
	m_device = nullptr;
}

bool ImGuiLayer::LoadFonts()
{
	ImGuiIO& io = ImGui::GetIO();
	const float fontAtlasScale = ImGuiLayer::UiScaleMultiplier;
	std::error_code errorCode;
	const std::filesystem::path basePath = std::filesystem::current_path(errorCode);
	const std::filesystem::path fontRoot = errorCode ? std::filesystem::path("assets/fonts") : (basePath / "assets" / "fonts");

	auto loadFontAtPath = [&](const std::filesystem::path& path, float size, const ImFontConfig* config = nullptr, const ImWchar* glyphRanges = nullptr) -> ImFont*
	{
		std::error_code existsError;
		if (!std::filesystem::exists(path, existsError))
		{
			return nullptr;
		}

		const std::string pathString = path.string();
		return io.Fonts->AddFontFromFileTTF(pathString.c_str(), size, config, glyphRanges);
	};

	auto loadProjectFont = [&](const std::filesystem::path& path, float size, const ImFontConfig* config = nullptr, const ImWchar* glyphRanges = nullptr) -> ImFont*
	{
		return loadFontAtPath(path, size, config, glyphRanges);
	};

	auto loadFirstExisting = [&](const std::array<const char*, 6>& candidates, float size, const ImFontConfig* config = nullptr, const ImWchar* glyphRanges = nullptr) -> ImFont*
	{
		for (const char* candidate : candidates)
		{
			if (candidate == nullptr)
			{
				continue;
			}

			if (ImFont* font = loadFontAtPath(candidate, size, config, glyphRanges))
			{
				return font;
			}
		}

		return nullptr;
	};

	ImFontConfig orbitronConfig{};
	orbitronConfig.OversampleH = 3;
	orbitronConfig.OversampleV = 2;
	orbitronConfig.RasterizerMultiply = 1.18f;

	ImFontConfig monoConfig{};
	monoConfig.PixelSnapH = true;
	monoConfig.OversampleH = 2;
	monoConfig.OversampleV = 1;
	monoConfig.RasterizerMultiply = 1.10f;

	ImFontConfig fallbackConfig{};
	fallbackConfig.MergeMode = true;
	fallbackConfig.PixelSnapH = true;
	fallbackConfig.OversampleH = 1;
	fallbackConfig.OversampleV = 1;
	fallbackConfig.RasterizerMultiply = 1.0f;
	const ImWchar* chineseGlyphRanges = io.Fonts->GetGlyphRangesChineseSimplifiedCommon();

	auto mergeChineseFallback = [&](ImFont* targetFont, float size) -> bool
	{
		if (targetFont == nullptr)
		{
			return false;
		}

		ImFontConfig targetFallbackConfig = fallbackConfig;
		targetFallbackConfig.DstFont = targetFont;

		if (loadProjectFont(fontRoot / "NotoSansSC-Regular.otf", size * fontAtlasScale, &targetFallbackConfig, chineseGlyphRanges) != nullptr)
		{
			return true;
		}

		if (loadProjectFont(fontRoot / "SourceHanSansSC-Regular.otf", size * fontAtlasScale, &targetFallbackConfig, chineseGlyphRanges) != nullptr)
		{
			return true;
		}

		return loadFirstExisting({
			"C:\\Windows\\Fonts\\msyh.ttc",
			"C:\\Windows\\Fonts\\msyh.ttf",
			"C:\\Windows\\Fonts\\Deng.ttf",
			"C:\\Windows\\Fonts\\simhei.ttf",
			"C:\\Windows\\Fonts\\simsun.ttc",
			nullptr
		}, size * fontAtlasScale, &targetFallbackConfig, chineseGlyphRanges) != nullptr;
	};

	m_fonts.branding = loadProjectFont(fontRoot / "Orbitron-wght.ttf", kBrandingFontSize * fontAtlasScale, &orbitronConfig);
	if (m_fonts.branding == nullptr)
	{
		m_fonts.branding = loadFirstExisting({
		"C:\\Windows\\Fonts\\bahnschrift.ttf",
		"C:\\Windows\\Fonts\\segoeuib.ttf",
		"C:\\Windows\\Fonts\\arialbd.ttf",
		nullptr,
		nullptr
		}, kBrandingFontSize * fontAtlasScale);
	}

	m_fonts.telemetry = loadProjectFont(fontRoot / "JetBrainsMono-wght.ttf", kTelemetryFontSize * fontAtlasScale, &monoConfig);
	if (m_fonts.telemetry == nullptr)
	{
		m_fonts.telemetry = loadFirstExisting({
		"C:\\Windows\\Fonts\\consola.ttf",
		"C:\\Windows\\Fonts\\segoeui.ttf",
		"C:\\Windows\\Fonts\\arial.ttf",
		nullptr,
		nullptr,
		nullptr
		}, kTelemetryFontSize * fontAtlasScale);
	}

	m_fonts.revision = loadProjectFont(fontRoot / "JetBrainsMono-wght.ttf", kRevisionFontSize * fontAtlasScale, &monoConfig);
	if (m_fonts.revision == nullptr)
	{
		m_fonts.revision = loadFirstExisting({
		"C:\\Windows\\Fonts\\consola.ttf",
		"C:\\Windows\\Fonts\\segoeui.ttf",
		"C:\\Windows\\Fonts\\arial.ttf",
		nullptr,
		nullptr,
		nullptr
		}, kRevisionFontSize * fontAtlasScale);
	}

		if (m_fonts.branding == nullptr)
		{
			ImFontConfig brandingFallbackConfig{};
			brandingFallbackConfig.SizePixels = kBrandingFontSize * fontAtlasScale;
			m_fonts.branding = io.Fonts->AddFontDefault(&brandingFallbackConfig);
		}
		if (m_fonts.telemetry == nullptr)
		{
			ImFontConfig telemetryFallbackConfig{};
			telemetryFallbackConfig.SizePixels = kTelemetryFontSize * fontAtlasScale;
			m_fonts.telemetry = io.Fonts->AddFontDefault(&telemetryFallbackConfig);
		}
		if (m_fonts.revision == nullptr)
		{
			m_fonts.revision = m_fonts.telemetry;
		}

		mergeChineseFallback(m_fonts.branding, kBrandingFontSize);
		mergeChineseFallback(m_fonts.telemetry, kTelemetryFontSize);
		if (m_fonts.revision != m_fonts.telemetry)
		{
			mergeChineseFallback(m_fonts.revision, kRevisionFontSize);
		}

	io.FontDefault = m_fonts.telemetry;
	io.FontGlobalScale = 1.0f / fontAtlasScale;
	return m_fonts.branding != nullptr && m_fonts.telemetry != nullptr && m_fonts.revision != nullptr;
}

bool ImGuiLayer::LoadConfigState()
{
	ConfigState loadedState;
	SetConfigLocale(loadedState, "en");
	if (!m_configIniPath.empty())
	{
		GetPrivateProfileStringA("config", "game_path", loadedState.gamePathBuffer.data(), loadedState.gamePathBuffer.data(), static_cast<DWORD>(loadedState.gamePathBuffer.size()), m_configIniPath.c_str());
		GetPrivateProfileStringA("config", "launch_args", loadedState.launchArgsBuffer.data(), loadedState.launchArgsBuffer.data(), static_cast<DWORD>(loadedState.launchArgsBuffer.size()), m_configIniPath.c_str());
		char localeCodeBuffer[32] = {};
		GetPrivateProfileStringA("config", "locale", loadedState.localeCode.data(), localeCodeBuffer, static_cast<DWORD>(std::size(localeCodeBuffer)), m_configIniPath.c_str());
		if (localeCodeBuffer[0] != '\0')
		{
			SetConfigLocale(loadedState, localeCodeBuffer);
		}
		loadedState.forceDx11Mode = GetPrivateProfileIntA("config", "force_dx11", loadedState.forceDx11Mode ? 1 : 0, m_configIniPath.c_str()) != 0;
		loadedState.autoStartOnBoot = GetPrivateProfileIntA("config", "auto_start", loadedState.autoStartOnBoot ? 1 : 0, m_configIniPath.c_str()) != 0;
		loadedState.closeBehavior = GetPrivateProfileIntA("config", "close_behavior", static_cast<int>(loadedState.closeBehavior), m_configIniPath.c_str()) == static_cast<int>(ConfigState::CloseBehavior::CloseLauncher)
			? ConfigState::CloseBehavior::CloseLauncher
			: ConfigState::CloseBehavior::MinimizeToTray;
		loadedState.bandwidthLimitEnabled = GetPrivateProfileIntA("config", "bandwidth_enabled", loadedState.bandwidthLimitEnabled ? 1 : 0, m_configIniPath.c_str()) != 0;
		loadedState.bandwidthLimitMbps = GetPrivateProfileIntA("config", "bandwidth_mbps", loadedState.bandwidthLimitMbps, m_configIniPath.c_str());

		m_switchState.profiles.clear();
		const int profileCount = GetPrivateProfileIntA("switch", "profile_count", 0, m_configIniPath.c_str());
		for (int index = 0; index < profileCount; ++index)
		{
			char keyBuffer[64] = {};
			sprintf_s(keyBuffer, "profile_%d_id", index);
			const std::string profileId = ReadIniString("switch", keyBuffer, m_configIniPath.c_str());
			if (profileId.empty())
			{
				continue;
			}

			sprintf_s(keyBuffer, "profile_%d_name", index);
			std::string profileName = ReadIniString("switch", keyBuffer, m_configIniPath.c_str());
			if (profileName.empty())
			{
				profileName = profileId;
			}

			sprintf_s(keyBuffer, "profile_%d_last_capture", index);
			m_switchState.profiles.push_back({ profileId, profileName, ReadLongLongSetting("switch", keyBuffer, 0, m_configIniPath.c_str()) });
		}
		EnsureDefaultSwitchProfiles();

		m_switchState.activeChannelIndex = GetPrivateProfileIntA("switch", "active_channel", m_switchState.activeChannelIndex, m_configIniPath.c_str());
		m_switchState.activeProfileIndex = ClampSwitchProfileIndex(GetPrivateProfileIntA("switch", "active_profile", m_switchState.activeProfileIndex, m_configIniPath.c_str()));
		m_switchState.selectedChannelIndex = m_switchState.activeChannelIndex;
		m_switchState.selectedProfileIndex = m_switchState.activeProfileIndex;
		m_switchState.autoLogin = GetPrivateProfileIntA("switch", "auto_login", m_switchState.autoLogin ? 1 : 0, m_configIniPath.c_str()) != 0;
		m_switchState.rememberToken = GetPrivateProfileIntA("switch", "remember_token", m_switchState.rememberToken ? 1 : 0, m_configIniPath.c_str()) != 0;
		m_switchState.revision = GetPrivateProfileIntA("switch", "revision", m_switchState.revision, m_configIniPath.c_str());
	}

	EnsureDefaultSwitchProfiles();
	m_switchState.activeProfileIndex = ClampSwitchProfileIndex(m_switchState.activeProfileIndex);
	m_switchState.selectedProfileIndex = ClampSwitchProfileIndex(m_switchState.selectedProfileIndex);

	m_configState = loadedState;
	m_appliedConfigState = loadedState;
	LoadLocalePack(m_configState.localeCode.data());
	return true;
}

bool ImGuiLayer::LoadLocalePack(const char* localeCode)
{
	m_localeEntries.clear();
	m_activeLocaleCode = (localeCode != nullptr && localeCode[0] != '\0') ? localeCode : "en";
	if (_stricmp(m_activeLocaleCode.c_str(), "en") == 0)
	{
		return true;
	}

	const std::filesystem::path localePath = FindLocaleFile(m_activeLocaleCode, m_basePath.empty() ? std::filesystem::current_path() : m_basePath);
	if (localePath.empty())
	{
		m_activeLocaleCode = "en";
		return false;
	}
	std::ifstream localeStream(localePath, std::ios::binary);
	if (!localeStream.is_open())
	{
		m_activeLocaleCode = "en";
		return false;
	}

	json localePayload = json::parse(localeStream, nullptr, false);
	if (!localePayload.is_object())
	{
		m_activeLocaleCode = "en";
		return false;
	}

	const json& stringsNode = localePayload.contains("strings") ? localePayload["strings"] : localePayload;
	if (!stringsNode.is_object())
	{
		m_activeLocaleCode = "en";
		return false;
	}

	for (auto it = stringsNode.begin(); it != stringsNode.end(); ++it)
	{
		if (it.value().is_string())
		{
			m_localeEntries[it.key()] = it.value().get<std::string>();
		}
	}

	return true;
}

bool ImGuiLayer::SaveConfigState(const ConfigState& state) const
{
	if (m_configIniPath.empty())
	{
		return false;
	}

	bool success = true;
	success = WritePrivateProfileStringA("config", "game_path", state.gamePathBuffer.data(), m_configIniPath.c_str()) != FALSE && success;
	success = WritePrivateProfileStringA("config", "launch_args", state.launchArgsBuffer.data(), m_configIniPath.c_str()) != FALSE && success;
	success = WritePrivateProfileStringA("config", "locale", state.localeCode.data(), m_configIniPath.c_str()) != FALSE && success;
	success = WritePrivateProfileStringA("config", "force_dx11", state.forceDx11Mode ? "1" : "0", m_configIniPath.c_str()) != FALSE && success;
	success = WritePrivateProfileStringA("config", "auto_start", state.autoStartOnBoot ? "1" : "0", m_configIniPath.c_str()) != FALSE && success;
	success = WriteIntSetting("config", "close_behavior", static_cast<int>(state.closeBehavior), m_configIniPath.c_str()) && success;
	success = WritePrivateProfileStringA("config", "bandwidth_enabled", state.bandwidthLimitEnabled ? "1" : "0", m_configIniPath.c_str()) != FALSE && success;
	success = WriteIntSetting("config", "bandwidth_mbps", state.bandwidthLimitMbps, m_configIniPath.c_str()) && success;
	return success;
}

void ImGuiLayer::SetConfigLocale(ConfigState& state, const char* localeCode)
{
	const char* effectiveLocaleCode = (localeCode != nullptr && localeCode[0] != '\0') ? localeCode : "en";
	CopyTextToArray(state.localeCode, effectiveLocaleCode);
	LoadLocalePack(state.localeCode.data());
}

const char* ImGuiLayer::GetLocalizedText(const char* key, const char* fallback) const
{
	if (key != nullptr)
	{
		if (const auto it = m_localeEntries.find(key); it != m_localeEntries.end() && !it->second.empty())
		{
			return it->second.c_str();
		}
	}

	return fallback != nullptr ? fallback : "";
}

const char* ImGuiLayer::GetActiveLocaleCode() const
{
	return m_activeLocaleCode.c_str();
}

bool ImGuiLayer::SaveSwitchState(const SwitchState& state) const
{
	if (m_configIniPath.empty())
	{
		return false;
	}

	bool success = true;
	success = WriteIntSetting("switch", "active_channel", state.activeChannelIndex, m_configIniPath.c_str()) && success;
	success = WriteIntSetting("switch", "active_profile", state.activeProfileIndex, m_configIniPath.c_str()) && success;
	success = WriteIntSetting("switch", "profile_count", static_cast<int>(state.profiles.size()), m_configIniPath.c_str()) && success;
	success = WritePrivateProfileStringA("switch", "auto_login", state.autoLogin ? "1" : "0", m_configIniPath.c_str()) != FALSE && success;
	success = WritePrivateProfileStringA("switch", "remember_token", state.rememberToken ? "1" : "0", m_configIniPath.c_str()) != FALSE && success;
	success = WriteIntSetting("switch", "revision", state.revision, m_configIniPath.c_str()) && success;
	for (size_t index = 0; index < state.profiles.size(); ++index)
	{
		char keyBuffer[64] = {};
		sprintf_s(keyBuffer, "profile_%zu_id", index);
		success = WritePrivateProfileStringA("switch", keyBuffer, state.profiles[index].id.c_str(), m_configIniPath.c_str()) != FALSE && success;
		sprintf_s(keyBuffer, "profile_%zu_name", index);
		success = WritePrivateProfileStringA("switch", keyBuffer, state.profiles[index].name.c_str(), m_configIniPath.c_str()) != FALSE && success;
		sprintf_s(keyBuffer, "profile_%zu_last_capture", index);
		success = WriteLongLongSetting("switch", keyBuffer, state.profiles[index].lastCapturedUnix, m_configIniPath.c_str()) && success;
	}
	return success;
}

void ImGuiLayer::SaveLayoutState()
{
	if (!m_imguiIniPath.empty())
	{
		ImGui::SaveIniSettingsToDisk(m_imguiIniPath.c_str());
	}
}

void ImGuiLayer::BuildDefaultDockLayout(int pageIndex, ImGuiID dockspaceId, const ImVec2& dockspaceSize)
{
	if (dockspaceId == 0)
	{
		return;
	}

	if (DockNodeHasLayout(ImGui::DockBuilderGetNode(dockspaceId)))
	{
		return;
	}

	ImGui::DockBuilderRemoveNode(dockspaceId);
	ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace | ImGuiDockNodeFlags_NoWindowMenuButton | ImGuiDockNodeFlags_AutoHideTabBar);
	ImGui::DockBuilderSetNodeSize(dockspaceId, dockspaceSize);

	switch (pageIndex)
	{
	case kPageLaunch:
	{
		ImGuiID leftNode = dockspaceId;
		ImGuiID rightNode = 0;
		ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Right, 0.34f, &rightNode, &leftNode);
		ImGuiID startNode = 0;
		ImGui::DockBuilderSplitNode(rightNode, ImGuiDir_Down, 0.56f, &startNode, &rightNode);
		ImGui::DockBuilderDockWindow("Silent Verdict###operation_silent_verdict", leftNode);
		ImGui::DockBuilderDockWindow("Operations", rightNode);
		ImGui::DockBuilderDockWindow("Start Game", startNode);
		break;
	}
	case kPageMods:
	{
		ImGuiID leftNode = dockspaceId;
		ImGuiID rightNode = 0;
		ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Right, 0.35f, &rightNode, &leftNode);
		ImGuiID integrityNode = 0;
		ImGui::DockBuilderSplitNode(rightNode, ImGuiDir_Down, 0.42f, &integrityNode, &rightNode);
		ImGui::DockBuilderDockWindow("Community Workshop Grid###mods_workshop_grid", leftNode);
		ImGui::DockBuilderDockWindow("Modkit // System Status###mods_system_status", rightNode);
		ImGui::DockBuilderDockWindow("Integrity Checklist###mods_integrity_checklist", integrityNode);
		break;
	}
	case kPageManagement:
	{
		ImGui::DockBuilderDockWindow("Installed Modules###management_installed_modules", dockspaceId);
		break;
	}
	case kPageSwitch:
	{
		ImGuiID topNode = dockspaceId;
		ImGuiID bottomNode = 0;
		ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Down, 0.38f, &bottomNode, &topNode);
		ImGuiID currentLoadoutNode = topNode;
		ImGuiID channelsNode = 0;
		ImGui::DockBuilderSplitNode(topNode, ImGuiDir_Down, 0.56f, &channelsNode, &currentLoadoutNode);
		ImGuiID operatorNode = bottomNode;
		ImGuiID rightNode = 0;
		ImGui::DockBuilderSplitNode(bottomNode, ImGuiDir_Right, 0.34f, &rightNode, &operatorNode);
		ImGuiID switchLogNode = 0;
		ImGuiID sessionNode = rightNode;
		ImGui::DockBuilderSplitNode(rightNode, ImGuiDir_Down, 0.46f, &switchLogNode, &sessionNode);
		ImGui::DockBuilderDockWindow("Current Loadout###switch_current_loadout", currentLoadoutNode);
		ImGui::DockBuilderDockWindow("Distribution Channel // Select###switch_distribution_channels", channelsNode);
		ImGui::DockBuilderDockWindow("Operator Roster // Quick Switch###switch_operator_roster", operatorNode);
		ImGui::DockBuilderDockWindow("Session Controls###switch_session_controls", sessionNode);
		ImGui::DockBuilderDockWindow("Switch Log // Recent###switch_recent_log", switchLogNode);
		break;
	}
	case kPageConfig:
	{
		ImGuiID leftNode = dockspaceId;
		ImGuiID rightNode = 0;
		ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Right, 0.34f, &rightNode, &leftNode);
		ImGuiID networkNode = 0;
		ImGuiID flagsNode = 0;
		ImGuiID closeNode = 0;
		ImGui::DockBuilderSplitNode(leftNode, ImGuiDir_Down, 0.28f, &networkNode, &leftNode);
		ImGui::DockBuilderSplitNode(leftNode, ImGuiDir_Down, 0.33f, &flagsNode, &leftNode);
		ImGui::DockBuilderSplitNode(leftNode, ImGuiDir_Down, 0.52f, &closeNode, &leftNode);
		ImGuiID aboutNode = 0;
		ImGui::DockBuilderSplitNode(rightNode, ImGuiDir_Down, 0.44f, &aboutNode, &rightNode);
		ImGui::DockBuilderDockWindow("Executable Runtime###config_runtime_exec", leftNode);
		ImGui::DockBuilderDockWindow("Close Behavior###config_close_behavior", closeNode);
		ImGui::DockBuilderDockWindow("Runtime Flags###config_runtime_flags", flagsNode);
		ImGui::DockBuilderDockWindow("Network // Bandwidth###config_network_bandwidth", networkNode);
		ImGui::DockBuilderDockWindow("Version History & Legal###config_version_legal", rightNode);
		ImGui::DockBuilderDockWindow("About // System###config_about_system", aboutNode);
		break;
	}
	default:
		break;
	}

	ImGui::DockBuilderFinish(dockspaceId);
}

void ImGuiLayer::BeginFrame()
{
	if (m_modsService)
	{
		m_modsService->Poll();
	}

	EnsureLaunchReleaseFeed();
	PollLaunchReleaseFeed();
	PollSwitchService();

	ImGui_ImplDX11_NewFrame();
	ImGui_ImplWin32_NewFrame();
	ImGuiIO& io = ImGui::GetIO();
	if (ImGuiLayer::UiScaleMultiplier != 1.0f)
	{
		io.DisplaySize.x /= ImGuiLayer::UiScaleMultiplier;
		io.DisplaySize.y /= ImGuiLayer::UiScaleMultiplier;
		io.DisplayFramebufferScale = ImVec2(ImGuiLayer::UiScaleMultiplier, ImGuiLayer::UiScaleMultiplier);
	}
	else
	{
		io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
	}
	UpdatePageTransition(ImGui::GetIO().DeltaTime);
	ImGui::NewFrame();
}

void ImGuiLayer::PollSwitchService()
{
	if (!m_switchService)
	{
		return;
	}

	m_switchService->Poll();
	std::optional<SwitchOperationResult> result = m_switchService->TakeCompletedResult();
	if (!result.has_value())
	{
		return;
	}

	bool switchStateChanged = false;

	if (result->succeeded && result->updateActiveSelection)
	{
		m_switchState.activeChannelIndex = result->targetChannelIndex;
		m_switchState.selectedChannelIndex = result->targetChannelIndex;
		m_switchState.activeProfileIndex = result->targetProfileIndex;
		m_switchState.selectedProfileIndex = result->targetProfileIndex;
		m_switchState.revision = (std::max)(1, m_switchState.revision + ((result->channelChanged || result->accountChanged) ? 1 : 0));
		switchStateChanged = true;
	}

	if (result->capturedAtUnix > 0)
	{
		for (const std::string& profileId : result->capturedProfileCodes)
		{
			MarkSwitchProfileCaptured(profileId, result->capturedAtUnix);
			switchStateChanged = true;
		}
	}

	if (switchStateChanged)
	{
		SaveSwitchState(m_switchState);
	}

	for (const std::string& entry : result->logEntries)
	{
		PushSwitchLogEntry(entry);
	}
}

void ImGuiLayer::EnsureLaunchReleaseFeed()
{
	if (m_launchReleaseRequested || m_launchReleaseLoading)
	{
		return;
	}

	m_launchReleaseRequested = true;
	m_launchReleaseLoading = true;
	m_launchReleaseError.clear();
	m_launchReleasePayloadTask = std::async(std::launch::async, []()
	{
		return ReadUrlText(kGithubReleaseFeedUrl, kGithubJsonAcceptHeader);
	});
}

void ImGuiLayer::PollLaunchReleaseFeed()
{
	if (!m_launchReleaseLoading || !m_launchReleasePayloadTask.valid())
	{
		return;
	}

	if (m_launchReleasePayloadTask.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
	{
		return;
	}

	try
	{
		const json payload = json::parse(m_launchReleasePayloadTask.get());
		if (!payload.is_array())
		{
			throw std::runtime_error("GitHub releases API returned an unexpected payload.");
		}

		std::vector<LaunchReleaseEntry> entries;
		entries.reserve(3);
		for (const json& releaseNode : payload)
		{
			if (!releaseNode.is_object() || releaseNode.value("draft", false))
			{
				continue;
			}

			LaunchReleaseEntry entry;
			entry.version = releaseNode.value("tag_name", std::string());
			entry.title = releaseNode.value("name", std::string());
			if (entry.title.empty())
			{
				entry.title = entry.version.empty() ? std::string("Untitled release") : entry.version;
			}

			if (entry.version.empty())
			{
				entry.version = releaseNode.value("prerelease", false) ? std::string("preview") : std::string("release");
			}

			entry.notes = BuildReleaseExcerpt(releaseNode.value("body", std::string()));
			entry.publishedLabel = BuildReleaseDateLabel(releaseNode.value("published_at", std::string()));
			entry.releaseUrl = releaseNode.value("html_url", std::string(kGithubReleasePageUrl));
			entries.push_back(std::move(entry));

			if (entries.size() >= 3)
			{
				break;
			}
		}

		m_launchReleaseEntries = std::move(entries);
		m_launchReleaseError.clear();
	}
	catch (const std::exception& exception)
	{
		m_launchReleaseEntries.clear();
		m_launchReleaseError = exception.what();
	}

	m_launchReleaseLoading = false;
}

bool ImGuiLayer::BeginSwitchApplyOperation(bool launchAfterApply)
{
	if (!m_switchService || m_switchService->IsBusy())
	{
		PushSwitchLogEntry("switch busy // wait for current operation to finish");
		return false;
	}

	const std::filesystem::path executablePath = Utf8ToWide(m_configState.gamePathBuffer.data());
	std::error_code errorCode;
	if (executablePath.empty() || !std::filesystem::exists(executablePath, errorCode))
	{
		PushSwitchLogEntry("switch blocked // verify target executable path");
		if (launchAfterApply)
		{
			RequestSidebarSelection(kSidebarConfigIndex);
		}
		return false;
	}

	SwitchApplyRequest request;
	request.gameExecutablePath = executablePath;
	request.activeChannel = ResolveSwitchChannelKind(m_switchState.activeChannelIndex);
	request.targetChannel = ResolveSwitchChannelKind(m_switchState.selectedChannelIndex);
	request.targetChannelIndex = m_switchState.selectedChannelIndex;
	request.targetProfileIndex = m_switchState.selectedProfileIndex;
	request.activeProfileCode = GetSwitchProfileSlotCode(m_switchState.activeProfileIndex);
	request.targetProfileCode = GetSwitchProfileSlotCode(m_switchState.selectedProfileIndex);
	request.launchArguments = Utf8ToWide(m_configState.launchArgsBuffer.data());
	if (launchAfterApply && !m_launchWithModLoader && m_configState.forceDx11Mode)
	{
		request.launchArguments = AppendLaunchArgumentToken(std::move(request.launchArguments), L"-force-d3d11");
	}
	if (launchAfterApply && m_launchWithModLoader)
	{
		const ModsCatalogSnapshot modsSnapshot = m_modsService ? m_modsService->GetSnapshot() : ModsCatalogSnapshot{};
		if (modsSnapshot.modLoaderInstallPath.empty())
		{
			PushSwitchLogEntry("launch blocked // configure the EFMI target in MODS before using XXMI");
			RequestSidebarSelection(kSidebarModsIndex);
			return false;
		}

		if (!modsSnapshot.modLoaderInstalled)
		{
			PushSwitchLogEntry("launch blocked // install the EFMI loader in MODS before using XXMI");
			RequestSidebarSelection(kSidebarModsIndex);
			return false;
		}

		const std::filesystem::path xxmiLauncherExecutablePath = modsSnapshot.xxmiLauncherExecutablePath;
		if (xxmiLauncherExecutablePath.empty())
		{
			PushSwitchLogEntry("launch blocked // XXMI Launcher is missing from workspace cache");
			RequestSidebarSelection(kSidebarModsIndex);
			return false;
		}

		request.xxmiLauncherExecutablePath = xxmiLauncherExecutablePath;
		request.modLoaderInstallPath = modsSnapshot.modLoaderInstallPath;
	}
	request.launchAfterApply = launchAfterApply;

	if (!m_switchService->QueueApply(std::move(request)))
	{
		PushSwitchLogEntry("switch queue rejected // service busy");
		return false;
	}

	PushSwitchLogEntry(launchAfterApply
		? (m_launchWithModLoader ? "switch queued // launch requested // XXMI mod loader" : "switch queued // launch requested")
		: "switch queued // applying selection");
	return true;
}

bool ImGuiLayer::BeginSwitchCaptureOperation()
{
	if (!m_switchService || m_switchService->IsBusy())
	{
		PushSwitchLogEntry("account capture blocked // service busy");
		return false;
	}

	const std::string profileCode = GetSwitchProfileSlotCode(m_switchState.selectedProfileIndex);
	if (profileCode.empty() || profileCode == "NU")
	{
		PushSwitchLogEntry("account capture blocked // select a non-null operator slot");
		return false;
	}

	SwitchCaptureRequest request;
	request.channel = ResolveSwitchChannelKind(m_switchState.activeChannelIndex);
	request.profileCode = profileCode;
	if (!m_switchService->QueueCaptureCurrentAccount(std::move(request)))
	{
		PushSwitchLogEntry("account capture blocked // queue rejected");
		return false;
	}

	PushSwitchLogEntry("account capture queued // " + profileCode);
	return true;
}

void ImGuiLayer::RequestSidebarSelection(int index)
{
	const int clampedIndex = (std::clamp)(index, 0, kSidebarConfigIndex);
	if (clampedIndex == m_targetSidebarIndex)
	{
		return;
	}

	m_targetSidebarIndex = clampedIndex;
	if (m_selectedSidebarIndex == m_targetSidebarIndex)
	{
		m_pageTransitionProgress = 1.0f;
		return;
	}

	m_pageTransitionProgress = 0.0f;
}

void ImGuiLayer::UpdatePageTransition(float deltaTime)
{
	const float targetHighlightIndex = static_cast<float>(m_targetSidebarIndex);
	const float highlightBlend = ClampUnit(deltaTime * kSidebarHighlightLerpSpeed);
	m_sidebarHighlightIndex = ImLerp(m_sidebarHighlightIndex, targetHighlightIndex, highlightBlend);
	if (std::fabs(m_sidebarHighlightIndex - targetHighlightIndex) < 0.001f)
	{
		m_sidebarHighlightIndex = targetHighlightIndex;
	}

	if (m_pageTransitionProgress >= 1.0f)
	{
		if (m_selectedSidebarIndex != m_targetSidebarIndex)
		{
			m_selectedSidebarIndex = m_targetSidebarIndex;
		}
		return;
	}

	m_pageTransitionProgress = (std::min)(1.0f, m_pageTransitionProgress + (deltaTime / kPageTransitionDurationSeconds));
	if (m_pageTransitionProgress >= 0.5f && m_selectedSidebarIndex != m_targetSidebarIndex)
	{
		m_selectedSidebarIndex = m_targetSidebarIndex;
	}
}

float ImGuiLayer::GetWorkspaceTransitionOverlayAlpha() const
{
	if (m_pageTransitionProgress >= 1.0f)
	{
		return 0.0f;
	}

	if (m_pageTransitionProgress < 0.5f)
	{
		return EaseInOutCubic(m_pageTransitionProgress / 0.5f);
	}

	return 1.0f - EaseInOutCubic((m_pageTransitionProgress - 0.5f) / 0.5f);
}

void ImGuiLayer::EndFrame()
{
	ImGui::Render();
}

void ImGuiLayer::Render()
{
	m_activePageIndex = ResolvePageIndex(m_selectedSidebarIndex);
	ImGuiViewport* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(viewport->Pos);
	ImGui::SetNextWindowSize(viewport->Size);
	ImGui::SetNextWindowViewport(viewport->ID);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kMainBackground);

	constexpr ImGuiWindowFlags rootFlags = ImGuiWindowFlags_NoTitleBar
		| ImGuiWindowFlags_NoResize
		| ImGuiWindowFlags_NoMove
		| ImGuiWindowFlags_NoCollapse
		| ImGuiWindowFlags_NoSavedSettings
		| ImGuiWindowFlags_NoDocking
		| ImGuiWindowFlags_NoBringToFrontOnFocus
		| ImGuiWindowFlags_NoScrollbar
		| ImGuiWindowFlags_NoScrollWithMouse;

	if (ImGui::Begin("LauncherRoot", nullptr, rootFlags))
	{
		RenderTopBar();
		RenderSidebar();
		RenderWorkspace();
		const float overlayAlpha = GetWorkspaceTransitionOverlayAlpha();
		if (overlayAlpha > 0.0f)
		{
			ImGui::GetForegroundDrawList(viewport)->AddRectFilled(
				m_workspaceFadePosition,
				ImVec2(m_workspaceFadePosition.x + m_workspaceFadeSize.x, m_workspaceFadePosition.y + m_workspaceFadeSize.y),
				IM_COL32(0, 0, 0, static_cast<int>(std::round(overlayAlpha * 255.0f))));
		}
		RenderBottomStatusBar();
	}

	ImGui::End();
	ImGui::PopStyleColor();
	ImGui::PopStyleVar(3);
}

void ImGuiLayer::RenderDrawData()
{
	if (ImGui::GetCurrentContext() != nullptr)
	{
		ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
	}
}

void ImGuiLayer::RenderTopBar()
{
	ImGui::SetCursorPos(ImVec2(0.0f, 0.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	if (ImGui::BeginChild("TopBar", ImVec2(0.0f, kTopBarHeight), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 barMin = ImGui::GetWindowPos();
		const ImVec2 barMax = ImVec2(barMin.x + ImGui::GetWindowWidth(), barMin.y + kTopBarHeight);
		drawList->AddRectFilled(barMin, barMax, ToColor(kMainBackground));
		drawList->AddLine(ImVec2(barMin.x, barMax.y - 1.0f), ImVec2(barMax.x, barMax.y - 1.0f), ToColor(kDividerColor), 1.0f);

		constexpr float brandMarkSize = 14.0f;
		const ImVec2 markMin = ImVec2(barMin.x + 12.0f, barMin.y + std::round((kTopBarHeight - brandMarkSize) * 0.5f) - 1.0f);
		const ImVec2 markMax = ImVec2(markMin.x + 14.0f, markMin.y + 14.0f);
		drawList->AddRectFilled(markMin, markMax, ToColor(kAccentOrange));
		drawList->AddRectFilled(ImVec2(markMin.x + 4.0f, markMin.y + 4.0f), ImVec2(markMax.x - 4.0f, markMax.y - 4.0f), ToColor(kMainBackground));

		const char* brandLabel = "ENDLAUNCHER";
		const float brandTextX = barMin.x + 36.0f;
		const float brandTextY = barMin.y + std::round((kTopBarHeight - kBrandingFontSize) * 0.5f) - 2.0f;
		drawList->AddText(m_fonts.branding, kBrandingFontSize, ImVec2(brandTextX, brandTextY), ToColor(kActiveWhite), brandLabel);

		const char* pageCode = ResolveSidebarCode(m_selectedSidebarIndex);
		const char* pageLabel = ResolveSidebarLabel(m_selectedSidebarIndex);
		if (m_selectedSidebarIndex == kSidebarModsIndex)
		{
			pageLabel = GetLocalizedText("sidebar.mods", pageLabel);
		}
		else if (m_selectedSidebarIndex == kSidebarManagementIndex)
		{
			pageLabel = GetLocalizedText("sidebar.management", pageLabel);
		}
		else if (m_selectedSidebarIndex == kSidebarSwitchIndex)
		{
			pageLabel = GetLocalizedText("sidebar.switch", pageLabel);
		}
		else if (m_selectedSidebarIndex == kSidebarConfigIndex)
		{
			pageLabel = GetLocalizedText("sidebar.config", pageLabel);
		}
		else
		{
			pageLabel = GetLocalizedText("sidebar.launch", pageLabel);
		}
		const float brandWidth = MeasureTextWidth(m_fonts.branding, kBrandingFontSize, brandLabel);
		const float pageInfoX = brandTextX + brandWidth + 28.0f;
		constexpr float pageInfoGap = 2.0f;
		const float pageInfoBlockHeight = kRevisionFontSize + kTelemetryFontSize + pageInfoGap;
		const float pageInfoTopY = barMin.y + std::round((kTopBarHeight - pageInfoBlockHeight) * 0.5f) - 1.0f;
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(pageInfoX, pageInfoTopY), ToColor(kSubLabelGray), pageCode);
		drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(pageInfoX, pageInfoTopY + kRevisionFontSize + pageInfoGap), ToColor(kAccentOrange), pageLabel);

		const ImVec2 buttonSize = ImVec2(kWindowControlButtonWidth, kTopBarHeight);
		m_minimizeButtonRect = {};
		ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - buttonSize.x, 0.0f));
		RenderWindowControlButton("##TopBarClose", "", buttonSize, IM_COL32(0, 0, 0, 0), ToColor(kHoverRed), m_windowHandle, WM_CLOSE, m_closeButtonRect, true);
	}
	ImGui::EndChild();
	ImGui::PopStyleVar();
}

void ImGuiLayer::RenderWorkspace()
{
	const ImVec2 workspaceSize = ImVec2(
		ImGui::GetWindowWidth() - kSidebarWidth,
		ImGui::GetWindowHeight() - kTopBarHeight - kBottomStatusBarHeight - kBottomStatusBarSeam);

	ImGui::SetCursorPos(ImVec2(kSidebarWidth, kTopBarHeight));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	ImGui::PushStyleColor(ImGuiCol_ChildBg, kWorkspaceBackground);
	if (ImGui::BeginChild("Workspace", workspaceSize, false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 areaMin = ImGui::GetWindowPos();
		const ImVec2 areaMax = ImVec2(areaMin.x + workspaceSize.x, areaMin.y + workspaceSize.y);
		m_workspaceFadePosition = areaMin;
		m_workspaceFadeSize = workspaceSize;
		drawList->AddRectFilled(areaMin, areaMax, ToColor(kWorkspaceBackground));

		ImGuiID dockId = 0;
		bool* dockBuilt = nullptr;
		if (m_activePageIndex == kPageConfig)
		{
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
			ImGui::BeginChild("ConfigControlHost", ImVec2(0.0f, kConfigToolbarHeight), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
			RenderConfigControlRow();
			ImGui::EndChild();
			ImGui::PopStyleVar();
			m_configDockId = ImGui::GetID("ConfigDockspace");
			dockId = m_configDockId;
			dockBuilt = &m_configDockBuilt;
		}
		else if (m_activePageIndex == kPageManagement)
		{
			m_managementDockId = ImGui::GetID("ManagementDockspace");
			dockId = m_managementDockId;
			dockBuilt = &m_managementDockBuilt;
		}
		else if (m_activePageIndex == kPageSwitch)
		{
			m_switchDockId = ImGui::GetID("SwitchDockspace");
			dockId = m_switchDockId;
			dockBuilt = &m_switchDockBuilt;
		}
		else if (m_activePageIndex == kPageMods)
		{
			m_modsDockId = ImGui::GetID("ModsDockspace");
			dockId = m_modsDockId;
			dockBuilt = &m_modsDockBuilt;
		}
		else
		{
			m_launchDockId = ImGui::GetID("LaunchDockspace");
			dockId = m_launchDockId;
			dockBuilt = &m_launchDockBuilt;
		}

		m_workspaceDockId = dockId;
		m_workspacePosition = ImGui::GetCursorScreenPos();
		m_workspaceSize = ImGui::GetContentRegionAvail();
		ImGui::DockSpace(dockId, m_workspaceSize, ImGuiDockNodeFlags_NoWindowMenuButton | ImGuiDockNodeFlags_AutoHideTabBar);

		const bool hasLayout = DockNodeHasLayout(ImGui::DockBuilderGetNode(dockId));
		if (dockBuilt != nullptr && (!*dockBuilt || !hasLayout))
		{
			if (!hasLayout)
			{
				BuildDefaultDockLayout(m_activePageIndex, dockId, m_workspaceSize);
			}
			*dockBuilt = true;
		}
	}
	ImGui::EndChild();
	ImGui::PopStyleColor();
	ImGui::PopStyleVar();

	RenderDockspacePanels(m_activePageIndex);
}

void ImGuiLayer::RenderDockspacePanels(int pageIndex)
{
	switch (pageIndex)
	{
	case kPageMods:
		ApplyDockedPanelWindowClass();
		RenderModsCommunityWorkshopPanel();
		ApplyDockedPanelWindowClass();
		RenderModsSystemStatusPanel();
		ApplyDockedPanelWindowClass();
		RenderModsIntegrityChecklistPanel();
		break;
	case kPageManagement:
		ApplyDockedPanelWindowClass();
		RenderManagementInstalledModulesPanel();
		break;
	case kPageSwitch:
		ApplyDockedPanelWindowClass();
		RenderSwitchCurrentLoadoutPanel();
		ApplyDockedPanelWindowClass();
		RenderSwitchDistributionChannelsPanel();
		ApplyDockedPanelWindowClass();
		RenderSwitchOperatorRosterPanel();
		ApplyDockedPanelWindowClass();
		RenderSwitchSessionControlsPanel();
		ApplyDockedPanelWindowClass();
		RenderSwitchRecentLogPanel();
		break;
	case kPageConfig:
		ApplyDockedPanelWindowClass();
		RenderRuntimeConfigPanel();
		ApplyDockedPanelWindowClass();
		RenderCloseBehaviorPanel();
		ApplyDockedPanelWindowClass();
		RenderRuntimeFlagsPanel();
		ApplyDockedPanelWindowClass();
		RenderNetworkBandwidthPanel();
		ApplyDockedPanelWindowClass();
		RenderVersionLegalPanel();
		ApplyDockedPanelWindowClass();
		RenderAboutSystemPanel();
		break;
	case kPageLaunch:
	default:
		ApplyDockedPanelWindowClass();
		RenderSilentVerdictPanel();
		ApplyDockedPanelWindowClass();
		RenderOperationsPanel();
		ApplyDockedPanelWindowClass();
		RenderStartGamePanel();
		break;
	}
}

void ImGuiLayer::RenderStartGamePanel()
{
	ImGui::SetNextWindowDockID(m_launchDockId, ImGuiCond_FirstUseEver);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
	ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
	constexpr ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::Begin("Start Game", nullptr, panelFlags))
	{
		const float panelWidth = DrawConfigPanelHeader(m_fonts.telemetry, m_fonts.revision, GetLocalizedText("launch.start.header", "START GAME"), "LCH.01");
		ActivatePanelGrabZone("##LaunchStartGameGrabZone");
		const ModsCatalogSnapshot modsSnapshot = m_modsService ? m_modsService->GetSnapshot() : ModsCatalogSnapshot{};
		const bool executableReady = DoesExecutablePathExist(m_configState.gamePathBuffer.data());
		const std::filesystem::path executablePath = Utf8ToWide(m_configState.gamePathBuffer.data());
		const std::filesystem::path xxmiLauncherExecutablePath = modsSnapshot.xxmiLauncherExecutablePath;
		const bool xxmiLauncherReady = !xxmiLauncherExecutablePath.empty();
		const bool modLoaderLaunchReady = modsSnapshot.modLoaderInstalled && xxmiLauncherReady;
		const bool switchBusy = m_switchService && m_switchService->IsBusy();
		const std::string switchStatus = m_switchService ? m_switchService->GetStatusMessage() : std::string();
		const ImVec4 statusColor = executableReady ? (switchBusy ? kAccentOrange : kLatencyGreen) : kWarningOrange;

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 heroMin = ImGui::GetCursorScreenPos();
		const ImVec2 heroSize = ImVec2(panelWidth, 62.0f);
		const ImVec2 heroMax = ImVec2(heroMin.x + heroSize.x, heroMin.y + heroSize.y);
		ImGui::InvisibleButton("##LaunchHeroButton", heroSize);
		const bool hovered = ImGui::IsItemHovered();
		if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
		{
			if (executableReady)
			{
				BeginSwitchApplyOperation(true);
			}
			else
			{
				RequestSidebarSelection(kSidebarConfigIndex);
			}
		}

		const ImVec4 heroFill = executableReady
			? (hovered ? ImVec4(1.0f, 110.0f / 255.0f, 24.0f / 255.0f, 1.0f) : kAccentOrange)
			: (hovered ? ImVec4(88.0f / 255.0f, 88.0f / 255.0f, 88.0f / 255.0f, 1.0f) : ImVec4(62.0f / 255.0f, 62.0f / 255.0f, 62.0f / 255.0f, 1.0f));
		const ImVec4 heroTextColor = executableReady ? kPanelButtonText : kActiveWhite;
		drawList->AddRectFilled(heroMin, heroMax, ToColor(heroFill));
		drawList->AddRectFilledMultiColor(heroMin, heroMax, IM_COL32(0, 0, 0, 26), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 10), IM_COL32(0, 0, 0, 22));
		DrawDiagonalLinePattern(
			drawList,
			ImVec2(heroMin.x + 1.0f, heroMin.y + 1.0f),
			ImVec2(heroMax.x - 1.0f, heroMax.y - 1.0f),
			executableReady ? IM_COL32(20, 20, 20, 82) : IM_COL32(215, 215, 215, 24),
			10.0f);
		drawList->AddRect(heroMin, heroMax, ToColor(executableReady ? kAccentOrange : kDividerColor), 0.0f, 0, 1.0f);

		const ImVec2 iconMin = ImVec2(heroMin.x + 10.0f, heroMin.y + 10.0f);
		const ImVec2 iconMax = ImVec2(iconMin.x + 24.0f, iconMin.y + 24.0f);
		drawList->AddRectFilled(iconMin, iconMax, ToColor(kPureBlack));
		drawList->AddRect(iconMin, iconMax, ToColor(executableReady ? WithAlpha(kPanelButtonText, 0.22f) : WithAlpha(kActiveWhite, 0.18f)), 0.0f, 0, 1.0f);
		drawList->AddTriangleFilled(
			ImVec2(iconMin.x + 7.0f, iconMin.y + 5.0f),
			ImVec2(iconMin.x + 7.0f, iconMax.y - 5.0f),
			ImVec2(iconMax.x - 6.0f, iconMin.y + 12.0f),
			ToColor(executableReady ? kAccentOrange : kMutedGray));

		const float bodyLeft = iconMax.x + 12.0f;
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(bodyLeft, heroMin.y + 9.0f), ToColor(WithAlpha(heroTextColor, 0.72f)), executableReady ? "// EXEC.PRIMARY" : "// CONFIG REQUIRED");
		drawList->AddText(m_fonts.branding, 25.0f, ImVec2(bodyLeft, heroMin.y + 24.0f), ToColor(heroTextColor), GetLocalizedText("launch.start.header", "START GAME"));

		const char* buildLabel = "BUILD 0.1.0";
		const std::string readyLabel = !executableReady
			? GetLocalizedText("launch.start.verify_target", "VERIFY TARGET")
			: (switchBusy
				? GetLocalizedText("launch.start.switch_in_progress", "SWITCH IN PROGRESS")
				: GetLocalizedText("launch.start.ready_verified", "READY // VERIFIED"));
		const float readyWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, readyLabel.c_str());
		const float buildWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, buildLabel);
		const float metricsRight = heroMax.x - 34.0f;
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(metricsRight - buildWidth, heroMin.y + 15.0f), ToColor(WithAlpha(heroTextColor, 0.84f)), buildLabel);
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(metricsRight - readyWidth, heroMin.y + 30.0f), ToColor(executableReady ? (switchBusy ? kPanelButtonText : kPanelButtonText) : kActiveWhite), readyLabel.c_str());
		drawList->AddLine(ImVec2(heroMax.x - 26.0f, heroMin.y + 10.0f), ImVec2(heroMax.x - 26.0f, heroMax.y - 10.0f), ToColor(WithAlpha(heroTextColor, 0.18f)), 1.0f);
		DrawChevronRight(drawList, ImVec2(heroMax.x - 13.0f, heroMin.y + (heroSize.y * 0.5f)), ToColor(heroTextColor));

		ImGui::Dummy(ImVec2(0.0f, 8.0f));
		const std::string modLoaderHint = modLoaderLaunchReady
			? (modsSnapshot.modLoaderInstallPathLabel.empty()
				? std::string("Route launch through XXMI Launcher with the configured EFMI target")
				: ("Route launch through XXMI Launcher using " + modsSnapshot.modLoaderInstallPathLabel))
			: (modsSnapshot.modLoaderInstallPath.empty()
				? std::string("Mod loader target is not configured - set it in MODS before launch")
				: (!modsSnapshot.modLoaderInstalled
					? std::string("EFMI loader is not installed in the configured target")
					: std::string("XXMI Launcher is missing - reinstall the loader bundle in MODS")));
		const ImVec2 modLoaderToggleMin = ImGui::GetCursorScreenPos();
		const ImVec2 modLoaderToggleSize(panelWidth, 46.0f);
		const ImVec2 modLoaderToggleMax(modLoaderToggleMin.x + modLoaderToggleSize.x, modLoaderToggleMin.y + modLoaderToggleSize.y);
		ImGui::InvisibleButton("##LaunchWithModLoaderToggle", modLoaderToggleSize);
		const bool modLoaderHovered = ImGui::IsItemHovered();
		if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
		{
			m_launchWithModLoader = !m_launchWithModLoader;
		}

		const ImVec4 modLoaderBorderColor = m_launchWithModLoader
			? (modLoaderLaunchReady ? kAccentOrange : kWarningOrange)
			: (modLoaderHovered ? kMutedGray : kDividerColor);
		const ImVec4 modLoaderFillColor = m_launchWithModLoader
			? ImVec4(22.0f / 255.0f, 17.0f / 255.0f, 14.0f / 255.0f, 1.0f)
			: (modLoaderHovered ? ImVec4(18.0f / 255.0f, 18.0f / 255.0f, 18.0f / 255.0f, 1.0f) : kConfigPanelBackground);
		drawList->AddRectFilled(modLoaderToggleMin, modLoaderToggleMax, ToColor(modLoaderFillColor));
		drawList->AddRect(modLoaderToggleMin, modLoaderToggleMax, ToColor(modLoaderBorderColor), 0.0f, 0, m_launchWithModLoader ? 1.4f : 1.0f);

		const ImVec2 checkboxMin(modLoaderToggleMin.x + 12.0f, modLoaderToggleMin.y + 14.0f);
		const ImVec2 checkboxMax(checkboxMin.x + 12.0f, checkboxMin.y + 12.0f);
		drawList->AddRect(checkboxMin, checkboxMax, ToColor(m_launchWithModLoader ? modLoaderBorderColor : kMutedGray), 0.0f, 0, 1.0f);
		if (m_launchWithModLoader)
		{
			drawList->AddLine(ImVec2(checkboxMin.x + 2.0f, checkboxMin.y + 6.0f), ImVec2(checkboxMin.x + 5.0f, checkboxMin.y + 9.0f), ToColor(modLoaderBorderColor), 1.2f);
			drawList->AddLine(ImVec2(checkboxMin.x + 5.0f, checkboxMin.y + 9.0f), ImVec2(checkboxMax.x - 2.0f, checkboxMin.y + 2.0f), ToColor(modLoaderBorderColor), 1.2f);
		}

		drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(modLoaderToggleMin.x + 34.0f, modLoaderToggleMin.y + 9.0f), ToColor(kActiveWhite), GetLocalizedText("launch.start.mod_loader", "WITH MOD LOADER (XXMI // FORCE D3D11)"));
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(modLoaderToggleMin.x + 34.0f, modLoaderToggleMin.y + 26.0f), ToColor(modLoaderLaunchReady ? kMutedGray : kWarningOrange), modLoaderHint.c_str(), nullptr, panelWidth - 46.0f);

		ImGui::Dummy(ImVec2(0.0f, 14.0f));
		ImGui::PushFont(m_fonts.branding);
		ImGui::TextColored(
			executableReady ? (switchBusy ? kAccentOrange : kActiveWhite) : kWarningOrange,
			"%s",
			executableReady
				? (switchBusy
					? GetLocalizedText("launch.start.switch_service_active", "SWITCH SERVICE ACTIVE")
					: GetLocalizedText("launch.start.ready_to_deploy", "READY TO DEPLOY"))
				: GetLocalizedText("launch.start.target_not_found", "TARGET NOT FOUND"));
		ImGui::PopFont();
		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(statusColor, "%s", executableReady ? (switchBusy ? switchStatus.c_str() : GetLocalizedText("launch.start.system_check_complete", "SYSTEM CHECK COMPLETE")) : GetLocalizedText("launch.start.open_config_verify", "OPEN CONFIG AND VERIFY EXECUTABLE PATH"));
		ImGui::PopFont();

		ImGui::Dummy(ImVec2(0.0f, 10.0f));
		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(kMutedGray, "%s", GetLocalizedText("launch.start.target_executable", "TARGET EXECUTABLE"));
		ImGui::PopFont();
		ImGui::PushFont(m_fonts.telemetry);
		ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + panelWidth);
		ImGui::TextUnformatted(m_configState.gamePathBuffer.data());
		ImGui::PopTextWrapPos();
		ImGui::PopFont();

		ImGui::Dummy(ImVec2(0.0f, 8.0f));
		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(kMutedGray, "%s", GetLocalizedText("launch.start.runtime_flags", "RUNTIME FLAGS"));
		ImGui::PopFont();
		ImGui::PushFont(m_fonts.telemetry);
		ImGui::TextColored(kActiveWhite, "%s", m_configState.forceDx11Mode ? GetLocalizedText("launch.start.dx11_enabled", "DX11 OVERRIDE ENABLED") : GetLocalizedText("launch.start.default_renderer", "DEFAULT RENDERER"));
		ImGui::SameLine();
		ImGui::TextColored(kSubLabelGray, "%s", m_configState.bandwidthLimitEnabled ? GetLocalizedText("launch.start.bandwidth_capped", "| BANDWIDTH CAPPED") : GetLocalizedText("launch.start.full_throughput", "| FULL THROUGHPUT"));
		if (m_launchWithModLoader)
		{
			ImGui::SameLine();
			ImGui::TextColored(modLoaderLaunchReady ? kAccentOrange : kWarningOrange, "%s", modLoaderLaunchReady ? GetLocalizedText("launch.start.xxmi_routed", "| XXMI ROUTED") : GetLocalizedText("launch.start.xxmi_missing", "| XXMI MISSING"));
		}
		ImGui::PopFont();
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);
}

void ImGuiLayer::RenderSilentVerdictPanel()
{
	ImGui::SetNextWindowDockID(m_launchDockId, ImGuiCond_FirstUseEver);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
	ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
	constexpr ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar;
	if (ImGui::Begin("Silent Verdict###operation_silent_verdict", nullptr, panelFlags))
	{
		const float panelWidth = DrawConfigPanelHeader(m_fonts.telemetry, m_fonts.revision, "ENDLAUNCHER // ARKNIGHTS: ENDFIELD", "BRF.21");
		ActivatePanelGrabZone("##SilentVerdictGrabZone");
		const float imageHeight = (std::clamp)(panelWidth * 0.75f, 260.0f, 400.0f);
		const ImVec2 imageMin = ImGui::GetCursorScreenPos();
		RenderOpImage(imageMin, ImVec2(panelWidth, imageHeight));
		ImGui::Dummy(ImVec2(0.0f, imageHeight + 14.0f));

		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(
			m_launchReleaseLoading ? kAccentOrange : (!m_launchReleaseError.empty() ? kWarningOrange : kMutedGray),
			"%s",
			m_launchReleaseLoading ? "GITHUB RELEASES // SYNCING" : (!m_launchReleaseError.empty() ? "GITHUB RELEASES // DIRECT LINK READY" : "GITHUB RELEASES // LIVE"));
		ImGui::PopFont();
		ImGui::Dummy(ImVec2(0.0f, 8.0f));

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		auto openReleaseUrl = [&](const std::string& url)
		{
			const std::wstring wideUrl = Utf8ToWide(url.empty() ? std::string_view(kGithubReleasePageUrl) : std::string_view(url));
			if (!wideUrl.empty())
			{
				ShellExecuteW(nullptr, L"open", wideUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
			}
		};

		auto drawReleaseCard = [&](const char* id, const LaunchReleaseEntry& release, const ImVec2& cardSize, const ImVec4& accentColor, bool emphasized)
		{
			const ImVec2 cardMin = ImGui::GetCursorScreenPos();
			const ImVec2 cardMax(cardMin.x + cardSize.x, cardMin.y + cardSize.y);
			ImGui::InvisibleButton(id, cardSize);
			const bool hovered = ImGui::IsItemHovered();
			if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
			{
				openReleaseUrl(release.releaseUrl);
			}

			const ImVec4 fillColor = hovered
				? ImVec4(18.0f / 255.0f, 18.0f / 255.0f, 18.0f / 255.0f, 1.0f)
				: (emphasized ? ImVec4(12.0f / 255.0f, 11.0f / 255.0f, 10.0f / 255.0f, 1.0f) : kPanelBackground);
			const ImVec4 borderColor = hovered ? accentColor : (emphasized ? WithAlpha(accentColor, 0.72f) : kDividerColor);
			const float versionWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, release.version.c_str());
			const float badgeWidth = (std::max)(70.0f, versionWidth + 16.0f);
			const float publishedWidth = release.publishedLabel.empty() ? 0.0f : MeasureTextWidth(m_fonts.revision, kRevisionFontSize, release.publishedLabel.c_str());
			const float titleLeft = cardMin.x + 20.0f + badgeWidth + 16.0f;
			const float titleRight = cardMax.x - (release.publishedLabel.empty() ? 14.0f : (publishedWidth + 22.0f));

			drawList->AddRectFilled(cardMin, cardMax, ToColor(fillColor));
			drawList->AddRect(cardMin, cardMax, ToColor(borderColor), 0.0f, 0, hovered ? 1.4f : 1.0f);
			drawList->AddRectFilled(ImVec2(cardMin.x + 12.0f, cardMin.y + 12.0f), ImVec2(cardMin.x + 12.0f + badgeWidth, cardMin.y + 30.0f), IM_COL32(0, 0, 0, emphasized ? 160 : 132));
			drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(cardMin.x + 20.0f, cardMin.y + 14.0f), ToColor(kBracketWhite), release.version.c_str());
			if (!release.publishedLabel.empty())
			{
				drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(cardMax.x - publishedWidth - 14.0f, cardMin.y + 14.0f), ToColor(WithAlpha(kMutedGray, 0.92f)), release.publishedLabel.c_str());
			}
			const ImVec4 titleClipRect(titleLeft, cardMin.y + 10.0f, titleRight, cardMin.y + 28.0f);
			drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(titleLeft, cardMin.y + 10.0f), ToColor(kActiveWhite), release.title.c_str(), nullptr, 0.0f, &titleClipRect);

			const ImVec2 noteMin(cardMin.x + 14.0f, cardMin.y + 38.0f);
			const float wrapWidth = cardSize.x - 28.0f;
			const ImVec4 noteClipRect(noteMin.x, noteMin.y, cardMax.x - 14.0f, cardMax.y - 10.0f);
			drawList->AddText(m_fonts.revision, kRevisionFontSize, noteMin, ToColor(kMutedGray), release.notes.c_str(), nullptr, wrapWidth, &noteClipRect);

			if (hovered)
			{
				DrawChevronRight(drawList, ImVec2(cardMax.x - 14.0f, cardMin.y + (cardSize.y * 0.5f)), ToColor(accentColor));
			}

			ImGui::Dummy(ImVec2(0.0f, 8.0f));
		};

		if (m_launchReleaseEntries.empty())
		{
			LaunchReleaseEntry placeholderEntry{};
			placeholderEntry.version = m_launchReleaseLoading ? "SYNC" : (!m_launchReleaseError.empty() ? "OPEN" : "LIVE");
			placeholderEntry.title = m_launchReleaseLoading
				? std::string("Fetching latest GitHub releases")
				: (!m_launchReleaseError.empty() ? std::string("Open the public releases page") : std::string("No public releases detected yet"));
			placeholderEntry.notes = m_launchReleaseLoading
				? std::string("Pulling the latest tag, title, and notes from GitHub for this launch surface.")
				: (!m_launchReleaseError.empty()
					? BuildReleaseExcerpt(m_launchReleaseError + std::string(" Open the releases page directly to review downloads and notes."), 170)
					: std::string("Publish a GitHub release and it will appear here automatically on the next app start."));
			placeholderEntry.publishedLabel = m_launchReleaseLoading ? "API" : "GITHUB";
			placeholderEntry.releaseUrl = kGithubReleasePageUrl;
			drawReleaseCard("##GithubReleaseFallback", placeholderEntry, ImVec2(panelWidth, 96.0f), m_launchReleaseError.empty() ? kAccentOrange : kWarningOrange, true);
		}
		else
		{
			for (size_t releaseIndex = 0; releaseIndex < m_launchReleaseEntries.size(); ++releaseIndex)
			{
				const float cardHeight = releaseIndex == 0 ? 104.0f : 92.0f;
				const std::string releaseCardId = "##GithubReleaseCard" + std::to_string(releaseIndex);
				drawReleaseCard(
					releaseCardId.c_str(),
					m_launchReleaseEntries[releaseIndex],
					ImVec2(panelWidth, cardHeight),
					releaseIndex == 0 ? kAccentOrange : kMutedGray,
					releaseIndex == 0);
			}
		}

		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(kSubLabelGray, "%s", "CLICK ANY CARD TO OPEN ON GITHUB");
		ImGui::PopFont();
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);
}

void ImGuiLayer::RenderOperationsPanel()
{
	ImGui::SetNextWindowDockID(m_launchDockId, ImGuiCond_FirstUseEver);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
	ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
	constexpr ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar;
	if (ImGui::Begin("Operations", nullptr, panelFlags))
	{
		const float panelWidth = DrawConfigPanelHeader(m_fonts.telemetry, m_fonts.revision, GetLocalizedText("launch.operations.header", "CONTROL CENTER"), "OPS.03");
		ActivatePanelGrabZone("##OperationsGrabZone");
		const ModsCatalogSnapshot snapshot = m_modsService ? m_modsService->GetSnapshot() : ModsCatalogSnapshot{};
		const bool executableReady = DoesExecutablePathExist(m_configState.gamePathBuffer.data());
		const bool switchBusy = m_switchService && m_switchService->IsBusy();
		const std::string switchStatus = m_switchService ? m_switchService->GetStatusMessage() : std::string();
		const SwitchProfileSlot& activeProfile = ResolveSwitchProfile(m_switchState.activeProfileIndex);
		const std::filesystem::path executablePath = Utf8ToWide(m_configState.gamePathBuffer.data());
		const std::filesystem::path targetDirectory = executablePath.has_parent_path() ? executablePath.parent_path() : std::filesystem::path();
		const bool targetDirectoryReady = executableReady && !targetDirectory.empty() && std::filesystem::exists(targetDirectory);
		const bool hasModAttention = !snapshot.lastError.empty() || snapshot.warningInstalledModCount > 0 || snapshot.hasPendingLoadoutChanges;

		std::string statusHeadline;
		std::string statusDetail;
		ImVec4 statusAccent = kLatencyGreen;
		if (!executableReady)
		{
			statusHeadline = GetLocalizedText("launch.operations.config_required", "CONFIG REQUIRED");
			statusDetail = "Set the game executable in CONFIG before launching or opening the target directory.";
			statusAccent = kWarningOrange;
		}
		else if (switchBusy)
		{
			statusHeadline = GetLocalizedText("launch.operations.switch_apply_active", "SWITCH APPLY ACTIVE");
			statusDetail = switchStatus.empty() ? "Channel/account payload is being applied right now." : switchStatus;
			statusAccent = kAccentOrange;
		}
		else if (hasModAttention)
		{
			statusHeadline = GetLocalizedText("launch.operations.mod_state_review", "MOD STATE NEEDS REVIEW");
			if (!snapshot.lastError.empty())
			{
				statusDetail = snapshot.lastError;
			}
			else if (snapshot.hasPendingLoadoutChanges)
			{
				statusDetail = std::to_string(snapshot.pendingLoadoutChangeCount) + " pending loadout changes are waiting in MANAGEMENT.";
			}
			else
			{
				statusDetail = std::to_string(snapshot.warningInstalledModCount) + " installed mods need attention before the next launch.";
			}
			statusAccent = kWarningOrange;
		}
		else
		{
			statusHeadline = GetLocalizedText("launch.operations.ready_to_deploy", "READY TO DEPLOY");
			statusDetail = "Target verified. Use START GAME to apply the current channel/account and boot the client.";
			statusAccent = kLatencyGreen;
		}

		const ImVec4 switchBlueAccent = ImVec4(112.0f / 255.0f, 176.0f / 255.0f, 1.0f, 1.0f);
		const ImVec4 switchGoldAccent = ImVec4(1.0f, 190.0f / 255.0f, 0.0f, 1.0f);

		struct ActionTile
		{
			const char* id;
			const char* kicker;
			const char* label;
			const char* subtitle;
			ImVec4 accent;
			bool enabled;
		};

		const std::array<ActionTile, 4> actionTiles = {{
			{ "##LaunchQuickConfig", "01 // CONFIG", GetLocalizedText("launch.operations.open_config", "OPEN CONFIG"), GetLocalizedText("launch.operations.open_config_desc", "Target path, launch args, runtime flags"), kAccentOrange, true },
			{ "##LaunchQuickSwitch", "02 // SWITCH", GetLocalizedText("launch.operations.channel_center", "CHANNEL CENTER"), GetLocalizedText("launch.operations.channel_center_desc", "Profiles, channels, account payloads"), switchBlueAccent, true },
			{ "##LaunchQuickMods", "03 // MODS", GetLocalizedText("launch.operations.mod_workshop", "MOD WORKSHOP"), GetLocalizedText("launch.operations.mod_workshop_desc", "Downloads, management, loader status"), switchGoldAccent, true },
			{ "##LaunchQuickFolder", "04 // TARGET", GetLocalizedText("launch.operations.open_game_dir", "OPEN GAME DIR"), GetLocalizedText("launch.operations.open_game_dir_desc", "Jump straight to the verified install folder"), kLatencyGreen, targetDirectoryReady }
		}};

		auto measureWrappedTextHeight = [](ImFont* font, float fontSize, const char* text, float wrapWidth) -> float
		{
			if (text == nullptr || text[0] == '\0')
			{
				return 0.0f;
			}

			if (font != nullptr)
			{
				return font->CalcTextSizeA(fontSize, FLT_MAX, wrapWidth, text).y;
			}

			return ImGui::CalcTextSize(text).y;
		};

		struct ActionTileLayout
		{
			float wrapWidth = 0.0f;
			float labelY = 0.0f;
			float subtitleY = 0.0f;
			float height = 0.0f;
		};

		auto computeActionTileLayout = [&](const ActionTile& tile, float tileWidth)
		{
			ActionTileLayout layout{};
			layout.wrapWidth = (std::max)(0.0f, tileWidth - 28.0f);
			const float kickerHeight = (std::max)(16.0f, measureWrappedTextHeight(m_fonts.revision, kRevisionFontSize, tile.kicker, layout.wrapWidth));
			const float labelHeight = measureWrappedTextHeight(m_fonts.telemetry, kTelemetryFontSize, tile.label, layout.wrapWidth);
			const float subtitleHeight = measureWrappedTextHeight(m_fonts.revision, kRevisionFontSize, tile.subtitle, layout.wrapWidth);
			layout.labelY = 12.0f + kickerHeight + 9.0f;
			layout.subtitleY = layout.labelY + labelHeight + 6.0f;
			layout.height = (std::max)(76.0f, layout.subtitleY + subtitleHeight + 14.0f);
			return layout;
		};

		auto drawActionTile = [&](const ActionTile& tile, const ImVec2& size)
		{
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			const ImVec2 tileMin = ImGui::GetCursorScreenPos();
			const ImVec2 tileMax = ImVec2(tileMin.x + size.x, tileMin.y + size.y);
			const ActionTileLayout layout = computeActionTileLayout(tile, size.x);
			ImGui::InvisibleButton(tile.id, size);
			const bool hovered = ImGui::IsItemHovered();
			const bool clicked = tile.enabled && ImGui::IsItemClicked(ImGuiMouseButton_Left);

			const ImVec4 fill = !tile.enabled
				? ImVec4(15.0f / 255.0f, 15.0f / 255.0f, 15.0f / 255.0f, 1.0f)
				: (hovered ? ImVec4(20.0f / 255.0f, 20.0f / 255.0f, 20.0f / 255.0f, 1.0f) : kPanelBackground);
			const ImVec4 kickerColor = tile.enabled ? tile.accent : WithAlpha(kMutedGray, 0.68f);
			const ImVec4 labelColor = tile.enabled ? kActiveWhite : WithAlpha(kMutedGray, 0.82f);
			const ImVec4 subtitleColor = tile.enabled ? kMutedGray : WithAlpha(kMutedGray, 0.56f);

			drawList->AddRectFilled(tileMin, tileMax, ToColor(fill));
			drawList->AddRect(tileMin, tileMax, ToColor(hovered && tile.enabled ? WithAlpha(tile.accent, 0.92f) : kDividerColor), 0.0f, 0, 1.0f);
			drawList->AddRectFilled(ImVec2(tileMin.x + 10.0f, tileMin.y + 10.0f), ImVec2(tileMin.x + 62.0f, tileMin.y + 26.0f), IM_COL32(0, 0, 0, tile.enabled ? 150 : 120));
			drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(tileMin.x + 16.0f, tileMin.y + 12.0f), ToColor(kickerColor), tile.kicker);
			const ImVec4 labelClipRect(tileMin.x + 14.0f, tileMin.y + layout.labelY, tileMax.x - 14.0f, tileMax.y - 12.0f);
			drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(tileMin.x + 14.0f, tileMin.y + layout.labelY), ToColor(labelColor), tile.label, nullptr, layout.wrapWidth, &labelClipRect);
			const ImVec4 subtitleClipRect(tileMin.x + 14.0f, tileMin.y + layout.subtitleY, tileMax.x - 14.0f, tileMax.y - 12.0f);
			drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(tileMin.x + 14.0f, tileMin.y + layout.subtitleY), ToColor(subtitleColor), tile.subtitle, nullptr, layout.wrapWidth, &subtitleClipRect);

			if (hovered && tile.enabled)
			{
				DrawChevronRight(drawList, ImVec2(tileMax.x - 14.0f, tileMin.y + (size.y * 0.5f)), ToColor(tile.accent));
			}

			return clicked;
		};

		const float tileGap = 8.0f;
		const float tileWidth = (panelWidth - tileGap) * 0.5f;
		std::array<float, 4> tileHeights{};
		for (size_t tileIndex = 0; tileIndex < actionTiles.size(); ++tileIndex)
		{
			tileHeights[tileIndex] = computeActionTileLayout(actionTiles[tileIndex], tileWidth).height;
		}

		auto handleActionTileClick = [&](size_t tileIndex)
		{
			switch (tileIndex)
			{
			case 0:
				RequestSidebarSelection(kSidebarConfigIndex);
				break;
			case 1:
				RequestSidebarSelection(kSidebarSwitchIndex);
				break;
			case 2:
				RequestSidebarSelection(kSidebarModsIndex);
				break;
			case 3:
				ShellExecuteW(nullptr, L"open", targetDirectory.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
				break;
			default:
				break;
			}
		};

		for (size_t rowStart = 0; rowStart < actionTiles.size(); rowStart += 2)
		{
			float rowHeight = tileHeights[rowStart];
			if (rowStart + 1 < actionTiles.size())
			{
				rowHeight = (std::max)(rowHeight, tileHeights[rowStart + 1]);
			}

			if (drawActionTile(actionTiles[rowStart], ImVec2(tileWidth, rowHeight)))
			{
				handleActionTileClick(rowStart);
			}

			if (rowStart + 1 < actionTiles.size())
			{
				ImGui::SameLine(0.0f, tileGap);
				if (drawActionTile(actionTiles[rowStart + 1], ImVec2(tileWidth, rowHeight)))
				{
					handleActionTileClick(rowStart + 1);
				}
			}

			if (rowStart + 2 < actionTiles.size())
			{
				ImGui::Dummy(ImVec2(0.0f, tileGap));
			}
		}

		ImGui::Dummy(ImVec2(0.0f, 14.0f));
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 statusMin = ImGui::GetCursorScreenPos();
		const float statusWrapWidth = panelWidth - 28.0f;
		const float statusHeadlineY = 38.0f;
		const float statusHeadlineHeight = measureWrappedTextHeight(m_fonts.branding, 22.0f, statusHeadline.c_str(), statusWrapWidth);
		const float statusDetailY = statusHeadlineY + statusHeadlineHeight + 6.0f;
		const float statusDetailHeight = measureWrappedTextHeight(m_fonts.revision, kRevisionFontSize, statusDetail.c_str(), statusWrapWidth);
		const ImVec2 statusSize(panelWidth, (std::max)(94.0f, statusDetailY + statusDetailHeight + 14.0f));
		const ImVec2 statusMax(statusMin.x + statusSize.x, statusMin.y + statusSize.y);
		ImGui::Dummy(statusSize);
		drawList->AddRectFilled(statusMin, statusMax, ToColor(kPanelBackground));
		drawList->AddRect(statusMin, statusMax, ToColor(kDividerColor), 0.0f, 0, 1.0f);
		drawList->AddRectFilled(ImVec2(statusMin.x + 12.0f, statusMin.y + 12.0f), ImVec2(statusMin.x + 92.0f, statusMin.y + 30.0f), IM_COL32(0, 0, 0, 142));
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(statusMin.x + 18.0f, statusMin.y + 14.0f), ToColor(statusAccent), "LIVE STATUS");
		const ImVec4 headlineClipRect(statusMin.x + 14.0f, statusMin.y + statusHeadlineY, statusMax.x - 18.0f, statusMax.y - 12.0f);
		drawList->AddText(m_fonts.branding, 22.0f, ImVec2(statusMin.x + 14.0f, statusMin.y + statusHeadlineY), ToColor(kActiveWhite), statusHeadline.c_str(), nullptr, statusWrapWidth, &headlineClipRect);
		const ImVec4 statusClipRect(statusMin.x + 14.0f, statusMin.y + statusDetailY, statusMax.x - 18.0f, statusMax.y - 12.0f);
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(statusMin.x + 14.0f, statusMin.y + statusDetailY), ToColor(kMutedGray), statusDetail.c_str(), nullptr, statusWrapWidth, &statusClipRect);

		ImGui::Dummy(ImVec2(0.0f, 10.0f));

		struct StatusSlot
		{
			const char* label;
			std::string value;
			std::string detail;
			ImVec4 accent;
		};

		const std::string channelValue = std::string(GetSwitchActiveChannelCode()) + " // ACTIVE";
		const std::string profileValue = activeProfile.name + " // " + GetSwitchActiveProfileCode();
		const std::string modsValue = std::to_string(snapshot.enabledInstalledModCount) + " / " + std::to_string(snapshot.installedModCount) + " ENABLED";
		const std::string modsDetail = snapshot.isRefreshing
			? "Workshop metadata refresh is running."
			: (snapshot.hasLoaded
				? (snapshot.lastUpdatedLabel.empty() ? "Workshop cache ready." : snapshot.lastUpdatedLabel)
				: "Workshop cache has not been loaded yet.");
		const std::string targetValue = executableReady ? "VERIFIED" : "MISSING";
		const std::string targetDetail = m_configState.gamePathBuffer.data()[0] != '\0'
			? std::string(m_configState.gamePathBuffer.data())
			: std::string("No executable path configured yet.");

		const std::array<StatusSlot, 4> slots = {{
			{ "ACTIVE CHANNEL", channelValue, "Current distribution selected for launch.", kAccentOrange },
			{ "ACTIVE ACCOUNT", profileValue, switchBusy ? switchStatus : "Profile snapshot and login payload ready.", switchBlueAccent },
			{ "MOD LOADOUT", modsValue, modsDetail, hasModAttention ? kWarningOrange : kLatencyGreen },
			{ "TARGET PATH", targetValue, targetDetail, executableReady ? kLatencyGreen : kWarningOrange }
		}};

		float slotLeftColumnWidth = 0.0f;
		for (const StatusSlot& slot : slots)
		{
			const float labelWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, slot.label);
			const float valueWidth = MeasureTextWidth(m_fonts.telemetry, kTelemetryFontSize, slot.value.c_str());
			slotLeftColumnWidth = (std::max)(slotLeftColumnWidth, (std::max)(labelWidth, valueWidth) + 42.0f);
		}
		const float slotLeftColumnMaxWidth = (std::max)(132.0f, panelWidth * 0.46f);
		const float slotLeftColumnMinWidth = (std::min)(150.0f, slotLeftColumnMaxWidth);
		slotLeftColumnWidth = (std::clamp)(slotLeftColumnWidth, slotLeftColumnMinWidth, slotLeftColumnMaxWidth);

		for (const StatusSlot& slot : slots)
		{
			const ImVec2 rowMin = ImGui::GetCursorScreenPos();
			const float slotValueWrapWidth = (std::max)(0.0f, slotLeftColumnWidth - 34.0f);
			const float slotValueHeight = measureWrappedTextHeight(m_fonts.telemetry, kTelemetryFontSize, slot.value.c_str(), slotValueWrapWidth);
			const float detailWrapWidth = (std::max)(0.0f, panelWidth - slotLeftColumnWidth - 18.0f);
			const float detailHeight = measureWrappedTextHeight(m_fonts.revision, kRevisionFontSize, slot.detail.c_str(), detailWrapWidth);
			const float rowHeight = (std::max)(52.0f, (std::max)(24.0f + slotValueHeight + 10.0f, 12.0f + detailHeight + 12.0f));
			const ImVec2 rowSize(panelWidth, rowHeight);
			const ImVec2 rowMax(rowMin.x + rowSize.x, rowMin.y + rowSize.y);
			ImGui::Dummy(rowSize);
			drawList->AddRectFilled(rowMin, rowMax, ToColor(kPanelBackground));
			drawList->AddRect(rowMin, rowMax, ToColor(kDividerColor), 0.0f, 0, 1.0f);
			drawList->AddRectFilled(ImVec2(rowMin.x + 10.0f, rowMin.y + 12.0f), ImVec2(rowMin.x + 14.0f, rowMin.y + rowSize.y - 12.0f), ToColor(slot.accent));
			drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(rowMin.x + 24.0f, rowMin.y + 10.0f), ToColor(kMutedGray), slot.label);
			const ImVec4 valueClipRect(rowMin.x + 24.0f, rowMin.y + 24.0f, rowMin.x + slotLeftColumnWidth - 10.0f, rowMax.y - 10.0f);
			drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(rowMin.x + 24.0f, rowMin.y + 24.0f), ToColor(kActiveWhite), slot.value.c_str(), nullptr, slotValueWrapWidth, &valueClipRect);
			const ImVec4 detailClipRect(rowMin.x + slotLeftColumnWidth, rowMin.y + 12.0f, rowMax.x - 14.0f, rowMax.y - 10.0f);
			drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(rowMin.x + slotLeftColumnWidth, rowMin.y + 12.0f), ToColor(slot.accent), slot.detail.c_str(), nullptr, detailWrapWidth, &detailClipRect);
			ImGui::Dummy(ImVec2(0.0f, 8.0f));
		}
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);
}

void ImGuiLayer::RenderOpImage(const ImVec2& topLeft, const ImVec2& size)
{
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	const ImVec2 bottomRight = ImVec2(topLeft.x + size.x, topLeft.y + size.y);
	std::error_code errorCode;
	const std::filesystem::path basePath = std::filesystem::current_path(errorCode);
	const std::filesystem::path imagePath = errorCode
		? std::filesystem::path("assets/images/launch-silent-verdict.png")
		: (basePath / "assets" / "images" / "launch-silent-verdict.png");
	ModsPreviewTexture* heroTexture = EnsureModsPreviewTexture(-1, imagePath);
	drawList->AddRectFilled(topLeft, bottomRight, ToColor(kPanelBackground));
	if (heroTexture != nullptr && heroTexture->shaderResourceView != nullptr)
	{
		ImVec2 uv0(0.0f, 0.0f);
		ImVec2 uv1(1.0f, 1.0f);
		ComputeCenteredCropUv(heroTexture->size, size, &uv0, &uv1);
		drawList->AddImage((ImTextureID)(intptr_t)heroTexture->shaderResourceView, topLeft, bottomRight, uv0, uv1);
		drawList->AddRectFilled(topLeft, bottomRight, IM_COL32(0, 0, 0, 26));
		drawList->AddRectFilledMultiColor(topLeft, bottomRight, IM_COL32(0, 0, 0, 54), IM_COL32(0, 0, 0, 34), IM_COL32(0, 0, 0, 146), IM_COL32(0, 0, 0, 118));
	}
	drawList->AddRect(topLeft, bottomRight, ToColor(kDividerColor), 0.0f, 0, 1.0f);
	DrawSquareGridPattern(drawList, topLeft, bottomRight, IM_COL32(18, 18, 18, heroTexture != nullptr ? 116 : 180), 26.0f);
	DrawSquareGridPattern(drawList, topLeft, bottomRight, IM_COL32(34, 34, 34, heroTexture != nullptr ? 72 : 124), 52.0f);
	constexpr const char* authorLabel = "ORIGIN // HYPERGRYPH";
	const float authorLabelWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, authorLabel);
	drawList->AddRectFilled(ImVec2(topLeft.x + 10.0f, topLeft.y + 10.0f), ImVec2(topLeft.x + authorLabelWidth + 34.0f, topLeft.y + 28.0f), IM_COL32(0, 0, 0, 158));
	drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(topLeft.x + 18.0f, topLeft.y + 12.0f), ToColor(kBracketWhite), authorLabel);
}