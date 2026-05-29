#include "imgui_layer_internal.h"

#include <algorithm>
#include <array>
#include <cstdio>

using namespace imgui_layer::detail;

void ImGuiLayer::RenderRuntimeConfigPanel()
{
	ImGui::SetNextWindowDockID(m_configDockId, ImGuiCond_FirstUseEver);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
	ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
	constexpr ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::Begin("Executable Runtime###config_runtime_exec", nullptr, panelFlags))
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const float panelWidth = DrawConfigPanelHeader(m_fonts.telemetry, m_fonts.revision, GetLocalizedText("config.runtime.header", "EXECUTABLE // RUNTIME"), "CFG.01");
		const char* gamePathLabel = GetLocalizedText("config.runtime.game_path", "GAME PATH // EXEC.PATH");
		const char* requiredLabel = GetLocalizedText("config.runtime.required", "REQUIRED");
		const char* browseLabel = GetLocalizedText("config.runtime.browse", "BROWSE");
		const char* launchArgsLabel = GetLocalizedText("config.runtime.launch_args", "LAUNCH ARGUMENTS // EXEC.ARGS");
		const char* optionalLabel = GetLocalizedText("config.runtime.optional", "OPTIONAL");

		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(kMutedGray, "%s", gamePathLabel);
		const float requiredWidth = ImGui::CalcTextSize(requiredLabel).x;
		ImGui::SameLine(panelWidth - requiredWidth);
		ImGui::TextColored(kAccentOrange, "%s", requiredLabel);
		ImGui::PopFont();

		const bool pathExists = DoesExecutablePathExist(m_configState.gamePathBuffer.data());
		const ImVec4 pathStatusColor = pathExists ? kLatencyGreen : kWarningOrange;
		const char* pathStatusText = pathExists
			? GetLocalizedText("config.runtime.path_verified", " PATH VERIFIED | FILE PRESENT | READY")
			: GetLocalizedText("config.runtime.path_invalid", " PATH INVALID | FILE NOT FOUND | CHECK TARGET");

		const float browseWidth = (std::max)(92.0f, panelWidth * 0.15f);
		const float inputWidth = panelWidth - browseWidth - 8.0f;
		const ImVec2 inputStart = ImGui::GetCursorScreenPos();
		ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(5.0f / 255.0f, 5.0f / 255.0f, 5.0f / 255.0f, 1.0f));
		ImGui::PushStyleColor(ImGuiCol_Border, pathExists ? kLatencyGreen : kWarningOrange);
		ImGui::PushStyleColor(ImGuiCol_Text, kActiveWhite);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(18.0f, 8.0f));
		ImGui::PushFont(m_fonts.telemetry);
		ImGui::SetNextItemWidth(inputWidth);
		ImGui::InputText("##GamePath", m_configState.gamePathBuffer.data(), m_configState.gamePathBuffer.size());
		drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(inputStart.x + 6.0f, inputStart.y + 7.0f), ToColor(kAccentOrange), "> ");
		ImGui::PopFont();
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(3);

		ImGui::SameLine(0.0f, 8.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 0.14f));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 0.22f));
		ImGui::PushStyleColor(ImGuiCol_Border, pathExists ? kLatencyGreen : kAccentOrange);
		ImGui::PushStyleColor(ImGuiCol_Text, kAccentOrange);
		ImGui::PushFont(m_fonts.revision);
		if (ImGui::Button(browseLabel, ImVec2(browseWidth, 34.0f)))
		{
			BrowseForExecutablePath();
		}
		ImGui::PopFont();
		ImGui::PopStyleColor(5);
		ImGui::PopStyleVar();

		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(pathStatusColor, pathStatusText);
		ImGui::PopFont();

		ImGui::Dummy(ImVec2(0.0f, 14.0f));

		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(kMutedGray, "%s", launchArgsLabel);
		const float optionalWidth = ImGui::CalcTextSize(optionalLabel).x;
		ImGui::SameLine(panelWidth - optionalWidth);
		ImGui::TextColored(kSubLabelGray, "%s", optionalLabel);
		ImGui::PopFont();

		const ImVec2 argsStart = ImGui::GetCursorScreenPos();
		ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 1.0f));
		ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
		ImGui::PushStyleColor(ImGuiCol_Text, kAccentOrange);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(16.0f, 10.0f));
		ImGui::PushFont(m_fonts.telemetry);
		ImGui::InputTextMultiline("##LaunchArgs", m_configState.launchArgsBuffer.data(), m_configState.launchArgsBuffer.size(), ImVec2(panelWidth, 52.0f), ImGuiInputTextFlags_AutoSelectAll);
		drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(argsStart.x + 6.0f, argsStart.y + 10.0f), ToColor(kWarningOrange), "$ ");
		ImGui::PopFont();
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(3);

		const std::array<const char*, 5> quickTags = { "+ -nolog", "+ -high", "+ -windowed", "+ -novsync", "+ --safe" };
		for (size_t index = 0; index < quickTags.size(); ++index)
		{
			const char* tag = quickTags[index];
			const char* argument = tag + 2;
			const bool isActive = HasArgumentToken(m_configState.launchArgsBuffer.data(), argument);
			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f, 4.0f));
			ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
			ImGui::PushStyleColor(ImGuiCol_Button, isActive ? ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 0.16f) : ImVec4(21.0f / 255.0f, 21.0f / 255.0f, 21.0f / 255.0f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, isActive ? ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 0.22f) : ImVec4(30.0f / 255.0f, 30.0f / 255.0f, 30.0f / 255.0f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonActive, isActive ? ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 0.28f) : ImVec4(42.0f / 255.0f, 42.0f / 255.0f, 42.0f / 255.0f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_Border, isActive ? kAccentOrange : ImVec4(34.0f / 255.0f, 34.0f / 255.0f, 34.0f / 255.0f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_Text, isActive ? kAccentOrange : kMutedGray);
			ImGui::PushFont(m_fonts.revision);
			if (ImGui::Button(tag))
			{
				ToggleArgumentToken(m_configState.launchArgsBuffer.data(), m_configState.launchArgsBuffer.size(), argument);
			}
			ImGui::PopFont();
			ImGui::PopStyleColor(5);
			ImGui::PopStyleVar(2);

			if (index + 1 < quickTags.size())
			{
				ImGui::SameLine();
			}
		}
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);
}

