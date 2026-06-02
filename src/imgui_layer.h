#pragma once

#include <Windows.h>
#include <d3d11.h>

#include <array>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <imgui.h>

#include "mods_service.h"
#include "switch_service.h"

#ifndef ENDLAUNCHER_UI_SCALE
#define ENDLAUNCHER_UI_SCALE 1.0f
#endif

class ImGuiLayer
{
public:
	static constexpr float UiScaleMultiplier = ENDLAUNCHER_UI_SCALE;
	static_assert(UiScaleMultiplier > 0.0f, "ENDLAUNCHER_UI_SCALE must be greater than zero.");
	static constexpr LONG TopBarHeight = 48;

	bool Initialize(HWND windowHandle, ID3D11Device* device, ID3D11DeviceContext* deviceContext);
	void Shutdown();

	void BeginFrame();
	void EndFrame();
	void Render();
	void RenderDrawData();
	bool IsPointInTopBarButton(POINT clientPoint) const;
	bool ShouldMinimizeToTrayOnClose() const;

	static bool HandleMessage(HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);

private:
	struct Fonts
	{
		ImFont* branding = nullptr;
		ImFont* telemetry = nullptr;
		ImFont* revision = nullptr;
	};

	struct ModsPreviewTexture
	{
		std::filesystem::path sourcePath;
		ID3D11Texture2D* texture = nullptr;
		ID3D11ShaderResourceView* shaderResourceView = nullptr;
		ImVec2 size{};
	};

	struct ConfigState
	{
		enum class CloseBehavior
		{
			MinimizeToTray,
			CloseLauncher
		};

		ConfigState();
		bool operator==(const ConfigState& other) const
		{
			return gamePathBuffer == other.gamePathBuffer
				&& launchArgsBuffer == other.launchArgsBuffer
				&& localeCode == other.localeCode
				&& forceDx11Mode == other.forceDx11Mode
				&& autoStartOnBoot == other.autoStartOnBoot
				&& closeBehavior == other.closeBehavior
				&& bandwidthLimitEnabled == other.bandwidthLimitEnabled
				&& bandwidthLimitMbps == other.bandwidthLimitMbps;
		}

		std::array<char, 512> gamePathBuffer{};
		std::array<char, 512> launchArgsBuffer{};
		std::array<char, 32> localeCode{};
		bool forceDx11Mode = false;
		bool autoStartOnBoot = false;
		CloseBehavior closeBehavior = CloseBehavior::MinimizeToTray;
		bool bandwidthLimitEnabled = true;
		int bandwidthLimitMbps = 48;
	};

	struct SwitchProfileSlot
	{
		std::string id;
		std::string name;
		long long lastCapturedUnix = 0;
	};

	struct SwitchState
	{
		int activeChannelIndex = 0;
		int selectedChannelIndex = 0;
		int activeProfileIndex = 0;
		int selectedProfileIndex = 0;
		bool autoLogin = true;
		bool rememberToken = true;
		int revision = 64;
		std::vector<SwitchProfileSlot> profiles;
	};

	struct LaunchReleaseEntry
	{
		std::string version;
		std::string title;
		std::string notes;
		std::string publishedLabel;
		std::string releaseUrl;
	};

	bool LoadFonts();
	bool LoadConfigState();
	bool LoadLocalePack(const char* localeCode);
	bool SaveConfigState(const ConfigState& state) const;
	bool SaveSwitchState(const SwitchState& state) const;
	void SaveLayoutState();
	void SetConfigLocale(ConfigState& state, const char* localeCode);
	const char* GetLocalizedText(const char* key, const char* fallback) const;
	const char* GetActiveLocaleCode() const;
	void RequestSidebarSelection(int index);
	void UpdatePageTransition(float deltaTime);
	float GetWorkspaceTransitionOverlayAlpha() const;
	void PollSwitchService();
	void EnsureLaunchReleaseFeed();
	void PollLaunchReleaseFeed();
	bool BeginSwitchApplyOperation(bool launchAfterApply);
	bool BeginSwitchCaptureOperation();
	void BuildDefaultDockLayout(int pageIndex, ImGuiID dockspaceId, const ImVec2& dockspaceSize);
	void RenderTopBar();
	void RenderSidebar();
	void RenderSidebarItem(int index, const char* icon, const char* label, const char* subLabel);
	void RenderBottomStatusBar();
	void RenderWorkspace();
	void RenderDockspacePanels(int pageIndex);
	void RenderStartGamePanel();
	void RenderSilentVerdictPanel();
	void RenderRuntimeConfigPanel();
	void RenderRuntimeFlagsPanel();
	void RenderCloseBehaviorPanel();
	void RenderNetworkBandwidthPanel();
	void RenderModsCommunityWorkshopPanel();
	void RenderModsSystemStatusPanel();
	void RenderModsIntegrityChecklistPanel();
	void RenderManagementInstalledModulesPanel();
	void RenderSwitchCurrentLoadoutPanel();
	void RenderSwitchDistributionChannelsPanel();
	void RenderSwitchOperatorRosterPanel();
	void RenderSwitchSessionControlsPanel();
	void RenderSwitchRecentLogPanel();
	void RenderAboutSystemPanel();
	void RenderVersionLegalPanel();
	void RenderConfigControlRow();
	void RenderOperationsPanel();
	void RenderOpImage(const ImVec2& topLeft, const ImVec2& size);
	void BrowseForExecutablePath();
	std::filesystem::path BrowseForFolderPath(const std::filesystem::path& initialDirectory = {});
	void ReleaseModsPreviewTextures();
	ModsPreviewTexture* EnsureModsPreviewTexture(int modId, const std::filesystem::path& sourcePath);
	void RenderWindowControlButton(const char* id, const char* label, const ImVec2& size, ImU32 backgroundColor, ImU32 hoverColor, HWND windowHandle, UINT action, RECT& buttonBounds, bool usePowerIcon = false);
	void UpdateTopBarButtonBounds(const ImVec2& min, const ImVec2& max, RECT& destination);
	void PrepareSwitchStateFrame();
	void EnsureDefaultSwitchProfiles();
	int ClampSwitchProfileIndex(int value) const;
	const SwitchProfileSlot& ResolveSwitchProfile(int index) const;
	SwitchProfileSlot& ResolveSwitchProfile(int index);
	int FindSwitchProfileIndexById(std::string_view id) const;
	std::string GenerateSwitchProfileId() const;
	void MarkSwitchProfileCaptured(std::string_view id, long long capturedAtUnix);
	void PushSwitchLogEntry(const std::string& text);
	const char* GetSwitchActiveProfileCode() const;
	const char* GetSwitchActiveChannelCode() const;
	const char* GetSwitchProfileSlotCode(int index) const;

