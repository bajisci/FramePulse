#pragma once

#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

struct FpsSnapshot {
    bool etwRunning = false;
    bool etwAccessDenied = false;
    std::wstring statusText;

    bool hasActiveApp = false;
    bool isFullscreen = false;
    DWORD activePid = 0;
    std::wstring activeAppName;
    HMONITOR activeMonitor = nullptr;

    double fps = 0.0;
    double fpsMin = 0.0;
    double fpsMax = 0.0;
    double fps1PctLow = 0.0;
    double frametimeMs = 0.0;

    // Recent FPS samples for sparkline graph (oldest -> newest)
    std::vector<float> fpsHistory;
};

class FpsMonitor {
public:
    FpsMonitor();
    ~FpsMonitor();

    bool Start();
    void Stop();

    // Call periodically from UI/overlay thread (e.g. 4-10 Hz) to sample metrics & update graph history
    FpsSnapshot Sample(DWORD ownPid);

    bool IsEtwRunning() const { return m_etwRunning.load(); }
    bool IsAccessDenied() const { return m_etwAccessDenied.load(); }

private:
    enum class PresentSource { UserMode, Kernel };

    struct ProcessFrames {
        std::deque<int64_t> timestampsQpc;     // Recent frame QPC timestamps (last ~10s)
        std::deque<double> frameDeltasMs;      // Recent inter-frame times in ms (up to 600 frames)
        std::deque<std::pair<int64_t, double>> fpsBuckets; // (qpc, fps) over last 10s for min/max
        int64_t lastUserModeQpc = 0;
        int64_t lastAnyPresentQpc = 0;
        int64_t lastBucketQpc = 0;
    };

    static void WINAPI StaticEventCallback(PEVENT_RECORD eventRecord);
    void OnEventRecord(PEVENT_RECORD eventRecord);
    void ConsumerThreadProc();
    void RecordPresent(DWORD pid, int64_t qpc, PresentSource source);

    bool EnableProviderWithFilter(const GUID& provider, ULONGLONG matchAnyKeyword,
                                  const std::vector<USHORT>& eventIds);

    static DWORD ResolveForegroundPid(HWND fgHwnd);
    static std::wstring QueryProcessBaseName(DWORD pid);
    static bool IsWindowFullscreen(HWND hwnd, HMONITOR* outMonitor);
    static bool IsIgnoredSystemProcess(const std::wstring& lowerName);

    TRACEHANDLE m_sessionHandle = 0;
    TRACEHANDLE m_traceHandle = INVALID_PROCESSTRACE_HANDLE;
    std::thread m_consumerThread;

    std::atomic<bool> m_running{false};
    std::atomic<bool> m_etwRunning{false};
    std::atomic<bool> m_etwAccessDenied{false};
    std::wstring m_statusText;

    double m_qpcFreq = 1.0;

    std::mutex m_mutex;
    std::unordered_map<DWORD, ProcessFrames> m_procMap;

    // UI-thread tracking state
    DWORD m_lastTrackedPid = 0;
    std::wstring m_lastTrackedName;
    std::deque<float> m_fpsHistory;
    static constexpr size_t kMaxHistory = 80;

    static FpsMonitor* s_instance;
};
