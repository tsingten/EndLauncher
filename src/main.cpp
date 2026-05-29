#include <Windows.h>
#include <windowsx.h>

#include <array>
#include <cmath>
#include <shellapi.h>

#include <tchar.h>

#include "d3d11_context.h"
#include "imgui_layer.h"

#include <backends/imgui_impl_win32.h>

namespace
{
	constexpr int kDefaultWindowWidth = 1280;
	constexpr int kDefaultWindowHeight = 800;
	constexpr UINT kTrayIconId = 1;
	constexpr UINT kTrayCallbackMessage = WM_APP + 1;
	constexpr UINT_PTR kTrayCommandHeader = 1000;
	constexpr UINT_PTR kTrayCommandOpen = 1001;
	constexpr UINT_PTR kTrayCommandExit = 1002;
	constexpr UINT kTrayMenuBaseDpi = 96;
	constexpr UINT kTrayMenuWidth = 280;
	constexpr UINT kTrayMenuHeaderHeight = 52;
	constexpr UINT kTrayMenuItemHeight = 48;
	constexpr COLORREF kTrayMenuBackground = RGB(13, 13, 13);
	constexpr COLORREF kTrayMenuHeaderBackground = RGB(9, 9, 9);
	constexpr COLORREF kTrayMenuHoverBackground = RGB(23, 23, 23);
	constexpr COLORREF kTrayMenuBorder = RGB(26, 26, 26);
	constexpr COLORREF kTrayMenuAccent = RGB(255, 85, 0);
	constexpr COLORREF kTrayMenuDanger = RGB(173, 48, 36);
	constexpr COLORREF kTrayMenuText = RGB(229, 229, 229);
	constexpr COLORREF kTrayMenuMuted = RGB(118, 118, 118);

	struct TrayMenuEntry
	{
		UINT_PTR id = 0;
		const wchar_t* code = L"";
		const wchar_t* label = L"";
		const wchar_t* detail = L"";
		bool destructive = false;
		bool header = false;
	};

	constexpr std::array<TrayMenuEntry, 3> kTrayMenuEntries = {{
		{ kTrayCommandHeader, L"SYS.TRAY", L"ENDLAUNCHER", L"BACKGROUND PROCESS ONLINE", false, true },
		{ kTrayCommandOpen, L"AX.01", L"RESTORE WINDOW", L"Return to launcher workspace", false, false },
		{ kTrayCommandExit, L"AX.99", L"EXIT LAUNCHER", L"Terminate the background process", true, false }
	}};

	struct AppState
	{
		D3D11Context graphics;
		ImGuiLayer ui;
		bool trayIconVisible = false;
	};

	constexpr wchar_t kWindowClassName[] = L"EndLauncherMainWindow";
	constexpr wchar_t kWindowTitle[] = L"EndLauncher";
	constexpr wchar_t kTrayTooltip[] = L"ENDLAUNCHER // SYSTEM TRAY";
	constexpr wchar_t kTrayNotificationTitle[] = L"ENDLAUNCHER // BACKGROUND";
	constexpr wchar_t kTrayNotificationText[] = L"Launcher minimized to tray. Double-click the tray icon to restore the workspace.";

	POINT ScalePhysicalClientPointToUi(POINT clientPoint)
	{
		if (ImGuiLayer::UiScaleMultiplier == 1.0f)
		{
			return clientPoint;
		}

		clientPoint.x = static_cast<LONG>(std::lround(static_cast<double>(clientPoint.x) / ImGuiLayer::UiScaleMultiplier));
		clientPoint.y = static_cast<LONG>(std::lround(static_cast<double>(clientPoint.y) / ImGuiLayer::UiScaleMultiplier));
		return clientPoint;
	}

	const TrayMenuEntry* FindTrayMenuEntry(UINT_PTR id)
	{
		for (const TrayMenuEntry& entry : kTrayMenuEntries)
		{
			if (entry.id == id)
			{
				return &entry;
			}
		}

		return nullptr;
	}

