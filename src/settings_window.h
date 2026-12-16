#pragma once

#include "config.h"
#include <windows.h>
#include <string>

class SettingsWindow {
public:
    SettingsWindow();
    ~SettingsWindow();

    bool Create(HINSTANCE hInst, HWND notifyHwnd, Config* cfg);
    void Destroy();

    void Show();
    void Hide();
    bool IsVisible() const;

    void SyncFromConfig();
    void UpdateStatusText(const std::wstring& status, bool showAdminBtn);

    HWND GetHwnd() const { return m_hwnd; }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void CreateControls();
    void PopulateMonitors();
    void NotifyChanged();
    void UpdateSliderEdits(int skipEditId = 0);
    void ApplyEditValue(int editId, bool clampAndNormalize);
    int S(int px) const;

    HINSTANCE m_hInst = nullptr;
    HWND m_hwnd = nullptr;
    HWND m_notifyHwnd = nullptr;
    Config* m_cfg = nullptr;

    HFONT m_font = nullptr;
    HFONT m_fontBold = nullptr;
    int m_dpi = 96;
    bool m_syncing = false;
};
