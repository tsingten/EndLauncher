#include "imgui_layer_internal.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

using namespace imgui_layer::detail;

namespace
{
	constexpr float kSwitchActionButtonHeight = 32.0f;
	constexpr float kSwitchSectionGap = 10.0f;
	constexpr float kSwitchLoadoutTileHeight = 56.0f;
	constexpr float kSwitchChannelCardHeight = 126.0f;
	constexpr float kSwitchProfileRowHeight = 58.0f;
	constexpr int kMaxSwitchProfileSlots = 24;
	constexpr ImVec4 kSwitchPanelFill = ImVec4(12.0f / 255.0f, 12.0f / 255.0f, 12.0f / 255.0f, 1.0f);
	constexpr ImVec4 kSwitchCardFill = ImVec4(14.0f / 255.0f, 14.0f / 255.0f, 14.0f / 255.0f, 1.0f);
	constexpr ImVec4 kSwitchCardHover = ImVec4(20.0f / 255.0f, 20.0f / 255.0f, 20.0f / 255.0f, 1.0f);
	constexpr ImVec4 kSwitchGold = ImVec4(1.0f, 190.0f / 255.0f, 0.0f, 1.0f);
	constexpr ImVec4 kSwitchPink = ImVec4(1.0f, 92.0f / 255.0f, 170.0f / 255.0f, 1.0f);
	constexpr ImVec4 kSwitchGreen = ImVec4(95.0f / 255.0f, 230.0f / 255.0f, 110.0f / 255.0f, 1.0f);
	constexpr ImVec4 kSwitchBlue = ImVec4(112.0f / 255.0f, 176.0f / 255.0f, 1.0f, 1.0f);

	struct SwitchChannel
	{
		const char* code;
		const char* title;
		const char* region;
		const char* build;
		const char* ping;
		const char* size;
		const char* badge;
		const char* action;
		ImVec4 accent;
		bool installed;
		bool degraded;
	};

	struct DefaultSwitchProfile
	{
		const char* id;
		const char* name;
	};

	struct SwitchProfileRowData
	{
		const char* code;
		const char* name;
		const char* subtitle;
		const char* idLabel;
		const char* timestampLabel;
		const char* stateLabel;
		ImVec4 accent;
		bool hasSnapshot = false;
		bool isNullSlot = false;
	};

	const std::array<SwitchChannel, 4> kSwitchChannels = {{
		{ "CN", "OFFICIAL // CN", "China - Mainland", "0.4.21", "14ms", "12.5G", "OFFICIAL", "INSTALLED", kAccentOrange, true, false },
		{ "BIL", "BILIBILI EDITION", "China - Bilibili distro", "0.4.21-b", "22ms", "12.8G", "PARTNER", "INSTALLED", kSwitchPink, true, false },
		{ "EN", "INTERNATIONAL", "Global - EN/JP/KR", "0.4.20", "84ms", "13.2G", "GLOBAL", "DOWNLOAD", kSwitchGold, false, false },
		{ "GP", "GOOGLE PLAY", "Android - GP distro", "0.4.19", "142ms", "9.6G", "MOBILE", "DOWNLOAD", kMutedGray, false, true }
	}};

	const std::array<DefaultSwitchProfile, 4> kDefaultSwitchProfiles = {{
		{ "AX", "AXIS-07" },
		{ "NU", "NULL-OPERATOR" },
		{ "TA", "TALOS-9" },
		{ "SI", "SILENCE-2" }
	}};

	const std::array<ImVec4, 4> kSwitchProfilePalette = {{
		kAccentOrange,
		kSwitchBlue,
		kSwitchPink,
		kSwitchGold
	}};

	int ClampSwitchIndex(int value, int count)
	{
		return std::clamp(value, 0, (std::max)(0, count - 1));
	}

	const SwitchChannel& ResolveChannel(int index)
	{
		return kSwitchChannels[ClampSwitchIndex(index, static_cast<int>(kSwitchChannels.size()))];
	}

	bool IsNullSwitchProfileId(std::string_view profileId)
	{
		return profileId == "NU";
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

	std::string CompactSwitchBadgeCode(const char* text)
	{
		std::string code = text != nullptr ? std::string(text) : std::string();
		if (code.size() > 2)
		{
			code.resize(2);
		}
		return code;
	}

	ImVec2 MeasureTextSize(ImFont* font, float fontSize, const char* text)
	{
		if (text == nullptr || text[0] == '\0')
		{
			return ImVec2(0.0f, 0.0f);
		}

		if (font != nullptr)
		{
			return font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text);
		}

		return ImGui::CalcTextSize(text);
	}

	void DrawCenteredBadgeLabel(ImDrawList* drawList, ImFont* font, float fontSize, const ImVec2& min, const ImVec2& max, ImU32 color, const char* text)
	{
		if (text == nullptr || text[0] == '\0')
		{
			return;
		}

		const ImVec2 textSize = MeasureTextSize(font, fontSize, text);
		const ImVec2 textPos = ImVec2(
			std::round(min.x + ((max.x - min.x) - textSize.x) * 0.5f),
			std::round(min.y + ((max.y - min.y) - textSize.y) * 0.5f));
		drawList->AddText(font, fontSize, textPos, color, text);
	}

	std::string FormatClockLabel()
	{
		std::time_t now = std::time(nullptr);
		std::tm timeInfo{};
		if (localtime_s(&timeInfo, &now) != 0)
		{
			return "--:--";
		}

		char buffer[16] = {};
		strftime(buffer, sizeof(buffer), "%H:%M", &timeInfo);
		return buffer;
	}

	void PushSwitchLog(std::vector<std::string>& logEntries, const std::string& text)
	{
		logEntries.insert(logEntries.begin(), "[" + FormatClockLabel() + "] " + text);
		if (logEntries.size() > 6)
		{
			logEntries.resize(6);
		}
	}

	std::string TrimSwitchProfileName(std::string_view text)
	{
		const size_t first = text.find_first_not_of(" \t\r\n");
		if (first == std::string_view::npos)
		{
			return {};
		}

		const size_t last = text.find_last_not_of(" \t\r\n");
		return std::string(text.substr(first, last - first + 1));
	}

	template <size_t N>
	void CopyTextToBuffer(std::array<char, N>& destination, std::string_view source)
	{
		strncpy_s(destination.data(), destination.size(), std::string(source).c_str(), _TRUNCATE);
	}

