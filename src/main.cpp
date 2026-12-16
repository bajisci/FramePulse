#include "config.h"
#include "fps_monitor.h"
#include "sys_monitor.h"
#include "overlay_window.h"
#include "settings_window.h"
#include "resource.h"

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <cstring>
#include <string>

static const wchar_t* kControllerClass = L"FramePulse_Controller_Class";
static const wchar_t* kSingleInstanceMutex = L"Local\\FramePulse_SingleInstance_Mutex";
static constexpr UINT_PTR kTimerTickId = 1;

struct AppState {
    HINSTANCE hInst = nullptr;
    HWND ctrlHwnd = nullptr;
    HICON trayIcon = nullptr;
    NOTIFYICONDATAW nid = {};
    HWINEVENTHOOK fgHook = nullptr;

    Config config;
    FpsMonitor fpsMon;
    SysMonitor sysMon;
    OverlayWindow overlay;
    SettingsWindow settings;

    DWORD ownPid = 0;
    int activeTimerMs = 250;
};

static AppState* g_app = nullptr;

// Generate a crisp 32x32 gold/emerald "FP" badge icon in memory (zero external asset files!)
static HICON CreateFramePulseIcon() {
    const int sz = 32;
    BITMAPV5HEADER bi = {};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = sz;
    bi.bV5Height = -sz;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask   = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask  = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP hColor = CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);
    if (!hColor || !bits) return LoadIconW(nullptr, IDI_APPLICATION);

    auto* px = static_cast<uint32_t*>(bits);
    for (int y = 0; y < sz; ++y) {
        for (int x = 0; x < sz; ++x) {
            bool corner = (x < 3 && y < 3) || (x >= sz - 3 && y < 3) ||
                          (x < 3 && y >= sz - 3) || (x >= sz - 3 && y >= sz - 3);
            if (corner) {
                px[y * sz + x] = 0x00000000;
            } else if (x == 0 || y == 0 || x == sz - 1 || y == sz - 1 ||
                       (x == 1 && y < 4) || (y == 1 && x < 4)) {
                px[y * sz + x] = 0xFF39D96C; // Crisp Steam green border
            } else {
                px[y * sz + x] = 0xFF12161E; // Sleek dark slate fill
            }
        }
    }

    // Draw bold "F" and "P" in gold & emerald green
    auto fillRect = [&](int x0, int y0, int w, int h, uint32_t col) {
        for (int y = y0; y < y0 + h && y < sz; ++y) {
            for (int x = x0; x < x0 + w && x < sz; ++x) {
                if (x >= 0 && y >= 0) px[y * sz + x] = col;
            }
        }
    };

    const uint32_t gold = 0xFFFFD814;
    const uint32_t green = 0xFF4BE878;

    // "F" (left side)
    fillRect(5, 7, 3, 18, gold);
    fillRect(5, 7, 10, 3, gold);
    fillRect(5, 14, 8, 3, gold);

    // "P" (right side)
    fillRect(17, 7, 3, 18, green);
    fillRect(17, 7, 10, 3, green);
    fillRect(24, 7, 3, 10, green);
    fillRect(17, 14, 10, 3, green);

    HBITMAP hMask = CreateBitmap(sz, sz, 1, 1, nullptr);
    ICONINFO ii = {};
    ii.fIcon = TRUE;
    ii.hbmMask = hMask;
    ii.hbmColor = hColor;
    HICON hIcon = CreateIconIndirect(&ii);

    DeleteObject(hColor);
    DeleteObject(hMask);
    return hIcon ? hIcon : LoadIconW(nullptr, IDI_APPLICATION);
}

static void RelaunchAsAdmin(HWND hwnd) {
    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = L"runas";
    sei.lpFile = exePath;
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) {
        PostQuitMessage(0);
    } else {
        MessageBoxW(hwnd, L"Administrator elevation was cancelled.", L"FramePulse", MB_OK | MB_ICONINFORMATION);
    }
}

static void CALLBACK ForegroundWinEventProc(
    HWINEVENTHOOK, DWORD event, HWND, LONG, LONG, DWORD, DWORD) {
    if (event == EVENT_SYSTEM_FOREGROUND && g_app) {
        g_app->overlay.RaiseTopmost();
    }
}

static void UpdateTickTimer(AppState* app) {
    int hz = app->config.refreshRateHz;
    int ms = (hz >= 10) ? 100 : (hz == 4 ? 250 : (hz == 2 ? 500 : 1000));
    if (ms != app->activeTimerMs) {
        app->activeTimerMs = ms;
        SetTimer(app->ctrlHwnd, kTimerTickId, static_cast<UINT>(ms), nullptr);
    }
}