void ImGuiLayer::RenderRuntimeFlagsPanel()
{
	ImGui::SetNextWindowDockID(m_configDockId, ImGuiCond_FirstUseEver);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
	ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
	constexpr ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::Begin("Runtime Flags###config_runtime_flags", nullptr, panelFlags))
	{
		const float panelWidth = DrawConfigPanelHeader(m_fonts.telemetry, m_fonts.revision, GetLocalizedText("config.flags.header", "RUNTIME FLAGS"), "CFG.02");
		(void)panelWidth;

		ImGui::Columns(2, nullptr, false);

		const float forceCardWidth = ImGui::GetColumnWidth() - 8.0f;
		const ImVec2 forceCardMin = ImGui::GetCursorScreenPos();
		const ImVec2 forceCardSize = ImVec2(forceCardWidth, 90.0f);
		const ImVec2 forceCardMax = ImVec2(forceCardMin.x + forceCardSize.x, forceCardMin.y + forceCardSize.y);
		ImGui::InvisibleButton("##ForceDx11Card", forceCardSize);
		const bool forceHovered = ImGui::IsItemHovered();
		if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
		{
			m_configState.forceDx11Mode = !m_configState.forceDx11Mode;
		}

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const bool forceEnabled = m_configState.forceDx11Mode;
		const ImVec4 forceFill = forceEnabled ? ImVec4(25.0f / 255.0f, 21.0f / 255.0f, 17.0f / 255.0f, 1.0f) : (forceHovered ? ImVec4(18.0f / 255.0f, 18.0f / 255.0f, 18.0f / 255.0f, 1.0f) : kConfigPanelBackground);
		drawList->AddRectFilled(forceCardMin, forceCardMax, ToColor(forceFill));
		drawList->AddRect(forceCardMin, forceCardMax, ToColor(forceEnabled ? kAccentOrange : kDividerColor), 0.0f, 0, forceEnabled ? 1.5f : 1.0f);
		drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(forceCardMin.x + 12.0f, forceCardMin.y + 12.0f), ToColor(forceEnabled ? kAccentOrange : kMutedGray), forceEnabled ? "[X]" : "[ ]");
		drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(forceCardMin.x + 48.0f, forceCardMin.y + 12.0f), ToColor(kActiveWhite), GetLocalizedText("config.flags.force_dx11.title", "FORCE DX11 MODE"));
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(forceCardMin.x + 48.0f, forceCardMin.y + 34.0f), ToColor(kMutedGray), GetLocalizedText("config.flags.force_dx11.desc", "Override default DX12 renderer - improves legacy GPU stability"), nullptr, forceCardSize.x - 60.0f);

		ImGui::NextColumn();

		const float autoCardWidth = ImGui::GetColumnWidth() - 8.0f;
		const ImVec2 autoCardMin = ImGui::GetCursorScreenPos();
		const ImVec2 autoCardSize = ImVec2(autoCardWidth, 90.0f);
		const ImVec2 autoCardMax = ImVec2(autoCardMin.x + autoCardSize.x, autoCardMin.y + autoCardSize.y);
		ImGui::InvisibleButton("##AutoStartCard", autoCardSize);
		const bool autoHovered = ImGui::IsItemHovered();
		if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
		{
			m_configState.autoStartOnBoot = !m_configState.autoStartOnBoot;
		}

		const bool autoEnabled = m_configState.autoStartOnBoot;
		drawList->AddRectFilled(autoCardMin, autoCardMax, ToColor(autoHovered ? ImVec4(18.0f / 255.0f, 18.0f / 255.0f, 18.0f / 255.0f, 1.0f) : kConfigPanelBackground));
		drawList->AddRect(autoCardMin, autoCardMax, ToColor(autoEnabled ? kAccentOrange : kDividerColor), 0.0f, 0, 1.0f);
		const ImVec2 checkboxMin = ImVec2(autoCardMin.x + 12.0f, autoCardMin.y + 14.0f);
		const ImVec2 checkboxMax = ImVec2(checkboxMin.x + 12.0f, checkboxMin.y + 12.0f);
		drawList->AddRect(checkboxMin, checkboxMax, ToColor(autoEnabled ? kAccentOrange : kMutedGray), 0.0f, 0, 1.0f);
		if (autoEnabled)
		{
			drawList->AddLine(ImVec2(checkboxMin.x + 2.0f, checkboxMin.y + 6.0f), ImVec2(checkboxMin.x + 5.0f, checkboxMin.y + 9.0f), ToColor(kAccentOrange), 1.2f);
			drawList->AddLine(ImVec2(checkboxMin.x + 5.0f, checkboxMin.y + 9.0f), ImVec2(checkboxMax.x - 2.0f, checkboxMin.y + 2.0f), ToColor(kAccentOrange), 1.2f);
		}
		drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(autoCardMin.x + 32.0f, autoCardMin.y + 12.0f), ToColor(kActiveWhite), GetLocalizedText("config.flags.auto_start.title", "AUTO-START ON BOOT"));
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(autoCardMin.x + 32.0f, autoCardMin.y + 34.0f), ToColor(kMutedGray), GetLocalizedText("config.flags.auto_start.desc", "Register launcher with system startup (HKCU\\Run)"), nullptr, autoCardSize.x - 42.0f);

		ImGui::Columns(1);
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);
}