	std::string BuildSwitchProfileBadgeCode(std::string_view name, std::string_view fallbackId)
	{
		std::string code;
		bool takeNextCharacter = true;
		for (char character : name)
		{
			const unsigned char value = static_cast<unsigned char>(character);
			if (std::isalnum(value) != 0)
			{
				if (takeNextCharacter)
				{
					code.push_back(static_cast<char>(std::toupper(value)));
					if (code.size() == 2)
					{
						return code;
					}
				}
				takeNextCharacter = false;
			}
			else
			{
				takeNextCharacter = true;
			}
		}

		for (char character : fallbackId)
		{
			const unsigned char value = static_cast<unsigned char>(character);
			if (std::isalnum(value) == 0)
			{
				continue;
			}

			code.push_back(static_cast<char>(std::toupper(value)));
			if (code.size() == 2)
			{
				return code;
			}
		}

		if (code.empty())
		{
			return "??";
		}

		return code;
	}

	std::string FormatSwitchCaptureTimestamp(long long unixTimestamp)
	{
		if (unixTimestamp <= 0)
		{
			return "CAPTURED EARLIER";
		}

		std::time_t rawTime = static_cast<std::time_t>(unixTimestamp);
		std::tm timeInfo{};
		if (localtime_s(&timeInfo, &rawTime) != 0)
		{
			return "CAPTURED EARLIER";
		}

		char buffer[32] = {};
		strftime(buffer, sizeof(buffer), "%Y.%m.%d - %H:%M", &timeInfo);
		return buffer;
	}

	ImVec4 ResolveSwitchProfileAccent(int index, bool isNullSlot)
	{
		if (isNullSlot)
		{
			return kWarningOrange;
		}

		return kSwitchProfilePalette[static_cast<size_t>(index) % kSwitchProfilePalette.size()];
	}

	void EnsureSwitchLogDefaults(std::vector<std::string>& logEntries, std::string_view channelTitle, std::string_view profileName)
	{
		if (!logEntries.empty())
		{
			return;
		}

		logEntries.push_back("[--:--] session restored // " + std::string(channelTitle) + " + " + std::string(profileName));
		logEntries.push_back("[--:--] token cache verified // auto-login ready");
		logEntries.push_back("[--:--] earlier entries archived");
	}

	bool DrawSwitchButton(const char* id, const char* label, const ImVec2& size, bool accent, bool enabled, ImFont* font)
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 buttonMin = ImGui::GetCursorScreenPos();
		const ImVec2 buttonMax = ImVec2(buttonMin.x + size.x, buttonMin.y + size.y);
		ImGui::InvisibleButton(id, size);
		const bool hovered = enabled && ImGui::IsItemHovered();
		const bool clicked = enabled && ImGui::IsItemClicked(ImGuiMouseButton_Left);
		const ImVec4 fillColor = !enabled
			? ImVec4(20.0f / 255.0f, 20.0f / 255.0f, 20.0f / 255.0f, 1.0f)
			: (accent
				? (hovered ? ImVec4(1.0f, 112.0f / 255.0f, 24.0f / 255.0f, 1.0f) : kAccentOrange)
				: (hovered ? kHoverGray : ImVec4(18.0f / 255.0f, 18.0f / 255.0f, 18.0f / 255.0f, 1.0f)));
		const ImVec4 borderColor = !enabled ? kDividerColor : (accent ? kAccentOrange : WithAlpha(kActiveWhite, 0.38f));
		const ImVec4 textColor = !enabled ? kMutedGray : (accent ? kPanelButtonText : kActiveWhite);
		drawList->AddRectFilled(buttonMin, buttonMax, ToColor(fillColor));
		drawList->AddRect(buttonMin, buttonMax, ToColor(borderColor), 0.0f, 0, 1.0f);
		if (accent && enabled)
		{
			DrawDiagonalLinePattern(drawList, ImVec2(buttonMin.x + 1.0f, buttonMin.y + 1.0f), ImVec2(buttonMax.x - 1.0f, buttonMax.y - 1.0f), IM_COL32(20, 20, 20, 76), 9.0f);
		}

