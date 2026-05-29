#include "imgui_layer_internal.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <shellapi.h>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

using namespace imgui_layer::detail;

namespace
{
	constexpr float kManagementStatCardHeight = 76.0f;
	constexpr float kManagementActionButtonHeight = 32.0f;
	constexpr float kManagementToolbarHeight = 34.0f;
	constexpr float kManagementTableRowHeight = 44.0f;
	constexpr ImVec4 kManagementCardFill = ImVec4(12.0f / 255.0f, 12.0f / 255.0f, 12.0f / 255.0f, 1.0f);
	constexpr ImVec4 kManagementOkGreen = ImVec4(110.0f / 255.0f, 1.0f, 160.0f / 255.0f, 1.0f);
	constexpr ImVec4 kManagementMutedFill = ImVec4(18.0f / 255.0f, 18.0f / 255.0f, 18.0f / 255.0f, 1.0f);
	constexpr ImVec4 kManagementErrorFill = ImVec4(88.0f / 255.0f, 26.0f / 255.0f, 20.0f / 255.0f, 0.22f);

	struct ManagementFilterTag
	{
		std::string label;
		std::string key;
	};

	std::string ToLowerAscii(std::string value)
	{
		for (char& character : value)
		{
			character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
		}

		return value;
	}

	std::string ToUpperAscii(std::string value)
	{
		for (char& character : value)
		{
			character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
		}

		return value;
	}

	std::string CompactManagementFilterLabel(std::string value, size_t maxLength)
	{
		if (value.size() <= maxLength)
		{
			return value;
		}

		value.resize(maxLength);
		return value;
	}

	std::string FormatStorageValue(long long bytes)
	{
		char buffer[32] = {};
		const double size = static_cast<double>(bytes);
		if (bytes >= (1024ll * 1024ll * 1024ll))
		{
			sprintf_s(buffer, "%.2f GB", size / (1024.0 * 1024.0 * 1024.0));
			return buffer;
		}

		if (bytes >= (1024ll * 1024ll))
		{
			sprintf_s(buffer, "%.0f MB", size / (1024.0 * 1024.0));
			return buffer;
		}

		if (bytes >= 1024ll)
		{
			sprintf_s(buffer, "%.0f KB", size / 1024.0);
			return buffer;
		}

		if (bytes > 0)
		{
			sprintf_s(buffer, "%lld B", bytes);
			return buffer;
		}

		return "0 KB";
	}

	std::string FormatDateLabel(long long unixTimestamp, const char* format)
	{
		if (unixTimestamp <= 0)
		{
			return "--";
		}

		std::time_t value = static_cast<std::time_t>(unixTimestamp);
		std::tm timeInfo{};
		if (localtime_s(&timeInfo, &value) != 0)
		{
			return "--";
		}

		char buffer[64] = {};
		strftime(buffer, sizeof(buffer), format, &timeInfo);
		return buffer;
	}

	bool ContainsCaseInsensitive(std::string_view haystack, std::string_view needle)
	{
		if (needle.empty())
		{
			return true;
		}

		return ToLowerAscii(std::string(haystack)).find(ToLowerAscii(std::string(needle))) != std::string::npos;
	}

	std::string ResolveManagementFilterLabel(const ModsInstalledEntry& entry)
	{
		if (!entry.tagLabel.empty())
		{
			return entry.tagLabel;
		}
		if (!entry.leafCategoryName.empty())
		{
			return entry.leafCategoryName;
		}
		if (!entry.rootCategoryName.empty())
		{
			return entry.rootCategoryName;
		}

		return "UNCATEGORIZED";
	}

	std::string ResolveManagementFilterKey(const ModsInstalledEntry& entry)
	{
		return ToLowerAscii(ResolveManagementFilterLabel(entry));
	}

