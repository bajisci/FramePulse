#include "settings_window.h"
#include "resource.h"

#include <commctrl.h>
#include <shellapi.h>
#include <cstdio>
#include <vector>

static const wchar_t* kSettingsClassName = L"FramePulse_Settings_Class";

SettingsWindow::SettingsWindow() = default;

SettingsWindow::~SettingsWindow() {
    Destroy();
}

int SettingsWindow::S(int px) const {
    return MulDiv(px, m_dpi, 96);
}

bool SettingsWindow::Create(HINSTANCE hInst, HWND notifyHwnd, Config* cfg) {
    m_hInst = hInst;
    m_notifyHwnd = notifyHwnd;
    m_cfg = cfg;

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &SettingsWindow::StaticWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = kSettingsClassName;
    wc.hIcon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                             GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    wc.hIconSm = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    RegisterClassExW(&wc);

    // Get primary monitor DPI before creating window
    HDC hdc = GetDC(nullptr);
    m_dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);

    const int clientW = S(628);
    const int clientH = S(696);
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc = { 0, 0, clientW, clientH };
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    int winW = rc.right - rc.left;
    int winH = rc.bottom - rc.top;
    int scrW = GetSystemMetrics(SM_CXSCREEN);
    int scrH = GetSystemMetrics(SM_CYSCREEN);

    m_hwnd = CreateWindowExW(
        0,
        kSettingsClassName,
        L"FramePulse — Lightweight Performance Overlay",
        style,
        (scrW - winW) / 2, (scrH - winH) / 2,
        winW, winH,
        nullptr, nullptr, hInst, this);

    if (!m_hwnd) return false;

    CreateControls();
    SyncFromConfig();
    return true;
}

void SettingsWindow::Destroy() {
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    if (m_font) {
        DeleteObject(m_font);
        m_font = nullptr;
    }
    if (m_fontBold) {
        DeleteObject(m_fontBold);
        m_fontBold = nullptr;
    }
}

void SettingsWindow::Show() {
    if (!m_hwnd) return;
    SyncFromConfig();
    ShowWindow(m_hwnd, SW_SHOW);
    SetForegroundWindow(m_hwnd);
}

void SettingsWindow::Hide() {
    if (m_hwnd) {
        ShowWindow(m_hwnd, SW_HIDE);
    }
}

bool SettingsWindow::IsVisible() const {
    return m_hwnd && IsWindowVisible(m_hwnd);
}

struct MonNameCtx {
    HWND combo;
    int index;
};