		const float textWidth = MeasureTextWidth(font, kRevisionFontSize, label);
		drawList->AddText(font, kRevisionFontSize, ImVec2(buttonMin.x + (std::max)(8.0f, (size.x - textWidth) * 0.5f), buttonMin.y + std::round((size.y - kRevisionFontSize) * 0.5f) - 1.0f), ToColor(textColor), label);
		return clicked;
	}

	void DrawSectionChrome(const char* title, const char* rightLabel, ImFont* font)
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 cursor = ImGui::GetCursorScreenPos();
		const float width = ImGui::GetContentRegionAvail().x;
		drawList->AddRectFilled(cursor, ImVec2(cursor.x + 6.0f, cursor.y + 6.0f), ToColor(kAccentOrange));
		drawList->AddText(font, kRevisionFontSize, ImVec2(cursor.x + 14.0f, cursor.y - 1.0f), ToColor(kActiveWhite), title);
		if (rightLabel != nullptr && rightLabel[0] != '\0')
		{
			const float labelWidth = MeasureTextWidth(font, kRevisionFontSize, rightLabel);
			drawList->AddText(font, kRevisionFontSize, ImVec2(cursor.x + width - labelWidth, cursor.y - 1.0f), ToColor(kSubLabelGray), rightLabel);
		}
		ImGui::Dummy(ImVec2(0.0f, 22.0f));
	}

	bool BeginSwitchSection(const char* id, const ImVec2& size, const char* title, const char* rightLabel, ImFont* font)
	{
		ImGui::PushStyleColor(ImGuiCol_ChildBg, kSwitchPanelFill);
		ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
		const bool visible = ImGui::BeginChild(id, size, true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(2);
		if (visible)
		{
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			const ImVec2 min = ImGui::GetWindowPos();
			const ImVec2 max = ImVec2(min.x + ImGui::GetWindowSize().x, min.y + ImGui::GetWindowSize().y);
			drawList->AddRectFilled(min, max, ToColor(kSwitchPanelFill));
			drawList->AddRect(min, max, ToColor(kDividerColor), 0.0f, 0, 1.0f);
			DrawSectionChrome(title, rightLabel, font);
		}
		return visible;
	}

	void EndSwitchSection()
	{
		ImGui::EndChild();
	}

	void DrawLoadoutTile(const char* id, const char* code, const char* title, const char* detail, const char* status, const ImVec4& accent, const ImVec2& size, ImFont* telemetryFont, ImFont* revisionFont)
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 tileMin = ImGui::GetCursorScreenPos();
		const ImVec2 tileMax = ImVec2(tileMin.x + size.x, tileMin.y + size.y);
		const std::string badgeCode = CompactSwitchBadgeCode(code);
		ImGui::InvisibleButton(id, size);
		drawList->AddRectFilled(tileMin, tileMax, ToColor(kSwitchCardFill));
		drawList->AddRect(tileMin, tileMax, ToColor(WithAlpha(accent, 0.72f)), 0.0f, 0, 1.0f);
		const ImVec2 badgeMin = ImVec2(tileMin.x + 12.0f, tileMin.y + 14.0f);
		const ImVec2 badgeMax = ImVec2(badgeMin.x + 28.0f, badgeMin.y + 28.0f);
		drawList->AddRect(badgeMin, badgeMax, ToColor(accent), 0.0f, 0, 1.4f);
		DrawCenteredBadgeLabel(drawList, revisionFont, kRevisionFontSize, badgeMin, badgeMax, ToColor(accent), badgeCode.c_str());
		const float textX = badgeMax.x + 12.0f;
		drawList->AddText(revisionFont, kRevisionFontSize, ImVec2(textX, tileMin.y + 10.0f), ToColor(kSubLabelGray), title);
		drawList->AddText(telemetryFont, kTelemetryFontSize, ImVec2(textX, tileMin.y + 26.0f), ToColor(kActiveWhite), detail, nullptr, (std::max)(64.0f, size.x - 150.0f));
		const float statusWidth = MeasureTextWidth(revisionFont, kRevisionFontSize, status);
		drawList->AddText(revisionFont, kRevisionFontSize, ImVec2(tileMax.x - statusWidth - 12.0f, tileMin.y + 18.0f), ToColor(accent), status);
	}

	void DrawMetric(ImDrawList* drawList, ImFont* labelFont, ImFont* valueFont, const ImVec2& origin, const char* label, const char* value, const ImVec4& color)
	{
		drawList->AddText(labelFont, kRevisionFontSize, origin, ToColor(kSubLabelGray), label);
		drawList->AddText(valueFont, kRevisionFontSize, ImVec2(origin.x, origin.y + 14.0f), ToColor(color), value);
	}

	bool DrawChannelCard(const char* id, const SwitchChannel& channel, const ImVec2& size, bool selected, bool active, ImFont* telemetryFont, ImFont* revisionFont)
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 cardMin = ImGui::GetCursorScreenPos();
		const ImVec2 cardMax = ImVec2(cardMin.x + size.x, cardMin.y + size.y);
		const std::string iconCode = CompactSwitchBadgeCode(channel.code);
		ImGui::InvisibleButton(id, size);
		const bool hovered = ImGui::IsItemHovered();
		const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
		const ImVec4 borderColor = selected ? channel.accent : (hovered ? WithAlpha(channel.accent, 0.62f) : kDividerColor);
		const ImVec4 fillColor = hovered ? kSwitchCardHover : kSwitchCardFill;
		drawList->AddRectFilled(cardMin, cardMax, ToColor(fillColor));
		drawList->AddRect(cardMin, cardMax, ToColor(borderColor), 0.0f, 0, selected ? 2.0f : 1.0f);
		DrawDiagonalLinePattern(drawList, ImVec2(cardMin.x + 1.0f, cardMin.y + 1.0f), ImVec2(cardMax.x - 1.0f, cardMin.y + 44.0f), IM_COL32(38, 38, 38, 130), 12.0f);
		if (active)
		{
			drawList->AddRectFilled(ImVec2(cardMin.x, cardMin.y), ImVec2(cardMin.x + 3.0f, cardMax.y), ToColor(channel.accent));
		}

		const ImVec2 iconMin = ImVec2(cardMin.x + 12.0f, cardMin.y + 16.0f);
		const ImVec2 iconMax = ImVec2(iconMin.x + 38.0f, iconMin.y + 38.0f);
		drawList->AddRect(iconMin, iconMax, ToColor(channel.accent), 0.0f, 0, 1.5f);
		DrawCenteredBadgeLabel(drawList, telemetryFont, kTelemetryFontSize, iconMin, iconMax, ToColor(channel.accent), iconCode.c_str());

		const float badgeWidth = MeasureTextWidth(revisionFont, kRevisionFontSize, channel.badge) + 16.0f;
		const ImVec2 badgeMin = ImVec2(cardMax.x - badgeWidth - 10.0f, cardMin.y + 14.0f);
		const ImVec2 badgeMax = ImVec2(badgeMin.x + badgeWidth, badgeMin.y + 18.0f);
		drawList->AddRect(badgeMin, badgeMax, ToColor(WithAlpha(channel.accent, 0.74f)), 0.0f, 0, 1.0f);
		DrawCenteredBadgeLabel(drawList, revisionFont, kRevisionFontSize, badgeMin, badgeMax, ToColor(channel.accent), channel.badge);

		const float bodyTop = cardMin.y + 62.0f;
		drawList->AddText(telemetryFont, kTelemetryFontSize, ImVec2(cardMin.x + 12.0f, bodyTop), ToColor(kActiveWhite), channel.title, nullptr, size.x - 24.0f);
		drawList->AddText(revisionFont, kRevisionFontSize, ImVec2(cardMin.x + 12.0f, bodyTop + 18.0f), ToColor(kSubLabelGray), channel.region, nullptr, size.x - 24.0f);
		return clicked;
	}

	struct ProfileRowAction
	{
		bool selected = false;
		bool quickSwitch = false;
	};

	constexpr ImGuiWindowFlags kSwitchPanelFlags = ImGuiWindowFlags_NoTitleBar;

	bool BeginSwitchDockPanel(const char* windowName, ImGuiID dockId)
	{
		ImGui::SetNextWindowDockID(dockId, ImGuiCond_FirstUseEver);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
		ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
		ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
		return ImGui::Begin(windowName, nullptr, kSwitchPanelFlags);
	}

	void EndSwitchDockPanel()
	{
		ImGui::End();
		ImGui::PopStyleColor(2);
		ImGui::PopStyleVar(3);
	}

	ProfileRowAction DrawProfileRow(const char* id, const SwitchProfileRowData& profile, const ImVec2& size, bool selected, bool active, ImFont* telemetryFont, ImFont* revisionFont)
	{
		ProfileRowAction action;
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 rowCursor = ImGui::GetCursorPos();
		const ImVec2 rowMin = ImGui::GetCursorScreenPos();
		const ImVec2 rowMax = ImVec2(rowMin.x + size.x, rowMin.y + size.y);
		const std::string badgeCode = CompactSwitchBadgeCode(profile.code);
		ImGui::SetNextItemAllowOverlap();
		ImGui::InvisibleButton(id, size);
		const bool hovered = ImGui::IsItemHovered();
		if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
		{
			action.selected = true;
		}

		const ImVec4 rowFill = active
			? ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 0.12f)
			: (hovered ? kSwitchCardHover : kSwitchCardFill);
		drawList->AddRectFilled(rowMin, rowMax, ToColor(rowFill));
		drawList->AddRect(rowMin, rowMax, ToColor(selected ? profile.accent : kDividerColor), 0.0f, 0, selected ? 1.5f : 1.0f);
		if (active)
		{
			drawList->AddRectFilled(ImVec2(rowMin.x, rowMin.y), ImVec2(rowMin.x + 3.0f, rowMax.y), ToColor(profile.accent));
		}

		const ImVec2 badgeMin = ImVec2(rowMin.x + 12.0f, rowMin.y + 14.0f);
		const ImVec2 badgeMax = ImVec2(badgeMin.x + 30.0f, badgeMin.y + 30.0f);
		drawList->AddRect(badgeMin, badgeMax, ToColor(profile.accent), 0.0f, 0, 1.0f);
		DrawCenteredBadgeLabel(drawList, revisionFont, kRevisionFontSize, badgeMin, badgeMax, ToColor(profile.accent), badgeCode.c_str());

		const float textX = badgeMax.x + 12.0f;
		const float nameWidth = MeasureTextWidth(telemetryFont, kTelemetryFontSize, profile.name);
		drawList->AddText(telemetryFont, kTelemetryFontSize, ImVec2(textX, rowMin.y + 8.0f), ToColor(active ? kAccentOrange : kActiveWhite), profile.name);

		const float buttonWidth = active ? 78.0f : 86.0f;
		const bool canQuickSwitch = profile.isNullSlot || profile.hasSnapshot;
		const char* buttonLabel = active ? "ACTIVE" : (canQuickSwitch ? "SWITCH" : "EMPTY");
		const float buttonX = rowMax.x - buttonWidth - 12.0f;
		const float statusWidth = MeasureTextWidth(revisionFont, kRevisionFontSize, profile.stateLabel);
		const float levelWidth = MeasureTextWidth(revisionFont, kRevisionFontSize, profile.idLabel);
		const float lastSyncWidth = MeasureTextWidth(revisionFont, kRevisionFontSize, profile.timestampLabel);
		const float metricsY = rowMin.y + 13.0f;
		const float stateX = buttonX - 16.0f - statusWidth;
		const float metricsMinX = textX + (size.x > 880.0f ? 132.0f : 112.0f);
		float metricsLeft = buttonX - 16.0f;
		bool drawLevel = false;
		bool drawLastSync = false;
		const bool drawState = stateX >= metricsMinX;
		float levelX = 0.0f;
		float lastSyncX = 0.0f;
		if (size.x > 880.0f && drawState)
		{
			lastSyncX = stateX - 18.0f - lastSyncWidth;
			levelX = lastSyncX - 18.0f - levelWidth;
			if (levelX >= metricsMinX)
			{
				drawLevel = true;
				drawLastSync = true;
				metricsLeft = levelX;
			}
			else
			{
				levelX = stateX - 18.0f - levelWidth;
				if (levelX >= metricsMinX)
				{
					drawLevel = true;
					metricsLeft = levelX;
				}
				else
				{
					metricsLeft = stateX;
				}
			}
		}
		else if (size.x > 640.0f && drawState)
		{
			levelX = stateX - 18.0f - levelWidth;
			if (levelX >= metricsMinX)
			{
				drawLevel = true;
				metricsLeft = levelX;
			}
			else
			{
				metricsLeft = stateX;
			}
		}
		const float routeWrapWidth = (std::max)(90.0f, metricsLeft - textX - 16.0f);
		drawList->AddText(revisionFont, kRevisionFontSize, ImVec2(textX, rowMin.y + 28.0f), ToColor(kSubLabelGray), profile.subtitle, nullptr, routeWrapWidth);
		const ImVec4 stateColor = active
			? kAccentOrange
			: (profile.isNullSlot ? kWarningOrange : (profile.hasSnapshot ? kSwitchGreen : kMutedGray));
		if (size.x > 880.0f)
		{
			if (drawLevel)
			{
				drawList->AddText(revisionFont, kRevisionFontSize, ImVec2(levelX, metricsY), ToColor(kAccentOrange), profile.idLabel);
			}
			if (drawLastSync)
			{
				drawList->AddText(revisionFont, kRevisionFontSize, ImVec2(lastSyncX, metricsY), ToColor(kSubLabelGray), profile.timestampLabel);
			}
			if (drawState)
			{
				drawList->AddText(revisionFont, kRevisionFontSize, ImVec2(stateX, metricsY), ToColor(stateColor), profile.stateLabel);
			}
		}
		else if (size.x > 640.0f)
		{
			if (drawLevel)
			{
				drawList->AddText(revisionFont, kRevisionFontSize, ImVec2(levelX, metricsY), ToColor(kAccentOrange), profile.idLabel);
			}
			if (drawState)
			{
				drawList->AddText(revisionFont, kRevisionFontSize, ImVec2(stateX, metricsY), ToColor(stateColor), profile.stateLabel);
			}
		}

		ImGui::SetCursorScreenPos(ImVec2(buttonX, rowMin.y + 13.0f));
		if (DrawSwitchButton((std::string(id) + "Button").c_str(), buttonLabel, ImVec2(buttonWidth, 30.0f), active, !active && canQuickSwitch, revisionFont))
		{
			action.selected = true;
			action.quickSwitch = true;
		}
		ImGui::SetCursorPos(ImVec2(rowCursor.x, rowCursor.y + size.y));
		return action;
	}
}