	std::vector<ManagementFilterTag> BuildManagementFilters(const ModsCatalogSnapshot& snapshot)
	{
		std::vector<ManagementFilterTag> filters;
		filters.push_back({ "ALL", "all" });

		std::unordered_set<std::string> seen;
		for (const ModsInstalledEntry& entry : snapshot.installedMods)
		{
			const std::string key = ResolveManagementFilterKey(entry);
			if (key == "all" || !seen.insert(key).second)
			{
				continue;
			}

			filters.push_back({ ToUpperAscii(CompactManagementFilterLabel(ResolveManagementFilterLabel(entry), 18)), key });
		}

		return filters;
	}

	bool InstalledEntryMatchesFilter(const ModsInstalledEntry& entry, std::string_view filterKey)
	{
		return filterKey.empty() || filterKey == "all" || ResolveManagementFilterKey(entry) == filterKey;
	}

	bool InstalledEntryMatchesQuery(const ModsInstalledEntry& entry, const char* query)
	{
		if (query == nullptr || query[0] == '\0')
		{
			return true;
		}

		return ContainsCaseInsensitive(entry.name, query)
			|| ContainsCaseInsensitive(entry.submitterName, query)
			|| ContainsCaseInsensitive(entry.tagLabel, query)
			|| ContainsCaseInsensitive(entry.versionLabel, query)
			|| ContainsCaseInsensitive(entry.archiveFileName, query);
	}

	ImVec4 ResolveRowAccent(const ModsInstalledEntry& entry)
	{
		if (entry.missingPayload)
		{
			return kWarningOrange;
		}
		if (entry.hasPendingApply)
		{
			return kAccentOrange;
		}
		if (!entry.archivePresent)
		{
			return ImVec4(0.95f, 0.72f, 0.26f, 1.0f);
		}

		return kManagementOkGreen;
	}

	std::string BuildRowDetailLabel(const ModsInstalledEntry& entry)
	{
		if (entry.missingPayload)
		{
			return "PAYLOAD MISSING // REDOWNLOAD OR PRUNE THIS RECORD";
		}
		if (entry.hasPendingApply)
		{
			return entry.enabled ? "PENDING LOADOUT // WILL BE ENABLED ON APPLY" : "PENDING LOADOUT // WILL BE DISABLED ON APPLY";
		}
		if (!entry.archivePresent)
		{
			return "ARCHIVE CACHE MISSING // INSTALLED PAYLOAD STILL PRESENT";
		}
		if (!entry.submitterName.empty())
		{
			return "BY " + ToUpperAscii(entry.submitterName) + " // " + ToUpperAscii(entry.tagLabel);
		}

		return "LOCAL PAYLOAD VERIFIED // READY FOR NEXT LAUNCH";
	}

	bool DrawActionButton(const char* id, const char* label, const ImVec2& size, bool accent, bool enabled = true)
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 buttonMin = ImGui::GetCursorScreenPos();
		const ImVec2 buttonMax = ImVec2(buttonMin.x + size.x, buttonMin.y + size.y);
		ImGui::InvisibleButton(id, size);
		const bool hovered = enabled && ImGui::IsItemHovered();
		const bool clicked = enabled && ImGui::IsItemClicked(ImGuiMouseButton_Left);
		const ImVec4 fillColor = !enabled
			? kManagementMutedFill
			: (accent
				? (hovered ? ImVec4(1.0f, 110.0f / 255.0f, 24.0f / 255.0f, 1.0f) : kAccentOrange)
				: (hovered ? kHoverGray : kManagementMutedFill));
		const ImVec4 borderColor = !enabled ? kDividerColor : (accent ? kAccentOrange : kDividerColor);
		const ImVec4 textColor = !enabled ? kMutedGray : (accent ? kPanelButtonText : kActiveWhite);
		drawList->AddRectFilled(buttonMin, buttonMax, ToColor(fillColor));
		drawList->AddRect(buttonMin, buttonMax, ToColor(borderColor), 0.0f, 0, 1.0f);
		if (accent && enabled)
		{
			DrawDiagonalLinePattern(drawList, ImVec2(buttonMin.x + 1.0f, buttonMin.y + 1.0f), ImVec2(buttonMax.x - 1.0f, buttonMax.y - 1.0f), IM_COL32(20, 20, 20, 80), 10.0f);
		}