void ImGuiLayer::RenderCloseBehaviorPanel()
{
	ImGui::SetNextWindowDockID(m_configDockId, ImGuiCond_FirstUseEver);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
	ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
	constexpr ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::Begin("Close Behavior###config_close_behavior", nullptr, panelFlags))
	{
		DrawConfigPanelHeader(m_fonts.telemetry, m_fonts.revision, GetLocalizedText("config.close_behavior.header", "CLOSE BEHAVIOR"), "CFG.03");
		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(kMutedGray, "%s", GetLocalizedText("config.close_behavior.prompt", "ACTION ON PRESS [X] // SELECT ONE"));
		ImGui::PopFont();
		ImGui::Dummy(ImVec2(0.0f, 10.0f));

		ImGui::Columns(2, nullptr, false);
		const float cardHeight = 76.0f;
		const std::array<const char*, 2> ids = { "##MinimizeToTrayCard", "##CloseLauncherCard" };
		const std::array<ConfigState::CloseBehavior, 2> options = {
			ConfigState::CloseBehavior::MinimizeToTray,
			ConfigState::CloseBehavior::CloseLauncher
		};
		const std::array<const char*, 2> titles = {
			GetLocalizedText("config.close_behavior.minimize.title", "MINIMIZE TO TRAY"),
			GetLocalizedText("config.close_behavior.close.title", "CLOSE LAUNCHER")
		};
		const std::array<const char*, 2> descriptions = {
			GetLocalizedText("config.close_behavior.minimize.desc", "Keep background services active - faster relaunch"),
			GetLocalizedText("config.close_behavior.close.desc", "Terminate process - release all allocated resources")
		};

		for (size_t index = 0; index < options.size(); ++index)
		{
			const float cardWidth = ImGui::GetColumnWidth() - 8.0f;
			const ImVec2 cardMin = ImGui::GetCursorScreenPos();
			const ImVec2 cardSize = ImVec2(cardWidth, cardHeight);
			const ImVec2 cardMax = ImVec2(cardMin.x + cardSize.x, cardMin.y + cardSize.y);
			ImGui::InvisibleButton(ids[index], cardSize);
			const bool hovered = ImGui::IsItemHovered();
			if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
			{
				m_configState.closeBehavior = options[index];
			}

			const bool selected = m_configState.closeBehavior == options[index];
			const ImVec4 fillColor = selected ? ImVec4(25.0f / 255.0f, 21.0f / 255.0f, 17.0f / 255.0f, 1.0f) : (hovered ? ImVec4(18.0f / 255.0f, 18.0f / 255.0f, 18.0f / 255.0f, 1.0f) : kConfigPanelBackground);
			const ImVec4 borderColor = selected ? kAccentOrange : kDividerColor;
			const ImVec4 titleColor = selected ? kActiveWhite : WithAlpha(kActiveWhite, 0.68f);
			const ImVec4 bodyColor = selected ? kMutedGray : WithAlpha(kMutedGray, 0.68f);

			ImDrawList* drawList = ImGui::GetWindowDrawList();
			drawList->AddRectFilled(cardMin, cardMax, ToColor(fillColor));
			drawList->AddRect(cardMin, cardMax, ToColor(borderColor), 0.0f, 0, selected ? 2.0f : 1.0f);
			const ImVec2 radioCenter = ImVec2(cardMin.x + 18.0f, cardMin.y + (cardHeight * 0.5f));
			drawList->AddCircle(radioCenter, 6.0f, ToColor(selected ? kAccentOrange : bodyColor), 16, 1.2f);
			if (selected)
			{
				drawList->AddCircleFilled(radioCenter, 3.0f, ToColor(kAccentOrange), 12);
			}

			drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(cardMin.x + 34.0f, cardMin.y + 14.0f), ToColor(titleColor), titles[index]);
			drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(cardMin.x + 34.0f, cardMin.y + 35.0f), ToColor(bodyColor), descriptions[index], nullptr, cardSize.x - 46.0f);

			if (index + 1 < options.size())
			{
				ImGui::NextColumn();
			}
		}

		ImGui::Columns(1);
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);
}