void ImGuiLayer::EnsureDefaultSwitchProfiles()
{
	std::vector<SwitchProfileSlot> sanitizedProfiles;
	sanitizedProfiles.reserve(m_switchState.profiles.size() + kDefaultSwitchProfiles.size());
	for (const SwitchProfileSlot& slot : m_switchState.profiles)
	{
		const std::string trimmedId = TrimSwitchProfileName(slot.id);
		const std::string trimmedName = TrimSwitchProfileName(slot.name);
		if (trimmedId.empty())
		{
			continue;
		}

		const auto duplicate = std::find_if(sanitizedProfiles.begin(), sanitizedProfiles.end(), [&](const SwitchProfileSlot& existing)
		{
			return existing.id == trimmedId;
		});
		if (duplicate != sanitizedProfiles.end())
		{
			continue;
		}

		sanitizedProfiles.push_back({ trimmedId, trimmedName.empty() ? trimmedId : trimmedName, slot.lastCapturedUnix });
	}

	if (sanitizedProfiles.empty())
	{
		for (const DefaultSwitchProfile& slot : kDefaultSwitchProfiles)
		{
			sanitizedProfiles.push_back({ slot.id, slot.name, 0 });
		}
	}
	else if (std::none_of(sanitizedProfiles.begin(), sanitizedProfiles.end(), [](const SwitchProfileSlot& slot)
	{
		return IsNullSwitchProfileId(slot.id);
	}))
	{
		sanitizedProfiles.push_back({ "NU", "NULL-OPERATOR", 0 });
	}

	m_switchState.profiles = std::move(sanitizedProfiles);
}

int ImGuiLayer::ClampSwitchProfileIndex(int value) const
{
	return std::clamp(value, 0, (std::max)(0, static_cast<int>(m_switchState.profiles.size()) - 1));
}

