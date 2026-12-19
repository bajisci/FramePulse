#pragma once

#include <windows.h>
#include <string>

enum class DetailPreset : int {
    FpsOnly = 0,          // Minimal single FPS value
    FpsDetails = 1,       // FPS + Min/Max + 1% Low + Frametime + FPS Graph
    FpsCpuGpu = 2,        // FPS + CPU % + GPU % + GPU Temp
    FullDetails = 3,      // Full details: FPS + Graph + CPU/Cores + GPU/VRAM/Temp + RAM
    Custom = 4
};

enum class OverlayLayout : int {
    HorizontalBar = 0,    // Compact horizontal bar
    VerticalPanel = 1     // Stacked vertical panel
};

enum class ColorTheme : int {
    Vivid = 0,            // Green FPS, Cyan CPU, Amber GPU, Violet RAM
    CleanWhite = 1,       // Clean monochrome white/silver
    RetroYellow = 2,      // Classic bright yellow HUD
    NeonGreen = 3,        // High-contrast green
    AmberHud = 4          // Warm tactical amber
};

enum class ScreenPosition : int {
    TopLeft = 0,
    TopCenter = 1,
    TopRight = 2,
    BottomLeft = 3,
    BottomCenter = 4,
    BottomRight = 5,
    CustomXY = 6
};

struct Config {
    // Visibility & behavior
    bool overlayVisible = true;
    bool onlyShowInGames = false;
    bool dragMode = false;

    // Presets & style
    DetailPreset preset = DetailPreset::FullDetails;
    OverlayLayout layout = OverlayLayout::HorizontalBar;
    ColorTheme theme = ColorTheme::Vivid;

    // Position & sizing
    ScreenPosition position = ScreenPosition::TopLeft;
    int monitorMode = 0;       // 0 = Follow Active Window/Game, 1 = Primary, 2+ = Monitor index
    int offsetX = 16;          // Margin from corner (or absolute X when CustomXY)
    int offsetY = 16;          // Margin from corner (or absolute Y when CustomXY)
    int customAbsX = 40;       // Virtual-screen X when CustomXY / dragged
    int customAbsY = 40;       // Virtual-screen Y when CustomXY / dragged

    int fontSizePt = 16;       // 10..48 pt (text size!)
    int bgOpacity = 72;        // 0..100 %
    int textOpacity = 95;      // 30..100 %
    int refreshRateHz = 4;     // 1, 2, 4, or 10 Hz

    // Metric toggles
    bool showFps = true;
    bool showFpsMinMax = true;
    bool showFps1PctLow = false;
    bool showFrametime = false;
    bool showFpsGraph = true;

    bool showCpuPct = true;
    bool showCpuPerCore = true;
    bool showCpuClock = false;
    bool showCpuTemp = true;

    bool showGpuPct = true;
    bool showGpuVram = true;
    bool showGpuTemp = true;
    bool showGpuClock = false;

    bool showRam = true;
    bool showAppName = false;

    // Hotkeys (virtual key codes)
    UINT hotkeyToggle = VK_F12;
    UINT hotkeyCyclePos = VK_F11;
    UINT hotkeyCyclePreset = VK_F10;

    void ApplyPreset(DetailPreset p);
    DetailPreset DetectMatchingPreset() const;
};

std::wstring GetConfigFilePath();
bool LoadConfig(Config& cfg);
bool SaveConfig(const Config& cfg);
bool IsRunAtStartupEnabled();
bool SetRunAtStartup(bool enable);
