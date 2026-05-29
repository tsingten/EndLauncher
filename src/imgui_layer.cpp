#include "imgui_layer.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <string>
#include <string_view>

#include <commdlg.h>
#include <shobjidl.h>

#include <imgui.h>
#include <imgui_internal.h>
#include <backends/imgui_impl_win32.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);

namespace imgui_layer::detail
{
	extern float kBrandingFontSize;
	extern float kTelemetryFontSize;
	extern float kRevisionFontSize;

	constexpr float kTopBarHeight = static_cast<float>(ImGuiLayer::TopBarHeight);
	constexpr float kWindowControlButtonWidth = 46.0f;
	constexpr float kSidebarWidth = 180.0f;
	constexpr float kSidebarItemHeight = 45.0f;
	constexpr float kSidebarBottomSectionHeight = 70.0f;
	constexpr float kBottomStatusBarHeight = 25.0f;
	constexpr float kBottomStatusBarSeam = 1.0f;
	constexpr float kWorkspacePadding = 12.0f;
	constexpr float kPanelPatternSpacing = 18.0f;
	constexpr float kConfigToolbarHeight = 46.0f;
	constexpr float kSidebarItemGap = 12.0f;
	constexpr int kSidebarModsIndex = 1;
	constexpr int kSidebarManagementIndex = 2;
	constexpr int kSidebarSwitchIndex = 3;
	constexpr int kSidebarConfigIndex = 4;
	constexpr int kPageLaunch = 0;
	constexpr int kPageMods = 1;
	constexpr int kPageManagement = 2;
	constexpr int kPageConfig = 3;

