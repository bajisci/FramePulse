#include "config.h"

#include <shlobj.h>
#include <algorithm>
#include <cstdio>

void Config::ApplyPreset(DetailPreset p) {
    preset = p;
    switch (p) {
        case DetailPreset::FpsOnly:
            showFps = true;
            showFpsMinMax = false;
            showFps1PctLow = false;
            showFrametime = false;
            showFpsGraph = false;
            showCpuPct = false;
            showCpuPerCore = false;
            showCpuClock = false;
            showCpuTemp = false;
            showGpuPct = false;
            showGpuVram = false;
            showGpuTemp = false;
            showGpuClock = false;
            showRam = false;
            break;

        case DetailPreset::FpsDetails:
            showFps = true;
            showFpsMinMax = true;
            showFps1PctLow = true;
            showFrametime = true;
            showFpsGraph = true;
            showCpuPct = false;
            showCpuPerCore = false;
            showCpuClock = false;
            showCpuTemp = false;
            showGpuPct = false;
            showGpuVram = false;
            showGpuTemp = false;
            showGpuClock = false;
            showRam = false;
            break;

        case DetailPreset::FpsCpuGpu:
            showFps = true;
            showFpsMinMax = true;
            showFps1PctLow = false;
            showFrametime = false;
            showFpsGraph = false;
            showCpuPct = true;
            showCpuPerCore = false;
            showCpuClock = false;
            showCpuTemp = true;
            showGpuPct = true;
            showGpuVram = true;
            showGpuTemp = true;
            showGpuClock = false;
            showRam = false;
            break;

        case DetailPreset::FullDetails:
            showFps = true;
            showFpsMinMax = true;
            showFps1PctLow = false;
            showFrametime = false;
            showFpsGraph = true;
            showCpuPct = true;
            showCpuPerCore = true;
            showCpuClock = false;
            showCpuTemp = true;
            showGpuPct = true;
            showGpuVram = true;
            showGpuTemp = true;
            showGpuClock = false;
            showRam = true;
            break;

        case DetailPreset::Custom:
        default:
            break;
    }
}

DetailPreset Config::DetectMatchingPreset() const {
    for (int i = 0; i < 4; ++i) {
        Config test = *this;
        test.ApplyPreset(static_cast<DetailPreset>(i));
        if (test.showFps == showFps &&
            test.showFpsMinMax == showFpsMinMax &&
            test.showFps1PctLow == showFps1PctLow &&
            test.showFrametime == showFrametime &&
            test.showFpsGraph == showFpsGraph &&
            test.showCpuPct == showCpuPct &&
            test.showCpuPerCore == showCpuPerCore &&
            test.showCpuClock == showCpuClock &&
            test.showCpuTemp == showCpuTemp &&
            test.showGpuPct == showGpuPct &&
            test.showGpuVram == showGpuVram &&
            test.showGpuTemp == showGpuTemp &&
            test.showGpuClock == showGpuClock &&
            test.showRam == showRam) {
            return static_cast<DetailPreset>(i);
        }
    }
    return DetailPreset::Custom;
}

std::wstring GetConfigFilePath() {
    // Store in %APPDATA%\FramePulse\config.ini (works cleanly from any install location)
    PWSTR appData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)) && appData) {
        std::wstring dir = std::wstring(appData) + L"\\FramePulse";
        CoTaskMemFree(appData);
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\config.ini";
    }
    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring path(exePath);
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        path = path.substr(0, slash + 1);
    }
    return path + L"framepulse.ini";
}

static int ReadIniInt(const wchar_t* sec, const wchar_t* key, int defVal, const std::wstring& path) {
    return static_cast<int>(GetPrivateProfileIntW(sec, key, defVal, path.c_str()));
}

static void WriteIniInt(const wchar_t* sec, const wchar_t* key, int val, const std::wstring& path) {
    wchar_t buf[32];
    swprintf_s(buf, L"%d", val);
    WritePrivateProfileStringW(sec, key, buf, path.c_str());
}