	HWND m_windowHandle = nullptr;
	ID3D11Device* m_device = nullptr;
	Fonts m_fonts{};
	RECT m_minimizeButtonRect{};
	RECT m_closeButtonRect{};
	int m_selectedSidebarIndex = 0;
	int m_targetSidebarIndex = 0;
	int m_activePageIndex = 0;
	float m_sidebarHighlightIndex = 0.0f;
	float m_pageTransitionProgress = 1.0f;
	bool m_launchDockBuilt = false;
	bool m_modsDockBuilt = false;
	bool m_managementDockBuilt = false;
	bool m_switchDockBuilt = false;
	bool m_configDockBuilt = false;
	bool m_hasSavedLayout = false;
	ImGuiID m_workspaceDockId = 0;
	ImGuiID m_launchDockId = 0;
	ImGuiID m_modsDockId = 0;
	ImGuiID m_managementDockId = 0;
	ImGuiID m_switchDockId = 0;
	ImGuiID m_configDockId = 0;
	ImVec2 m_workspacePosition{};
	ImVec2 m_workspaceSize{};
	ImVec2 m_workspaceFadePosition{};
	ImVec2 m_workspaceFadeSize{};
	std::filesystem::path m_basePath;
	std::string m_imguiIniPath;
	std::string m_configIniPath;
	std::string m_activeLocaleCode = "en";
	std::unordered_map<std::string, std::string> m_localeEntries;
	std::array<char, 128> m_modSearchBuffer{};
	int m_modsFilterIndex = 0;
	std::string m_modsFilterKey;
	ImVec2 m_modsFilterHighlightMin{};
	ImVec2 m_modsFilterHighlightMax{};
	float m_modsFilterTransitionProgress = 1.0f;
	int m_modsFilterTransitionDirection = 1;
	bool m_modsFilterHighlightReady = false;
	int m_modsFilteredPageIndex = 1;
	bool m_modsShowNsfw = false;
	int m_modsRenderedPageIndex = 0;
	std::string m_modsRenderedViewKey;
	std::string m_modsFilteredPageCacheKey;
	ModsCatalogPageSlice m_modsFilteredPageCache{};
	int m_modsSelectedCard = 0;
	int m_modsPreviewLoadFrame = -1;
	int m_modsPreviewLoadsThisFrame = 0;
	std::array<char, 128> m_managementSearchBuffer{};
	int m_managementFilterIndex = 0;
	std::string m_managementFilterKey;
	bool m_managementShowDisabled = false;
	std::unordered_set<int> m_managementSelectedMods;
	float m_modsLastSyncTime = -1000.0f;
	std::unique_ptr<ModsService> m_modsService;
	std::unique_ptr<SwitchService> m_switchService;
	std::unordered_map<int, ModsPreviewTexture> m_modsPreviewTextures;
	ConfigState m_configState{};
	ConfigState m_appliedConfigState{};
	SwitchState m_switchState{};
	std::vector<std::string> m_switchLogEntries;
	std::array<char, 128> m_switchProfileNameBuffer{};
	int m_switchProfileEditIndex = -1;
	int m_switchProfileDeleteIndex = -1;
	bool m_switchProfileRenameMode = false;
	bool m_launchWithModLoader = false;
	std::future<std::string> m_launchReleasePayloadTask;
	std::vector<LaunchReleaseEntry> m_launchReleaseEntries;
	std::string m_launchReleaseError;
	bool m_launchReleaseLoading = false;
	bool m_launchReleaseRequested = false;
};