static void PerformOverlayTick(AppState* app) {
    FpsSnapshot fps = app->fpsMon.Sample(app->ownPid);
    SysSnapshot sys = app->sysMon.Sample();
    app->overlay.UpdateAndRender(app->config, fps, sys);

    if (app->settings.IsVisible()) {
        std::wstring st = fps.statusText;
        if (fps.hasActiveApp) {
            st += L"  |  Tracking: " + fps.activeAppName;
        }
        if (sys.gpuAvailable && !sys.gpuName.empty()) {
            st += L"  |  " + sys.gpuName;
        }
        app->settings.UpdateStatusText(st, fps.etwAccessDenied);
    }
}

static void ShowTrayMenu(AppState* app) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | MF_DEFAULT, IDM_TRAY_SETTINGS, L"Open Settings...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (app->config.overlayVisible ? MF_CHECKED : 0),
                IDM_TRAY_TOGGLE, L"Show Overlay\tF12");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_CYCLE_POS, L"Cycle Corner Position\tF11");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_CYCLE_MODE, L"Cycle Detail Preset\tF10");
    AppendMenuW(menu, MF_STRING | (app->config.dragMode ? MF_CHECKED : 0),
                IDM_TRAY_DRAG_MODE, L"Unlock Position (Drag Overlay)");

    if (app->fpsMon.IsAccessDenied()) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, IDM_TRAY_ADMIN, L"Restart as Administrator (Enable ETW FPS)");
    }

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT, L"Exit FramePulse");

    POINT pt = {};
    GetCursorPos(&pt);
    SetForegroundWindow(app->ctrlHwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, app->ctrlHwnd, nullptr);
    DestroyMenu(menu);
}