void ImGuiLayer::RenderNetworkBandwidthPanel()
{
	ImGui::SetNextWindowDockID(m_configDockId, ImGuiCond_FirstUseEver);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
	ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
	constexpr ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::Begin("Network // Bandwidth###config_network_bandwidth", nullptr, panelFlags))
	{
		const float panelWidth = DrawConfigPanelHeader(m_fonts.telemetry, m_fonts.revision, GetLocalizedText("config.bandwidth.header", "NETWORK // BANDWIDTH"), "CFG.04");
		const ImVec2 toggleSize = ImVec2(42.0f, 22.0f);

		ImGui::PushFont(m_fonts.telemetry);
		ImGui::TextColored(kActiveWhite, "%s", GetLocalizedText("config.bandwidth.limit", "DOWNLOAD SPEED LIMIT // NET.THROTTLE"));
		ImGui::PopFont();
		ImGui::SameLine();
		ImGui::SetCursorPosX((std::max)(0.0f, panelWidth - toggleSize.x));
		RenderToggleSwitch("##BandwidthLimitToggle", &m_configState.bandwidthLimitEnabled, toggleSize);

		ImGui::Dummy(ImVec2(0.0f, 12.0f));
		char speedText[32] = {};
		sprintf_s(speedText, "%d MB/s", m_configState.bandwidthLimitMbps);
		const float speedWidth = MeasureTextWidth(m_fonts.branding, 28.0f, speedText);
		const ImVec2 speedMin = ImGui::GetCursorScreenPos();
		ImGui::Dummy(ImVec2(0.0f, 34.0f));
		ImGui::GetWindowDrawList()->AddText(m_fonts.branding, 28.0f, ImVec2(speedMin.x + panelWidth - speedWidth, speedMin.y), ToColor(m_configState.bandwidthLimitEnabled ? kAccentOrange : WithAlpha(kMutedGray, 0.78f)), speedText);

		RenderBandwidthSlider("##BandwidthSlider", &m_configState.bandwidthLimitMbps, 1, 160, ImVec2(panelWidth, 46.0f), m_configState.bandwidthLimitEnabled, m_fonts.revision);
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);
}

