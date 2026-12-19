#include "overlay_window.h"
#include "resource.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

static const wchar_t* kOverlayClassName = L"FramePulse_Overlay_Class";

template <typename T>
static void SafeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

static D2D1_COLOR_F Rgba(float r, float g, float b, float a = 1.0f) {
    return D2D1::ColorF(r, g, b, a);
}

static D2D1_COLOR_F ScaleAlpha(D2D1_COLOR_F c, float alphaMul) {
    c.a = std::clamp(c.a * alphaMul, 0.0f, 1.0f);
    return c;
}

OverlayWindow::OverlayWindow() = default;

OverlayWindow::~OverlayWindow() {
    Destroy();
}

bool OverlayWindow::Create(HINSTANCE hInst, HWND ownerNotifyHwnd) {
    m_hInst = hInst;
    m_notifyHwnd = ownerNotifyHwnd;

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &OverlayWindow::StaticWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_SIZEALL);
    wc.lpszClassName = kOverlayClassName;
    RegisterClassExW(&wc);

    DWORD exStyle = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    m_hwnd = CreateWindowExW(
        exStyle,
        kOverlayClassName,
        L"FramePulse Overlay",
        WS_POPUP,
        16, 16, 200, 40,
        nullptr, nullptr, hInst, this);

    if (!m_hwnd) return false;

    if (!EnsureD2D()) {
        Destroy();
        return false;
    }

    return true;
}

void OverlayWindow::Destroy() {
    ReleaseSurface();
    ReleaseTextFormats();
    SafeRelease(m_tabularTypo);
    SafeRelease(m_brush);
    SafeRelease(m_dcTarget);
    SafeRelease(m_dwriteFactory);
    SafeRelease(m_d2dFactory);

    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

bool OverlayWindow::EnsureD2D() {
    if (!m_d2dFactory) {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &m_d2dFactory))) {
            return false;
        }
    }
    if (!m_dwriteFactory) {
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown**>(&m_dwriteFactory)))) {
            return false;
        }
    }
    if (!m_tabularTypo && m_dwriteFactory) {
        if (SUCCEEDED(m_dwriteFactory->CreateTypography(&m_tabularTypo)) && m_tabularTypo) {
            DWRITE_FONT_FEATURE feat = { DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1 };
            m_tabularTypo->AddFontFeature(feat);
        }
    }
    if (!m_dcTarget) {
        // Use SOFTWARE D2D render target for our tiny layered DIB surface:
        // avoids loading the ~150MB GPU driver/shader-compiler into our overlay process
        // and guarantees 0 MB VRAM + 0% GPU contention with fullscreen games!
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f,
            D2D1_RENDER_TARGET_USAGE_NONE,
            D2D1_FEATURE_LEVEL_DEFAULT);
        if (FAILED(m_d2dFactory->CreateDCRenderTarget(&props, &m_dcTarget))) {
            return false;
        }
        m_dcTarget->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        m_dcTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    }
    if (!m_brush && m_dcTarget) {
        if (FAILED(m_dcTarget->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &m_brush))) {
            return false;
        }
    }
    return true;
}

void OverlayWindow::ReleaseSurface() {
    if (m_memDc) {
        if (m_oldBmp) {
            SelectObject(m_memDc, m_oldBmp);
            m_oldBmp = nullptr;
        }
        DeleteDC(m_memDc);
        m_memDc = nullptr;
    }
    if (m_dib) {
        DeleteObject(m_dib);
        m_dib = nullptr;
    }
    m_dibBits = nullptr;
    m_surfW = 0;
    m_surfH = 0;
}

bool OverlayWindow::EnsureSurface(int width, int height) {
    width = std::clamp(width, 32, 3200);
    height = std::clamp(height, 20, 1800);
    if (m_memDc && m_dib && m_surfW == width && m_surfH == height) {
        return true;
    }

    ReleaseSurface();

    HDC screenDc = GetDC(nullptr);
    m_memDc = CreateCompatibleDC(screenDc);
    ReleaseDC(nullptr, screenDc);
    if (!m_memDc) return false;

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height; // top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    m_dib = CreateDIBSection(m_memDc, &bmi, DIB_RGB_COLORS, &m_dibBits, nullptr, 0);
    if (!m_dib || !m_dibBits) {
        ReleaseSurface();
        return false;
    }

    m_oldBmp = static_cast<HBITMAP>(SelectObject(m_memDc, m_dib));
    m_surfW = width;
    m_surfH = height;
    return true;
}

void OverlayWindow::ReleaseTextFormats() {
    SafeRelease(m_fmtBig);
    SafeRelease(m_fmtVal);
    SafeRelease(m_fmtLbl);
    SafeRelease(m_fmtTiny);
    m_cachedFontPt = 0;
}