	constexpr ImVec4 kMainBackground = ImVec4(11.0f / 255.0f, 11.0f / 255.0f, 11.0f / 255.0f, 1.0f);
	constexpr ImVec4 kSidebarBackground = ImVec4(14.0f / 255.0f, 14.0f / 255.0f, 14.0f / 255.0f, 1.0f);
	constexpr ImVec4 kBottomBarBackground = ImVec4(9.0f / 255.0f, 9.0f / 255.0f, 9.0f / 255.0f, 1.0f);
	constexpr ImVec4 kDividerColor = ImVec4(26.0f / 255.0f, 26.0f / 255.0f, 26.0f / 255.0f, 1.0f);
	constexpr ImVec4 kAccentOrange = ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 1.0f);
	constexpr ImVec4 kMutedGray = ImVec4(136.0f / 255.0f, 136.0f / 255.0f, 136.0f / 255.0f, 1.0f);
	constexpr ImVec4 kHeaderGray = ImVec4(68.0f / 255.0f, 68.0f / 255.0f, 68.0f / 255.0f, 1.0f);
	constexpr ImVec4 kSubLabelGray = ImVec4(102.0f / 255.0f, 102.0f / 255.0f, 102.0f / 255.0f, 1.0f);
	constexpr ImVec4 kWarningOrange = ImVec4(217.0f / 255.0f, 119.0f / 255.0f, 54.0f / 255.0f, 1.0f);
	constexpr ImVec4 kActiveWhite = ImVec4(229.0f / 255.0f, 229.0f / 255.0f, 229.0f / 255.0f, 1.0f);
	constexpr ImVec4 kHoverGray = ImVec4(34.0f / 255.0f, 34.0f / 255.0f, 34.0f / 255.0f, 1.0f);
	constexpr ImVec4 kSidebarItemHover = ImVec4(26.0f / 255.0f, 26.0f / 255.0f, 26.0f / 255.0f, 0.72f);
	constexpr ImVec4 kSidebarItemActive = ImVec4(34.0f / 255.0f, 34.0f / 255.0f, 34.0f / 255.0f, 1.0f);
	constexpr ImVec4 kHoverRed = ImVec4(163.0f / 255.0f, 0.0f, 0.0f, 1.0f);
	constexpr ImVec4 kLatencyGreen = ImVec4(0.0f, 1.0f, 0.0f, 1.0f);
	constexpr ImVec4 kPanelBackground = ImVec4(8.0f / 255.0f, 8.0f / 255.0f, 8.0f / 255.0f, 1.0f);
	constexpr ImVec4 kPanelButtonText = ImVec4(16.0f / 255.0f, 16.0f / 255.0f, 16.0f / 255.0f, 1.0f);
	constexpr ImVec4 kWorkspaceBackground = ImVec4(16.0f / 255.0f, 16.0f / 255.0f, 16.0f / 255.0f, 1.0f);
	constexpr ImVec4 kConfigPanelBackground = ImVec4(13.0f / 255.0f, 13.0f / 255.0f, 13.0f / 255.0f, 1.0f);
	constexpr ImVec4 kPureBlack = ImVec4(5.0f / 255.0f, 5.0f / 255.0f, 5.0f / 255.0f, 1.0f);
	constexpr ImVec4 kBracketWhite = ImVec4(0.92f, 0.92f, 0.92f, 1.0f);

	std::wstring Utf8ToWide(const char* utf8Text)
	{
		if (utf8Text == nullptr || utf8Text[0] == '\0')
		{
			return {};
		}

		const int wideLength = MultiByteToWideChar(CP_UTF8, 0, utf8Text, -1, nullptr, 0);
		if (wideLength <= 0)
		{
			return {};
		}

		std::wstring wideText(static_cast<size_t>(wideLength - 1), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, utf8Text, -1, wideText.data(), wideLength);
		return wideText;
	}

	bool WideToUtf8(const wchar_t* wideText, char* destination, size_t destinationSize)
	{
		if (destination == nullptr || destinationSize == 0)
		{
			return false;
		}

		destination[0] = '\0';
		if (wideText == nullptr || wideText[0] == L'\0')
		{
			return true;
		}

		const int requiredLength = WideCharToMultiByte(CP_UTF8, 0, wideText, -1, nullptr, 0, nullptr, nullptr);
		if (requiredLength <= 0 || static_cast<size_t>(requiredLength) > destinationSize)
		{
			return false;
		}

		return WideCharToMultiByte(CP_UTF8, 0, wideText, -1, destination, static_cast<int>(destinationSize), nullptr, nullptr) > 0;
	}

	std::filesystem::path ResolvePickerInitialDirectory(const std::filesystem::path& candidatePath)
	{
		if (candidatePath.empty())
		{
			return {};
		}

		std::error_code errorCode;
		if (std::filesystem::is_directory(candidatePath, errorCode))
		{
			return candidatePath;
		}

		errorCode.clear();
		if (std::filesystem::is_regular_file(candidatePath, errorCode))
		{
			return candidatePath.parent_path();
		}

		return {};
	}

	std::filesystem::path ShowFileSystemOpenDialog(
		HWND ownerWindow,
		const std::filesystem::path& initialPath,
		DWORD dialogOptions,
		const COMDLG_FILTERSPEC* filterSpecs = nullptr,
		UINT filterSpecCount = 0,
		const wchar_t* defaultExtension = nullptr)
	{
		std::filesystem::path selectedPath;
		const HRESULT initResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
		const bool shouldUninitialize = SUCCEEDED(initResult);
		if (FAILED(initResult) && initResult != RPC_E_CHANGED_MODE)
		{
			return {};
		}

		IFileOpenDialog* dialog = nullptr;
		try
		{
			if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
			{
				DWORD options = 0;
				if (SUCCEEDED(dialog->GetOptions(&options)))
				{
					options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | dialogOptions;
					if ((dialogOptions & FOS_PICKFOLDERS) == 0)
					{
						options |= FOS_FILEMUSTEXIST;
					}
					dialog->SetOptions(options);
				}

				if (filterSpecs != nullptr && filterSpecCount > 0)
				{
					dialog->SetFileTypes(filterSpecCount, filterSpecs);
					dialog->SetFileTypeIndex(1);
				}

				if (defaultExtension != nullptr && defaultExtension[0] != L'\0')
				{
					dialog->SetDefaultExtension(defaultExtension);
				}

				const std::filesystem::path initialDirectory = ResolvePickerInitialDirectory(initialPath);
				if (!initialDirectory.empty())
				{
					IShellItem* folderItem = nullptr;
					if (SUCCEEDED(SHCreateItemFromParsingName(initialDirectory.c_str(), nullptr, IID_PPV_ARGS(&folderItem))))
					{
						dialog->SetFolder(folderItem);
						folderItem->Release();
					}
				}

				if (SUCCEEDED(dialog->Show(ownerWindow)))
				{
					IShellItem* result = nullptr;
					if (SUCCEEDED(dialog->GetResult(&result)))
					{
						PWSTR fileSystemPath = nullptr;
						if (SUCCEEDED(result->GetDisplayName(SIGDN_FILESYSPATH, &fileSystemPath)) && fileSystemPath != nullptr)
						{
							selectedPath = fileSystemPath;
							CoTaskMemFree(fileSystemPath);
						}

						result->Release();
					}
				}
			}
		}
		catch (...)
		{
			selectedPath.clear();
		}

		if (dialog != nullptr)
		{
			dialog->Release();
		}

		if (shouldUninitialize)
		{
			CoUninitialize();
		}

		return selectedPath;
	}

	bool HasArgumentToken(const char* arguments, std::string_view token)
	{
		std::istringstream stream(arguments != nullptr ? arguments : "");
		std::string current;
		while (stream >> current)
		{
			if (current == token)
			{
				return true;
			}
		}

		return false;
	}

	void ToggleArgumentToken(char* arguments, size_t argumentsSize, std::string_view token)
	{
		std::istringstream stream(arguments != nullptr ? arguments : "");
		std::string current;
		std::string rebuilt;
		bool removed = false;
		while (stream >> current)
		{
			if (!removed && current == token)
			{
				removed = true;
				continue;
			}

			if (!rebuilt.empty())
			{
				rebuilt.push_back(' ');
			}
			rebuilt += current;
		}

		if (!removed)
		{
			if (!rebuilt.empty())
			{
				rebuilt.push_back(' ');
			}
			rebuilt.append(token.data(), token.size());
		}

		strncpy_s(arguments, argumentsSize, rebuilt.c_str(), _TRUNCATE);
	}

	bool DoesExecutablePathExist(const char* path)
	{
		const std::wstring widePath = Utf8ToWide(path);
		if (widePath.empty())
		{
			return false;
		}

		std::error_code errorCode;
		const std::filesystem::path filePath(widePath);
		return std::filesystem::exists(filePath, errorCode) && std::filesystem::is_regular_file(filePath, errorCode);
	}

	ImU32 ToColor(const ImVec4& color)
	{
		return ImGui::ColorConvertFloat4ToU32(color);
	}

	ImFont* LoadFontIfExists(ImGuiIO& io, const char* path, float size)
	{
		return io.Fonts->AddFontFromFileTTF(path, size);
	}

	void DrawDiagonalLinePattern(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, ImU32 color, float spacing)
	{
		const float width = max.x - min.x;
		const float height = max.y - min.y;
		for (float offset = -height; offset < width; offset += spacing)
		{
			drawList->AddLine(ImVec2(min.x + offset, min.y), ImVec2(min.x + offset + height, max.y), color, 1.0f);
		}
	}

	void DrawSquareGridPattern(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, ImU32 color, float spacing)
	{
		for (float x = min.x; x <= max.x; x += spacing)
		{
			drawList->AddLine(ImVec2(x, min.y), ImVec2(x, max.y), color, 1.0f);
		}
		for (float y = min.y; y <= max.y; y += spacing)
		{
			drawList->AddLine(ImVec2(min.x, y), ImVec2(max.x, y), color, 1.0f);
		}
	}

	template <size_t N>
	void CopyString(std::array<char, N>& destination, const char* source)
	{
		strncpy_s(destination.data(), destination.size(), source, _TRUNCATE);
	}

	ImVec4 LerpColor(const ImVec4& from, const ImVec4& to, float amount)
	{
		return ImVec4(
			ImLerp(from.x, to.x, amount),
			ImLerp(from.y, to.y, amount),
			ImLerp(from.z, to.z, amount),
			ImLerp(from.w, to.w, amount));
	}

	std::string GetDirectoryLabel(const char* executablePath)
	{
		const std::wstring widePath = Utf8ToWide(executablePath);
		if (widePath.empty())
		{
			return {};
		}

		std::filesystem::path path(widePath);
		std::wstring directory = path.has_parent_path() ? path.parent_path().wstring() : path.wstring();
		if (!directory.empty() && directory.back() != L'\\' && directory.back() != L'/')
		{
			directory.push_back(L'\\');
		}

		std::array<char, 512> buffer{};
		if (!WideToUtf8(directory.c_str(), buffer.data(), buffer.size()))
		{
			return {};
		}

		return buffer.data();
	}

	void DrawFolderIcon(ImDrawList* drawList, const ImVec2& min, ImU32 color)
	{
		drawList->AddRect(ImVec2(min.x, min.y + 4.0f), ImVec2(min.x + 14.0f, min.y + 13.0f), color, 0.0f, 0, 1.0f);
		drawList->AddRect(ImVec2(min.x + 2.0f, min.y), ImVec2(min.x + 7.0f, min.y + 4.0f), color, 0.0f, 0, 1.0f);
	}

	void DrawChipIcon(ImDrawList* drawList, const ImVec2& min, ImU32 color)
	{
		drawList->AddRect(ImVec2(min.x + 3.0f, min.y + 3.0f), ImVec2(min.x + 13.0f, min.y + 13.0f), color, 0.0f, 0, 1.0f);
		for (int index = 0; index < 4; ++index)
		{
			const float offset = 4.0f + (index * 3.0f);
			drawList->AddLine(ImVec2(min.x + offset, min.y), ImVec2(min.x + offset, min.y + 3.0f), color, 1.0f);
			drawList->AddLine(ImVec2(min.x + offset, min.y + 13.0f), ImVec2(min.x + offset, min.y + 16.0f), color, 1.0f);
			drawList->AddLine(ImVec2(min.x, min.y + offset), ImVec2(min.x + 3.0f, min.y + offset), color, 1.0f);
			drawList->AddLine(ImVec2(min.x + 13.0f, min.y + offset), ImVec2(min.x + 16.0f, min.y + offset), color, 1.0f);
		}
	}

	void DrawPulseIcon(ImDrawList* drawList, const ImVec2& min, ImU32 color)
	{
		const std::array<ImVec2, 6> points = {
			ImVec2(min.x, min.y + 9.0f),
			ImVec2(min.x + 4.0f, min.y + 9.0f),
			ImVec2(min.x + 7.0f, min.y + 4.0f),
			ImVec2(min.x + 10.0f, min.y + 13.0f),
			ImVec2(min.x + 13.0f, min.y + 7.0f),
			ImVec2(min.x + 18.0f, min.y + 7.0f)
		};
		drawList->AddPolyline(points.data(), static_cast<int>(points.size()), color, ImDrawFlags_None, 1.2f);
	}

	void ActivatePanelGrabZone(const char* id, float height)
	{
		ImGuiWindow* window = ImGui::GetCurrentWindow();
		if (window == nullptr || window->SkipItems)
		{
			return;
		}

		const ImVec2 cursorBackup = ImGui::GetCursorScreenPos();
		ImGui::SetCursorScreenPos(window->Pos);
		ImGui::InvisibleButton(id, ImVec2(window->Size.x, height));
		if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f))
		{
			ImGui::StartMouseMovingWindow(window);
		}
		ImGui::SetCursorScreenPos(cursorBackup);
	}

	bool DockNodeHasLayout(const ImGuiDockNode* dockNode)
	{
		if (dockNode == nullptr)
		{
			return false;
		}

		return dockNode->Windows.Size > 0 || dockNode->ChildNodes[0] != nullptr || dockNode->ChildNodes[1] != nullptr;
	}

	float MeasureTextWidth(ImFont* font, float fontSize, const char* text)
	{
		if (font == nullptr || text == nullptr)
		{
			return 0.0f;
		}

		return font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text).x;
	}

	ImVec4 WithAlpha(const ImVec4& color, float alpha)
	{
		return ImVec4(color.x, color.y, color.z, alpha);
	}

	float DrawConfigPanelHeader(ImFont* titleFont, ImFont* tagFont, const char* title, const char* tag, const ImVec4& titleColor, const ImVec4& tagColor)
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 headerMin = ImGui::GetCursorScreenPos();
		const float width = ImGui::GetContentRegionAvail().x;
		constexpr float headerHeight = 22.0f;

		drawList->AddRectFilled(headerMin, ImVec2(headerMin.x + 6.0f, headerMin.y + 6.0f), ToColor(kAccentOrange));
		drawList->AddText(titleFont, kTelemetryFontSize, ImVec2(headerMin.x + 14.0f, headerMin.y - 2.0f), ToColor(titleColor), title);
		if (tag != nullptr && tag[0] != '\0')
		{
			const float tagWidth = MeasureTextWidth(tagFont, kRevisionFontSize, tag);
			drawList->AddText(tagFont, kRevisionFontSize, ImVec2(headerMin.x + width - tagWidth, headerMin.y), ToColor(tagColor), tag);
		}
		drawList->AddLine(ImVec2(headerMin.x, headerMin.y + headerHeight), ImVec2(headerMin.x + width, headerMin.y + headerHeight), ToColor(kDividerColor), 1.0f);
		ImGui::Dummy(ImVec2(0.0f, headerHeight + 8.0f));
		return width;
	}

	bool RenderToggleSwitch(const char* id, bool* value, const ImVec2& size)
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 buttonMin = ImGui::GetCursorScreenPos();
		const ImVec2 buttonMax = ImVec2(buttonMin.x + size.x, buttonMin.y + size.y);

		ImGui::InvisibleButton(id, size);
		const bool hovered = ImGui::IsItemHovered();
		const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
		if (clicked)
		{
			*value = !*value;
		}

		const float rounding = size.y * 0.5f;
		const ImVec4 trackColor = *value
			? ImVec4(1.0f, 85.0f / 255.0f, 0.0f, hovered ? 0.92f : 0.78f)
			: ImVec4(18.0f / 255.0f, 18.0f / 255.0f, 18.0f / 255.0f, 1.0f);
		const ImVec4 borderColor = *value ? kAccentOrange : (hovered ? kMutedGray : kDividerColor);
		const float knobRadius = (size.y * 0.5f) - 3.0f;
		const float knobX = *value ? (buttonMax.x - (size.y * 0.5f)) : (buttonMin.x + (size.y * 0.5f));

		drawList->AddRectFilled(buttonMin, buttonMax, ToColor(trackColor), rounding);
		drawList->AddRect(buttonMin, buttonMax, ToColor(borderColor), rounding, 0, 1.0f);
		drawList->AddCircleFilled(ImVec2(knobX, buttonMin.y + (size.y * 0.5f)), knobRadius, ToColor(*value ? kMainBackground : kActiveWhite), 18);
		return clicked;
	}

	bool RenderBandwidthSlider(const char* id, int* value, int minValue, int maxValue, const ImVec2& size, bool enabled, ImFont* tickFont)
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 sliderMin = ImGui::GetCursorScreenPos();

		ImGui::InvisibleButton(id, size);
		const bool hovered = ImGui::IsItemHovered();
		const bool active = ImGui::IsItemActive();
		bool changed = false;

		const float trackStartX = sliderMin.x + 10.0f;
		const float trackEndX = sliderMin.x + size.x - 10.0f;
		const float trackWidth = (std::max)(1.0f, trackEndX - trackStartX);
		if (enabled && (active || (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))))
		{
			const float normalized = std::clamp((ImGui::GetIO().MousePos.x - trackStartX) / trackWidth, 0.0f, 1.0f);
			const int newValue = minValue + static_cast<int>((normalized * static_cast<float>(maxValue - minValue)) + 0.5f);
			if (newValue != *value)
			{
				*value = newValue;
				changed = true;
			}
		}

		const float valueNormalized = std::clamp(static_cast<float>(*value - minValue) / static_cast<float>(maxValue - minValue), 0.0f, 1.0f);
		const float knobX = ImLerp(trackStartX, trackEndX, valueNormalized);
		const float trackY = sliderMin.y + 10.0f;

		drawList->AddLine(ImVec2(trackStartX, trackY), ImVec2(trackEndX, trackY), ToColor(ImVec4(28.0f / 255.0f, 28.0f / 255.0f, 28.0f / 255.0f, 1.0f)), 2.0f);
		if (enabled)
		{
			drawList->AddRectFilledMultiColor(ImVec2(trackStartX, trackY - 2.0f), ImVec2(knobX, trackY + 2.0f), IM_COL32(212, 86, 16, 255), IM_COL32(255, 85, 0, 255), IM_COL32(255, 85, 0, 255), IM_COL32(212, 86, 16, 255));
		}
		else
		{
			drawList->AddLine(ImVec2(trackStartX, trackY), ImVec2(knobX, trackY), ToColor(WithAlpha(kMutedGray, 0.55f)), 4.0f);
		}

		drawList->AddCircleFilled(ImVec2(knobX, trackY), 6.0f, ToColor(enabled ? kAccentOrange : WithAlpha(kMutedGray, 0.8f)), 18);
		if (hovered || active)
		{
			drawList->AddCircle(ImVec2(knobX, trackY), 9.0f, ToColor(enabled ? WithAlpha(kAccentOrange, 0.40f) : WithAlpha(kMutedGray, 0.30f)), 18, 1.0f);
		}

		constexpr std::array<int, 5> ticks = { 1, 25, 50, 75, 160 };
		for (const int tick : ticks)
		{
			const float tickNormalized = std::clamp(static_cast<float>(tick - minValue) / static_cast<float>(maxValue - minValue), 0.0f, 1.0f);
			const float tickX = ImLerp(trackStartX, trackEndX, tickNormalized);
			drawList->AddLine(ImVec2(tickX, sliderMin.y + 18.0f), ImVec2(tickX, sliderMin.y + 23.0f), ToColor(WithAlpha(kMutedGray, enabled ? 0.9f : 0.45f)), 1.0f);
			char tickLabel[16] = {};
			sprintf_s(tickLabel, "%d", tick);
			const float tickWidth = MeasureTextWidth(tickFont, kRevisionFontSize, tickLabel);
			drawList->AddText(tickFont, kRevisionFontSize, ImVec2(tickX - (tickWidth * 0.5f), sliderMin.y + 28.0f), ToColor(WithAlpha(kMutedGray, enabled ? 1.0f : 0.55f)), tickLabel);
		}

		return changed;
	}

	void DrawRefreshGlyph(ImDrawList* drawList, const ImVec2& center, ImU32 color)
	{
		drawList->PathArcTo(center, 5.0f, IM_PI * 0.25f, IM_PI * 1.75f, 16);
		drawList->PathStroke(color, false, 1.3f);
		drawList->AddTriangleFilled(ImVec2(center.x + 3.0f, center.y - 5.5f), ImVec2(center.x + 7.0f, center.y - 4.0f), ImVec2(center.x + 3.5f, center.y - 1.5f), color);
	}

	void DrawSaveGlyph(ImDrawList* drawList, const ImVec2& topLeft, ImU32 color)
	{
		drawList->AddRect(topLeft, ImVec2(topLeft.x + 10.0f, topLeft.y + 10.0f), color, 0.0f, 0, 1.2f);
		drawList->AddRectFilled(ImVec2(topLeft.x + 2.0f, topLeft.y + 2.0f), ImVec2(topLeft.x + 8.0f, topLeft.y + 5.0f), color);
		drawList->AddRect(ImVec2(topLeft.x + 2.0f, topLeft.y + 6.0f), ImVec2(topLeft.x + 8.0f, topLeft.y + 9.0f), color, 0.0f, 0, 1.0f);
	}

	void DrawDocumentGlyph(ImDrawList* drawList, const ImVec2& topLeft, ImU32 color)
	{
		drawList->AddRect(topLeft, ImVec2(topLeft.x + 10.0f, topLeft.y + 12.0f), color, 0.0f, 0, 1.0f);
		drawList->AddLine(ImVec2(topLeft.x + 6.0f, topLeft.y), ImVec2(topLeft.x + 10.0f, topLeft.y + 4.0f), color, 1.0f);
		drawList->AddLine(ImVec2(topLeft.x + 6.0f, topLeft.y), ImVec2(topLeft.x + 6.0f, topLeft.y + 4.0f), color, 1.0f);
		drawList->AddLine(ImVec2(topLeft.x + 2.0f, topLeft.y + 6.0f), ImVec2(topLeft.x + 8.0f, topLeft.y + 6.0f), color, 1.0f);
		drawList->AddLine(ImVec2(topLeft.x + 2.0f, topLeft.y + 8.0f), ImVec2(topLeft.x + 8.0f, topLeft.y + 8.0f), color, 1.0f);
	}

	void DrawChevronRight(ImDrawList* drawList, const ImVec2& center, ImU32 color)
	{
		drawList->AddLine(ImVec2(center.x - 3.0f, center.y - 4.0f), ImVec2(center.x + 1.0f, center.y), color, 1.2f);
		drawList->AddLine(ImVec2(center.x + 1.0f, center.y), ImVec2(center.x - 3.0f, center.y + 4.0f), color, 1.2f);
	}

	void DrawPowerGlyph(ImDrawList* drawList, const ImVec2& center, ImU32 color)
	{
		constexpr float arcRotation = -IM_PI * 0.5f;
		drawList->PathArcTo(center, 7.0f, (IM_PI * 0.16f) + arcRotation, (IM_PI * 1.84f) + arcRotation, 18);
		drawList->PathStroke(color, false, 1.6f);
		drawList->AddLine(ImVec2(center.x, center.y - 8.0f), ImVec2(center.x, center.y - 1.0f), color, 1.6f);
	}
}