bool LoadConfig(Config& cfg) {
    std::wstring path = GetConfigFilePath();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }

    cfg.overlayVisible = ReadIniInt(L"General", L"OverlayVisible", 1, path) != 0;
    cfg.onlyShowInGames = ReadIniInt(L"General", L"OnlyShowInGames", 0, path) != 0;
    cfg.dragMode = false; // Always start click-through

    cfg.preset = static_cast<DetailPreset>(std::clamp(ReadIniInt(L"Style", L"Preset", 3, path), 0, 4));
    cfg.layout = static_cast<OverlayLayout>(std::clamp(ReadIniInt(L"Style", L"Layout", 0, path), 0, 1));
    cfg.theme = static_cast<ColorTheme>(std::clamp(ReadIniInt(L"Style", L"Theme", 0, path), 0, 4));

    cfg.position = static_cast<ScreenPosition>(std::clamp(ReadIniInt(L"Position", L"Corner", 0, path), 0, 6));
    cfg.monitorMode = std::max(0, ReadIniInt(L"Position", L"MonitorMode", 0, path));
    cfg.offsetX = std::clamp(ReadIniInt(L"Position", L"OffsetX", 16, path), 0, 2000);
    cfg.offsetY = std::clamp(ReadIniInt(L"Position", L"OffsetY", 16, path), 0, 2000);
    cfg.customAbsX = ReadIniInt(L"Position", L"CustomAbsX", 40, path);
    cfg.customAbsY = ReadIniInt(L"Position", L"CustomAbsY", 40, path);

    cfg.fontSizePt = std::clamp(ReadIniInt(L"Appearance", L"FontSizePt", 16, path), 10, 48);
    cfg.bgOpacity = std::clamp(ReadIniInt(L"Appearance", L"BgOpacity", 72, path), 0, 100);
    cfg.textOpacity = std::clamp(ReadIniInt(L"Appearance", L"TextOpacity", 95, path), 30, 100);
    int hz = ReadIniInt(L"Appearance", L"RefreshHz", 4, path);
    if (hz != 1 && hz != 2 && hz != 4 && hz != 10) hz = 4;
    cfg.refreshRateHz = hz;

    cfg.showFps = ReadIniInt(L"Metrics", L"ShowFps", 1, path) != 0;
    cfg.showFpsMinMax = ReadIniInt(L"Metrics", L"ShowFpsMinMax", 1, path) != 0;
    cfg.showFps1PctLow = ReadIniInt(L"Metrics", L"ShowFps1PctLow", 0, path) != 0;
    cfg.showFrametime = ReadIniInt(L"Metrics", L"ShowFrametime", 0, path) != 0;
    cfg.showFpsGraph = ReadIniInt(L"Metrics", L"ShowFpsGraph", 1, path) != 0;

    cfg.showCpuPct = ReadIniInt(L"Metrics", L"ShowCpuPct", 1, path) != 0;
    cfg.showCpuPerCore = ReadIniInt(L"Metrics", L"ShowCpuPerCore", 1, path) != 0;
    cfg.showCpuClock = ReadIniInt(L"Metrics", L"ShowCpuClock", 0, path) != 0;
    cfg.showCpuTemp = ReadIniInt(L"Metrics", L"ShowCpuTemp", 1, path) != 0;

    cfg.showGpuPct = ReadIniInt(L"Metrics", L"ShowGpuPct", 1, path) != 0;
    cfg.showGpuVram = ReadIniInt(L"Metrics", L"ShowGpuVram", 1, path) != 0;
    cfg.showGpuTemp = ReadIniInt(L"Metrics", L"ShowGpuTemp", 1, path) != 0;
    cfg.showGpuClock = ReadIniInt(L"Metrics", L"ShowGpuClock", 0, path) != 0;

    cfg.showRam = ReadIniInt(L"Metrics", L"ShowRam", 1, path) != 0;
    cfg.showAppName = ReadIniInt(L"Metrics", L"ShowAppName", 0, path) != 0;

    cfg.preset = cfg.DetectMatchingPreset();
    return true;
}