void OverlayWindow::EnsureTextFormats(int fontSizePt) {
    if (m_cachedFontPt == fontSizePt && m_fmtBig && m_fmtVal && m_fmtLbl && m_fmtTiny) {
        return;
    }
    ReleaseTextFormats();
    if (!m_dwriteFactory) return;

    float basePx = static_cast<float>(fontSizePt) * (96.0f / 72.0f);
    float bigPx  = basePx * 1.15f;
    float valPx  = basePx * 0.96f;
    float lblPx  = std::max(9.0f, basePx * 0.72f);
    float tinyPx = std::max(8.5f, basePx * 0.64f);

    auto makeFmt = [&](float px, DWRITE_FONT_WEIGHT weight, IDWriteTextFormat** outFmt) {
        m_dwriteFactory->CreateTextFormat(
            L"Segoe UI", nullptr, weight,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            px, L"en-us", outFmt);
        if (*outFmt) {
            (*outFmt)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            (*outFmt)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    };

    makeFmt(bigPx,  DWRITE_FONT_WEIGHT_BOLD,     &m_fmtBig);
    makeFmt(valPx,  DWRITE_FONT_WEIGHT_SEMI_BOLD, &m_fmtVal);
    makeFmt(lblPx,  DWRITE_FONT_WEIGHT_SEMI_BOLD, &m_fmtLbl);
    makeFmt(tinyPx, DWRITE_FONT_WEIGHT_MEDIUM,   &m_fmtTiny);

    m_cachedFontPt = fontSizePt;
}

OverlayWindow::ThemeColors OverlayWindow::GetTheme(const Config& cfg) const {
    ThemeColors th = {};
    float bgA = std::clamp(cfg.bgOpacity / 100.0f, 0.0f, 1.0f);

    th.bg      = Rgba(0.06f, 0.07f, 0.09f, bgA * 0.92f);
    th.border  = Rgba(1.00f, 1.00f, 1.00f, bgA * 0.16f);
    th.divider = Rgba(1.00f, 1.00f, 1.00f, std::max(0.18f, bgA * 0.22f));

    switch (cfg.theme) {
        case ColorTheme::Vivid:
            th.label     = Rgba(0.68f, 0.73f, 0.80f, 1.0f);
            th.textMain  = Rgba(0.95f, 0.97f, 1.00f, 1.0f);
            th.textSub   = Rgba(0.75f, 0.80f, 0.86f, 1.0f);
            th.fpsColor  = Rgba(0.36f, 0.92f, 0.48f, 1.0f); // Crisp emerald green
            th.cpuColor  = Rgba(0.35f, 0.78f, 1.00f, 1.0f); // Sky cyan
            th.gpuColor  = Rgba(0.98f, 0.68f, 0.25f, 1.0f); // Warm amber-orange
            th.vramColor = Rgba(0.98f, 0.82f, 0.36f, 1.0f);
            th.ramColor  = Rgba(0.76f, 0.58f, 1.00f, 1.0f); // Soft violet
            th.graphLine = Rgba(0.36f, 0.92f, 0.48f, 0.95f);
            th.graphFill = Rgba(0.36f, 0.92f, 0.48f, 0.20f);
            break;

        case ColorTheme::CleanWhite:
            th.label     = Rgba(0.66f, 0.69f, 0.74f, 1.0f);
            th.textMain  = Rgba(0.95f, 0.96f, 0.98f, 1.0f);
            th.textSub   = Rgba(0.76f, 0.79f, 0.84f, 1.0f);
            th.fpsColor  = Rgba(0.98f, 0.99f, 1.00f, 1.0f);
            th.cpuColor  = Rgba(0.92f, 0.94f, 0.97f, 1.0f);
            th.gpuColor  = Rgba(0.92f, 0.94f, 0.97f, 1.0f);
            th.vramColor = Rgba(0.86f, 0.89f, 0.93f, 1.0f);
            th.ramColor  = Rgba(0.92f, 0.94f, 0.97f, 1.0f);
            th.graphLine = Rgba(0.88f, 0.92f, 0.98f, 0.92f);
            th.graphFill = Rgba(0.88f, 0.92f, 0.98f, 0.16f);
            break;

        case ColorTheme::RetroYellow:
            th.label     = Rgba(0.95f, 0.78f, 0.12f, 1.0f);
            th.textMain  = Rgba(1.00f, 0.92f, 0.08f, 1.0f);
            th.textSub   = Rgba(0.95f, 0.84f, 0.25f, 1.0f);
            th.fpsColor  = Rgba(1.00f, 0.91f, 0.00f, 1.0f); // Classic bright yellow
            th.cpuColor  = Rgba(1.00f, 0.91f, 0.00f, 1.0f);
            th.gpuColor  = Rgba(1.00f, 0.91f, 0.00f, 1.0f);
            th.vramColor = Rgba(1.00f, 0.88f, 0.15f, 1.0f);
            th.ramColor  = Rgba(1.00f, 0.91f, 0.00f, 1.0f);
            th.graphLine = Rgba(1.00f, 0.91f, 0.00f, 0.95f);
            th.graphFill = Rgba(1.00f, 0.91f, 0.00f, 0.20f);
            break;

        case ColorTheme::NeonGreen:
            th.label     = Rgba(0.25f, 0.80f, 0.35f, 1.0f);
            th.textMain  = Rgba(0.22f, 1.00f, 0.30f, 1.0f);
            th.textSub   = Rgba(0.45f, 0.92f, 0.52f, 1.0f);
            th.fpsColor  = Rgba(0.22f, 1.00f, 0.30f, 1.0f);
            th.cpuColor  = Rgba(0.22f, 1.00f, 0.30f, 1.0f);
            th.gpuColor  = Rgba(0.22f, 1.00f, 0.30f, 1.0f);
            th.vramColor = Rgba(0.32f, 0.95f, 0.42f, 1.0f);
            th.ramColor  = Rgba(0.22f, 1.00f, 0.30f, 1.0f);
            th.graphLine = Rgba(0.22f, 1.00f, 0.30f, 0.95f);
            th.graphFill = Rgba(0.22f, 1.00f, 0.30f, 0.20f);
            break;

        case ColorTheme::AmberHud:
            th.label     = Rgba(0.86f, 0.56f, 0.18f, 1.0f);
            th.textMain  = Rgba(1.00f, 0.68f, 0.16f, 1.0f);
            th.textSub   = Rgba(0.95f, 0.72f, 0.35f, 1.0f);
            th.fpsColor  = Rgba(1.00f, 0.68f, 0.16f, 1.0f);
            th.cpuColor  = Rgba(1.00f, 0.68f, 0.16f, 1.0f);
            th.gpuColor  = Rgba(1.00f, 0.68f, 0.16f, 1.0f);
            th.vramColor = Rgba(0.98f, 0.76f, 0.32f, 1.0f);
            th.ramColor  = Rgba(1.00f, 0.68f, 0.16f, 1.0f);
            th.graphLine = Rgba(1.00f, 0.68f, 0.16f, 0.95f);
            th.graphFill = Rgba(1.00f, 0.68f, 0.16f, 0.20f);
            break;
    }
    return th;
}

float OverlayWindow::MeasureTextWidth(const std::wstring& text, IDWriteTextFormat* fmt) {
    if (text.empty() || !m_dwriteFactory || !fmt) return 0.0f;
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(m_dwriteFactory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                                 fmt, 2000.0f, 200.0f, &layout)) || !layout) {
        return 0.0f;
    }
    if (m_tabularTypo) {
        DWRITE_TEXT_RANGE range = { 0, static_cast<UINT32>(text.size()) };
        layout->SetTypography(m_tabularTypo, range);
    }
    DWRITE_TEXT_METRICS tm = {};
    layout->GetMetrics(&tm);
    layout->Release();
    return std::ceil(tm.widthIncludingTrailingWhitespace);
}