using namespace imgui_layer::detail;

ImGuiLayer::ConfigState::ConfigState()
{
	CopyString(gamePathBuffer, "D:\\Games\\Endfield\\Endfield.exe");
	CopyString(launchArgsBuffer, "-nolog -high -maxMem=12288");
	CopyString(localeCode, "en");
}

void ImGuiLayer::BrowseForExecutablePath()
{
	static constexpr COMDLG_FILTERSPEC filterSpecs[] = {
		{ L"Executable Files (*.exe)", L"*.exe" },
		{ L"All Files (*.*)", L"*.*" }
	};

	const std::filesystem::path selectedPath = ShowFileSystemOpenDialog(
		m_windowHandle,
		std::filesystem::path(Utf8ToWide(m_configState.gamePathBuffer.data())),
		0,
		filterSpecs,
		static_cast<UINT>(std::size(filterSpecs)),
		L"exe");
	if (!selectedPath.empty())
	{
		WideToUtf8(selectedPath.c_str(), m_configState.gamePathBuffer.data(), m_configState.gamePathBuffer.size());
	}
}

std::filesystem::path ImGuiLayer::BrowseForFolderPath(const std::filesystem::path& initialDirectory)
{
	return ShowFileSystemOpenDialog(m_windowHandle, initialDirectory, FOS_PICKFOLDERS);
}