static LRESULT CALLBACK ControllerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppState* app = g_app;
    if (!app) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_TIMER:
            if (wParam == kTimerTickId) {
                PerformOverlayTick(app);
            }
            return 0;

        case WM_CONFIG_CHANGED:
            app->overlay.ApplyDragMode(app->config.dragMode);
            UpdateTickTimer(app);
            SaveConfig(app->config);
            PerformOverlayTick(app);
            return 0;

        case WM_OVERLAY_DRAGGED:
            app->config.position = ScreenPosition::CustomXY;
            app->config.customAbsX = static_cast<int>(static_cast<intptr_t>(wParam));
            app->config.customAbsY = static_cast<int>(static_cast<intptr_t>(lParam));
            SaveConfig(app->config);
            app->settings.SyncFromConfig();
            return 0;

        case WM_HOTKEY:
            if (wParam == HK_TOGGLE_OVERLAY) {
                app->config.overlayVisible = !app->config.overlayVisible;
                SaveConfig(app->config);
                app->settings.SyncFromConfig();
                PerformOverlayTick(app);
            } else if (wParam == HK_CYCLE_POSITION) {
                int next = (static_cast<int>(app->config.position) + 1) % 6; // Cycle the 6 standard snap positions
                app->config.position = static_cast<ScreenPosition>(next);
                SaveConfig(app->config);
                app->settings.SyncFromConfig();
                PerformOverlayTick(app);
            } else if (wParam == HK_CYCLE_PRESET) {
                int next = (static_cast<int>(app->config.preset) + 1) % 4; // Cycle the 4 detail presets
                app->config.ApplyPreset(static_cast<DetailPreset>(next));
                SaveConfig(app->config);
                app->settings.SyncFromConfig();
                PerformOverlayTick(app);
            }
            return 0;

        case WM_TRAYICON:
            if (LOWORD(lParam) == WM_LBUTTONDBLCLK || LOWORD(lParam) == WM_LBUTTONUP) {
                app->settings.Show();
            } else if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU) {
                ShowTrayMenu(app);
            }
            return 0;

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            switch (id) {
                case IDM_TRAY_SETTINGS:
                    app->settings.Show();
                    break;
                case IDM_TRAY_TOGGLE:
                    app->config.overlayVisible = !app->config.overlayVisible;
                    SaveConfig(app->config);
                    app->settings.SyncFromConfig();
                    PerformOverlayTick(app);
                    break;
                case IDM_TRAY_CYCLE_POS: {
                    int next = (static_cast<int>(app->config.position) + 1) % 6;
                    app->config.position = static_cast<ScreenPosition>(next);
                    SaveConfig(app->config);
                    app->settings.SyncFromConfig();
                    PerformOverlayTick(app);
                    break;
                }
                case IDM_TRAY_CYCLE_MODE: {
                    int next = (static_cast<int>(app->config.preset) + 1) % 4;
                    app->config.ApplyPreset(static_cast<DetailPreset>(next));
                    SaveConfig(app->config);
                    app->settings.SyncFromConfig();
                    PerformOverlayTick(app);
                    break;
                }
                case IDM_TRAY_DRAG_MODE:
                    app->config.dragMode = !app->config.dragMode;
                    if (app->config.dragMode) app->config.overlayVisible = true;
                    app->overlay.ApplyDragMode(app->config.dragMode);
                    app->settings.SyncFromConfig();
                    PerformOverlayTick(app);
                    break;
                case IDM_TRAY_ADMIN:
                    RelaunchAsAdmin(hwnd);
                    break;
                case IDM_TRAY_EXIT:
                    PostQuitMessage(0);
                    break;
            }
            return 0;
        }

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR lpCmdLine, int) {
    // High-DPI Per-Monitor V2 awareness
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // Prevent duplicate instances (if already running, pop open existing settings window!)
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, kSingleInstanceMutex);
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"FramePulse_Settings_Class", nullptr);
        if (existing) {
            ShowWindow(existing, SW_SHOW);
            SetForegroundWindow(existing);
        }
        CloseHandle(hMutex);
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_WIN95_CLASSES | ICC_BAR_CLASSES };
    InitCommonControlsEx(&icc);

    AppState app;
    g_app = &app;
    app.hInst = hInst;
    app.ownPid = GetCurrentProcessId();
    app.trayIcon = CreateFramePulseIcon();

    LoadConfig(app.config);

    // Hidden controller window (owns tray icon, timer, hotkeys)
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = ControllerWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kControllerClass;
    RegisterClassExW(&wc);

    app.ctrlHwnd = CreateWindowExW(0, kControllerClass, L"FramePulse Controller", 0,
                                   0, 0, 0, 0, HWND_MESSAGE, nullptr, hInst, nullptr);
    if (!app.ctrlHwnd) {
        if (hMutex) CloseHandle(hMutex);
        CoUninitialize();
        return 1;
    }

    // Add System Tray icon
    app.nid.cbSize = sizeof(app.nid);
    app.nid.hWnd = app.ctrlHwnd;
    app.nid.uID = 1;
    app.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    app.nid.uCallbackMessage = WM_TRAYICON;
    app.nid.hIcon = app.trayIcon;
    wcscpy_s(app.nid.szTip, L"FramePulse — Performance Overlay (F12 Toggle)");
    Shell_NotifyIconW(NIM_ADD, &app.nid);

    // Register global hotkeys (with MOD_NOREPEAT)
    if (!RegisterHotKey(app.ctrlHwnd, HK_TOGGLE_OVERLAY, MOD_NOREPEAT, app.config.hotkeyToggle)) {
        RegisterHotKey(app.ctrlHwnd, HK_TOGGLE_OVERLAY, MOD_NOREPEAT | MOD_CONTROL | MOD_SHIFT, app.config.hotkeyToggle);
    }
    RegisterHotKey(app.ctrlHwnd, HK_CYCLE_POSITION, MOD_NOREPEAT, app.config.hotkeyCyclePos);
    RegisterHotKey(app.ctrlHwnd, HK_CYCLE_PRESET, MOD_NOREPEAT, app.config.hotkeyCyclePreset);

    // Initialize monitors & windows
    app.sysMon.Initialize();
    app.fpsMon.Start();
    app.overlay.Create(hInst, app.ctrlHwnd);
    app.settings.Create(hInst, app.ctrlHwnd, &app.config);
    SendMessageW(app.settings.GetHwnd(), WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(app.trayIcon));
    SendMessageW(app.settings.GetHwnd(), WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(app.trayIcon));

    // Re-assert topmost immediately whenever a fullscreen game takes focus
    app.fgHook = SetWinEventHook(
        EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
        nullptr, ForegroundWinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);

    // Show settings unless launched with --minimized (e.g., Windows Startup)
    bool startMinimized = (lpCmdLine && wcsstr(lpCmdLine, L"--minimized") != nullptr);
    if (!startMinimized) {
        app.settings.Show();
    }

    // Initial render + periodic update timer
    app.activeTimerMs = 0;
    UpdateTickTimer(&app);
    PerformOverlayTick(&app);

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!app.settings.IsVisible() || !IsDialogMessageW(app.settings.GetHwnd(), &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    // Clean shutdown
    KillTimer(app.ctrlHwnd, kTimerTickId);
    if (app.fgHook) UnhookWinEvent(app.fgHook);
    UnregisterHotKey(app.ctrlHwnd, HK_TOGGLE_OVERLAY);
    UnregisterHotKey(app.ctrlHwnd, HK_CYCLE_POSITION);
    UnregisterHotKey(app.ctrlHwnd, HK_CYCLE_PRESET);
    Shell_NotifyIconW(NIM_DELETE, &app.nid);

    app.settings.Destroy();
    app.overlay.Destroy();
    app.fpsMon.Stop();
    app.sysMon.Shutdown();

    if (app.ctrlHwnd) DestroyWindow(app.ctrlHwnd);
    if (app.trayIcon) DestroyIcon(app.trayIcon);
    g_app = nullptr;

    if (hMutex) CloseHandle(hMutex);
    CoUninitialize();
    return 0;
}