static BOOL CALLBACK EnumMonitorNameProc(HMONITOR hMon, HDC, LPRECT rc, LPARAM lParam) {
    auto* ctx = reinterpret_cast<MonNameCtx*>(lParam);
    ++ctx->index;
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(hMon, &mi);
    wchar_t label[128];
    swprintf_s(label, L"Monitor %d (%ldx%ld%s)",
               ctx->index, rc->right - rc->left, rc->bottom - rc->top,
               (mi.dwFlags & MONITORINFOF_PRIMARY) ? L", Primary" : L"");
    SendMessageW(ctx->combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    return TRUE;
}

void SettingsWindow::PopulateMonitors() {
    HWND cb = GetDlgItem(m_hwnd, IDC_COMBO_MONITOR);
    if (!cb) return;
    SendMessageW(cb, CB_RESETCONTENT, 0, 0);
    SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Follow Active Game / Window"));
    SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Primary Monitor"));
    MonNameCtx ctx{ cb, 0 };
    EnumDisplayMonitors(nullptr, nullptr, EnumMonitorNameProc, reinterpret_cast<LPARAM>(&ctx));
}

void SettingsWindow::CreateControls() {
    m_font = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                         DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                         CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    m_fontBold = CreateFontW(-S(14), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD style,
                    int x, int y, int w, int h, int id = 0, bool bold = false) -> HWND {
        HWND ctl = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                                   S(x), S(y), S(w), S(h),
                                   m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                   m_hInst, nullptr);
        SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(bold ? m_fontBold : m_font), TRUE);
        return ctl;
    };

    // Status banner
    make(L"STATIC", L"Status: Initializing...", SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, 14, 10, 600, 24, IDC_LBL_STATUS, true);
    HWND btnAdmin = make(L"BUTTON", L"Restart as Admin", BS_PUSHBUTTON, 486, 9, 128, 26, IDC_BTN_ELEVATE);
    ShowWindow(btnAdmin, SW_HIDE);

    // ===== Group 1: Style & Layout =====
    make(L"BUTTON", L"Style && Presets", BS_GROUPBOX, 14, 40, 600, 92, 0, true);

    make(L"STATIC", L"Detail Preset:", SS_LEFT | SS_CENTERIMAGE, 28, 64, 92, 22);
    HWND cbPreset = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 124, 62, 178, 160, IDC_COMBO_PRESET);
    SendMessageW(cbPreset, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"FPS Only (Minimal)"));
    SendMessageW(cbPreset, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"FPS Details"));
    SendMessageW(cbPreset, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"FPS + CPU & GPU"));
    SendMessageW(cbPreset, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Full Details"));
    SendMessageW(cbPreset, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Custom"));

    make(L"STATIC", L"Layout:", SS_LEFT | SS_CENTERIMAGE, 326, 64, 86, 22);
    HWND cbLayout = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 416, 62, 184, 120, IDC_COMBO_LAYOUT);
    SendMessageW(cbLayout, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Horizontal Bar"));
    SendMessageW(cbLayout, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Vertical Panel (Stacked)"));

    make(L"STATIC", L"Color Theme:", SS_LEFT | SS_CENTERIMAGE, 28, 98, 92, 22);
    HWND cbTheme = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 124, 96, 178, 160, IDC_COMBO_THEME);
    SendMessageW(cbTheme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Vivid"));
    SendMessageW(cbTheme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Clean White"));
    SendMessageW(cbTheme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Retro Yellow"));
    SendMessageW(cbTheme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Neon Green"));
    SendMessageW(cbTheme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Amber HUD"));

    make(L"STATIC", L"Refresh Rate:", SS_LEFT | SS_CENTERIMAGE, 326, 98, 86, 22);
    HWND cbRefresh = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 416, 96, 184, 140, IDC_COMBO_REFRESH);
    SendMessageW(cbRefresh, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"1 Hz (Ultra Low CPU)"));
    SendMessageW(cbRefresh, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"2 Hz (Light)"));
    SendMessageW(cbRefresh, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"4 Hz (Balanced)"));
    SendMessageW(cbRefresh, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"10 Hz (Smooth Graphs)"));

    // ===== Group 2: Metrics =====
    make(L"BUTTON", L"Overlay Metrics (Toggle Any Combination)", BS_GROUPBOX, 14, 142, 600, 252, 0, true);

    // Left column (Framerate)
    make(L"BUTTON", L"FPS Counter", BS_AUTOCHECKBOX | WS_TABSTOP, 28, 168, 260, 22, IDC_CHK_FPS);
    make(L"BUTTON", L"Min / Max FPS (\u2193 / \u2191)", BS_AUTOCHECKBOX | WS_TABSTOP, 28, 194, 260, 22, IDC_CHK_FPS_MINMAX);
    make(L"BUTTON", L"1% Low FPS", BS_AUTOCHECKBOX | WS_TABSTOP, 28, 220, 260, 22, IDC_CHK_FPS_1PCT);
    make(L"BUTTON", L"Frametime (ms)", BS_AUTOCHECKBOX | WS_TABSTOP, 28, 246, 260, 22, IDC_CHK_FRAMETIME);
    make(L"BUTTON", L"FPS History Graph", BS_AUTOCHECKBOX | WS_TABSTOP, 28, 272, 260, 22, IDC_CHK_FPS_GRAPH);
    make(L"BUTTON", L"Active Game / Process Name", BS_AUTOCHECKBOX | WS_TABSTOP, 28, 298, 260, 22, IDC_CHK_APP_NAME);

    // Right column (Hardware - CPU / GPU / VRAM / RAM)
    make(L"BUTTON", L"CPU Utilization (%)", BS_AUTOCHECKBOX | WS_TABSTOP, 326, 168, 268, 22, IDC_CHK_CPU_PCT);
    make(L"BUTTON", L"CPU Per-Core Usage Graph", BS_AUTOCHECKBOX | WS_TABSTOP, 326, 192, 268, 22, IDC_CHK_CPU_CORES);
    make(L"BUTTON", L"CPU Clock Speed (GHz)", BS_AUTOCHECKBOX | WS_TABSTOP, 326, 216, 268, 22, IDC_CHK_CPU_CLOCK);
    make(L"BUTTON", L"CPU Temperature (\u00B0C)", BS_AUTOCHECKBOX | WS_TABSTOP, 326, 240, 268, 22, IDC_CHK_CPU_TEMP);
    make(L"BUTTON", L"GPU Utilization (%)", BS_AUTOCHECKBOX | WS_TABSTOP, 326, 264, 268, 22, IDC_CHK_GPU_PCT);
    make(L"BUTTON", L"GPU VRAM Usage (GB)", BS_AUTOCHECKBOX | WS_TABSTOP, 326, 288, 268, 22, IDC_CHK_GPU_VRAM);
    make(L"BUTTON", L"GPU Temperature (\u00B0C)", BS_AUTOCHECKBOX | WS_TABSTOP, 326, 312, 268, 22, IDC_CHK_GPU_TEMP);
    make(L"BUTTON", L"GPU Clock (MHz)", BS_AUTOCHECKBOX | WS_TABSTOP, 326, 336, 268, 22, IDC_CHK_GPU_CLOCK);
    make(L"BUTTON", L"System RAM Usage (GB / %)", BS_AUTOCHECKBOX | WS_TABSTOP, 326, 360, 268, 22, IDC_CHK_RAM);

    // ===== Group 3: Position, Size & Appearance =====
    make(L"BUTTON", L"Position, Text Size && Appearance", BS_GROUPBOX, 14, 404, 600, 216, 0, true);

    make(L"STATIC", L"Screen Position:", SS_LEFT | SS_CENTERIMAGE, 28, 430, 102, 22);
    HWND cbPos = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 134, 428, 168, 200, IDC_COMBO_POSITION);
    SendMessageW(cbPos, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Top-Left"));
    SendMessageW(cbPos, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Top-Center"));
    SendMessageW(cbPos, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Top-Right"));
    SendMessageW(cbPos, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Bottom-Left"));
    SendMessageW(cbPos, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Bottom-Center"));
    SendMessageW(cbPos, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Bottom-Right"));
    SendMessageW(cbPos, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Custom (Dragged)"));

    make(L"STATIC", L"Monitor:", SS_LEFT | SS_CENTERIMAGE, 326, 430, 62, 22);
    make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 392, 428, 208, 160, IDC_COMBO_MONITOR);
    PopulateMonitors();

    auto makeSlider = [&](const wchar_t* label, const wchar_t* unit, int y,
                          int idSlider, int idEdit, int minV, int maxV,
                          int xBase, int lblW, int slW, int editW) {
        make(L"STATIC", label, SS_LEFT | SS_CENTERIMAGE, xBase, y, lblW, 22);
        HWND sl = make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, xBase + lblW + 2, y, slW, 24, idSlider);
        SendMessageW(sl, TBM_SETRANGE, TRUE, MAKELPARAM(minV, maxV));
        HWND ed = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_RIGHT | ES_NUMBER | ES_AUTOHSCROLL,
                                  S(xBase + lblW + slW + 6), S(y), S(editW), S(22),
                                  m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(idEdit)),
                                  m_hInst, nullptr);
        SendMessageW(ed, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
        SendMessageW(ed, EM_SETLIMITTEXT, 4, 0);
        make(L"STATIC", unit, SS_LEFT | SS_CENTERIMAGE, xBase + lblW + slW + editW + 10, y, 22, 22);
    };

    makeSlider(L"Text Size:",    L"pt", 462, IDC_SLIDER_FONT,      IDC_LBL_FONT_VAL, 10,  48,  28, 90, 114, 42);
    makeSlider(L"Bg Opacity:",   L"%",  492, IDC_SLIDER_BG_ALPHA,  IDC_LBL_BG_VAL,    0, 100,  28, 90, 114, 42);
    makeSlider(L"Text Opacity:", L"%",  522, IDC_SLIDER_TXT_ALPHA, IDC_LBL_TXT_VAL,  30, 100,  28, 90, 114, 42);

    makeSlider(L"Margin X:",     L"px", 462, IDC_SLIDER_OFFSET_X,  IDC_LBL_OFFX_VAL,  0, 500, 326, 72, 132, 44);
    makeSlider(L"Margin Y:",     L"px", 492, IDC_SLIDER_OFFSET_Y,  IDC_LBL_OFFY_VAL,  0, 500, 326, 72, 132, 44);

    // Behavior toggles inside Position group
    make(L"BUTTON", L"Show Overlay (F12)", BS_AUTOCHECKBOX | WS_TABSTOP, 28, 558, 168, 22, IDC_CHK_VISIBLE);
    make(L"BUTTON", L"Games Only (Hide on Desktop)", BS_AUTOCHECKBOX | WS_TABSTOP, 204, 558, 220, 22, IDC_CHK_GAMES_ONLY);
    make(L"BUTTON", L"Start with Windows", BS_AUTOCHECKBOX | WS_TABSTOP, 440, 558, 160, 22, IDC_CHK_STARTUP);

    make(L"BUTTON", L"Unlock Overlay Position (Drag Anywhere on Screen with Mouse)",
         BS_AUTOCHECKBOX | WS_TABSTOP, 28, 586, 540, 22, IDC_CHK_DRAG_MODE, true);

    // Footer hotkeys + action buttons
    make(L"STATIC", L"Hotkeys:  F12 Toggle Overlay   |   F11 Cycle Corner   |   F10 Cycle Preset",
         SS_LEFT | SS_CENTERIMAGE, 16, 628, 596, 20);

    make(L"BUTTON", L"Reset Defaults", BS_PUSHBUTTON | WS_TABSTOP, 14, 656, 130, 28, IDC_BTN_RESET);
    make(L"BUTTON", L"Hide to System Tray", BS_PUSHBUTTON | WS_TABSTOP, 458, 656, 156, 28, IDC_BTN_HIDE_TRAY);
}

void SettingsWindow::UpdateSliderEdits(int skipEditId) {
    if (!m_hwnd || !m_cfg) return;
    bool prevSync = m_syncing;
    m_syncing = true;
    auto setNum = [&](int id, int val) {
        if (id == skipEditId) return;
        wchar_t buf[32];
        swprintf_s(buf, L"%d", val);
        SetDlgItemTextW(m_hwnd, id, buf);
    };
    setNum(IDC_LBL_FONT_VAL, m_cfg->fontSizePt);
    setNum(IDC_LBL_BG_VAL,   m_cfg->bgOpacity);
    setNum(IDC_LBL_TXT_VAL,  m_cfg->textOpacity);
    setNum(IDC_LBL_OFFX_VAL, m_cfg->offsetX);
    setNum(IDC_LBL_OFFY_VAL, m_cfg->offsetY);
    m_syncing = prevSync;
}

void SettingsWindow::ApplyEditValue(int editId, bool clampAndNormalize) {
    if (!m_hwnd || !m_cfg) return;

    int* field = nullptr;
    int sliderId = 0;
    int minV = 0, maxV = 100, sliderMax = 100;

    switch (editId) {
        case IDC_LBL_FONT_VAL: field = &m_cfg->fontSizePt;  sliderId = IDC_SLIDER_FONT;      minV = 10; maxV = 48;   sliderMax = 48;  break;
        case IDC_LBL_BG_VAL:   field = &m_cfg->bgOpacity;   sliderId = IDC_SLIDER_BG_ALPHA;  minV = 0;  maxV = 100;  sliderMax = 100; break;
        case IDC_LBL_TXT_VAL:  field = &m_cfg->textOpacity; sliderId = IDC_SLIDER_TXT_ALPHA; minV = 30; maxV = 100;  sliderMax = 100; break;
        case IDC_LBL_OFFX_VAL: field = &m_cfg->offsetX;     sliderId = IDC_SLIDER_OFFSET_X;  minV = 0;  maxV = 2000; sliderMax = 500; break;
        case IDC_LBL_OFFY_VAL: field = &m_cfg->offsetY;     sliderId = IDC_SLIDER_OFFSET_Y;  minV = 0;  maxV = 2000; sliderMax = 500; break;
        default: return;
    }

    wchar_t buf[32] = {};
    GetDlgItemTextW(m_hwnd, editId, buf, 32);
    if (buf[0] == L'\0') {
        if (clampAndNormalize) {
            UpdateSliderEdits();
        }
        return;
    }

    int val = _wtoi(buf);
    if (!clampAndNormalize) {
        // While typing: apply live if already in valid range, without fighting partial input (e.g. typing '2' on way to '24')
        if (val < minV || val > maxV) {
            return;
        }
    } else {
        if (val < minV) val = minV;
        if (val > maxV) val = maxV;
    }

    bool changed = (*field != val);
    *field = val;

    m_syncing = true;
    int slVal = (val > sliderMax) ? sliderMax : val;
    SendDlgItemMessageW(m_hwnd, sliderId, TBM_SETPOS, TRUE, slVal);
    if (clampAndNormalize) {
        wchar_t norm[32];
        swprintf_s(norm, L"%d", val);
        SetDlgItemTextW(m_hwnd, editId, norm);
    }
    m_syncing = false;

    if (changed || clampAndNormalize) {
        NotifyChanged();
    }
}

void SettingsWindow::SyncFromConfig() {
    if (!m_hwnd || !m_cfg) return;
    m_syncing = true;

    SendDlgItemMessageW(m_hwnd, IDC_COMBO_PRESET, CB_SETCURSEL, static_cast<WPARAM>(m_cfg->preset), 0);
    SendDlgItemMessageW(m_hwnd, IDC_COMBO_LAYOUT, CB_SETCURSEL, static_cast<WPARAM>(m_cfg->layout), 0);
    SendDlgItemMessageW(m_hwnd, IDC_COMBO_THEME, CB_SETCURSEL, static_cast<WPARAM>(m_cfg->theme), 0);
    SendDlgItemMessageW(m_hwnd, IDC_COMBO_POSITION, CB_SETCURSEL, static_cast<WPARAM>(m_cfg->position), 0);
    SendDlgItemMessageW(m_hwnd, IDC_COMBO_MONITOR, CB_SETCURSEL, static_cast<WPARAM>(m_cfg->monitorMode), 0);

    int hzIdx = 2;
    if (m_cfg->refreshRateHz == 1) hzIdx = 0;
    else if (m_cfg->refreshRateHz == 2) hzIdx = 1;
    else if (m_cfg->refreshRateHz == 4) hzIdx = 2;
    else if (m_cfg->refreshRateHz == 10) hzIdx = 3;
    SendDlgItemMessageW(m_hwnd, IDC_COMBO_REFRESH, CB_SETCURSEL, hzIdx, 0);

    auto setChk = [&](int id, bool val) {
        CheckDlgButton(m_hwnd, id, val ? BST_CHECKED : BST_UNCHECKED);
    };

    setChk(IDC_CHK_FPS, m_cfg->showFps);
    setChk(IDC_CHK_FPS_MINMAX, m_cfg->showFpsMinMax);
    setChk(IDC_CHK_FPS_1PCT, m_cfg->showFps1PctLow);
    setChk(IDC_CHK_FRAMETIME, m_cfg->showFrametime);
    setChk(IDC_CHK_FPS_GRAPH, m_cfg->showFpsGraph);
    setChk(IDC_CHK_APP_NAME, m_cfg->showAppName);

    setChk(IDC_CHK_CPU_PCT, m_cfg->showCpuPct);
    setChk(IDC_CHK_CPU_CORES, m_cfg->showCpuPerCore);
    setChk(IDC_CHK_CPU_CLOCK, m_cfg->showCpuClock);
    setChk(IDC_CHK_CPU_TEMP, m_cfg->showCpuTemp);
    setChk(IDC_CHK_GPU_PCT, m_cfg->showGpuPct);
    setChk(IDC_CHK_GPU_VRAM, m_cfg->showGpuVram);
    setChk(IDC_CHK_GPU_TEMP, m_cfg->showGpuTemp);
    setChk(IDC_CHK_GPU_CLOCK, m_cfg->showGpuClock);
    setChk(IDC_CHK_RAM, m_cfg->showRam);

    setChk(IDC_CHK_VISIBLE, m_cfg->overlayVisible);
    setChk(IDC_CHK_GAMES_ONLY, m_cfg->onlyShowInGames);
    setChk(IDC_CHK_DRAG_MODE, m_cfg->dragMode);
    setChk(IDC_CHK_STARTUP, IsRunAtStartupEnabled());

    SendDlgItemMessageW(m_hwnd, IDC_SLIDER_FONT, TBM_SETPOS, TRUE, m_cfg->fontSizePt);
    SendDlgItemMessageW(m_hwnd, IDC_SLIDER_BG_ALPHA, TBM_SETPOS, TRUE, m_cfg->bgOpacity);
    SendDlgItemMessageW(m_hwnd, IDC_SLIDER_TXT_ALPHA, TBM_SETPOS, TRUE, m_cfg->textOpacity);
    SendDlgItemMessageW(m_hwnd, IDC_SLIDER_OFFSET_X, TBM_SETPOS, TRUE, m_cfg->offsetX > 500 ? 500 : m_cfg->offsetX);
    SendDlgItemMessageW(m_hwnd, IDC_SLIDER_OFFSET_Y, TBM_SETPOS, TRUE, m_cfg->offsetY > 500 ? 500 : m_cfg->offsetY);

    UpdateSliderEdits();
    m_syncing = false;
}

void SettingsWindow::UpdateStatusText(const std::wstring& status, bool showAdminBtn) {
    if (!m_hwnd) return;
    std::wstring line = L"Status: " + status;
    HWND lbl = GetDlgItem(m_hwnd, IDC_LBL_STATUS);
    if (lbl) {
        SetWindowPos(lbl, nullptr, 0, 0, S(showAdminBtn ? 464 : 600), S(24), SWP_NOMOVE | SWP_NOZORDER);
        SetWindowTextW(lbl, line.c_str());
    }
    ShowWindow(GetDlgItem(m_hwnd, IDC_BTN_ELEVATE), showAdminBtn ? SW_SHOW : SW_HIDE);
}

void SettingsWindow::NotifyChanged() {
    if (m_notifyHwnd) {
        PostMessageW(m_notifyHwnd, WM_CONFIG_CHANGED, 0, 0);
    }
}

LRESULT CALLBACK SettingsWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SettingsWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<SettingsWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->WndProc(hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT SettingsWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CLOSE:
            // Hide to system tray instead of terminating the overlay
            Hide();
            return 0;

        case WM_HSCROLL:
            if (!m_syncing && m_cfg) {
                HWND src = reinterpret_cast<HWND>(lParam);
                int srcId = src ? GetDlgCtrlID(src) : 0;
                if (srcId == IDC_SLIDER_FONT)      m_cfg->fontSizePt  = static_cast<int>(SendMessageW(src, TBM_GETPOS, 0, 0));
                if (srcId == IDC_SLIDER_BG_ALPHA)  m_cfg->bgOpacity   = static_cast<int>(SendMessageW(src, TBM_GETPOS, 0, 0));
                if (srcId == IDC_SLIDER_TXT_ALPHA) m_cfg->textOpacity = static_cast<int>(SendMessageW(src, TBM_GETPOS, 0, 0));
                if (srcId == IDC_SLIDER_OFFSET_X)  m_cfg->offsetX     = static_cast<int>(SendMessageW(src, TBM_GETPOS, 0, 0));
                if (srcId == IDC_SLIDER_OFFSET_Y)  m_cfg->offsetY     = static_cast<int>(SendMessageW(src, TBM_GETPOS, 0, 0));
                UpdateSliderEdits();
                NotifyChanged();
            }
            return 0;

        case WM_COMMAND: {
            if (m_syncing || !m_cfg) return 0;
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);

            // Pressing Enter in an edit box commits & clamps its value cleanly
            if (id == IDOK) {
                HWND focused = GetFocus();
                if (focused) {
                    ApplyEditValue(GetDlgCtrlID(focused), true);
                }
                return 0;
            }

            if (code == EN_CHANGE || code == EN_KILLFOCUS) {
                if (id == IDC_LBL_FONT_VAL || id == IDC_LBL_BG_VAL || id == IDC_LBL_TXT_VAL ||
                    id == IDC_LBL_OFFX_VAL || id == IDC_LBL_OFFY_VAL) {
                    ApplyEditValue(id, code == EN_KILLFOCUS);
                }
                return 0;
            }

            auto getChk = [&](int cid) { return IsDlgButtonChecked(hwnd, cid) == BST_CHECKED; };

            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendDlgItemMessageW(hwnd, id, CB_GETCURSEL, 0, 0));
                if (sel < 0) return 0;
                switch (id) {
                    case IDC_COMBO_PRESET:
                        m_cfg->ApplyPreset(static_cast<DetailPreset>(sel));
                        SyncFromConfig();
                        NotifyChanged();
                        break;
                    case IDC_COMBO_LAYOUT:
                        m_cfg->layout = static_cast<OverlayLayout>(sel);
                        NotifyChanged();
                        break;
                    case IDC_COMBO_THEME:
                        m_cfg->theme = static_cast<ColorTheme>(sel);
                        NotifyChanged();
                        break;
                    case IDC_COMBO_POSITION:
                        m_cfg->position = static_cast<ScreenPosition>(sel);
                        NotifyChanged();
                        break;
                    case IDC_COMBO_MONITOR:
                        m_cfg->monitorMode = sel;
                        NotifyChanged();
                        break;
                    case IDC_COMBO_REFRESH: {
                        static const int kHz[] = { 1, 2, 4, 10 };
                        m_cfg->refreshRateHz = kHz[sel < 4 ? sel : 2];
                        NotifyChanged();
                        break;
                    }
                }
                return 0;
            }

            if (code == BN_CLICKED) {
                switch (id) {
                    case IDC_CHK_FPS:        m_cfg->showFps = getChk(id); break;
                    case IDC_CHK_FPS_MINMAX: m_cfg->showFpsMinMax = getChk(id); break;
                    case IDC_CHK_FPS_1PCT:   m_cfg->showFps1PctLow = getChk(id); break;
                    case IDC_CHK_FRAMETIME:  m_cfg->showFrametime = getChk(id); break;
                    case IDC_CHK_FPS_GRAPH:  m_cfg->showFpsGraph = getChk(id); break;
                    case IDC_CHK_APP_NAME:   m_cfg->showAppName = getChk(id); break;
                    case IDC_CHK_CPU_PCT:    m_cfg->showCpuPct = getChk(id); break;
                    case IDC_CHK_CPU_CORES:  m_cfg->showCpuPerCore = getChk(id); break;
                    case IDC_CHK_CPU_CLOCK:  m_cfg->showCpuClock = getChk(id); break;
                    case IDC_CHK_CPU_TEMP:   m_cfg->showCpuTemp = getChk(id); break;
                    case IDC_CHK_GPU_PCT:    m_cfg->showGpuPct = getChk(id); break;
                    case IDC_CHK_GPU_VRAM:   m_cfg->showGpuVram = getChk(id); break;
                    case IDC_CHK_GPU_TEMP:   m_cfg->showGpuTemp = getChk(id); break;
                    case IDC_CHK_GPU_CLOCK:  m_cfg->showGpuClock = getChk(id); break;
                    case IDC_CHK_RAM:        m_cfg->showRam = getChk(id); break;
                    case IDC_CHK_VISIBLE:    m_cfg->overlayVisible = getChk(id); break;
                    case IDC_CHK_GAMES_ONLY: m_cfg->onlyShowInGames = getChk(id); break;
                    case IDC_CHK_DRAG_MODE:  m_cfg->dragMode = getChk(id); break;
                    case IDC_CHK_STARTUP:
                        SetRunAtStartup(getChk(id));
                        return 0;
                    case IDC_BTN_RESET:
                        *m_cfg = Config();
                        SyncFromConfig();
                        NotifyChanged();
                        return 0;
                    case IDC_BTN_HIDE_TRAY:
                        Hide();
                        return 0;
                    case IDC_BTN_ELEVATE:
                        PostMessageW(m_notifyHwnd, WM_COMMAND, IDM_TRAY_ADMIN, 0);
                        return 0;
                    default:
                        return 0;
                }

                // Update detected preset combo cleanly
                m_cfg->preset = m_cfg->DetectMatchingPreset();
                m_syncing = true;
                SendDlgItemMessageW(hwnd, IDC_COMBO_PRESET, CB_SETCURSEL, static_cast<WPARAM>(m_cfg->preset), 0);
                m_syncing = false;
                NotifyChanged();
                return 0;
            }
            break;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