const ImGuiLayer::SwitchProfileSlot& ImGuiLayer::ResolveSwitchProfile(int index) const
{
	return m_switchState.profiles[ClampSwitchProfileIndex(index)];
}

ImGuiLayer::SwitchProfileSlot& ImGuiLayer::ResolveSwitchProfile(int index)
{
	return m_switchState.profiles[ClampSwitchProfileIndex(index)];
}

int ImGuiLayer::FindSwitchProfileIndexById(std::string_view id) const
{
	for (size_t index = 0; index < m_switchState.profiles.size(); ++index)
	{
		if (m_switchState.profiles[index].id == id)
		{
			return static_cast<int>(index);
		}
	}

	return -1;
}

std::string ImGuiLayer::GenerateSwitchProfileId() const
{
	for (int candidate = 1; candidate <= 9999; ++candidate)
	{
		char buffer[16] = {};
		sprintf_s(buffer, candidate < 100 ? "P%02d" : "P%03d", candidate);
		if (FindSwitchProfileIndexById(buffer) < 0)
		{
			return buffer;
		}
	}

	return "P" + std::to_string(m_switchState.profiles.size() + 1);
}

void ImGuiLayer::MarkSwitchProfileCaptured(std::string_view id, long long capturedAtUnix)
{
	const int profileIndex = FindSwitchProfileIndexById(id);
	if (profileIndex >= 0)
	{
		ResolveSwitchProfile(profileIndex).lastCapturedUnix = capturedAtUnix;
	}
}

void ImGuiLayer::PrepareSwitchStateFrame()
{
	EnsureDefaultSwitchProfiles();
	m_switchState.activeChannelIndex = ClampSwitchIndex(m_switchState.activeChannelIndex, static_cast<int>(kSwitchChannels.size()));
	m_switchState.selectedChannelIndex = ClampSwitchIndex(m_switchState.selectedChannelIndex, static_cast<int>(kSwitchChannels.size()));
	m_switchState.activeProfileIndex = ClampSwitchProfileIndex(m_switchState.activeProfileIndex);
	m_switchState.selectedProfileIndex = ClampSwitchProfileIndex(m_switchState.selectedProfileIndex);
	EnsureSwitchLogDefaults(m_switchLogEntries, ResolveChannel(m_switchState.activeChannelIndex).title, ResolveSwitchProfile(m_switchState.activeProfileIndex).name);
}

void ImGuiLayer::PushSwitchLogEntry(const std::string& text)
{
	PushSwitchLog(m_switchLogEntries, text);
}

void ImGuiLayer::RenderSwitchCurrentLoadoutPanel()
{
	PrepareSwitchStateFrame();
	int activeChannelIndex = m_switchState.activeChannelIndex;
	int activeProfileIndex = m_switchState.activeProfileIndex;
	bool hasPendingSwitch = activeChannelIndex != m_switchState.selectedChannelIndex
		|| activeProfileIndex != m_switchState.selectedProfileIndex;

	if (BeginSwitchDockPanel("Current Loadout###switch_current_loadout", m_switchDockId))
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const float panelWidth = ImGui::GetContentRegionAvail().x;
		const ImVec2 headerCursor = ImGui::GetCursorPos();
		const ImVec2 headerStart = ImGui::GetCursorScreenPos();
		const float breadcrumbHeight = (std::max)(14.0f, kRevisionFontSize + 2.0f);
		drawList->AddRectFilled(headerStart, ImVec2(headerStart.x + 6.0f, headerStart.y + 6.0f), ToColor(kAccentOrange));
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(headerStart.x + 14.0f, headerStart.y - 1.0f), ToColor(kAccentOrange), "// SWITCH // M.04");
		ImGui::Dummy(ImVec2(0.0f, breadcrumbHeight));
		ImGui::PushFont(m_fonts.branding);
		ImGui::TextColored(kActiveWhite, "%s", GetLocalizedText("switch.current.header", "CHANNEL & PROFILE SWITCH"));
		ImGui::PopFont();
		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(kSubLabelGray, "%s", GetLocalizedText("switch.current.subtitle", "Hot-swap distribution channel and operator credentials - session restart required"));
		ImGui::PopFont();
		const float textBlockBottomY = ImGui::GetCursorPosY();

		const ImVec2 commitSize = ImVec2(142.0f, kSwitchActionButtonHeight);
		const ImVec2 commitOrigin = ImVec2(headerCursor.x + (std::max)(0.0f, panelWidth - commitSize.x), headerCursor.y + 12.0f);
		const bool switchBusy = m_switchService && m_switchService->IsBusy();
		ImGui::SetCursorPos(commitOrigin);
		if (DrawSwitchButton("##SwitchCommit", GetLocalizedText("switch.current.commit", "COMMIT SWITCH"), commitSize, true, !switchBusy, m_fonts.revision))
		{
			BeginSwitchApplyOperation(false);
		}

		const float headerBottomY = (std::max)(textBlockBottomY, commitOrigin.y + commitSize.y);
		ActivatePanelGrabZone("##SwitchCurrentLoadoutGrabZone", headerBottomY + 6.0f);
		ImGui::SetCursorPosY(headerBottomY + 16.0f);

		const SwitchChannel& activeChannel = ResolveChannel(activeChannelIndex);
		const SwitchProfileSlot& activeProfile = ResolveSwitchProfile(activeProfileIndex);
		const bool activeProfileHasSnapshot = IsNullSwitchProfileId(activeProfile.id)
			|| (m_switchService && m_switchService->HasAccountBackup(ResolveSwitchChannelKind(activeChannelIndex), activeProfile.id));
		const std::string activeProfileBadgeCode = BuildSwitchProfileBadgeCode(activeProfile.name, activeProfile.id);
		const char* activeProfileStatus = IsNullSwitchProfileId(activeProfile.id)
			? "SESSION CLEAR"
			: (activeProfileHasSnapshot ? "SNAPSHOT READY" : "NO SNAPSHOT");
		const int loadoutColumns = panelWidth > 900.0f ? 3 : (panelWidth > 620.0f ? 2 : 1);
		const float loadoutGap = 8.0f;
		const float tileWidth = (panelWidth - loadoutGap * static_cast<float>((std::max)(0, loadoutColumns - 1))) / static_cast<float>(loadoutColumns);
		for (int tileIndex = 0; tileIndex < 3; ++tileIndex)
		{
			if (tileIndex > 0)
			{
				if ((tileIndex % loadoutColumns) != 0)
				{
					ImGui::SameLine(0.0f, loadoutGap);
				}
				else
				{
					ImGui::Dummy(ImVec2(0.0f, 6.0f));
				}
			}

			const ImVec2 tileSize = ImVec2(tileWidth, kSwitchLoadoutTileHeight);
			switch (tileIndex)
			{
			case 0:
				DrawLoadoutTile("##SwitchLoadoutChannel", activeChannel.code, "// CHANNEL", activeChannel.title, activeChannel.build, activeChannel.accent, tileSize, m_fonts.telemetry, m_fonts.revision);
				break;
			case 1:
				DrawLoadoutTile("##SwitchLoadoutProfile", activeProfileBadgeCode.c_str(), "// OPERATOR", activeProfile.name.c_str(), activeProfileStatus, ResolveSwitchProfileAccent(activeProfileIndex, IsNullSwitchProfileId(activeProfile.id)), tileSize, m_fonts.telemetry, m_fonts.revision);
				break;
			default:
				DrawLoadoutTile("##SwitchLoadoutSession", hasPendingSwitch ? "PEN" : "RD", "// SESSION", hasPendingSwitch ? "STAGED // AWAITING COMMIT" : "READY - SESSION VERIFIED", m_switchState.rememberToken ? "TOKEN CACHED" : "TOKEN VOLATILE", hasPendingSwitch ? kSwitchGold : kSwitchGreen, tileSize, m_fonts.telemetry, m_fonts.revision);
				break;
			}
		}
	}
	EndSwitchDockPanel();
}