void ImGuiLayer::RenderSidebar()
{
	ImGui::SetCursorPos(ImVec2(0.0f, kTopBarHeight));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, kSidebarItemGap));
	const float sidebarHeight = ImGui::GetWindowHeight() - kTopBarHeight - kBottomStatusBarHeight - kBottomStatusBarSeam;
	ImGui::BeginChild("Sidebar", ImVec2(kSidebarWidth, sidebarHeight), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

	const ImVec2 sidebarMin = ImGui::GetWindowPos();
	const ImVec2 sidebarSize = ImGui::GetWindowSize();
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	drawList->AddRectFilled(sidebarMin, ImVec2(sidebarMin.x + sidebarSize.x, sidebarMin.y + sidebarSize.y), ToColor(kSidebarBackground));
	drawList->AddLine(ImVec2(sidebarMin.x + kSidebarWidth, sidebarMin.y), ImVec2(sidebarMin.x + kSidebarWidth, sidebarMin.y + sidebarSize.y), ToColor(kDividerColor), 1.0f);

	ImGui::SetCursorPos(ImVec2(15.0f, 14.0f));
	ImGui::PushFont(m_fonts.revision);
	ImGui::TextColored(kHeaderGray, "// NAVIGATION");
	ImGui::PopFont();

	const float navTopOffset = 38.0f;
	const float highlightStep = kSidebarItemHeight + kSidebarItemGap;
	const float highlightTop = navTopOffset + (m_sidebarHighlightIndex * highlightStep);
	const ImVec2 highlightMin = ImVec2(sidebarMin.x, sidebarMin.y + highlightTop);
	const ImVec2 highlightMax = ImVec2(highlightMin.x + kSidebarWidth, highlightMin.y + kSidebarItemHeight);
	drawList->AddRectFilled(highlightMin, highlightMax, ToColor(kSidebarItemActive));
	drawList->AddRectFilled(highlightMin, ImVec2(highlightMin.x + 3.0f, highlightMax.y), ToColor(kAccentOrange));
	drawList->AddLine(ImVec2(highlightMin.x + 3.0f, highlightMin.y), ImVec2(highlightMax.x, highlightMin.y), ToColor(WithAlpha(kAccentOrange, 0.18f)), 1.0f);

	ImGui::SetCursorPos(ImVec2(0.0f, 38.0f));
	RenderSidebarItem(0, "[ ]", GetLocalizedText("sidebar.launch", "LAUNCH"), "M.01");
	RenderSidebarItem(1, "[ ]", GetLocalizedText("sidebar.mods", "MODS"), "M.02");
	RenderSidebarItem(2, "[ ]", GetLocalizedText("sidebar.management", "MANAGEMENT"), "M.03");
	RenderSidebarItem(3, "[ ]", GetLocalizedText("sidebar.switch", "SWITCH"), "M.04");
	RenderSidebarItem(4, "[ ]", GetLocalizedText("sidebar.config", "CONFIG"), "M.05");

	ImGui::SetCursorPosY(ImGui::GetWindowHeight() - kSidebarBottomSectionHeight);
	ImGui::SetCursorPosX(15.0f);
	ImGui::PushFont(m_fonts.revision);
	ImGui::TextColored(kHeaderGray, "// SESSION");
	ImGui::PopFont();

	const ImVec2 avatarMin = ImVec2(sidebarMin.x + 15.0f, sidebarMin.y + sidebarSize.y - 36.0f);
	const ImVec2 avatarMax = ImVec2(avatarMin.x + 24.0f, avatarMin.y + 24.0f);
	drawList->AddRect(avatarMin, avatarMax, ToColor(kAccentOrange), 0.0f, 0, 1.0f);
	drawList->AddRectFilled(ImVec2(avatarMin.x + 4.0f, avatarMin.y + 4.0f), ImVec2(avatarMax.x - 4.0f, avatarMax.y - 4.0f), ToColor(kAccentOrange));

	ImGui::SetCursorScreenPos(ImVec2(avatarMax.x + 10.0f, avatarMin.y - 1.0f));
	ImGui::PushFont(m_fonts.telemetry);
	ImGui::TextColored(kActiveWhite, "%s", GetSwitchActiveProfileCode());
	ImGui::SetCursorScreenPos(ImVec2(avatarMax.x + 10.0f, avatarMin.y + 13.0f));
	ImGui::PushFont(m_fonts.revision);
	const std::string sessionLabel = std::string(GetSwitchActiveChannelCode()) + " // ENDFIELD";
	ImGui::TextColored(kSubLabelGray, "%s", sessionLabel.c_str());
	ImGui::PopFont();
	ImGui::PopFont();

	ImGui::EndChild();
	ImGui::PopStyleVar(2);
}