void OverlayWindow::DrawShadowedText(const std::wstring& text, IDWriteTextFormat* fmt,
                                     float x, float y, float w, float h,
                                     D2D1_COLOR_F color, DWRITE_TEXT_ALIGNMENT align) {
    if (text.empty() || !m_dwriteFactory || !m_dcTarget || !m_brush || !fmt) return;

    IDWriteTextLayout* layout = nullptr;
    if (FAILED(m_dwriteFactory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                                 fmt, std::max(1.0f, w), std::max(1.0f, h), &layout)) || !layout) {
        return;
    }
    layout->SetTextAlignment(align);
    layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    if (m_tabularTypo) {
        DWRITE_TEXT_RANGE range = { 0, static_cast<UINT32>(text.size()) };
        layout->SetTypography(m_tabularTypo, range);
    }

    // Soft dark drop shadow so text stays razor-sharp even with 0% background opacity
    m_brush->SetColor(Rgba(0.0f, 0.0f, 0.0f, color.a * 0.85f));
    m_dcTarget->DrawTextLayout(D2D1::Point2F(x + 1.25f, y + 1.25f), layout, m_brush);

    m_brush->SetColor(color);
    m_dcTarget->DrawTextLayout(D2D1::Point2F(x, y), layout, m_brush);

    layout->Release();
}

void OverlayWindow::DrawFpsGraph(float x, float y, float w, float h,
                                 const std::vector<float>& history, const ThemeColors& th, float textAlpha) {
    if (!m_dcTarget || !m_brush || !m_d2dFactory || w < 8.0f || h < 8.0f) return;

    // Subtle dark graph well
    D2D1_ROUNDED_RECT well = D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), 3.0f, 3.0f);
    m_brush->SetColor(Rgba(0.0f, 0.0f, 0.0f, 0.35f * textAlpha));
    m_dcTarget->FillRoundedRectangle(well, m_brush);
    m_brush->SetColor(Rgba(1.0f, 1.0f, 1.0f, 0.10f * textAlpha));
    m_dcTarget->DrawRoundedRectangle(well, m_brush, 1.0f);

    if (history.size() < 2) return;

    float maxVal = 60.0f;
    for (float v : history) {
        if (v > maxVal) maxVal = v;
    }
    // Round ceiling nicely to 60/120/144/240/etc.
    maxVal = std::ceil(maxVal / 30.0f) * 30.0f;
    if (maxVal < 60.0f) maxVal = 60.0f;

    const float pad = 2.0f;
    const float gx = x + pad;
    const float gy = y + pad;
    const float gw = w - pad * 2.0f;
    const float gh = h - pad * 2.0f;

    ID2D1PathGeometry* fillGeo = nullptr;
    ID2D1PathGeometry* lineGeo = nullptr;
    m_d2dFactory->CreatePathGeometry(&fillGeo);
    m_d2dFactory->CreatePathGeometry(&lineGeo);
    if (!fillGeo || !lineGeo) {
        SafeRelease(fillGeo);
        SafeRelease(lineGeo);
        return;
    }

    ID2D1GeometrySink* fillSink = nullptr;
    ID2D1GeometrySink* lineSink = nullptr;
    fillGeo->Open(&fillSink);
    lineGeo->Open(&lineSink);

    const size_t n = history.size();
    auto pointAt = [&](size_t i) -> D2D1_POINT_2F {
        float t = static_cast<float>(i) / static_cast<float>(n - 1);
        float norm = std::clamp(history[i] / maxVal, 0.0f, 1.0f);
        return D2D1::Point2F(gx + t * gw, gy + gh * (1.0f - norm));
    };

    D2D1_POINT_2F p0 = pointAt(0);
    lineSink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
    fillSink->BeginFigure(D2D1::Point2F(gx, gy + gh), D2D1_FIGURE_BEGIN_FILLED);
    fillSink->AddLine(p0);

    for (size_t i = 1; i < n; ++i) {
        D2D1_POINT_2F pt = pointAt(i);
        lineSink->AddLine(pt);
        fillSink->AddLine(pt);
    }

    fillSink->AddLine(D2D1::Point2F(gx + gw, gy + gh));
    fillSink->EndFigure(D2D1_FIGURE_END_CLOSED);
    lineSink->EndFigure(D2D1_FIGURE_END_OPEN);

    fillSink->Close();
    lineSink->Close();
    SafeRelease(fillSink);
    SafeRelease(lineSink);

    m_brush->SetColor(ScaleAlpha(th.graphFill, textAlpha));
    m_dcTarget->FillGeometry(fillGeo, m_brush);

    m_brush->SetColor(ScaleAlpha(th.graphLine, textAlpha));
    m_dcTarget->DrawGeometry(lineGeo, m_brush, 1.5f);

    SafeRelease(fillGeo);
    SafeRelease(lineGeo);
}

void OverlayWindow::DrawCpuCoreBars(float x, float y, float w, float h,
                                    const std::vector<float>& cores, const ThemeColors& th, float textAlpha) {
    if (!m_dcTarget || !m_brush || cores.empty() || w < 8.0f || h < 8.0f) return;

    D2D1_ROUNDED_RECT well = D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), 3.0f, 3.0f);
    m_brush->SetColor(Rgba(0.0f, 0.0f, 0.0f, 0.35f * textAlpha));
    m_dcTarget->FillRoundedRectangle(well, m_brush);
    m_brush->SetColor(Rgba(1.0f, 1.0f, 1.0f, 0.10f * textAlpha));
    m_dcTarget->DrawRoundedRectangle(well, m_brush, 1.0f);

    const float pad = 2.0f;
    const float gx = x + pad;
    const float gy = y + pad;
    const float gw = w - pad * 2.0f;
    const float gh = h - pad * 2.0f;

    const size_t n = cores.size();
    const float gap = (n > 16) ? 1.0f : 1.5f;
    float barW = (gw - gap * static_cast<float>(n - 1)) / static_cast<float>(n);
    if (barW < 1.5f) barW = 1.5f;

    for (size_t i = 0; i < n; ++i) {
        float bx = gx + static_cast<float>(i) * (barW + gap);
        if (bx + barW > gx + gw + 0.5f) break;

        float pct = std::clamp(cores[i] / 100.0f, 0.0f, 1.0f);
        float bh = std::max(1.5f, gh * pct);

        D2D1_COLOR_F col = th.cpuColor;
        if (cores[i] >= 88.0f) {
            col = Rgba(1.00f, 0.32f, 0.32f, 1.0f); // Red hot bottleneck core
        } else if (cores[i] >= 65.0f) {
            col = Rgba(1.00f, 0.78f, 0.22f, 1.0f); // Warm high-load core
        }
        m_brush->SetColor(ScaleAlpha(col, textAlpha));
        m_dcTarget->FillRectangle(D2D1::RectF(bx, gy + gh - bh, bx + barW, gy + gh), m_brush);
    }
}