void ImGuiLayer::RenderAboutSystemPanel()
{
	ImGui::SetNextWindowDockID(m_configDockId, ImGuiCond_FirstUseEver);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
	ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
	constexpr ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::Begin("About // System###config_about_system", nullptr, panelFlags))
	{
		const float panelWidth = DrawConfigPanelHeader(m_fonts.telemetry, m_fonts.revision, GetLocalizedText("config.about.header", "ABOUT // SYSTEM"), "INFO.01");
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 brandMin = ImGui::GetCursorScreenPos();
		const ImVec2 brandMax = ImVec2(brandMin.x + 40.0f, brandMin.y + 40.0f);
		drawList->AddRectFilled(brandMin, brandMax, ToColor(kAccentOrange));
		drawList->AddRectFilled(ImVec2(brandMin.x + 9.0f, brandMin.y + 9.0f), ImVec2(brandMax.x - 9.0f, brandMax.y - 9.0f), ToColor(kPureBlack));
		drawList->AddText(m_fonts.branding, 24.0f, ImVec2(brandMin.x + 54.0f, brandMin.y - 2.0f), ToColor(kAccentOrange), "ENDFIELD");
		drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(brandMin.x + 54.0f, brandMin.y + 24.0f), ToColor(kActiveWhite), GetLocalizedText("config.about.operator_terminal", "OPERATOR TERMINAL"));
		ImGui::Dummy(ImVec2(0.0f, 52.0f));

		struct InfoRow
		{
			const char* key;
			const char* value;
			ImVec4 color;
		};

		const std::array<InfoRow, 5> rows = { {
			{ "LAUNCHER", "v0.1.0", kActiveWhite },
			{ "BUILD DATE", "2026/5/29", kActiveWhite },
			{ "ENGINE", "DEAR IMGUI", kActiveWhite },
			{ "CHANNEL", "RELEASE", kAccentOrange },
			{ "DISTRO ID", "ringco", kAccentOrange }
		} };

		ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(0.0f, 6.0f));
		if (ImGui::BeginTable("##AboutSystemTable", 2, ImGuiTableFlags_SizingStretchProp, ImVec2(panelWidth, 0.0f)))
		{
			ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, 0.48f);
			ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.52f);
			for (const InfoRow& row : rows)
			{
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::PushFont(m_fonts.revision);
				ImGui::TextColored(kMutedGray, "%s", row.key);
				ImGui::PopFont();

				ImGui::TableSetColumnIndex(1);
				const float valueWidth = MeasureTextWidth(m_fonts.telemetry, kTelemetryFontSize, row.value);
				ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(0.0f, ImGui::GetContentRegionAvail().x - valueWidth));
				ImGui::PushFont(m_fonts.telemetry);
				ImGui::TextColored(row.color, "%s", row.value);
				ImGui::PopFont();
			}
			ImGui::EndTable();
		}
		ImGui::PopStyleVar();

		ImGui::Dummy(ImVec2(0.0f, 10.0f));
		const ImVec2 buttonMin = ImGui::GetCursorScreenPos();
		const ImVec2 buttonSize = ImVec2(panelWidth, 34.0f);
		const ImVec2 buttonMax = ImVec2(buttonMin.x + buttonSize.x, buttonMin.y + buttonSize.y);
		ImGui::InvisibleButton("##CheckUpdatesButton", buttonSize);
		const bool hovered = ImGui::IsItemHovered();
		if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
		{
			OutputDebugStringA("Check for updates requested\n");
		}

		const ImVec4 borderColor = hovered ? kAccentOrange : kDividerColor;
		const ImVec4 textColor = hovered ? kAccentOrange : kActiveWhite;
		drawList->AddRectFilled(buttonMin, buttonMax, ToColor(hovered ? ImVec4(22.0f / 255.0f, 22.0f / 255.0f, 22.0f / 255.0f, 1.0f) : ImVec4(0.0f, 0.0f, 0.0f, 0.0f)));
		drawList->AddRect(buttonMin, buttonMax, ToColor(borderColor), 0.0f, 0, 1.0f);
		const char* buttonLabel = GetLocalizedText("config.about.check_updates", "CHECK FOR UPDATES");
		const float buttonLabelWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, buttonLabel);
		const float contentStartX = buttonMin.x + ((buttonSize.x - (buttonLabelWidth + 18.0f)) * 0.5f);
		drawList->AddCircle(ImVec2(contentStartX + 5.0f, buttonMin.y + 17.0f), 5.0f, ToColor(textColor), 16, 1.0f);
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(contentStartX + 18.0f, buttonMin.y + 10.0f), ToColor(textColor), buttonLabel);
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);
}