void ImGuiLayer::RenderSidebarItem(int index, const char* icon, const char* label, const char* subLabel)
{
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	const ImVec2 itemMin = ImGui::GetCursorScreenPos();
	const ImVec2 itemSize = ImVec2(kSidebarWidth, kSidebarItemHeight);
	const ImVec2 itemMax = ImVec2(itemMin.x + itemSize.x, itemMin.y + itemSize.y);
	const bool isTargeted = m_targetSidebarIndex == index;

	ImGui::InvisibleButton(label, itemSize);
	const bool hovered = ImGui::IsItemHovered();
	if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
	{
		RequestSidebarSelection(index);
	}

	if (hovered && !isTargeted)
	{
		drawList->AddRectFilled(itemMin, itemMax, ToColor(kSidebarItemHover));
	}

	const float textBaseX = itemMin.x + 15.0f;
	const float iconWidth = ImGui::CalcTextSize(icon).x;
	const float labelX = textBaseX + iconWidth + 10.0f;
	const ImVec4 iconColor = isTargeted ? kAccentOrange : (hovered ? kActiveWhite : kMutedGray);
	const ImVec4 labelColor = isTargeted ? kActiveWhite : (hovered ? WithAlpha(kActiveWhite, 0.92f) : kActiveWhite);
	const ImVec4 subLabelColor = isTargeted ? WithAlpha(kAccentOrange, 0.88f) : kSubLabelGray;
	drawList->AddText(ImVec2(textBaseX, itemMin.y + 10.0f), ToColor(iconColor), icon);
	drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(labelX, itemMin.y + 8.0f), ToColor(labelColor), label);
	drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(labelX, itemMin.y + 24.0f), ToColor(subLabelColor), subLabel);
}