		const float textWidth = MeasureTextWidth(ImGui::GetFont(), kRevisionFontSize, label);
		drawList->AddText(ImGui::GetFont(), kRevisionFontSize, ImVec2(buttonMin.x + ((size.x - textWidth) * 0.5f), buttonMin.y + 9.0f), ToColor(textColor), label);
		return clicked;
	}

	void DrawStatCard(const char* id, const char* label, const std::string& value, const std::string& footer, const ImVec4& accentColor, const ImVec2& size, ImFont* valueFont, ImFont* labelFont, ImFont* footerFont)
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 cardMin = ImGui::GetCursorScreenPos();
		const ImVec2 cardMax = ImVec2(cardMin.x + size.x, cardMin.y + size.y);
		ImGui::InvisibleButton(id, size);
		const bool hovered = ImGui::IsItemHovered();
		drawList->AddRectFilled(cardMin, cardMax, ToColor(hovered ? ImVec4(16.0f / 255.0f, 16.0f / 255.0f, 16.0f / 255.0f, 1.0f) : kManagementCardFill));
		drawList->AddRect(cardMin, cardMax, ToColor(kDividerColor), 0.0f, 0, 1.0f);
		DrawDiagonalLinePattern(drawList, ImVec2(cardMin.x + 1.0f, cardMin.y + 1.0f), ImVec2(cardMax.x - 1.0f, cardMax.y - 1.0f), IM_COL32(36, 36, 36, 128), 14.0f);
		drawList->AddRectFilled(cardMin, ImVec2(cardMin.x + 3.0f, cardMax.y), ToColor(accentColor));
		drawList->AddText(labelFont, kRevisionFontSize, ImVec2(cardMin.x + 14.0f, cardMin.y + 10.0f), ToColor(kMutedGray), label);
		drawList->AddText(valueFont, 24.0f, ImVec2(cardMin.x + 14.0f, cardMin.y + 26.0f), ToColor(kActiveWhite), value.c_str());
		drawList->AddText(footerFont, kRevisionFontSize, ImVec2(cardMin.x + 14.0f, cardMax.y - 18.0f), ToColor(accentColor), footer.c_str());
	}
}