struct MonEnumCtx {
    std::vector<RECT> rects;
};

static BOOL CALLBACK EnumMonProc(HMONITOR, HDC, LPRECT rc, LPARAM lParam) {
    auto* ctx = reinterpret_cast<MonEnumCtx*>(lParam);
    ctx->rects.push_back(*rc);
    return TRUE;
}

RECT OverlayWindow::ResolveTargetMonitorRect(const Config& cfg, HMONITOR activeMon) const {
    RECT rc = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };

    if (cfg.monitorMode == 0 && activeMon) {
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(activeMon, &mi)) {
            return mi.rcMonitor;
        }
    } else if (cfg.monitorMode == 1) {
        HMONITOR prim = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(prim, &mi)) {
            return mi.rcMonitor;
        }
    } else if (cfg.monitorMode >= 2) {
        MonEnumCtx ctx;
        EnumDisplayMonitors(nullptr, nullptr, EnumMonProc, reinterpret_cast<LPARAM>(&ctx));
        int idx = cfg.monitorMode - 2;
        if (idx >= 0 && idx < static_cast<int>(ctx.rects.size())) {
            return ctx.rects[idx];
        }
    }
    return rc;
}

POINT OverlayWindow::ComputeWindowPosition(const Config& cfg, int winW, int winH, HMONITOR activeMon) const {
    if (cfg.position == ScreenPosition::CustomXY) {
        return POINT{ cfg.customAbsX, cfg.customAbsY };
    }

    RECT mr = ResolveTargetMonitorRect(cfg, activeMon);
    int x = mr.left + cfg.offsetX;
    int y = mr.top + cfg.offsetY;

    switch (cfg.position) {
        case ScreenPosition::TopLeft:
            x = mr.left + cfg.offsetX;
            y = mr.top + cfg.offsetY;
            break;
        case ScreenPosition::TopCenter:
            x = mr.left + (mr.right - mr.left - winW) / 2;
            y = mr.top + cfg.offsetY;
            break;
        case ScreenPosition::TopRight:
            x = mr.right - winW - cfg.offsetX;
            y = mr.top + cfg.offsetY;
            break;
        case ScreenPosition::BottomLeft:
            x = mr.left + cfg.offsetX;
            y = mr.bottom - winH - cfg.offsetY;
            break;
        case ScreenPosition::BottomCenter:
            x = mr.left + (mr.right - mr.left - winW) / 2;
            y = mr.bottom - winH - cfg.offsetY;
            break;
        case ScreenPosition::BottomRight:
            x = mr.right - winW - cfg.offsetX;
            y = mr.bottom - winH - cfg.offsetY;
            break;
        case ScreenPosition::CustomXY:
            break;
    }
    return POINT{ x, y };
}