	HBRUSH GetTrayMenuBackgroundBrush()
	{
		static HBRUSH brush = CreateSolidBrush(kTrayMenuBackground);
		return brush;
	}

	void FillSolidRect(HDC deviceContext, const RECT& rect, COLORREF color)
	{
		HBRUSH brush = CreateSolidBrush(color);
		if (brush != nullptr)
		{
			FillRect(deviceContext, &rect, brush);
			DeleteObject(brush);
		}
	}

	int ScaleTrayMetric(UINT dpi, int value)
	{
		return MulDiv(value, static_cast<int>(dpi), static_cast<int>(kTrayMenuBaseDpi));
	}

	int ScaleTrayMetricX(HDC deviceContext, int value)
	{
		return ScaleTrayMetric(static_cast<UINT>(GetDeviceCaps(deviceContext, LOGPIXELSX)), value);
	}

	int ScaleTrayMetricY(HDC deviceContext, int value)
	{
		return ScaleTrayMetric(static_cast<UINT>(GetDeviceCaps(deviceContext, LOGPIXELSY)), value);
	}

	UINT GetTrayMenuDpi(HWND windowHandle)
	{
		const UINT dpi = GetDpiForWindow(windowHandle);
		return dpi != 0 ? dpi : kTrayMenuBaseDpi;
	}

	void DrawTrayMenuText(HDC deviceContext, RECT rect, const wchar_t* text, COLORREF color, int pixelSize, int fontWeight, const wchar_t* faceName, UINT format)
	{
		if (text == nullptr || text[0] == L'\0')
		{
			return;
		}

		const int pixelHeight = -ScaleTrayMetricY(deviceContext, pixelSize);
		HFONT font = CreateFontW(
			pixelHeight,
			0,
			0,
			0,
			fontWeight,
			FALSE,
			FALSE,
			FALSE,
			DEFAULT_CHARSET,
			OUT_DEFAULT_PRECIS,
			CLIP_DEFAULT_PRECIS,
			CLEARTYPE_QUALITY,
			DEFAULT_PITCH | FF_DONTCARE,
			faceName);
		HGDIOBJ oldFont = SelectObject(deviceContext, font != nullptr ? font : GetStockObject(DEFAULT_GUI_FONT));
		SetBkMode(deviceContext, TRANSPARENT);
		SetTextColor(deviceContext, color);
		DrawTextW(deviceContext, text, -1, &rect, format);
		SelectObject(deviceContext, oldFont);
		if (font != nullptr)
		{
			DeleteObject(font);
		}
	}