void ImGuiLayer::RenderVersionLegalPanel()
{
	ImGui::SetNextWindowDockID(m_configDockId, ImGuiCond_FirstUseEver);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
	ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
	constexpr ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar;
	if (ImGui::Begin("Version History & Legal###config_version_legal", nullptr, panelFlags))
	{
		const float panelWidth = DrawConfigPanelHeader(m_fonts.telemetry, m_fonts.revision, GetLocalizedText("config.legal.header", "VERSION HISTORY + LEGAL"), "VER.LOG / DOC.AGR");
		auto renderSectionHeader = [&](const char* label)
		{
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			const ImVec2 sectionMin = ImGui::GetCursorScreenPos();
			drawList->AddRectFilled(sectionMin, ImVec2(sectionMin.x + 5.0f, sectionMin.y + 5.0f), ToColor(kAccentOrange));
			drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(sectionMin.x + 12.0f, sectionMin.y - 1.0f), ToColor(kActiveWhite), label);
			drawList->AddLine(ImVec2(sectionMin.x, sectionMin.y + 14.0f), ImVec2(sectionMin.x + panelWidth, sectionMin.y + 14.0f), ToColor(kDividerColor), 1.0f);
			ImGui::Dummy(ImVec2(0.0f, 22.0f));
		};

		renderSectionHeader(GetLocalizedText("config.legal.version_history", "VERSION HISTORY // VER.LOG"));
		const float versionHeight = (std::min)(160.0f, (std::max)(104.0f, ImGui::GetContentRegionAvail().y * 0.42f));
		ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 6.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 0.0f);
		ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
		ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, kAccentOrange);
		ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ImVec4(1.0f, 110.0f / 255.0f, 24.0f / 255.0f, 1.0f));
		ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, ImVec4(233.0f / 255.0f, 72.0f / 255.0f, 0.0f, 1.0f));
		if (ImGui::BeginChild("##VersionHistoryScroll", ImVec2(0.0f, versionHeight), true, ImGuiWindowFlags_AlwaysVerticalScrollbar))
		{
			struct VersionRow
			{
				const char* version;
				const char* status;
				const char* date;
				ImVec4 dotColor;
			};

			const std::array<VersionRow, 4> rows = { {
				{ "v0.1.0", "CURRENT", "2027.05.27", kLatencyGreen },
				{ "v4.7.20", "STABLE", "2027.05.10", kLatencyGreen },
				{ "v4.7.19", "STABLE", "2027.05.04", kLatencyGreen },
				{ "v4.7.18", "DEPRECATED", "2027.04.22", kMutedGray }
			} };

			ImDrawList* childDrawList = ImGui::GetWindowDrawList();
			const float contentWidth = ImGui::GetContentRegionAvail().x;
			for (const VersionRow& row : rows)
			{
				const float rowHeight = 32.0f;
				const ImVec2 rowMin = ImGui::GetCursorScreenPos();
				const ImVec2 rowMax = ImVec2(rowMin.x + contentWidth, rowMin.y + rowHeight);
				ImGui::Dummy(ImVec2(contentWidth, rowHeight));

				childDrawList->AddCircleFilled(ImVec2(rowMin.x + 10.0f, rowMin.y + (rowHeight * 0.5f)), 3.0f, ToColor(row.dotColor), 12);
				childDrawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(rowMin.x + 20.0f, rowMin.y + 5.0f), ToColor(kActiveWhite), row.version);
				childDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(rowMin.x + 86.0f, rowMin.y + 7.0f), ToColor(row.dotColor), row.status);
				const float dateWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, row.date);
				childDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(rowMax.x - dateWidth - 8.0f, rowMin.y + 7.0f), ToColor(kSubLabelGray), row.date);
				childDrawList->AddLine(ImVec2(rowMin.x, rowMax.y), ImVec2(rowMax.x, rowMax.y), ToColor(kDividerColor), 1.0f);
			}
		}
		ImGui::EndChild();
		ImGui::PopStyleColor(4);
		ImGui::PopStyleVar(2);

		ImGui::Dummy(ImVec2(0.0f, 10.0f));
		renderSectionHeader(GetLocalizedText("config.legal.documents", "LEGAL // EULA // DOC.AGR"));

		struct LegalItem
		{
			const char* id;
			const char* title;
			const char* subtitle;
			const char* debugText;
		};

		const std::array<LegalItem, 4> items = { {
			{ "##LegalAgreement", GetLocalizedText("config.legal.user_agreement.title", "User Agreement"), GetLocalizedText("config.legal.user_agreement.subtitle", "Effective 2027.01.04  rev.12"), "Legal item opened: User Agreement\n" },
			{ "##LegalPrivacy", GetLocalizedText("config.legal.privacy.title", "Privacy Policy"), GetLocalizedText("config.legal.privacy.subtitle", "Data handling & telemetry scope"), "Legal item opened: Privacy Policy\n" },
			{ "##LegalLicenses", GetLocalizedText("config.legal.licenses.title", "Third-Party Licenses"), GetLocalizedText("config.legal.licenses.subtitle", "Open-source attributions"), "Legal item opened: Third-Party Licenses\n" },
			{ "##LegalConduct", GetLocalizedText("config.legal.conduct.title", "Code of Conduct"), GetLocalizedText("config.legal.conduct.subtitle", "Operator community guidelines"), "Legal item opened: Code of Conduct\n" }
		} };

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		for (const LegalItem& item : items)
		{
			const ImVec2 itemMin = ImGui::GetCursorScreenPos();
			const ImVec2 itemSize = ImVec2(panelWidth, 42.0f);
			const ImVec2 itemMax = ImVec2(itemMin.x + itemSize.x, itemMin.y + itemSize.y);
			ImGui::InvisibleButton(item.id, itemSize);
			const bool hovered = ImGui::IsItemHovered();
			if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
			{
				OutputDebugStringA(item.debugText);
			}

			drawList->AddRectFilled(itemMin, itemMax, ToColor(hovered ? ImVec4(22.0f / 255.0f, 22.0f / 255.0f, 22.0f / 255.0f, 1.0f) : ImVec4(0.0f, 0.0f, 0.0f, 0.0f)));
			drawList->AddLine(ImVec2(itemMin.x, itemMax.y), ImVec2(itemMax.x, itemMax.y), ToColor(kDividerColor), 1.0f);
			DrawDocumentGlyph(drawList, ImVec2(itemMin.x + 10.0f, itemMin.y + 14.0f), ToColor(kAccentOrange));
			drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(itemMin.x + 30.0f, itemMin.y + 7.0f), ToColor(hovered ? kActiveWhite : kMutedGray), item.title);
			drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(itemMin.x + 30.0f, itemMin.y + 23.0f), ToColor(kSubLabelGray), item.subtitle);
			DrawChevronRight(drawList, ImVec2(itemMax.x - 16.0f, itemMin.y + 21.0f), ToColor(hovered ? kAccentOrange : kMutedGray));
		}
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);
}