void ImGuiLayer::RenderBottomStatusBar()
{
	const float rootWidth = ImGui::GetWindowWidth();
	const float rootHeight = ImGui::GetWindowHeight();
	ImGui::SetCursorPos(ImVec2(0.0f, rootHeight - kBottomStatusBarHeight));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 0.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 0.0f));
	ImGui::BeginChild("BottomStatusBar", ImVec2(0.0f, kBottomStatusBarHeight), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoInputs);

	const ImVec2 barMin = ImGui::GetWindowPos();
	const ImVec2 barSize = ImGui::GetWindowSize();
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	drawList->AddRectFilled(barMin, ImVec2(barMin.x + barSize.x, barMin.y + barSize.y), ToColor(kBottomBarBackground));
	drawList->AddLine(barMin, ImVec2(barMin.x + barSize.x, barMin.y), ToColor(kDividerColor), 1.0f);

	ImGui::PushFont(m_fonts.revision);
	const float textY = (kBottomStatusBarHeight - kRevisionFontSize) * 0.5f - 1.0f;
	const float blockY = (kBottomStatusBarHeight - 12.0f) * 0.5f;

	ImGui::SetCursorPos(ImVec2(10.0f, blockY));
	ImGui::InvisibleButton("##StatusIndicator", ImVec2(18.0f, 12.0f));
	const ImVec2 indicatorMin = ImGui::GetItemRectMin();
	const ImVec2 indicatorMax = ImGui::GetItemRectMax();
	drawList->AddRectFilled(indicatorMin, indicatorMax, ToColor(kAccentOrange));
	drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(indicatorMin.x + 3.0f, indicatorMin.y - 1.0f), ToColor(kMainBackground), "AX");

	ImGui::SetCursorPos(ImVec2(34.0f, textY));
	ImGui::TextColored(kActiveWhite, "%s", GetLocalizedText("status.sys_ok", "SYS.OK"));
	ImGui::SameLine();
	ImGui::TextColored(kMutedGray, "|");
	ImGui::SameLine();
	ImGui::TextColored(kMutedGray, "%s", GetLocalizedText("status.link_stable", "LINK STABLE"));
	ImGui::SameLine();
	ImGui::TextColored(kMutedGray, "|");
	ImGui::SameLine();
	const char* activeSection = GetLocalizedText("sidebar.launch", "LAUNCH");
	if (m_selectedSidebarIndex == kSidebarConfigIndex)
	{
		activeSection = GetLocalizedText("sidebar.config", "CONFIG");
	}
	else if (m_selectedSidebarIndex == kSidebarManagementIndex)
	{
		activeSection = GetLocalizedText("sidebar.management", "MANAGEMENT");
	}
	else if (m_selectedSidebarIndex == kSidebarModsIndex)
	{
		activeSection = GetLocalizedText("sidebar.mods", "MODS");
	}
	else if (m_selectedSidebarIndex == kSidebarSwitchIndex)
	{
		activeSection = GetLocalizedText("sidebar.switch", "SWITCH");
	}
	ImGui::TextColored(kAccentOrange, "%s", activeSection);

	const char* rightText = "DX11 / DOCKSPACE / LIVE";
	const float rightWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, rightText);
	ImGui::SetCursorPos(ImVec2(rootWidth - rightWidth - 10.0f, textY));
	ImGui::TextColored(kMutedGray, "%s", rightText);

	ImGui::PopFont();
	ImGui::EndChild();
	ImGui::PopStyleVar(2);
}

