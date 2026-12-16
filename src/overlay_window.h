#pragma once

#include "config.h"
#include "fps_monitor.h"
#include "sys_monitor.h"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <string>

class OverlayWindow {
public:
    OverlayWindow();
    ~OverlayWindow();

    bool Create(HINSTANCE hInst, HWND ownerNotifyHwnd);
    void Destroy();

    void UpdateAndRender(const Config& cfg, const FpsSnapshot& fps, const SysSnapshot& sys);
    void ApplyDragMode(bool dragEnabled);
    void RaiseTopmost();
    void Hide();

    HWND GetHwnd() const { return m_hwnd; }

private:
    struct ThemeColors {
        D2D1_COLOR_F bg;
        D2D1_COLOR_F border;
        D2D1_COLOR_F divider;
        D2D1_COLOR_F label;
        D2D1_COLOR_F textMain;
        D2D1_COLOR_F textSub;
        D2D1_COLOR_F fpsColor;
        D2D1_COLOR_F cpuColor;
        D2D1_COLOR_F gpuColor;
        D2D1_COLOR_F vramColor;
        D2D1_COLOR_F ramColor;
        D2D1_COLOR_F graphLine;
        D2D1_COLOR_F graphFill;
    };

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureD2D();
    bool EnsureSurface(int width, int height);
    void ReleaseSurface();
    void EnsureTextFormats(int fontSizePt);
    void ReleaseTextFormats();

    ThemeColors GetTheme(const Config& cfg) const;
    float MeasureTextWidth(const std::wstring& text, IDWriteTextFormat* fmt);
    void DrawShadowedText(const std::wstring& text, IDWriteTextFormat* fmt,
                          float x, float y, float w, float h,
                          D2D1_COLOR_F color, DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING);

    void DrawFpsGraph(float x, float y, float w, float h,
                      const std::vector<float>& history, const ThemeColors& th, float textAlpha);
    void DrawCpuCoreBars(float x, float y, float w, float h,
                         const std::vector<float>& cores, const ThemeColors& th, float textAlpha);

    RECT ResolveTargetMonitorRect(const Config& cfg, HMONITOR activeMon) const;
    POINT ComputeWindowPosition(const Config& cfg, int winW, int winH, HMONITOR activeMon) const;

    HINSTANCE m_hInst = nullptr;
    HWND m_hwnd = nullptr;
    HWND m_notifyHwnd = nullptr;
    bool m_dragMode = false;
    bool m_visible = false;

    // Direct2D / DirectWrite resources
    ID2D1Factory* m_d2dFactory = nullptr;
    IDWriteFactory* m_dwriteFactory = nullptr;
    ID2D1DCRenderTarget* m_dcTarget = nullptr;
    ID2D1SolidColorBrush* m_brush = nullptr;

    IDWriteTextFormat* m_fmtBig = nullptr;
    IDWriteTextFormat* m_fmtVal = nullptr;
    IDWriteTextFormat* m_fmtLbl = nullptr;
    IDWriteTextFormat* m_fmtTiny = nullptr;
    IDWriteTypography* m_tabularTypo = nullptr;
    int m_cachedFontPt = 0;

    // Offscreen 32-bit premultiplied BGRA DIB surface for UpdateLayeredWindow
    HDC m_memDc = nullptr;
    HBITMAP m_dib = nullptr;
    HBITMAP m_oldBmp = nullptr;
    void* m_dibBits = nullptr;
    int m_surfW = 0;
    int m_surfH = 0;
};