void ImGuiLayer::RenderSwitchDistributionChannelsPanel()
{
	PrepareSwitchStateFrame();
	if (BeginSwitchDockPanel("Distribution Channel // Select###switch_distribution_channels", m_switchDockId))
	{
		const float panelWidth = ImGui::GetContentRegionAvail().x;
		DrawSectionChrome(GetLocalizedText("switch.channels.header", "// DISTRIBUTION CHANNEL // SELECT"), "CHAN.4", m_fonts.revision);
		ActivatePanelGrabZone("##SwitchChannelsGrabZone");

		const int channelColumns = panelWidth > 980.0f ? 4 : (panelWidth > 560.0f ? 2 : 1);
		const float channelGap = 10.0f;
		const float channelCardWidth = (panelWidth - channelGap * static_cast<float>((std::max)(0, channelColumns - 1))) / static_cast<float>(channelColumns);
		for (size_t index = 0; index < kSwitchChannels.size(); ++index)
		{
			if (index > 0 && static_cast<int>(index % channelColumns) != 0)
			{
				ImGui::SameLine(0.0f, channelGap);
			}

			const SwitchChannel& channel = kSwitchChannels[index];
			if (DrawChannelCard((std::string("##SwitchChannel") + std::to_string(index)).c_str(), channel, ImVec2(channelCardWidth, kSwitchChannelCardHeight), static_cast<int>(index) == m_switchState.selectedChannelIndex, static_cast<int>(index) == m_switchState.activeChannelIndex, m_fonts.telemetry, m_fonts.revision))
			{
				m_switchState.selectedChannelIndex = static_cast<int>(index);
				PushSwitchLogEntry("channel selected // " + std::string(channel.title));
			}
		}
	}
	EndSwitchDockPanel();
}