void ImGuiLayer::RenderWindowControlButton(const char* id, const char* label, const ImVec2& size, ImU32 backgroundColor, ImU32 hoverColor, HWND windowHandle, UINT action, RECT& buttonBounds, bool usePowerIcon)
{
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	const ImVec2 buttonMin = ImGui::GetCursorScreenPos();
	const ImVec2 buttonMax = ImVec2(buttonMin.x + size.x, buttonMin.y + size.y);
	ImGui::InvisibleButton(id, size);
	const bool hovered = ImGui::IsItemHovered();
	const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
	const ImU32 currentBackground = hovered ? hoverColor : backgroundColor;
	drawList->AddRectFilled(buttonMin, buttonMax, currentBackground);

	if (usePowerIcon)
	{
		DrawPowerGlyph(drawList, ImVec2(buttonMin.x + (size.x * 0.5f), buttonMin.y + (size.y * 0.5f) + 1.0f), ToColor(kActiveWhite));
	}
	else
	{
		const ImVec2 textSize = ImGui::CalcTextSize(label);
		const ImVec2 textPosition = ImVec2(buttonMin.x + ((size.x - textSize.x) * 0.5f), buttonMin.y + ((size.y - textSize.y) * 0.5f) - (label[0] == '-' ? 5.0f : 1.0f));
		drawList->AddText(textPosition, ToColor(kActiveWhite), label);
	}

	UpdateTopBarButtonBounds(buttonMin, buttonMax, buttonBounds);

	if (clicked)
	{
		if (action == WM_SYSCOMMAND)
		{
			PostMessage(windowHandle, WM_SYSCOMMAND, SC_MINIMIZE, 0);
		}
		else
		{
			PostMessage(windowHandle, action, 0, 0);
		}
	}
}

void ImGuiLayer::UpdateTopBarButtonBounds(const ImVec2& min, const ImVec2& max, RECT& destination)
{
	destination.left = static_cast<LONG>(min.x);
	destination.top = static_cast<LONG>(min.y);
	destination.right = static_cast<LONG>(max.x);
	destination.bottom = static_cast<LONG>(max.y);
}

bool ImGuiLayer::IsPointInTopBarButton(POINT clientPoint) const
{
	return PtInRect(&m_closeButtonRect, clientPoint);
}

bool ImGuiLayer::ShouldMinimizeToTrayOnClose() const
{
	return m_appliedConfigState.closeBehavior == ConfigState::CloseBehavior::MinimizeToTray;
}

bool ImGuiLayer::HandleMessage(HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam)
{
	if (ImGui::GetCurrentContext() == nullptr)
	{
		return false;
	}

	return ImGui_ImplWin32_WndProcHandler(windowHandle, message, wParam, lParam);
}