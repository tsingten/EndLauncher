#pragma once

#include "imgui_layer.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

#include <imgui_internal.h>

namespace imgui_layer::detail
{
	inline constexpr float kTopBarHeight = static_cast<float>(ImGuiLayer::TopBarHeight);
	inline constexpr float kWindowControlButtonWidth = 46.0f;
	inline constexpr float kSidebarWidth = 180.0f;
	inline constexpr float kSidebarItemHeight = 45.0f;
	inline constexpr float kSidebarBottomSectionHeight = 70.0f;
	inline constexpr float kBottomStatusBarHeight = 25.0f;
	inline constexpr float kBottomStatusBarSeam = 1.0f;
	inline constexpr float kWorkspacePadding = 12.0f;
	inline constexpr float kBrandingFontSizeBase = 22.0f;
	inline constexpr float kTelemetryFontSizeBase = 14.0f;
	inline constexpr float kRevisionFontSizeBase = 13.0f;
	inline float kBrandingFontSize = kBrandingFontSizeBase;
	inline float kTelemetryFontSize = kTelemetryFontSizeBase;
	inline float kRevisionFontSize = kRevisionFontSizeBase;
	inline constexpr float kPanelPatternSpacing = 18.0f;
	inline constexpr float kConfigToolbarHeight = 46.0f;
	inline constexpr int kSidebarModsIndex = 1;
	inline constexpr int kSidebarManagementIndex = 2;
	inline constexpr int kSidebarSwitchIndex = 3;
	inline constexpr int kSidebarConfigIndex = 4;
	inline constexpr int kPageLaunch = 0;
	inline constexpr int kPageMods = 1;
	inline constexpr int kPageManagement = 2;
	inline constexpr int kPageSwitch = 3;
	inline constexpr int kPageConfig = 4;

	inline constexpr ImVec4 kMainBackground = ImVec4(11.0f / 255.0f, 11.0f / 255.0f, 11.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kSidebarBackground = ImVec4(14.0f / 255.0f, 14.0f / 255.0f, 14.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kBottomBarBackground = ImVec4(9.0f / 255.0f, 9.0f / 255.0f, 9.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kDividerColor = ImVec4(26.0f / 255.0f, 26.0f / 255.0f, 26.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kAccentOrange = ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 1.0f);
	inline constexpr ImVec4 kMutedGray = ImVec4(136.0f / 255.0f, 136.0f / 255.0f, 136.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kHeaderGray = ImVec4(68.0f / 255.0f, 68.0f / 255.0f, 68.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kSubLabelGray = ImVec4(102.0f / 255.0f, 102.0f / 255.0f, 102.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kWarningOrange = ImVec4(217.0f / 255.0f, 119.0f / 255.0f, 54.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kActiveWhite = ImVec4(229.0f / 255.0f, 229.0f / 255.0f, 229.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kHoverGray = ImVec4(34.0f / 255.0f, 34.0f / 255.0f, 34.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kSidebarItemHover = ImVec4(26.0f / 255.0f, 26.0f / 255.0f, 26.0f / 255.0f, 0.72f);
	inline constexpr ImVec4 kSidebarItemActive = ImVec4(34.0f / 255.0f, 34.0f / 255.0f, 34.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kHoverRed = ImVec4(163.0f / 255.0f, 0.0f, 0.0f, 1.0f);
	inline constexpr ImVec4 kLatencyGreen = ImVec4(0.0f, 1.0f, 0.0f, 1.0f);
	inline constexpr ImVec4 kPanelBackground = ImVec4(8.0f / 255.0f, 8.0f / 255.0f, 8.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kPanelButtonText = ImVec4(16.0f / 255.0f, 16.0f / 255.0f, 16.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kWorkspaceBackground = ImVec4(16.0f / 255.0f, 16.0f / 255.0f, 16.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kConfigPanelBackground = ImVec4(13.0f / 255.0f, 13.0f / 255.0f, 13.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kPureBlack = ImVec4(5.0f / 255.0f, 5.0f / 255.0f, 5.0f / 255.0f, 1.0f);
	inline constexpr ImVec4 kBracketWhite = ImVec4(0.92f, 0.92f, 0.92f, 1.0f);

	inline void ApplyDockedPanelWindowClass()
	{
		ImGuiWindowClass windowClass{};
		windowClass.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_AutoHideTabBar;
		ImGui::SetNextWindowClass(&windowClass);
	}

	inline void ApplyFontScale(float fontScale)
	{
		const float clampedScale = std::clamp(fontScale, 1.0f, 1.35f);
		kBrandingFontSize = std::round(kBrandingFontSizeBase * clampedScale);
		kTelemetryFontSize = std::round(kTelemetryFontSizeBase * clampedScale);
		kRevisionFontSize = std::round(kRevisionFontSizeBase * clampedScale);
	}

	bool HasArgumentToken(const char* arguments, std::string_view token);
	void ToggleArgumentToken(char* arguments, size_t argumentsSize, std::string_view token);
	bool DoesExecutablePathExist(const char* path);
	ImU32 ToColor(const ImVec4& color);
	ImFont* LoadFontIfExists(ImGuiIO& io, const char* path, float size);
	void DrawDiagonalLinePattern(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, ImU32 color, float spacing);
	void DrawSquareGridPattern(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, ImU32 color, float spacing);
	ImVec4 LerpColor(const ImVec4& from, const ImVec4& to, float amount);
	std::string GetDirectoryLabel(const char* executablePath);
	void DrawFolderIcon(ImDrawList* drawList, const ImVec2& min, ImU32 color);
	void DrawChipIcon(ImDrawList* drawList, const ImVec2& min, ImU32 color);
	void DrawPulseIcon(ImDrawList* drawList, const ImVec2& min, ImU32 color);
	void ActivatePanelGrabZone(const char* id, float height = 24.0f);
	bool DockNodeHasLayout(const ImGuiDockNode* dockNode);
	float MeasureTextWidth(ImFont* font, float fontSize, const char* text);
	ImVec4 WithAlpha(const ImVec4& color, float alpha);
	float DrawConfigPanelHeader(ImFont* titleFont, ImFont* tagFont, const char* title, const char* tag, const ImVec4& titleColor = kActiveWhite, const ImVec4& tagColor = kSubLabelGray);
	bool RenderToggleSwitch(const char* id, bool* value, const ImVec2& size);
	bool RenderBandwidthSlider(const char* id, int* value, int minValue, int maxValue, const ImVec2& size, bool enabled, ImFont* tickFont);
	void DrawRefreshGlyph(ImDrawList* drawList, const ImVec2& center, ImU32 color);
	void DrawSaveGlyph(ImDrawList* drawList, const ImVec2& topLeft, ImU32 color);
	void DrawDocumentGlyph(ImDrawList* drawList, const ImVec2& topLeft, ImU32 color);
	void DrawChevronRight(ImDrawList* drawList, const ImVec2& center, ImU32 color);
	void DrawPowerGlyph(ImDrawList* drawList, const ImVec2& center, ImU32 color);
}