void ImGuiLayer::RenderConfigControlRow()
{
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	const ImVec2 windowMin = ImGui::GetWindowPos();
	const ImVec2 windowSize = ImGui::GetWindowSize();
	const ImVec2 windowMax = ImVec2(windowMin.x + windowSize.x, windowMin.y + windowSize.y);
	const bool hasPendingChanges = !(m_configState == m_appliedConfigState);
	const char* headerText = GetLocalizedText("config.controls.header", "CONFIG CONTROLS // LOCAL STATE");
	const char* statusText = hasPendingChanges
		? GetLocalizedText("config.controls.pending", "CHANGES PENDING")
		: GetLocalizedText("config.controls.applied", "ALL CHANGES APPLIED");
	const char* localeLabel = GetLocalizedText("config.controls.language", "LANGUAGE");
	const char* resetLabel = GetLocalizedText("config.controls.reset", "RESET");
	const char* applyLabel = GetLocalizedText("config.controls.apply", "APPLY CHANGES");
	const ImVec4 statusColor = hasPendingChanges ? kAccentOrange : kMutedGray;
	const float toolbarPaddingX = 12.0f;
	const float controlHeight = 30.0f;
	const float controlTop = windowMin.y + std::floor((windowSize.y - controlHeight) * 0.5f);
	const float controlCenterY = controlTop + (controlHeight * 0.5f);
	const float revisionTextY = std::floor(controlCenterY - (kRevisionFontSize * 0.5f)) - 1.0f;
	const float telemetryTextY = std::floor(controlCenterY - (kTelemetryFontSize * 0.5f)) - 1.0f;
	const float labelGap = 10.0f;
	const float buttonGap = 8.0f;
	const float groupGap = 14.0f;

	drawList->AddRectFilled(windowMin, windowMax, ToColor(kConfigPanelBackground));
	drawList->AddLine(ImVec2(windowMin.x, windowMin.y + windowSize.y - 1.0f), ImVec2(windowMin.x + windowSize.x, windowMin.y + windowSize.y - 1.0f), ToColor(kDividerColor), 1.0f);
	const ImVec2 markerMin = ImVec2(windowMin.x + toolbarPaddingX, controlCenterY - 3.0f);
	const ImVec2 markerMax = ImVec2(markerMin.x + 6.0f, markerMin.y + 6.0f);
	drawList->AddRectFilled(markerMin, markerMax, ToColor(kAccentOrange));
	const float headerTextX = markerMax.x + 8.0f;
	drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(headerTextX, revisionTextY), ToColor(kMutedGray), headerText);

	const ImVec2 localeButtonSize = ImVec2(54.0f, controlHeight);
	const float localeLabelWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, localeLabel);
	const float resetLabelWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, resetLabel);
	const float applyLabelWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, applyLabel);
	const ImVec2 resetSize = ImVec2((std::max)(96.0f, resetLabelWidth + 44.0f), controlHeight);
	const ImVec2 applySize = ImVec2((std::max)(156.0f, applyLabelWidth + 48.0f), controlHeight);
	const float totalWidth = localeLabelWidth + labelGap + (localeButtonSize.x * 2.0f) + buttonGap + groupGap + resetSize.x + buttonGap + applySize.x;
	const float controlGroupLeft = windowMax.x - toolbarPaddingX - totalWidth;

	const float headerRight = headerTextX + MeasureTextWidth(m_fonts.revision, kRevisionFontSize, headerText);
	const float statusWidth = MeasureTextWidth(m_fonts.telemetry, kTelemetryFontSize, statusText);
	const float statusLeft = headerRight + 18.0f;
	const float statusRight = controlGroupLeft - 18.0f;
	if (statusRight > statusLeft)
	{
		const float statusX = (std::max)(statusLeft, statusRight - statusWidth);
		const ImVec4 statusClipRect(statusLeft, windowMin.y, statusRight, windowMax.y);
		drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(statusX, telemetryTextY), ToColor(statusColor), statusText, nullptr, 0.0f, &statusClipRect);
	}

	const ImVec2 localeLabelMin = ImVec2(controlGroupLeft, revisionTextY);
	drawList->AddText(m_fonts.revision, kRevisionFontSize, localeLabelMin, ToColor(kMutedGray), localeLabel);

	const auto drawLocaleButton = [&](const char* id, const ImVec2& min, const char* code, const char* label)
	{
		const ImVec2 size = localeButtonSize;
		const ImVec2 max = ImVec2(min.x + size.x, min.y + size.y);
		ImGui::SetCursorScreenPos(min);
		ImGui::InvisibleButton(id, size);
		const bool hovered = ImGui::IsItemHovered();
		const bool selected = _stricmp(m_configState.localeCode.data(), code) == 0;
		if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !selected)
		{
			SetConfigLocale(m_configState, code);
		}
		const ImVec4 fill = selected
			? ImVec4(25.0f / 255.0f, 21.0f / 255.0f, 17.0f / 255.0f, 1.0f)
			: (hovered ? ImVec4(24.0f / 255.0f, 24.0f / 255.0f, 24.0f / 255.0f, 1.0f) : ImVec4(18.0f / 255.0f, 18.0f / 255.0f, 18.0f / 255.0f, 1.0f));
		drawList->AddRectFilled(min, max, ToColor(fill));
		drawList->AddRect(min, max, ToColor(selected ? kAccentOrange : kDividerColor), 0.0f, 0, 1.0f);
		const ImU32 textColor = ToColor(selected ? kAccentOrange : (hovered ? kActiveWhite : kMutedGray));
		const float labelWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, label);
		drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(min.x + std::floor((size.x - labelWidth) * 0.5f), revisionTextY), textColor, label);
	};

	const ImVec2 localeEnMin = ImVec2(localeLabelMin.x + localeLabelWidth + labelGap, controlTop);
	drawLocaleButton("##ConfigLocaleEnglish", localeEnMin, "en", "EN");
	const ImVec2 localeZhMin = ImVec2(localeEnMin.x + localeButtonSize.x + buttonGap, controlTop);
	drawLocaleButton("##ConfigLocaleChinese", localeZhMin, "zh-CN", "ZH");

	const ImVec2 resetMin = ImVec2(localeZhMin.x + localeButtonSize.x + groupGap, controlTop);
	ImGui::SetCursorScreenPos(resetMin);

	const ImVec2 resetMax = ImVec2(resetMin.x + resetSize.x, resetMin.y + resetSize.y);
	ImGui::InvisibleButton("##ConfigResetButton", resetSize);
	const bool resetHovered = ImGui::IsItemHovered();
	if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && hasPendingChanges)
	{
		m_configState = m_appliedConfigState;
		LoadLocalePack(m_configState.localeCode.data());
	}
	drawList->AddRectFilled(resetMin, resetMax, ToColor(resetHovered ? ImVec4(34.0f / 255.0f, 34.0f / 255.0f, 34.0f / 255.0f, 1.0f) : ImVec4(20.0f / 255.0f, 20.0f / 255.0f, 20.0f / 255.0f, 1.0f)));
	drawList->AddRect(resetMin, resetMax, ToColor(hasPendingChanges ? kActiveWhite : kDividerColor), 0.0f, 0, 1.0f);
	const ImU32 resetColor = ToColor(hasPendingChanges ? (resetHovered ? kActiveWhite : WithAlpha(kActiveWhite, 0.86f)) : WithAlpha(kMutedGray, 0.75f));
	const float resetIconWidth = 12.0f;
	const float resetContentGap = 9.0f;
	const float resetContentWidth = resetIconWidth + resetContentGap + resetLabelWidth;
	const float resetContentX = resetMin.x + std::floor((resetSize.x - resetContentWidth) * 0.5f);
	DrawRefreshGlyph(drawList, ImVec2(resetContentX + 6.0f, controlCenterY), resetColor);
	drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(resetContentX + resetIconWidth + resetContentGap, revisionTextY), resetColor, resetLabel);

	const ImVec2 applyMin = ImVec2(resetMin.x + resetSize.x + buttonGap, controlTop);
	ImGui::SetCursorScreenPos(applyMin);
	const ImVec2 applyMax = ImVec2(applyMin.x + applySize.x, applyMin.y + applySize.y);
	ImGui::InvisibleButton("##ConfigApplyButton", applySize);
	const bool applyHovered = ImGui::IsItemHovered();
	if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
	{
		m_appliedConfigState = m_configState;
		SaveConfigState(m_appliedConfigState);
		OutputDebugStringA("Config changes applied\n");
	}
	const ImVec4 applyFill = hasPendingChanges ? (applyHovered ? ImVec4(1.0f, 110.0f / 255.0f, 24.0f / 255.0f, 1.0f) : kAccentOrange) : ImVec4(168.0f / 255.0f, 76.0f / 255.0f, 18.0f / 255.0f, 1.0f);
	drawList->AddRectFilled(applyMin, applyMax, ToColor(applyFill));
	drawList->AddRect(applyMin, applyMax, ToColor(hasPendingChanges ? kAccentOrange : ImVec4(198.0f / 255.0f, 92.0f / 255.0f, 24.0f / 255.0f, 1.0f)), 0.0f, 0, 1.0f);
	const float applyIconWidth = 10.0f;
	const float applyContentGap = 8.0f;
	const float applyContentWidth = applyIconWidth + applyContentGap + applyLabelWidth;
	const float applyContentX = applyMin.x + std::floor((applySize.x - applyContentWidth) * 0.5f);
	DrawSaveGlyph(drawList, ImVec2(applyContentX, controlCenterY - 5.0f), ToColor(kMainBackground));
	drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(applyContentX + applyIconWidth + applyContentGap, revisionTextY), ToColor(kMainBackground), applyLabel);
}