void OverlayWindow::UpdateAndRender(const Config& cfg, const FpsSnapshot& fps, const SysSnapshot& sys) {
    if (!m_hwnd) return;

    bool shouldShow = cfg.overlayVisible;
    if (shouldShow && cfg.onlyShowInGames && !cfg.dragMode) {
        shouldShow = fps.hasActiveApp;
    }

    if (!shouldShow) {
        Hide();
        return;
    }

    if (!EnsureD2D()) return;
    EnsureTextFormats(cfg.fontSizePt);

    const float scale = static_cast<float>(cfg.fontSizePt) / 16.0f;
    const float padX = std::round(12.0f * scale);
    const float padY = std::round(7.0f * scale);
    const float textAlpha = std::clamp(cfg.textOpacity / 100.0f, 0.3f, 1.0f);
    const ThemeColors th = GetTheme(cfg);

    // Format strings
    wchar_t buf[128];

    std::wstring strFpsVal;
    if (fps.etwAccessDenied) {
        strFpsVal = L"ADMIN";
    } else if (fps.hasActiveApp && fps.fps > 0.05) {
        swprintf_s(buf, L"%.0f", std::round(fps.fps));
        strFpsVal = buf;
    } else {
        strFpsVal = L"--";
    }

    std::wstring strFpsSub;
    if (cfg.showFpsMinMax) {
        if (fps.hasActiveApp && fps.fpsMax > 0.05) {
            swprintf_s(buf, L"\u2193%.0f \u2191%.0f", std::round(fps.fpsMin), std::round(fps.fpsMax));
        } else {
            swprintf_s(buf, L"\u2193-- \u2191--");
        }
        strFpsSub += buf;
    }
    if (cfg.showFps1PctLow) {
        if (!strFpsSub.empty()) strFpsSub += L"  ";
        if (fps.hasActiveApp && fps.fps1PctLow > 0.05) {
            swprintf_s(buf, L"1%% %.0f", std::round(fps.fps1PctLow));
        } else {
            swprintf_s(buf, L"1%% --");
        }
        strFpsSub += buf;
    }
    if (cfg.showFrametime) {
        if (!strFpsSub.empty()) strFpsSub += L"  ";
        if (fps.hasActiveApp && fps.frametimeMs > 0.01) {
            swprintf_s(buf, L"%.1fms", fps.frametimeMs);
        } else {
            swprintf_s(buf, L"--ms");
        }
        strFpsSub += buf;
    }

    std::wstring strCpuVal;
    swprintf_s(buf, L"%.0f%%", std::round(sys.cpuTotalPct));
    strCpuVal = buf;
    std::wstring strCpuTemp;
    if (cfg.showCpuTemp) {
        if (sys.cpuTempAvailable) {
            swprintf_s(buf, L"%d\u00B0C", sys.cpuTempC);
            strCpuTemp = buf;
        } else {
            strCpuTemp = L"--\u00B0C";
        }
    }
    std::wstring strCpuClock;
    if (cfg.showCpuClock && sys.cpuClockGhz > 0.1f) {
        swprintf_s(buf, L"%.2fGHz", sys.cpuClockGhz);
        strCpuClock = buf;
    }

    std::wstring strGpuVal;
    if (sys.gpuAvailable) {
        swprintf_s(buf, L"%.0f%%", std::round(sys.gpuUtilPct));
        strGpuVal = buf;
    } else {
        strGpuVal = L"--";
    }
    std::wstring strGpuTemp;
    if (cfg.showGpuTemp && sys.gpuTempAvailable) {
        swprintf_s(buf, L"%d\u00B0C", sys.gpuTempC);
        strGpuTemp = buf;
    }
    std::wstring strGpuClock;
    if (cfg.showGpuClock && sys.gpuClockAvailable) {
        swprintf_s(buf, L"%dMHz", sys.gpuClockMhz);
        strGpuClock = buf;
    }
    std::wstring strVramVal;
    if (sys.gpuAvailable && sys.vramTotalGB > 0.05) {
        swprintf_s(buf, L"%.1f/%.0fG", sys.vramUsedGB, sys.vramTotalGB);
        strVramVal = buf;
    } else {
        strVramVal = L"--";
    }

    std::wstring strRamVal;
    swprintf_s(buf, L"%.1f/%.0fG", sys.ramUsedGB, sys.ramTotalGB);
    strRamVal = buf;
    std::wstring strRamPct;
    swprintf_s(buf, L"%.0f%%", std::round(sys.ramPct));
    strRamPct = buf;

    bool hasFpsSection = cfg.showFps || cfg.showFpsMinMax || cfg.showFps1PctLow || cfg.showFrametime || cfg.showFpsGraph;
    bool hasCpuSection = cfg.showCpuPct || cfg.showCpuPerCore || cfg.showCpuClock || cfg.showCpuTemp;
    bool hasGpuSection = cfg.showGpuPct || cfg.showGpuTemp || cfg.showGpuClock || cfg.showGpuVram;
    bool hasRamSection = cfg.showRam;
    bool hasAppSection = cfg.showAppName && !fps.activeAppName.empty();

    // Ensure at least FPS shows if user unchecked everything
    if (!hasFpsSection && !hasCpuSection && !hasGpuSection && !hasRamSection) {
        hasFpsSection = true;
    }

    int winW = 200;
    int winH = 40;
    const float dragBannerH = cfg.dragMode ? std::round(16.0f * scale) : 0.0f;

    if (cfg.layout == OverlayLayout::HorizontalBar) {
        // Compute tight horizontal layout
        const float itemGap = std::round(6.0f * scale);
        const float divGap = std::round(10.0f * scale);
        const float rowH = std::round(28.0f * scale);
        const float graphW = std::round(68.0f * scale);
        const float graphH = std::round(20.0f * scale);
        const float coreW = std::round(std::clamp(static_cast<float>(sys.cpuCorePct.size()) * 3.2f, 36.0f, 84.0f) * scale);

        float curX = padX;
        int sections = 0;
        auto addSectionGap = [&]() {
            if (sections > 0) curX += divGap * 2.0f + 1.0f;
            ++sections;
        };

        if (hasAppSection) {
            addSectionGap();
            curX += MeasureTextWidth(fps.activeAppName, m_fmtLbl);
        }
        if (hasFpsSection) {
            addSectionGap();
            if (cfg.showFps || (!cfg.showFpsMinMax && !cfg.showFps1PctLow && !cfg.showFrametime && !cfg.showFpsGraph)) {
                curX += std::max(MeasureTextWidth(L"999", m_fmtBig), MeasureTextWidth(strFpsVal, m_fmtBig));
                curX += std::round(4.0f * scale) + MeasureTextWidth(L"FPS", m_fmtLbl);
            }
            if (!strFpsSub.empty()) {
                curX += itemGap + MeasureTextWidth(strFpsSub, m_fmtTiny);
            }
            if (cfg.showFpsGraph) {
                curX += itemGap + graphW;
            }
        }
        if (hasCpuSection) {
            addSectionGap();
            curX += MeasureTextWidth(L"CPU", m_fmtLbl);
            if (cfg.showCpuPct) {
                curX += std::round(5.0f * scale) + std::max(MeasureTextWidth(L"99%", m_fmtVal), MeasureTextWidth(strCpuVal, m_fmtVal));
            }
            if (!strCpuTemp.empty()) {
                curX += itemGap + MeasureTextWidth(strCpuTemp, m_fmtVal);
            }
            if (!strCpuClock.empty()) {
                curX += itemGap + MeasureTextWidth(strCpuClock, m_fmtTiny);
            }
            if (cfg.showCpuPerCore && !sys.cpuCorePct.empty()) {
                curX += itemGap + coreW;
            }
        }
        if (hasGpuSection) {
            addSectionGap();
            if (cfg.showGpuPct || cfg.showGpuTemp || cfg.showGpuClock) {
                curX += MeasureTextWidth(L"GPU", m_fmtLbl);
                if (cfg.showGpuPct) {
                    curX += std::round(5.0f * scale) + std::max(MeasureTextWidth(L"99%", m_fmtVal), MeasureTextWidth(strGpuVal, m_fmtVal));
                }
                if (!strGpuTemp.empty()) {
                    curX += itemGap + MeasureTextWidth(strGpuTemp, m_fmtVal);
                }
                if (!strGpuClock.empty()) {
                    curX += itemGap + MeasureTextWidth(strGpuClock, m_fmtTiny);
                }
            }
            if (cfg.showGpuVram) {
                if (cfg.showGpuPct || cfg.showGpuTemp || cfg.showGpuClock) curX += itemGap * 1.4f;
                curX += MeasureTextWidth(L"VRAM", m_fmtLbl) + std::round(5.0f * scale) + MeasureTextWidth(strVramVal, m_fmtVal);
            }
        }
        if (hasRamSection) {
            addSectionGap();
            curX += MeasureTextWidth(L"RAM", m_fmtLbl) + std::round(5.0f * scale) + MeasureTextWidth(strRamVal, m_fmtVal);
            curX += std::round(4.0f * scale) + MeasureTextWidth(strRamPct, m_fmtTiny);
        }

        winW = static_cast<int>(std::ceil(curX + padX));
        winH = static_cast<int>(std::ceil(rowH + padY * 2.0f + dragBannerH));

        if (!EnsureSurface(winW, winH)) return;

        RECT rcSurface = { 0, 0, winW, winH };
        m_dcTarget->BindDC(m_memDc, &rcSurface);
        m_dcTarget->BeginDraw();
        m_dcTarget->Clear(D2D1::ColorF(0, 0, 0, 0));

        // Background pill
        if (cfg.bgOpacity > 0) {
            D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(
                D2D1::RectF(0.5f, 0.5f, winW - 0.5f, winH - 0.5f),
                8.0f * scale, 8.0f * scale);
            m_brush->SetColor(th.bg);
            m_dcTarget->FillRoundedRectangle(pill, m_brush);
            m_brush->SetColor(th.border);
            m_dcTarget->DrawRoundedRectangle(pill, m_brush, 1.0f);
        }

        float topY = padY;
        if (cfg.dragMode) {
            DrawShadowedText(L"DRAG TO MOVE (LOCK IN SETTINGS OR TRAY)", m_fmtTiny,
                             padX, 2.0f, winW - padX * 2.0f, dragBannerH,
                             Rgba(0.35f, 0.88f, 1.0f, 0.95f), DWRITE_TEXT_ALIGNMENT_CENTER);
            topY += dragBannerH;
        }

        // Render sections left-to-right
        curX = padX;
        sections = 0;
        auto drawDividerIfNeeded = [&]() {
            if (sections > 0) {
                curX += divGap;
                m_brush->SetColor(ScaleAlpha(th.divider, textAlpha));
                m_dcTarget->DrawLine(
                    D2D1::Point2F(curX + 0.5f, topY + 4.0f * scale),
                    D2D1::Point2F(curX + 0.5f, topY + rowH - 4.0f * scale),
                    m_brush, 1.0f);
                curX += divGap + 1.0f;
            }
            ++sections;
        };

        if (hasAppSection) {
            drawDividerIfNeeded();
            float w = MeasureTextWidth(fps.activeAppName, m_fmtLbl);
            DrawShadowedText(fps.activeAppName, m_fmtLbl, curX, topY, w + 4.0f, rowH, ScaleAlpha(th.textSub, textAlpha));
            curX += w;
        }

        if (hasFpsSection) {
            drawDividerIfNeeded();
            if (cfg.showFps || (!cfg.showFpsMinMax && !cfg.showFps1PctLow && !cfg.showFrametime && !cfg.showFpsGraph)) {
                float vw = std::max(MeasureTextWidth(L"999", m_fmtBig), MeasureTextWidth(strFpsVal, m_fmtBig));
                DrawShadowedText(strFpsVal, m_fmtBig, curX, topY, vw + 2.0f, rowH,
                                 ScaleAlpha(th.fpsColor, textAlpha), DWRITE_TEXT_ALIGNMENT_TRAILING);
                curX += vw + std::round(4.0f * scale);
                float lw = MeasureTextWidth(L"FPS", m_fmtLbl);
                DrawShadowedText(L"FPS", m_fmtLbl, curX, topY + 1.0f * scale, lw + 2.0f, rowH,
                                 ScaleAlpha(th.label, textAlpha));
                curX += lw;
            }
            if (!strFpsSub.empty()) {
                curX += itemGap;
                float sw = MeasureTextWidth(strFpsSub, m_fmtTiny);
                DrawShadowedText(strFpsSub, m_fmtTiny, curX, topY + 1.0f * scale, sw + 4.0f, rowH,
                                 ScaleAlpha(th.textSub, textAlpha));
                curX += sw;
            }
            if (cfg.showFpsGraph) {
                curX += itemGap;
                DrawFpsGraph(curX, topY + (rowH - graphH) * 0.5f, graphW, graphH, fps.fpsHistory, th, textAlpha);
                curX += graphW;
            }
        }

        if (hasCpuSection) {
            drawDividerIfNeeded();
            float lw = MeasureTextWidth(L"CPU", m_fmtLbl);
            DrawShadowedText(L"CPU", m_fmtLbl, curX, topY + 1.0f * scale, lw + 2.0f, rowH, ScaleAlpha(th.label, textAlpha));
            curX += lw;
            if (cfg.showCpuPct) {
                curX += std::round(5.0f * scale);
                float vw = std::max(MeasureTextWidth(L"99%", m_fmtVal), MeasureTextWidth(strCpuVal, m_fmtVal));
                DrawShadowedText(strCpuVal, m_fmtVal, curX, topY, vw + 2.0f, rowH,
                                 ScaleAlpha(th.cpuColor, textAlpha), DWRITE_TEXT_ALIGNMENT_TRAILING);
                curX += vw;
            }
            if (!strCpuTemp.empty()) {
                curX += itemGap;
                float tw = MeasureTextWidth(strCpuTemp, m_fmtVal);
                D2D1_COLOR_F tCol = (sys.cpuTempAvailable && sys.cpuTempC >= 90) ? Rgba(1.0f, 0.35f, 0.35f) : th.textMain;
                DrawShadowedText(strCpuTemp, m_fmtVal, curX, topY, tw + 2.0f, rowH, ScaleAlpha(tCol, textAlpha));
                curX += tw;
            }
            if (!strCpuClock.empty()) {
                curX += itemGap;
                float cw = MeasureTextWidth(strCpuClock, m_fmtTiny);
                DrawShadowedText(strCpuClock, m_fmtTiny, curX, topY + 1.0f * scale, cw + 4.0f, rowH,
                                 ScaleAlpha(th.textSub, textAlpha));
                curX += cw;
            }
            if (cfg.showCpuPerCore && !sys.cpuCorePct.empty()) {
                curX += itemGap;
                DrawCpuCoreBars(curX, topY + (rowH - graphH) * 0.5f, coreW, graphH, sys.cpuCorePct, th, textAlpha);
                curX += coreW;
            }
        }

        if (hasGpuSection) {
            drawDividerIfNeeded();
            if (cfg.showGpuPct || cfg.showGpuTemp || cfg.showGpuClock) {
                float lw = MeasureTextWidth(L"GPU", m_fmtLbl);
                DrawShadowedText(L"GPU", m_fmtLbl, curX, topY + 1.0f * scale, lw + 2.0f, rowH, ScaleAlpha(th.label, textAlpha));
                curX += lw;
                if (cfg.showGpuPct) {
                    curX += std::round(5.0f * scale);
                    float vw = std::max(MeasureTextWidth(L"99%", m_fmtVal), MeasureTextWidth(strGpuVal, m_fmtVal));
                    DrawShadowedText(strGpuVal, m_fmtVal, curX, topY, vw + 2.0f, rowH,
                                     ScaleAlpha(th.gpuColor, textAlpha), DWRITE_TEXT_ALIGNMENT_TRAILING);
                    curX += vw;
                }
                if (!strGpuTemp.empty()) {
                    curX += itemGap;
                    float tw = MeasureTextWidth(strGpuTemp, m_fmtVal);
                    D2D1_COLOR_F tCol = (sys.gpuTempC >= 85) ? Rgba(1.0f, 0.35f, 0.35f) : th.textMain;
                    DrawShadowedText(strGpuTemp, m_fmtVal, curX, topY, tw + 2.0f, rowH, ScaleAlpha(tCol, textAlpha));
                    curX += tw;
                }
                if (!strGpuClock.empty()) {
                    curX += itemGap;
                    float cw = MeasureTextWidth(strGpuClock, m_fmtTiny);
                    DrawShadowedText(strGpuClock, m_fmtTiny, curX, topY + 1.0f * scale, cw + 4.0f, rowH,
                                     ScaleAlpha(th.textSub, textAlpha));
                    curX += cw;
                }
            }
            if (cfg.showGpuVram) {
                if (cfg.showGpuPct || cfg.showGpuTemp || cfg.showGpuClock) curX += itemGap * 1.4f;
                float lw = MeasureTextWidth(L"VRAM", m_fmtLbl);
                DrawShadowedText(L"VRAM", m_fmtLbl, curX, topY + 1.0f * scale, lw + 2.0f, rowH, ScaleAlpha(th.label, textAlpha));
                curX += lw + std::round(5.0f * scale);
                float vw = MeasureTextWidth(strVramVal, m_fmtVal);
                DrawShadowedText(strVramVal, m_fmtVal, curX, topY, vw + 4.0f, rowH, ScaleAlpha(th.vramColor, textAlpha));
                curX += vw;
            }
        }

        if (hasRamSection) {
            drawDividerIfNeeded();
            float lw = MeasureTextWidth(L"RAM", m_fmtLbl);
            DrawShadowedText(L"RAM", m_fmtLbl, curX, topY + 1.0f * scale, lw + 2.0f, rowH, ScaleAlpha(th.label, textAlpha));
            curX += lw + std::round(5.0f * scale);
            float vw = MeasureTextWidth(strRamVal, m_fmtVal);
            DrawShadowedText(strRamVal, m_fmtVal, curX, topY, vw + 2.0f, rowH, ScaleAlpha(th.ramColor, textAlpha));
            curX += vw + std::round(4.0f * scale);
            float pw = MeasureTextWidth(strRamPct, m_fmtTiny);
            DrawShadowedText(strRamPct, m_fmtTiny, curX, topY + 1.0f * scale, pw + 4.0f, rowH, ScaleAlpha(th.textSub, textAlpha));
        }

        if (cfg.dragMode) {
            D2D1_ROUNDED_RECT border = D2D1::RoundedRect(
                D2D1::RectF(1.5f, 1.5f, winW - 1.5f, winH - 1.5f),
                8.0f * scale, 8.0f * scale);
            m_brush->SetColor(Rgba(0.25f, 0.85f, 1.0f, 0.95f));
            m_dcTarget->DrawRoundedRectangle(border, m_brush, 2.0f);
        }

        m_dcTarget->EndDraw();
    } else {
        // Vertical Panel Layout (Classic Stacked HUD)
        struct Row {
            std::wstring label;
            std::wstring value;
            D2D1_COLOR_F valColor;
            bool isBig = false;
            int graphType = 0; // 0=text, 1=fpsGraph, 2=cpuCores
        };
        std::vector<Row> rows;

        if (hasAppSection) {
            rows.push_back({ L"APP", fps.activeAppName, th.textSub, false, 0 });
        }
        if (cfg.showFps || (!hasCpuSection && !hasGpuSection && !hasRamSection && !cfg.showFpsMinMax && !cfg.showFps1PctLow && !cfg.showFrametime && !cfg.showFpsGraph)) {
            rows.push_back({ L"FPS", strFpsVal, th.fpsColor, true, 0 });
        }
        if (!strFpsSub.empty()) {
            rows.push_back({ L"", strFpsSub, th.textSub, false, 0 });
        }
        if (cfg.showFpsGraph) {
            rows.push_back({ L"", L"", th.graphLine, false, 1 });
        }
        if (cfg.showCpuPct || cfg.showCpuTemp || cfg.showCpuClock) {
            std::wstring val = cfg.showCpuPct ? strCpuVal : L"";
            if (!strCpuTemp.empty()) {
                if (!val.empty()) val += L"  ";
                val += strCpuTemp;
            }
            if (!strCpuClock.empty()) {
                if (!val.empty()) val += L"  ";
                val += strCpuClock;
            }
            rows.push_back({ L"CPU", val, th.cpuColor, false, 0 });
        }
        if (cfg.showCpuPerCore && !sys.cpuCorePct.empty()) {
            rows.push_back({ L"", L"", th.cpuColor, false, 2 });
        }
        if (cfg.showGpuPct || cfg.showGpuTemp || cfg.showGpuClock) {
            std::wstring val;
            if (cfg.showGpuPct) val += strGpuVal;
            if (!strGpuTemp.empty()) {
                if (!val.empty()) val += L"  ";
                val += strGpuTemp;
            }
            if (!strGpuClock.empty()) {
                if (!val.empty()) val += L"  ";
                val += strGpuClock;
            }
            rows.push_back({ L"GPU", val, th.gpuColor, false, 0 });
        }
        if (cfg.showGpuVram) {
            rows.push_back({ L"VRAM", strVramVal, th.vramColor, false, 0 });
        }
        if (cfg.showRam) {
            rows.push_back({ L"RAM", strRamVal + L" (" + strRamPct + L")", th.ramColor, false, 0 });
        }

        const float rowH = std::round(24.0f * scale);
        const float bigRowH = std::round(30.0f * scale);
        const float graphRowH = std::round(32.0f * scale);
        const float rowGap = std::round(3.0f * scale);
        const float colGap = std::round(14.0f * scale);

        float maxLblW = 0.0f;
        float maxValW = 0.0f;
        float totalH = padY * 2.0f + dragBannerH;

        for (size_t i = 0; i < rows.size(); ++i) {
            const auto& r = rows[i];
            if (r.graphType != 0) {
                totalH += graphRowH;
                maxValW = std::max(maxValW, std::round(130.0f * scale));
            } else {
                totalH += r.isBig ? bigRowH : rowH;
                if (!r.label.empty()) {
                    maxLblW = std::max(maxLblW, MeasureTextWidth(r.label, m_fmtLbl));
                }
                IDWriteTextFormat* vf = r.isBig ? m_fmtBig : (r.label.empty() ? m_fmtTiny : m_fmtVal);
                maxValW = std::max(maxValW, MeasureTextWidth(r.value, vf));
            }
            if (i + 1 < rows.size()) totalH += rowGap;
        }

        float contentW = std::max(maxLblW + (maxLblW > 0 ? colGap : 0.0f) + maxValW,
                                  cfg.dragMode ? std::round(140.0f * scale) : std::round(90.0f * scale));
        winW = static_cast<int>(std::ceil(contentW + padX * 2.0f));
        winH = static_cast<int>(std::ceil(totalH));

        if (!EnsureSurface(winW, winH)) return;

        RECT rcSurface = { 0, 0, winW, winH };
        m_dcTarget->BindDC(m_memDc, &rcSurface);
        m_dcTarget->BeginDraw();
        m_dcTarget->Clear(D2D1::ColorF(0, 0, 0, 0));

        if (cfg.bgOpacity > 0) {
            D2D1_ROUNDED_RECT panel = D2D1::RoundedRect(
                D2D1::RectF(0.5f, 0.5f, winW - 0.5f, winH - 0.5f),
                8.0f * scale, 8.0f * scale);
            m_brush->SetColor(th.bg);
            m_dcTarget->FillRoundedRectangle(panel, m_brush);
            m_brush->SetColor(th.border);
            m_dcTarget->DrawRoundedRectangle(panel, m_brush, 1.0f);
        }

        float curY = padY;
        if (cfg.dragMode) {
            DrawShadowedText(L"DRAG TO MOVE", m_fmtTiny,
                             padX, 2.0f, contentW, dragBannerH,
                             Rgba(0.35f, 0.88f, 1.0f, 0.95f), DWRITE_TEXT_ALIGNMENT_CENTER);
            curY += dragBannerH;
        }

        for (size_t i = 0; i < rows.size(); ++i) {
            const auto& r = rows[i];
            if (r.graphType == 1) {
                DrawFpsGraph(padX, curY + 2.0f, contentW, graphRowH - 4.0f, fps.fpsHistory, th, textAlpha);
                curY += graphRowH + rowGap;
            } else if (r.graphType == 2) {
                DrawCpuCoreBars(padX, curY + 2.0f, contentW, graphRowH - 4.0f, sys.cpuCorePct, th, textAlpha);
                curY += graphRowH + rowGap;
            } else {
                float h = r.isBig ? bigRowH : rowH;
                if (!r.label.empty()) {
                    DrawShadowedText(r.label, m_fmtLbl, padX, curY, maxLblW + 4.0f, h,
                                     ScaleAlpha(th.label, textAlpha), DWRITE_TEXT_ALIGNMENT_LEADING);
                    IDWriteTextFormat* vf = r.isBig ? m_fmtBig : m_fmtVal;
                    DrawShadowedText(r.value, vf, padX + maxLblW + colGap, curY,
                                     contentW - maxLblW - colGap, h,
                                     ScaleAlpha(r.valColor, textAlpha), DWRITE_TEXT_ALIGNMENT_TRAILING);
                } else {
                    DrawShadowedText(r.value, m_fmtTiny, padX, curY, contentW, h,
                                     ScaleAlpha(r.valColor, textAlpha), DWRITE_TEXT_ALIGNMENT_TRAILING);
                }
                curY += h + rowGap;
            }
        }

        if (cfg.dragMode) {
            D2D1_ROUNDED_RECT border = D2D1::RoundedRect(
                D2D1::RectF(1.5f, 1.5f, winW - 1.5f, winH - 1.5f),
                8.0f * scale, 8.0f * scale);
            m_brush->SetColor(Rgba(0.25f, 0.85f, 1.0f, 0.95f));
            m_dcTarget->DrawRoundedRectangle(border, m_brush, 2.0f);
        }

        m_dcTarget->EndDraw();
    }

    // Position and present via UpdateLayeredWindow (per-pixel alpha, zero flicker, G-Sync safe)
    POINT pos = ComputeWindowPosition(cfg, winW, winH, fps.activeMonitor);
    POINT ptSrc = { 0, 0 };
    SIZE sz = { winW, winH };
    BLENDFUNCTION bf = {};
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;

    HDC screenDc = GetDC(nullptr);
    UpdateLayeredWindow(m_hwnd, screenDc, &pos, &sz, m_memDc, &ptSrc, 0, &bf, ULW_ALPHA);
    ReleaseDC(nullptr, screenDc);

    if (!m_visible) {
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        m_visible = true;
    }

    SetWindowPos(m_hwnd, HWND_TOPMOST, pos.x, pos.y, winW, winH,
                 SWP_NOACTIVATE | SWP_NOSENDCHANGING);
}