	void DrawTrayMenuEntry(const DRAWITEMSTRUCT& drawItem, const TrayMenuEntry& entry)
	{
		HDC deviceContext = drawItem.hDC;
		const RECT itemRect = drawItem.rcItem;
		const int padLeft = ScaleTrayMetricX(deviceContext, 12);
		const int padRight = ScaleTrayMetricX(deviceContext, 12);
		const int markerSize = ScaleTrayMetricX(deviceContext, 8);
		const int chipWidth = ScaleTrayMetricX(deviceContext, 56);
		const int accentWidth = ScaleTrayMetricX(deviceContext, 3);
		const int labelOffsetX = ScaleTrayMetricX(deviceContext, 14);
		const bool hovered = !entry.header && (drawItem.itemState & ODS_SELECTED) != 0;
		const COLORREF accentColor = entry.destructive ? kTrayMenuDanger : kTrayMenuAccent;
		FillSolidRect(deviceContext, itemRect, entry.header ? kTrayMenuHeaderBackground : (hovered ? kTrayMenuHoverBackground : kTrayMenuBackground));

		RECT bottomLine = itemRect;
		bottomLine.top = bottomLine.bottom - 1;
		FillSolidRect(deviceContext, bottomLine, kTrayMenuBorder);

		if (entry.header)
		{
			RECT markerRect = {
				itemRect.left + padLeft,
				itemRect.top + ScaleTrayMetricY(deviceContext, 12),
				itemRect.left + padLeft + markerSize,
				itemRect.top + ScaleTrayMetricY(deviceContext, 12) + ScaleTrayMetricY(deviceContext, 8)
			};
			FillSolidRect(deviceContext, markerRect, kTrayMenuAccent);

			RECT codeRect = {
				itemRect.left + padLeft + ScaleTrayMetricX(deviceContext, 18),
				itemRect.top + ScaleTrayMetricY(deviceContext, 7),
				itemRect.right - padRight,
				itemRect.top + ScaleTrayMetricY(deviceContext, 17)
			};
			DrawTrayMenuText(deviceContext, codeRect, entry.code, kTrayMenuAccent, 7, FW_BOLD, L"Consolas", DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

			RECT labelRect = {
				itemRect.left + padLeft + ScaleTrayMetricX(deviceContext, 18),
				itemRect.top + ScaleTrayMetricY(deviceContext, 18),
				itemRect.right - padRight,
				itemRect.top + ScaleTrayMetricY(deviceContext, 32)
			};
			DrawTrayMenuText(deviceContext, labelRect, entry.label, kTrayMenuText, 11, FW_SEMIBOLD, L"Segoe UI", DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

			RECT detailRect = {
				itemRect.left + padLeft + ScaleTrayMetricX(deviceContext, 18),
				itemRect.top + ScaleTrayMetricY(deviceContext, 32),
				itemRect.right - padRight,
				itemRect.bottom - ScaleTrayMetricY(deviceContext, 7)
			};
			DrawTrayMenuText(deviceContext, detailRect, entry.detail, kTrayMenuMuted, 8, FW_NORMAL, L"Segoe UI", DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
			return;
		}

		if (hovered)
		{
			RECT accentRect = { itemRect.left, itemRect.top, itemRect.left + accentWidth, itemRect.bottom };
			FillSolidRect(deviceContext, accentRect, accentColor);
		}

		RECT chipRect = {
			itemRect.left + padLeft,
			itemRect.top + ScaleTrayMetricY(deviceContext, 10),
			itemRect.left + padLeft + chipWidth,
			itemRect.bottom - ScaleTrayMetricY(deviceContext, 10)
		};
		FillSolidRect(deviceContext, chipRect, RGB(5, 5, 5));
		HBRUSH chipBorderBrush = CreateSolidBrush(accentColor);
		if (chipBorderBrush != nullptr)
		{
			FrameRect(deviceContext, &chipRect, chipBorderBrush);
			DeleteObject(chipBorderBrush);
		}

		RECT codeRect = chipRect;
		DrawTrayMenuText(deviceContext, codeRect, entry.code, accentColor, 8, FW_BOLD, L"Consolas", DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

		RECT labelRect = {
			chipRect.right + labelOffsetX,
			itemRect.top + ScaleTrayMetricY(deviceContext, 8),
			itemRect.right - padRight,
			itemRect.top + ScaleTrayMetricY(deviceContext, 21)
		};
		DrawTrayMenuText(deviceContext, labelRect, entry.label, kTrayMenuText, 10, FW_SEMIBOLD, L"Segoe UI", DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

		RECT detailRect = {
			chipRect.right + labelOffsetX,
			itemRect.top + ScaleTrayMetricY(deviceContext, 24),
			itemRect.right - padRight,
			itemRect.bottom - ScaleTrayMetricY(deviceContext, 8)
		};
		DrawTrayMenuText(deviceContext, detailRect, entry.detail, hovered ? RGB(162, 162, 162) : kTrayMenuMuted, 8, FW_NORMAL, L"Segoe UI", DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
	}

	HICON ResolveWindowIcon(HWND windowHandle)
	{
		HICON icon = reinterpret_cast<HICON>(GetClassLongPtrW(windowHandle, GCLP_HICONSM));
		if (icon == nullptr)
		{
			icon = reinterpret_cast<HICON>(GetClassLongPtrW(windowHandle, GCLP_HICON));
		}
		if (icon == nullptr)
		{
			icon = LoadIconW(nullptr, IDI_APPLICATION);
		}
		return icon;
	}

	NOTIFYICONDATAW BuildTrayIconData(HWND windowHandle)
	{
		NOTIFYICONDATAW trayData{};
		trayData.cbSize = sizeof(trayData);
		trayData.hWnd = windowHandle;
		trayData.uID = kTrayIconId;
		trayData.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
		trayData.uCallbackMessage = kTrayCallbackMessage;
		trayData.hIcon = ResolveWindowIcon(windowHandle);
		wcsncpy_s(trayData.szTip, kTrayTooltip, _TRUNCATE);
		return trayData;
	}

	void RemoveTrayIcon(AppState* state, HWND windowHandle)
	{
		if (state == nullptr || !state->trayIconVisible)
		{
			return;
		}

		NOTIFYICONDATAW trayData = BuildTrayIconData(windowHandle);
		Shell_NotifyIconW(NIM_DELETE, &trayData);
		state->trayIconVisible = false;
	}

	bool EnsureTrayIcon(AppState* state, HWND windowHandle)
	{
		if (state == nullptr)
		{
			return false;
		}

		NOTIFYICONDATAW trayData = BuildTrayIconData(windowHandle);
		if (state->trayIconVisible)
		{
			return Shell_NotifyIconW(NIM_MODIFY, &trayData) != FALSE;
		}

		if (!Shell_NotifyIconW(NIM_ADD, &trayData))
		{
			return false;
		}
		trayData.uVersion = NOTIFYICON_VERSION_4;
		Shell_NotifyIconW(NIM_SETVERSION, &trayData);

		state->trayIconVisible = true;
		return true;
	}

	void ShowTrayNotification(HWND windowHandle)
	{
		NOTIFYICONDATAW trayData = BuildTrayIconData(windowHandle);
		trayData.uFlags = NIF_INFO;
		wcsncpy_s(trayData.szInfoTitle, kTrayNotificationTitle, _TRUNCATE);
		wcsncpy_s(trayData.szInfo, kTrayNotificationText, _TRUNCATE);
		trayData.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
		Shell_NotifyIconW(NIM_MODIFY, &trayData);
	}

	void RestoreFromTray(AppState* state, HWND windowHandle)
	{
		RemoveTrayIcon(state, windowHandle);
		ShowWindow(windowHandle, SW_SHOW);
		ShowWindow(windowHandle, SW_RESTORE);
		SetForegroundWindow(windowHandle);
	}

	void MinimizeToTray(AppState* state, HWND windowHandle)
	{
		if (!EnsureTrayIcon(state, windowHandle))
		{
			ShowWindow(windowHandle, SW_MINIMIZE);
			return;
		}

		ShowWindow(windowHandle, SW_HIDE);
		ShowTrayNotification(windowHandle);
	}

	void ShowTrayContextMenu(HWND windowHandle, POINT anchorPoint)
	{
		HMENU menuHandle = CreatePopupMenu();
		if (menuHandle == nullptr)
		{
			return;
		}

		MENUINFO menuInfo{};
		menuInfo.cbSize = sizeof(menuInfo);
		menuInfo.fMask = MIM_BACKGROUND;
		menuInfo.hbrBack = GetTrayMenuBackgroundBrush();
		SetMenuInfo(menuHandle, &menuInfo);

		for (const TrayMenuEntry& entry : kTrayMenuEntries)
		{
			UINT flags = MF_OWNERDRAW;
			if (entry.header)
			{
				flags |= MF_DISABLED;
			}

			AppendMenuW(menuHandle, flags, entry.id, reinterpret_cast<LPCWSTR>(&entry));
		}

		SetForegroundWindow(windowHandle);
		TrackPopupMenu(menuHandle, TPM_LEFTALIGN | TPM_BOTTOMALIGN | TPM_RIGHTBUTTON, anchorPoint.x, anchorPoint.y, 0, windowHandle, nullptr);
		DestroyMenu(menuHandle);
		NOTIFYICONDATAW trayData = BuildTrayIconData(windowHandle);
		Shell_NotifyIconW(NIM_SETFOCUS, &trayData);
		PostMessageW(windowHandle, WM_NULL, 0, 0);
	}

	LRESULT WINAPI WindowProc(HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam)
	{
		auto* state = reinterpret_cast<AppState*>(GetWindowLongPtr(windowHandle, GWLP_USERDATA));

		switch (message)
		{
		case WM_MEASUREITEM:
		{
			auto* measureItem = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
			if (measureItem != nullptr && measureItem->CtlType == ODT_MENU)
			{
				const TrayMenuEntry* entry = reinterpret_cast<const TrayMenuEntry*>(measureItem->itemData);
				if (entry == nullptr)
				{
					entry = FindTrayMenuEntry(measureItem->itemID);
				}
				if (entry != nullptr)
				{
					const UINT trayMenuDpi = GetTrayMenuDpi(windowHandle);
					measureItem->itemWidth = ScaleTrayMetric(trayMenuDpi, kTrayMenuWidth);
					measureItem->itemHeight = ScaleTrayMetric(trayMenuDpi, entry->header ? static_cast<int>(kTrayMenuHeaderHeight) : static_cast<int>(kTrayMenuItemHeight));
					return TRUE;
				}
			}
			break;
		}
		case WM_DRAWITEM:
		{
			auto* drawItem = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
			if (drawItem != nullptr && drawItem->CtlType == ODT_MENU)
			{
				const TrayMenuEntry* entry = reinterpret_cast<const TrayMenuEntry*>(drawItem->itemData);
				if (entry == nullptr)
				{
					entry = FindTrayMenuEntry(drawItem->itemID);
				}
				if (entry != nullptr)
				{
					DrawTrayMenuEntry(*drawItem, *entry);
					return TRUE;
				}
			}
			break;
		}
		case WM_COMMAND:
			switch (LOWORD(wParam))
			{
			case kTrayCommandOpen:
				RestoreFromTray(state, windowHandle);
				return 0;
			case kTrayCommandExit:
				RemoveTrayIcon(state, windowHandle);
				DestroyWindow(windowHandle);
				return 0;
			default:
				break;
			}
			break;
		case WM_CLOSE:
			if (state != nullptr && state->ui.ShouldMinimizeToTrayOnClose())
			{
				MinimizeToTray(state, windowHandle);
				return 0;
			}
			break;
		case WM_NCHITTEST:
		{
			const LRESULT hitResult = DefWindowProc(windowHandle, message, wParam, lParam);
			if (hitResult != HTCLIENT)
			{
				return hitResult;
			}

			POINT clientPoint{
				static_cast<LONG>(static_cast<short>(LOWORD(lParam))),
				static_cast<LONG>(static_cast<short>(HIWORD(lParam)))
			};
			ScreenToClient(windowHandle, &clientPoint);
			clientPoint = ScalePhysicalClientPointToUi(clientPoint);
			if (clientPoint.y >= 0 && clientPoint.y < ImGuiLayer::TopBarHeight)
			{
				if (state == nullptr || !state->ui.IsPointInTopBarButton(clientPoint))
				{
					return HTCAPTION;
				}
			}
			return HTCLIENT;
		}
		case WM_SYSCOMMAND:
			if ((wParam & 0xFFF0) == SC_MINIMIZE && state != nullptr && state->ui.ShouldMinimizeToTrayOnClose())
			{
				MinimizeToTray(state, windowHandle);
				return 0;
			}
			break;
		case WM_SIZE:
			if (state != nullptr && wParam != SIZE_MINIMIZED)
			{
				state->graphics.Resize(LOWORD(lParam), HIWORD(lParam));
			}
			return 0;
		case kTrayCallbackMessage:
		{
			const UINT trayEvent = LOWORD(static_cast<DWORD>(lParam));
			POINT anchorPoint{
				GET_X_LPARAM(wParam),
				GET_Y_LPARAM(wParam)
			};
			if (anchorPoint.x == 0 && anchorPoint.y == 0)
			{
				GetCursorPos(&anchorPoint);
			}

			switch (trayEvent)
			{
			case WM_LBUTTONDBLCLK:
			case NIN_SELECT:
			case NIN_KEYSELECT:
				RestoreFromTray(state, windowHandle);
				return 0;
			case WM_CONTEXTMENU:
				ShowTrayContextMenu(windowHandle, anchorPoint);
				return 0;
			default:
				break;
			}
			break;
		}
		case WM_DESTROY:
			RemoveTrayIcon(state, windowHandle);
			PostQuitMessage(0);
			return 0;
		default:
			break;
		}

		if (ImGuiLayer::HandleMessage(windowHandle, message, wParam, lParam))
		{
			return TRUE;
		}

		return DefWindowProc(windowHandle, message, wParam, lParam);
	}

	HWND CreateMainWindow(HINSTANCE instanceHandle, float dpiScale)
	{
		WNDCLASSEXW windowClass{};
		windowClass.cbSize = sizeof(windowClass);
		windowClass.style = CS_CLASSDC;
		windowClass.lpfnWndProc = WindowProc;
		windowClass.hInstance = instanceHandle;
		windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
		windowClass.hIconSm = LoadIconW(nullptr, IDI_APPLICATION);
		windowClass.lpszClassName = kWindowClassName;
		RegisterClassExW(&windowClass);

		return CreateWindowW(
			kWindowClassName,
			kWindowTitle,
			WS_POPUP | WS_MINIMIZEBOX,
			CW_USEDEFAULT,
			CW_USEDEFAULT,
			static_cast<int>(std::lround(kDefaultWindowWidth * dpiScale * ImGuiLayer::UiScaleMultiplier)),
			static_cast<int>(std::lround(kDefaultWindowHeight * dpiScale * ImGuiLayer::UiScaleMultiplier)),
			nullptr,
			nullptr,
			instanceHandle,
			nullptr);
	}
}

int WINAPI wWinMain(HINSTANCE instanceHandle, HINSTANCE, PWSTR, int commandShow)
{
	ImGui_ImplWin32_EnableDpiAwareness();
	const float mainScale = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));
	HWND windowHandle = CreateMainWindow(instanceHandle, mainScale);
	if (windowHandle == nullptr)
	{
		return 1;
	}

	AppState state;
	SetWindowLongPtr(windowHandle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&state));

	if (!state.graphics.Initialize(windowHandle))
	{
		DestroyWindow(windowHandle);
		UnregisterClassW(kWindowClassName, instanceHandle);
		return 1;
	}

	if (!state.ui.Initialize(windowHandle, state.graphics.GetDevice(), state.graphics.GetDeviceContext()))
	{
		state.graphics.Shutdown();
		DestroyWindow(windowHandle);
		UnregisterClassW(kWindowClassName, instanceHandle);
		return 1;
	}

	ShowWindow(windowHandle, commandShow);
	UpdateWindow(windowHandle);

	bool isRunning = true;
	while (isRunning)
	{
		MSG message{};
		while (PeekMessage(&message, nullptr, 0U, 0U, PM_REMOVE))
		{
			TranslateMessage(&message);
			DispatchMessage(&message);

			if (message.message == WM_QUIT)
			{
				isRunning = false;
			}
		}

		if (!isRunning)
		{
			break;
		}

		state.ui.BeginFrame();
		state.ui.Render();
		state.ui.EndFrame();

		constexpr float clearColor[4] = { 11.0f / 255.0f, 11.0f / 255.0f, 11.0f / 255.0f, 1.00f };
		state.graphics.BeginFrame(clearColor);
		state.ui.RenderDrawData();
		state.graphics.EndFrame();
	}

	state.ui.Shutdown();
	state.graphics.Shutdown();
	DestroyWindow(windowHandle);
	UnregisterClassW(kWindowClassName, instanceHandle);
	return 0;
}