void ImGuiLayer::RenderSwitchOperatorRosterPanel()
{
	PrepareSwitchStateFrame();
	if (BeginSwitchDockPanel("Operator Roster // Quick Switch###switch_operator_roster", m_switchDockId))
	{
		const float panelWidth = ImGui::GetContentRegionAvail().x;
		const bool switchBusy = m_switchService && m_switchService->IsBusy();
		const SwitchChannelKind selectedChannelKind = ResolveSwitchChannelKind(m_switchState.selectedChannelIndex);
		std::string rosterLabel = "ACCT." + std::to_string(m_switchState.profiles.size());
		DrawSectionChrome(GetLocalizedText("switch.roster.header", "// OPERATOR ROSTER // QUICK SWITCH"), rosterLabel.c_str(), m_fonts.revision);
		ActivatePanelGrabZone("##SwitchRosterGrabZone");

		for (size_t index = 0; index < m_switchState.profiles.size(); ++index)
		{
			const SwitchProfileSlot& slot = ResolveSwitchProfile(static_cast<int>(index));
			const bool isNullSlot = IsNullSwitchProfileId(slot.id);
			const bool hasSnapshot = isNullSlot || (m_switchService && m_switchService->HasAccountBackup(selectedChannelKind, slot.id));
			const std::string badgeCode = BuildSwitchProfileBadgeCode(slot.name, slot.id);
			const char* channelCode = ResolveChannel(m_switchState.selectedChannelIndex).code;
			const std::string idLabel = "ID." + slot.id;
			const std::string timestampLabel = isNullSlot
				? "LAST CAPTURE // N/A"
				: (hasSnapshot ? (std::string("LAST CAPTURE // ") + FormatSwitchCaptureTimestamp(slot.lastCapturedUnix)) : "LAST CAPTURE // NONE");
			const std::string stateLabel = static_cast<int>(index) == m_switchState.activeProfileIndex
				? "ACTIVE"
				: (isNullSlot ? "CLEAR" : (hasSnapshot ? "RESTORE" : "UNCAPTURED"));
			const std::string subtitle = isNullSlot
				? (std::string("CHANNEL ") + channelCode + " // CLEAR SESSION CACHE ON APPLY")
				: (hasSnapshot
					? (std::string("CHANNEL ") + channelCode + " // SNAPSHOT AVAILABLE // CAN RESTORE")
					: (std::string("CHANNEL ") + channelCode + " // SNAPSHOT NOT CAPTURED"));
			const SwitchProfileRowData rowData = {
				badgeCode.c_str(),
				slot.name.c_str(),
				subtitle.c_str(),
				idLabel.c_str(),
				timestampLabel.c_str(),
				stateLabel.c_str(),
				ResolveSwitchProfileAccent(static_cast<int>(index), isNullSlot),
				hasSnapshot,
				isNullSlot
			};
			const ProfileRowAction action = DrawProfileRow((std::string("##SwitchProfileRow") + std::to_string(index)).c_str(), rowData, ImVec2(panelWidth, kSwitchProfileRowHeight), static_cast<int>(index) == m_switchState.selectedProfileIndex, static_cast<int>(index) == m_switchState.activeProfileIndex, m_fonts.telemetry, m_fonts.revision);
			if (action.selected)
			{
				m_switchState.selectedProfileIndex = static_cast<int>(index);
				PushSwitchLogEntry(std::string(action.quickSwitch ? "profile queued // " : "profile selected // ") + slot.name);
			}
			if (index + 1 < m_switchState.profiles.size())
			{
				ImGui::Dummy(ImVec2(0.0f, 6.0f));
			}
		}

		ImGui::Dummy(ImVec2(0.0f, 8.0f));
		const SwitchProfileSlot& selectedProfile = ResolveSwitchProfile(m_switchState.selectedProfileIndex);
		const bool selectedIsNull = IsNullSwitchProfileId(selectedProfile.id);
		const bool canCapture = !switchBusy && !selectedIsNull && m_switchState.selectedChannelIndex == m_switchState.activeChannelIndex;
		const bool canRename = !switchBusy && !selectedIsNull;
		const bool canDelete = !switchBusy && !selectedIsNull && m_switchState.selectedProfileIndex != m_switchState.activeProfileIndex;
		const bool canAdd = !switchBusy && static_cast<int>(m_switchState.profiles.size()) < kMaxSwitchProfileSlots;
		const float controlGap = 8.0f;
		const float controlWidth = (panelWidth - controlGap) * 0.5f;
		if (DrawSwitchButton("##SwitchCaptureAccount", GetLocalizedText("switch.roster.capture_current", "CAPTURE CURRENT ACCOUNT"), ImVec2(controlWidth, 28.0f), false, canCapture, m_fonts.revision))
		{
			BeginSwitchCaptureOperation();
		}
		ImGui::SameLine(0.0f, controlGap);
		if (DrawSwitchButton("##SwitchAddOperator", GetLocalizedText("switch.roster.add_slot", "+ ADD SLOT"), ImVec2(controlWidth, 28.0f), false, canAdd, m_fonts.revision))
		{
			CopyTextToBuffer(m_switchProfileNameBuffer, "NEW OPERATOR");
			m_switchProfileEditIndex = -1;
			m_switchProfileRenameMode = false;
			ImGui::OpenPopup("##SwitchProfileEditor");
		}

		ImGui::Dummy(ImVec2(0.0f, 8.0f));
		if (DrawSwitchButton("##SwitchRenameOperator", GetLocalizedText("switch.roster.rename_slot", "RENAME SLOT"), ImVec2(controlWidth, 28.0f), false, canRename, m_fonts.revision))
		{
			CopyTextToBuffer(m_switchProfileNameBuffer, selectedProfile.name);
			m_switchProfileEditIndex = m_switchState.selectedProfileIndex;
			m_switchProfileRenameMode = true;
			ImGui::OpenPopup("##SwitchProfileEditor");
		}
		ImGui::SameLine(0.0f, controlGap);
		if (DrawSwitchButton("##SwitchDeleteOperator", GetLocalizedText("switch.roster.delete_slot", "DELETE SLOT"), ImVec2(controlWidth, 28.0f), false, canDelete, m_fonts.revision))
		{
			m_switchProfileDeleteIndex = m_switchState.selectedProfileIndex;
			ImGui::OpenPopup("##SwitchDeleteProfile");
		}

		if (ImGui::BeginPopupModal("##SwitchProfileEditor", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::PushFont(m_fonts.revision);
			ImGui::TextColored(kSubLabelGray, "%s", m_switchProfileRenameMode ? GetLocalizedText("switch.roster.rename_account_slot", "RENAME ACCOUNT SLOT") : GetLocalizedText("switch.roster.add_account_slot", "ADD ACCOUNT SLOT"));
			ImGui::PopFont();
			ImGui::SetNextItemWidth(280.0f);
			ImGui::InputText("##SwitchProfileNameInput", m_switchProfileNameBuffer.data(), m_switchProfileNameBuffer.size(), ImGuiInputTextFlags_AutoSelectAll);
			const std::string trimmedName = TrimSwitchProfileName(m_switchProfileNameBuffer.data());
			const bool canCommit = !trimmedName.empty();
			if (DrawSwitchButton("##SwitchProfileEditorConfirm", m_switchProfileRenameMode ? GetLocalizedText("switch.roster.save_name", "SAVE NAME") : GetLocalizedText("switch.roster.add_slot", "+ ADD SLOT"), ImVec2(132.0f, 28.0f), true, canCommit, m_fonts.revision))
			{
				if (m_switchProfileRenameMode && m_switchProfileEditIndex >= 0)
				{
					SwitchProfileSlot& editedProfile = ResolveSwitchProfile(m_switchProfileEditIndex);
					const std::string previousName = editedProfile.name;
					editedProfile.name = trimmedName;
					SaveSwitchState(m_switchState);
					PushSwitchLogEntry("profile renamed // " + previousName + " -> " + editedProfile.name);
				}
				else
				{
					m_switchState.profiles.push_back({ GenerateSwitchProfileId(), trimmedName, 0 });
					m_switchState.selectedProfileIndex = static_cast<int>(m_switchState.profiles.size()) - 1;
					SaveSwitchState(m_switchState);
					PushSwitchLogEntry("profile added // " + trimmedName);
				}

				m_switchProfileEditIndex = -1;
				m_switchProfileRenameMode = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine(0.0f, 8.0f);
			if (DrawSwitchButton("##SwitchProfileEditorCancel", GetLocalizedText("common.cancel", "CANCEL"), ImVec2(116.0f, 28.0f), false, true, m_fonts.revision))
			{
				m_switchProfileEditIndex = -1;
				m_switchProfileRenameMode = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		if (ImGui::BeginPopupModal("##SwitchDeleteProfile", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			const SwitchProfileSlot& profileToDelete = ResolveSwitchProfile(m_switchProfileDeleteIndex);
			ImGui::PushFont(m_fonts.revision);
			ImGui::TextColored(kWarningOrange, "%s", GetLocalizedText("switch.roster.delete_account_slot", "DELETE ACCOUNT SLOT"));
			ImGui::PopFont();
			ImGui::PushFont(m_fonts.telemetry);
			ImGui::TextColored(kActiveWhite, "%s", profileToDelete.name.c_str());
			ImGui::PopFont();
			ImGui::PushFont(m_fonts.revision);
			ImGui::TextColored(kSubLabelGray, "%s", GetLocalizedText("switch.roster.delete_slot_desc", "Stored snapshots for this slot will also be removed."));
			ImGui::PopFont();
			if (DrawSwitchButton("##SwitchDeleteProfileConfirm", GetLocalizedText("common.delete", "DELETE"), ImVec2(116.0f, 28.0f), true, canDelete, m_fonts.revision))
			{
				const std::string deletedName = profileToDelete.name;
				const std::string deletedId = profileToDelete.id;
				if (m_switchService)
				{
					m_switchService->DeleteAccountBackups(deletedId);
				}
				m_switchState.profiles.erase(m_switchState.profiles.begin() + m_switchProfileDeleteIndex);
				if (m_switchState.selectedProfileIndex >= m_switchProfileDeleteIndex)
				{
					m_switchState.selectedProfileIndex = (std::max)(0, m_switchState.selectedProfileIndex - 1);
				}
				if (m_switchState.activeProfileIndex > m_switchProfileDeleteIndex)
				{
					--m_switchState.activeProfileIndex;
				}
				m_switchState.activeProfileIndex = ClampSwitchProfileIndex(m_switchState.activeProfileIndex);
				m_switchState.selectedProfileIndex = ClampSwitchProfileIndex(m_switchState.selectedProfileIndex);
				SaveSwitchState(m_switchState);
				PushSwitchLogEntry("profile deleted // " + deletedName + " // " + deletedId);
				m_switchProfileDeleteIndex = -1;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine(0.0f, 8.0f);
			if (DrawSwitchButton("##SwitchDeleteProfileCancel", GetLocalizedText("common.cancel", "CANCEL"), ImVec2(116.0f, 28.0f), false, true, m_fonts.revision))
			{
				m_switchProfileDeleteIndex = -1;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
	}
	EndSwitchDockPanel();
}

void ImGuiLayer::RenderSwitchSessionControlsPanel()
{
	PrepareSwitchStateFrame();
	if (BeginSwitchDockPanel("Session Controls###switch_session_controls", m_switchDockId))
	{
		DrawSectionChrome(GetLocalizedText("switch.session.header", "// SESSION CONTROLS"), "AUTH.CFG", m_fonts.revision);
		ActivatePanelGrabZone("##SwitchSessionGrabZone");

		const float panelWidth = ImGui::GetContentRegionAvail().x;
		const ImVec2 controlStart = ImGui::GetCursorScreenPos();
		const float toggleWidth = 38.0f;
		const float toggleX = controlStart.x + (std::max)(0.0f, panelWidth - toggleWidth);
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, controlStart, ToColor(kActiveWhite), GetLocalizedText("switch.session.auto_login", "AUTO-LOGIN"));
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(controlStart.x, controlStart.y + 18.0f), ToColor(kSubLabelGray), GetLocalizedText("switch.session.auto_login_desc", "Skip login screen on launch"));
		ImGui::SetCursorScreenPos(ImVec2(toggleX, controlStart.y + 2.0f));
		if (RenderToggleSwitch("##SwitchAutoLogin", &m_switchState.autoLogin, ImVec2(38.0f, 18.0f)))
		{
			SaveSwitchState(m_switchState);
			PushSwitchLogEntry(std::string("auto-login // ") + (m_switchState.autoLogin ? "enabled" : "disabled"));
		}

		drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(controlStart.x, controlStart.y + 50.0f), ToColor(kActiveWhite), GetLocalizedText("switch.session.remember_token", "REMEMBER TOKEN"));
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(controlStart.x, controlStart.y + 68.0f), ToColor(kSubLabelGray), GetLocalizedText("switch.session.remember_token_desc", "Cache encrypted refresh token"));
		ImGui::SetCursorScreenPos(ImVec2(toggleX, controlStart.y + 52.0f));
		if (RenderToggleSwitch("##SwitchRememberToken", &m_switchState.rememberToken, ImVec2(38.0f, 18.0f)))
		{
			SaveSwitchState(m_switchState);
			PushSwitchLogEntry(std::string("token cache // ") + (m_switchState.rememberToken ? "enabled" : "disabled"));
		}

		ImGui::SetCursorScreenPos(ImVec2(controlStart.x, controlStart.y + 100.0f));
		const float buttonGap = 8.0f;
		const float buttonWidth = (std::max)(120.0f, (panelWidth - buttonGap) * 0.5f);
		if (DrawSwitchButton("##SwitchUpdateToken", GetLocalizedText("switch.session.update_token", "UPDATE TOKEN"), ImVec2(buttonWidth, 28.0f), false, true, m_fonts.revision))
		{
			PushSwitchLogEntry("token update requested // awaiting auth bridge");
		}
		ImGui::SameLine(0.0f, buttonGap);
		if (DrawSwitchButton("##SwitchSignOutAll", GetLocalizedText("switch.session.sign_out_all", "SIGN OUT ALL"), ImVec2(buttonWidth, 28.0f), false, true, m_fonts.revision))
		{
			const int nullProfileIndex = FindSwitchProfileIndexById("NU");
			m_switchState.selectedProfileIndex = nullProfileIndex >= 0 ? nullProfileIndex : ClampSwitchProfileIndex(0);
			m_switchState.activeProfileIndex = m_switchState.selectedProfileIndex;
			m_switchState.autoLogin = false;
			SaveSwitchState(m_switchState);
			PushSwitchLogEntry("all sessions signed out // NULL-OPERATOR active");
		}

		ImGui::Dummy(ImVec2(0.0f, 134.0f));
	}
	EndSwitchDockPanel();
}

void ImGuiLayer::RenderSwitchRecentLogPanel()
{
	PrepareSwitchStateFrame();
	if (BeginSwitchDockPanel("Switch Log // Recent###switch_recent_log", m_switchDockId))
	{
		const float panelWidth = ImGui::GetContentRegionAvail().x;
		DrawSectionChrome("// SWITCH LOG // RECENT", "LOG.50", m_fonts.revision);
		ActivatePanelGrabZone("##SwitchLogGrabZone");

		ImDrawList* logDrawList = ImGui::GetWindowDrawList();
		const ImVec2 logStart = ImGui::GetCursorScreenPos();
		const float lineHeight = (std::max)(15.0f, kRevisionFontSize + 3.0f);
		const float lineGap = 3.0f;
		float logOffsetY = 0.0f;
		for (size_t index = 0; index < m_switchLogEntries.size(); ++index)
		{
			const ImVec4 color = index == 0 ? kAccentOrange : (index == 1 ? kActiveWhite : kSubLabelGray);
			const char* entryText = m_switchLogEntries[index].c_str();
			const ImVec2 wrappedSize = m_fonts.revision != nullptr
				? m_fonts.revision->CalcTextSizeA(kRevisionFontSize, FLT_MAX, panelWidth, entryText)
				: ImGui::CalcTextSize(entryText, nullptr, false, panelWidth);
			const float entryHeight = (std::max)(lineHeight, wrappedSize.y);
			logDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(logStart.x, logStart.y + logOffsetY), ToColor(color), entryText, nullptr, panelWidth);
			logOffsetY += entryHeight + lineGap;
		}

		ImGui::Dummy(ImVec2(0.0f, logOffsetY + 1.0f));
	}
	EndSwitchDockPanel();
}

const char* ImGuiLayer::GetSwitchActiveProfileCode() const
{
	return ResolveSwitchProfile(m_switchState.activeProfileIndex).name.c_str();
}

const char* ImGuiLayer::GetSwitchActiveChannelCode() const
{
	return ResolveChannel(m_switchState.activeChannelIndex).code;
}

const char* ImGuiLayer::GetSwitchProfileSlotCode(int index) const
{
	return ResolveSwitchProfile(index).id.c_str();
}