void OverlayWindow::ApplyDragMode(bool dragEnabled) {
    m_dragMode = dragEnabled;
    if (!m_hwnd) return;

    LONG_PTR ex = GetWindowLongPtrW(m_hwnd, GWL_EXSTYLE);
    if (dragEnabled) {
        ex &= ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
    } else {
        ex |= static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
    }
    SetWindowLongPtrW(m_hwnd, GWL_EXSTYLE, ex);
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void OverlayWindow::RaiseTopmost() {
    if (m_hwnd && m_visible) {
        SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void OverlayWindow::Hide() {
    if (m_hwnd && m_visible) {
        ShowWindow(m_hwnd, SW_HIDE);
        m_visible = false;
    }
}

LRESULT CALLBACK OverlayWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    OverlayWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<OverlayWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<OverlayWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->WndProc(hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT OverlayWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_NCHITTEST:
            if (m_dragMode) {
                return HTCAPTION;
            }
            return HTTRANSPARENT;

        case WM_EXITSIZEMOVE:
            if (m_dragMode && m_notifyHwnd) {
                RECT rc = {};
                if (GetWindowRect(hwnd, &rc)) {
                    PostMessageW(m_notifyHwnd, WM_OVERLAY_DRAGGED,
                                 static_cast<WPARAM>(rc.left), static_cast<LPARAM>(rc.top));
                }
            }
            return 0;

        case WM_DISPLAYCHANGE:
            RaiseTopmost();
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