bool SaveConfig(const Config& cfg) {
    std::wstring path = GetConfigFilePath();

    WriteIniInt(L"General", L"OverlayVisible", cfg.overlayVisible ? 1 : 0, path);
    WriteIniInt(L"General", L"OnlyShowInGames", cfg.onlyShowInGames ? 1 : 0, path);

    WriteIniInt(L"Style", L"Preset", static_cast<int>(cfg.preset), path);
    WriteIniInt(L"Style", L"Layout", static_cast<int>(cfg.layout), path);
    WriteIniInt(L"Style", L"Theme", static_cast<int>(cfg.theme), path);

    WriteIniInt(L"Position", L"Corner", static_cast<int>(cfg.position), path);
    WriteIniInt(L"Position", L"MonitorMode", cfg.monitorMode, path);
    WriteIniInt(L"Position", L"OffsetX", cfg.offsetX, path);
    WriteIniInt(L"Position", L"OffsetY", cfg.offsetY, path);
    WriteIniInt(L"Position", L"CustomAbsX", cfg.customAbsX, path);
    WriteIniInt(L"Position", L"CustomAbsY", cfg.customAbsY, path);

    WriteIniInt(L"Appearance", L"FontSizePt", cfg.fontSizePt, path);
    WriteIniInt(L"Appearance", L"BgOpacity", cfg.bgOpacity, path);
    WriteIniInt(L"Appearance", L"TextOpacity", cfg.textOpacity, path);
    WriteIniInt(L"Appearance", L"RefreshHz", cfg.refreshRateHz, path);

    WriteIniInt(L"Metrics", L"ShowFps", cfg.showFps ? 1 : 0, path);
    WriteIniInt(L"Metrics", L"ShowFpsMinMax", cfg.showFpsMinMax ? 1 : 0, path);
    WriteIniInt(L"Metrics", L"ShowFps1PctLow", cfg.showFps1PctLow ? 1 : 0, path);
    WriteIniInt(L"Metrics", L"ShowFrametime", cfg.showFrametime ? 1 : 0, path);
    WriteIniInt(L"Metrics", L"ShowFpsGraph", cfg.showFpsGraph ? 1 : 0, path);

    WriteIniInt(L"Metrics", L"ShowCpuPct", cfg.showCpuPct ? 1 : 0, path);
    WriteIniInt(L"Metrics", L"ShowCpuPerCore", cfg.showCpuPerCore ? 1 : 0, path);
    WriteIniInt(L"Metrics", L"ShowCpuClock", cfg.showCpuClock ? 1 : 0, path);
    WriteIniInt(L"Metrics", L"ShowCpuTemp", cfg.showCpuTemp ? 1 : 0, path);

    WriteIniInt(L"Metrics", L"ShowGpuPct", cfg.showGpuPct ? 1 : 0, path);
    WriteIniInt(L"Metrics", L"ShowGpuVram", cfg.showGpuVram ? 1 : 0, path);
    WriteIniInt(L"Metrics", L"ShowGpuTemp", cfg.showGpuTemp ? 1 : 0, path);
    WriteIniInt(L"Metrics", L"ShowGpuClock", cfg.showGpuClock ? 1 : 0, path);

    WriteIniInt(L"Metrics", L"ShowRam", cfg.showRam ? 1 : 0, path);
    WriteIniInt(L"Metrics", L"ShowAppName", cfg.showAppName ? 1 : 0, path);

    return true;
}

bool IsRunAtStartupEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    bool exists = (RegQueryValueExW(hKey, L"FramePulse", nullptr, &type, nullptr, &size) == ERROR_SUCCESS);
    RegCloseKey(hKey);
    return exists;
}

bool SetRunAtStartup(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    LSTATUS st = ERROR_SUCCESS;
    if (enable) {
        wchar_t exePath[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::wstring cmd = std::wstring(L"\"") + exePath + L"\" --minimized";
        st = RegSetValueExW(hKey, L"FramePulse", 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(cmd.c_str()),
                            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        st = RegDeleteValueW(hKey, L"FramePulse");
        if (st == ERROR_FILE_NOT_FOUND) st = ERROR_SUCCESS;
    }
    RegCloseKey(hKey);
    return st == ERROR_SUCCESS;
}