void ImGuiLayer::RenderManagementInstalledModulesPanel()
{
	const ModsCatalogSnapshot snapshot = m_modsService ? m_modsService->GetSnapshot() : ModsCatalogSnapshot{};
	for (auto selectionIt = m_managementSelectedMods.begin(); selectionIt != m_managementSelectedMods.end();)
	{
		const bool stillExists = std::any_of(snapshot.installedMods.begin(), snapshot.installedMods.end(), [selectionIt](const ModsInstalledEntry& entry)
		{
			return entry.modId == *selectionIt;
		});
		if (!stillExists)
		{
			selectionIt = m_managementSelectedMods.erase(selectionIt);
		}
		else
		{
			++selectionIt;
		}
	}

	std::vector<int> queuedRemovals;
	std::vector<std::pair<int, bool>> queuedToggles;
	bool queuedApplyLoadout = false;
	bool queuedDeleteSelected = false;

	ImGui::SetNextWindowDockID(m_managementDockId, ImGuiCond_FirstUseEver);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
	ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
	const ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::Begin("Installed Modules###management_installed_modules", nullptr, panelFlags))
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const float panelWidth = ImGui::GetContentRegionAvail().x;
		const ImVec2 headerCursor = ImGui::GetCursorPos();
		const ImVec2 headerStart = ImGui::GetCursorScreenPos();
		const float breadcrumbHeight = (std::max)(14.0f, kRevisionFontSize + 2.0f);
		drawList->AddRectFilled(headerStart, ImVec2(headerStart.x + 6.0f, headerStart.y + 6.0f), ToColor(kAccentOrange));
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(headerStart.x + 14.0f, headerStart.y - 1.0f), ToColor(kAccentOrange), "// MANAGEMENT // M.03");
		ImGui::Dummy(ImVec2(0.0f, breadcrumbHeight));
		ImGui::PushFont(m_fonts.branding);
		ImGui::TextColored(kActiveWhite, "%s", GetLocalizedText("management.header", "INSTALLED MODULES"));
		ImGui::PopFont();
		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(kSubLabelGray, "%s", GetLocalizedText("management.subtitle", "Toggle, audit and prune local mod payloads - changes apply on next launch"));
		ImGui::PopFont();
		const float textBlockBottomY = ImGui::GetCursorPosY();

		const float actionButtonWidth = 128.0f;
		const float actionGap = 8.0f;
		const float actionButtonRowWidth = (actionButtonWidth * 2.0f) + actionGap;
		const float actionRowY = headerCursor.y + (std::max)(6.0f, std::round((kTelemetryFontSize - kRevisionFontSize) + 8.0f));
		const ImVec2 actionOrigin = ImVec2(headerCursor.x + (std::max)(0.0f, panelWidth - actionButtonRowWidth), actionRowY);
		ImGui::SetCursorPos(actionOrigin);
		if (DrawActionButton("##ManagementOpenFolder", GetLocalizedText("management.open_folder", "OPEN FOLDER"), ImVec2(actionButtonWidth, kManagementActionButtonHeight), false))
		{
			const std::filesystem::path openPath = (!snapshot.modLoaderInstallPath.empty() ? (snapshot.modLoaderInstallPath / L"Mods") : snapshot.downloadDirectory);
			if (!openPath.empty())
			{
				ShellExecuteW(nullptr, L"open", openPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
			}
		}
		ImGui::SameLine(0.0f, actionGap);
		if (DrawActionButton("##ManagementApplyLoadout", GetLocalizedText("management.apply_loadout", "APPLY LOADOUT"), ImVec2(actionButtonWidth, kManagementActionButtonHeight), true, snapshot.hasPendingLoadoutChanges))
		{
			queuedApplyLoadout = true;
		}

		const float headerBottomY = (std::max)(textBlockBottomY, actionOrigin.y + kManagementActionButtonHeight);
		ActivatePanelGrabZone("##ManagementGrabZone", headerBottomY + 6.0f);
		ImGui::SetCursorPosY(headerBottomY + 16.0f);
		const float statGap = 8.0f;
		const float statWidth = (panelWidth - (statGap * 3.0f)) / 4.0f;
		const ImVec2 statSize = ImVec2(statWidth, kManagementStatCardHeight);
		DrawStatCard("##ManagementEnabledCard", GetLocalizedText("management.stats.enabled", "// ENABLED"), std::to_string(snapshot.enabledInstalledModCount), snapshot.hasPendingLoadoutChanges ? GetLocalizedText("management.stats.loadout_dirty", "LOADOUT DIRTY") : GetLocalizedText("management.stats.synced", "SYNCED"), snapshot.hasPendingLoadoutChanges ? kAccentOrange : kManagementOkGreen, statSize, m_fonts.branding, m_fonts.revision, m_fonts.revision);
		ImGui::SameLine(0.0f, statGap);
		DrawStatCard("##ManagementActiveSizeCard", GetLocalizedText("management.stats.active_size", "// ACTIVE SIZE"), FormatStorageValue(snapshot.activeInstalledSizeBytes), GetLocalizedText("management.stats.payload_ready", "PAYLOAD READY"), kAccentOrange, statSize, m_fonts.branding, m_fonts.revision, m_fonts.revision);
		ImGui::SameLine(0.0f, statGap);
		DrawStatCard("##ManagementDiskCard", GetLocalizedText("management.stats.total_on_disk", "// TOTAL ON DISK"), FormatStorageValue(snapshot.totalInstalledSizeBytes), GetLocalizedText("management.stats.archives_payload", "ARCHIVES + PAYLOAD"), kActiveWhite, statSize, m_fonts.branding, m_fonts.revision, m_fonts.revision);
		ImGui::SameLine(0.0f, statGap);
		DrawStatCard("##ManagementWarningCard", GetLocalizedText("management.stats.warnings", "// WARNINGS"), std::to_string(snapshot.warningInstalledModCount), snapshot.warningInstalledModCount > 0 ? GetLocalizedText("management.stats.review_required", "REVIEW REQUIRED") : GetLocalizedText("management.stats.no_issues", "NO ISSUES"), snapshot.warningInstalledModCount > 0 ? kWarningOrange : kManagementOkGreen, statSize, m_fonts.branding, m_fonts.revision, m_fonts.revision);

		ImGui::Dummy(ImVec2(0.0f, 12.0f));
		const std::string statusLabel = snapshot.lastError.empty()
			? (snapshot.statusMessage.empty() ? (snapshot.hasPendingLoadoutChanges ? std::string("PENDING LOADOUT CHANGES DETECTED") : std::string("LOADOUT SYNCHRONIZED")) : ToUpperAscii(snapshot.statusMessage))
			: ToUpperAscii(snapshot.lastError);
		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(snapshot.lastError.empty() ? (snapshot.hasPendingLoadoutChanges ? kWarningOrange : kManagementOkGreen) : kWarningOrange,
			"%s",
			statusLabel.c_str());
		ImGui::PopFont();

		ImGui::Dummy(ImVec2(0.0f, 8.0f));
		ImGui::PushStyleColor(ImGuiCol_FrameBg, kPureBlack);
		ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
		ImGui::PushStyleColor(ImGuiCol_Text, kActiveWhite);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12.0f, 8.0f));
		ImGui::SetNextItemWidth(panelWidth * 0.42f);
		ImGui::InputTextWithHint("##ManagementSearch", GetLocalizedText("management.search_hint", "search installed modules..."), m_managementSearchBuffer.data(), m_managementSearchBuffer.size());
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(3);

		ImGui::SameLine(0.0f, 8.0f);
		const bool hasSelectedMods = !m_managementSelectedMods.empty();
		if (DrawActionButton("##ManagementDeleteSelected", GetLocalizedText("management.delete_selected", "DELETE SELECTED"), ImVec2(148.0f, kManagementToolbarHeight), false, hasSelectedMods))
		{
			queuedDeleteSelected = hasSelectedMods;
		}

		const std::vector<ManagementFilterTag> filters = BuildManagementFilters(snapshot);
		if (m_managementFilterKey.empty())
		{
			m_managementFilterKey = filters.front().key;
		}
		const auto selectedFilterIt = std::find_if(filters.begin(), filters.end(), [this](const ManagementFilterTag& filter)
		{
			return filter.key == m_managementFilterKey;
		});
		m_managementFilterIndex = selectedFilterIt == filters.end()
			? 0
			: static_cast<int>(std::distance(filters.begin(), selectedFilterIt));
		if (selectedFilterIt == filters.end())
		{
			m_managementFilterKey = filters.front().key;
		}

		ImGui::Dummy(ImVec2(0.0f, 8.0f));
		for (size_t index = 0; index < filters.size(); ++index)
		{
			const bool selected = filters[index].key == m_managementFilterKey;
			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 6.0f));
			ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
			ImGui::PushStyleColor(ImGuiCol_Button, selected ? ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 0.14f) : kManagementMutedFill);
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, selected ? ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 0.22f) : kHoverGray);
			ImGui::PushStyleColor(ImGuiCol_ButtonActive, selected ? ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 0.28f) : kHoverGray);
			ImGui::PushStyleColor(ImGuiCol_Border, selected ? kAccentOrange : kDividerColor);
			ImGui::PushStyleColor(ImGuiCol_Text, selected ? kAccentOrange : kMutedGray);
			if (ImGui::Button(filters[index].label.c_str()))
			{
				m_managementFilterKey = filters[index].key;
				m_managementFilterIndex = static_cast<int>(index);
			}
			ImGui::PopStyleColor(5);
			ImGui::PopStyleVar(2);
			if (index + 1 < filters.size())
			{
				ImGui::SameLine();
			}
		}

		const char* showDisabledLabel = GetLocalizedText("management.show_disabled", "SHOW DISABLED");
		const float showDisabledLabelWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, showDisabledLabel);
		ImGui::SameLine(panelWidth - showDisabledLabelWidth - 58.0f);
		RenderToggleSwitch("##ManagementShowDisabled", &m_managementShowDisabled, ImVec2(36.0f, 18.0f));
		ImGui::SameLine();
		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(m_managementShowDisabled ? kAccentOrange : kMutedGray, "%s", showDisabledLabel);
		ImGui::PopFont();

		std::vector<size_t> visibleEntries;
		visibleEntries.reserve(snapshot.installedMods.size());
		const std::string activeFilterKey = m_managementFilterKey;
		for (size_t index = 0; index < snapshot.installedMods.size(); ++index)
		{
			const ModsInstalledEntry& entry = snapshot.installedMods[index];
			if (!m_managementShowDisabled && !entry.enabled)
			{
				continue;
			}
			if (!InstalledEntryMatchesFilter(entry, activeFilterKey) || !InstalledEntryMatchesQuery(entry, m_managementSearchBuffer.data()))
			{
				continue;
			}
			visibleEntries.push_back(index);
		}

		ImGui::Dummy(ImVec2(0.0f, 10.0f));
		if (visibleEntries.empty())
		{
			const ImVec2 emptyMin = ImGui::GetCursorScreenPos();
			const ImVec2 emptySize = ImVec2(panelWidth, 160.0f);
			const ImVec2 emptyMax = ImVec2(emptyMin.x + emptySize.x, emptyMin.y + emptySize.y);
			drawList->AddRectFilled(emptyMin, emptyMax, ToColor(kManagementCardFill));
			drawList->AddRect(emptyMin, emptyMax, ToColor(kDividerColor), 0.0f, 0, 1.0f);
			DrawDiagonalLinePattern(drawList, emptyMin, emptyMax, IM_COL32(32, 32, 32, 120), 16.0f);
			drawList->AddText(m_fonts.branding, 22.0f, ImVec2(emptyMin.x + 18.0f, emptyMin.y + 22.0f), ToColor(kActiveWhite), snapshot.installedMods.empty() ? GetLocalizedText("management.empty.none", "NO INSTALLED MODULES") : GetLocalizedText("management.empty.filter", "NO MODULES MATCH CURRENT FILTER"));
			drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(emptyMin.x + 18.0f, emptyMin.y + 56.0f), ToColor(kMutedGray), snapshot.installedMods.empty() ? GetLocalizedText("management.empty.none_desc", "DOWNLOAD MODS FROM THE MODS PAGE TO START BUILDING A LOADOUT") : GetLocalizedText("management.empty.filter_desc", "TRY A BROADER FILTER OR ENABLE SHOW DISABLED"));
			ImGui::Dummy(emptySize);
		}
		else
		{
			const bool beganRoster = ImGui::BeginChild("##ManagementRoster", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_NoScrollbar);
			if (beganRoster)
			{
				ImGui::PushStyleColor(ImGuiCol_FrameBg, kPureBlack);
				ImGui::PushStyleColor(ImGuiCol_CheckMark, kAccentOrange);
				ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
				ImGui::PushStyleColor(ImGuiCol_Header, kManagementMutedFill);
				ImGui::PushStyleColor(ImGuiCol_HeaderHovered, kHoverGray);
				ImGui::PushStyleColor(ImGuiCol_HeaderActive, kHoverGray);
				ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, kPureBlack);
				ImGui::PushStyleColor(ImGuiCol_TableBorderStrong, kDividerColor);
				ImGui::PushStyleColor(ImGuiCol_TableBorderLight, kDividerColor);
				ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(8.0f, 8.0f));
				ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
				const ImGuiTableFlags tableFlags = ImGuiTableFlags_ScrollY
					| ImGuiTableFlags_RowBg
					| ImGuiTableFlags_BordersOuterV
					| ImGuiTableFlags_BordersH
					| ImGuiTableFlags_SizingFixedFit
					| ImGuiTableFlags_NoPadOuterX;
				if (ImGui::BeginTable("##ManagementRosterTable", 10, tableFlags, ImVec2(0.0f, ImGui::GetContentRegionAvail().y)))
				{
					ImGui::TableSetupScrollFreeze(0, 1);
					ImGui::TableSetupColumn("SEL", ImGuiTableColumnFlags_WidthFixed, 30.0f);
					ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 28.0f);
					ImGui::TableSetupColumn("MODULE", ImGuiTableColumnFlags_WidthStretch, 0.0f);
					ImGui::TableSetupColumn("TAG", ImGuiTableColumnFlags_WidthFixed, 90.0f);
					ImGui::TableSetupColumn("VERSION", ImGuiTableColumnFlags_WidthFixed, 86.0f);
					ImGui::TableSetupColumn("SIZE", ImGuiTableColumnFlags_WidthFixed, 88.0f);
					ImGui::TableSetupColumn("INSTALLED", ImGuiTableColumnFlags_WidthFixed, 94.0f);
					ImGui::TableSetupColumn("LAST APPLIED", ImGuiTableColumnFlags_WidthFixed, 118.0f);
					ImGui::TableSetupColumn("TOOLS", ImGuiTableColumnFlags_WidthFixed, 152.0f);
					ImGui::TableSetupColumn("ENABLED", ImGuiTableColumnFlags_WidthFixed, 96.0f);

					const bool allVisibleSelected = !visibleEntries.empty() && std::all_of(visibleEntries.begin(), visibleEntries.end(), [this, &snapshot](size_t visibleIndex)
					{
						return m_managementSelectedMods.contains(snapshot.installedMods[visibleIndex].modId);
					});
					ImGui::TableNextRow(ImGuiTableRowFlags_Headers, 28.0f);
					ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, IM_COL32(8, 8, 8, 255));
					ImGui::TableNextColumn();
					bool selectAllVisible = allVisibleSelected;
					if (ImGui::Checkbox("##ManagementSelectAll", &selectAllVisible))
					{
						for (const size_t visibleIndex : visibleEntries)
						{
							const int modId = snapshot.installedMods[visibleIndex].modId;
							if (selectAllVisible)
							{
								m_managementSelectedMods.insert(modId);
							}
							else
							{
								m_managementSelectedMods.erase(modId);
							}
						}
					}

					const std::array<const char*, 9> headerLabels = { "ID", "MODULE", "TAG", "VERSION", "SIZE", "INSTALLED", "LAST APPLIED", "TOOLS", "ENABLED" };
					for (const char* headerLabel : headerLabels)
					{
						ImGui::TableNextColumn();
						ImGui::PushFont(m_fonts.revision);
						ImGui::TextColored(kMutedGray, "%s", headerLabel);
						ImGui::PopFont();
					}

					for (size_t visibleOrder = 0; visibleOrder < visibleEntries.size(); ++visibleOrder)
					{
						const ModsInstalledEntry& entry = snapshot.installedMods[visibleEntries[visibleOrder]];
						ImGui::PushID(entry.modId);
						ImGui::TableNextRow(0, kManagementTableRowHeight);
						const ImVec4 accentColor = ResolveRowAccent(entry);
						const ImU32 rowColor = entry.missingPayload
							? IM_COL32(54, 18, 14, 255)
							: (entry.hasPendingApply ? IM_COL32(42, 24, 8, 255) : IM_COL32(18, 18, 18, visibleOrder % 2 == 0 ? 255 : 242));
						ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, rowColor);

						ImGui::TableNextColumn();
						bool selected = m_managementSelectedMods.contains(entry.modId);
						if (ImGui::Checkbox("##ManagementSelected", &selected))
						{
							if (selected)
							{
								m_managementSelectedMods.insert(entry.modId);
							}
							else
							{
								m_managementSelectedMods.erase(entry.modId);
							}
						}

						ImGui::TableNextColumn();
						ImGui::PushFont(m_fonts.revision);
						ImGui::TextColored(kMutedGray, "%02zu", visibleOrder + 1);
						ImGui::PopFont();

						ImGui::TableNextColumn();
						ImGui::PushFont(m_fonts.telemetry);
						ImGui::TextColored(entry.missingPayload ? kWarningOrange : kActiveWhite, "%s", ToUpperAscii(entry.name).c_str());
						ImGui::PopFont();
						ImGui::PushFont(m_fonts.revision);
						ImGui::TextColored(accentColor, "%s", BuildRowDetailLabel(entry).c_str());
						ImGui::PopFont();

						ImGui::TableNextColumn();
						ImGui::PushFont(m_fonts.revision);
						ImGui::TextColored(kActiveWhite, "%s", ToUpperAscii(entry.tagLabel).c_str());
						ImGui::PopFont();

						ImGui::TableNextColumn();
						ImGui::PushFont(m_fonts.revision);
						ImGui::TextColored(kActiveWhite, "%s", entry.versionLabel.c_str());
						ImGui::PopFont();

						ImGui::TableNextColumn();
						ImGui::PushFont(m_fonts.revision);
						ImGui::TextColored(kActiveWhite, "%s", FormatStorageValue(entry.payloadSizeBytes).c_str());
						ImGui::PopFont();

						ImGui::TableNextColumn();
						ImGui::PushFont(m_fonts.revision);
						ImGui::TextColored(kMutedGray, "%s", FormatDateLabel(entry.installedAtUnix, "%Y.%m.%d").c_str());
						ImGui::PopFont();

						ImGui::TableNextColumn();
						ImGui::PushFont(m_fonts.revision);
						ImGui::TextColored(kMutedGray, "%s", FormatDateLabel(entry.lastAppliedAtUnix, "%Y.%m.%d %H:%M").c_str());
						ImGui::PopFont();

						ImGui::TableNextColumn();
						ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 4.0f));
						ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
						ImGui::PushStyleColor(ImGuiCol_Button, kManagementMutedFill);
						ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kHoverGray);
						ImGui::PushStyleColor(ImGuiCol_ButtonActive, kHoverGray);
						ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
						ImGui::PushStyleColor(ImGuiCol_Text, kActiveWhite);
						if (ImGui::Button("OPEN", ImVec2(58.0f, 0.0f)) && !entry.currentInstallPath.empty())
						{
							ShellExecuteW(nullptr, L"open", entry.currentInstallPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
						}
						ImGui::SameLine();
						ImGui::PushStyleColor(ImGuiCol_Text, kWarningOrange);
						if (ImGui::Button("DELETE", ImVec2(72.0f, 0.0f)))
						{
							queuedRemovals.push_back(entry.modId);
						}
						ImGui::PopStyleColor();
						ImGui::PopStyleColor(5);
						ImGui::PopStyleVar(2);

						ImGui::TableNextColumn();
						if (entry.missingPayload)
						{
							ImGui::PushFont(m_fonts.revision);
							ImGui::TextColored(kWarningOrange, "MISSING");
							ImGui::PopFont();
						}
						else
						{
							bool enabled = entry.enabled;
							if (RenderToggleSwitch("##ManagementEnabledToggle", &enabled, ImVec2(38.0f, 18.0f)))
							{
								queuedToggles.emplace_back(entry.modId, enabled);
							}
							ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 2.0f);
							ImGui::PushFont(m_fonts.revision);
							ImGui::TextColored(entry.hasPendingApply ? kWarningOrange : (entry.enabled ? kManagementOkGreen : kMutedGray), "%s", entry.hasPendingApply ? "PENDING" : (entry.enabled ? "ARMED" : "OFF"));
							ImGui::PopFont();
						}
						ImGui::PopID();
					}

					ImGui::EndTable();
				}
				ImGui::PopStyleVar(2);
				ImGui::PopStyleColor(9);
				}
			ImGui::EndChild();
		}
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);

	if (m_modsService)
	{
		if (queuedApplyLoadout)
		{
			m_modsService->ApplyLoadout();
		}

		for (const auto& [modId, enabled] : queuedToggles)
		{
			m_modsService->SetInstalledModEnabled(modId, enabled);
		}

		if (queuedDeleteSelected)
		{
			std::vector<int> selectedIds(m_managementSelectedMods.begin(), m_managementSelectedMods.end());
			for (const int modId : selectedIds)
			{
				m_modsService->RemoveInstalledMod(modId);
			}
			m_managementSelectedMods.clear();
		}

		for (const int modId : queuedRemovals)
		{
			m_managementSelectedMods.erase(modId);
			m_modsService->RemoveInstalledMod(modId);
		}
	}
}
