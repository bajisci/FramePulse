#define INITGUID
#include "fps_monitor.h"

#include <psapi.h>
#include <algorithm>
#include <cmath>
#include <cwctype>

// Microsoft-Windows-DXGI: {CA11C036-0102-4A2D-A6AD-F03CFED5D3C9}
static const GUID kDxgiProviderGuid =
    { 0xca11c036, 0x0102, 0x4a2d, { 0xa6, 0xad, 0xf0, 0x3c, 0xfe, 0xd5, 0xd3, 0xc9 } };

// Microsoft-Windows-D3D9: {783ACA0A-790E-4D7F-8451-AA850511C6B9}
static const GUID kD3d9ProviderGuid =
    { 0x783aca0a, 0x790e, 0x4d7f, { 0x84, 0x51, 0xaa, 0x85, 0x05, 0x11, 0xc6, 0xb9 } };

// Microsoft-Windows-DxgKrnl: {802EC45A-1E99-4B83-9920-87C98277BA9D}
static const GUID kDxgKrnlProviderGuid =
    { 0x802ec45a, 0x1e99, 0x4b83, { 0x99, 0x20, 0x87, 0xc9, 0x82, 0x77, 0xba, 0x9d } };

static const wchar_t* kSessionName = L"FramePulse_ETW_FPS_Session";

FpsMonitor* FpsMonitor::s_instance = nullptr;

FpsMonitor::FpsMonitor() {
    LARGE_INTEGER freq = {};
    QueryPerformanceFrequency(&freq);
    m_qpcFreq = static_cast<double>(freq.QuadPart);
    if (m_qpcFreq <= 0.0) m_qpcFreq = 10000000.0;
}

FpsMonitor::~FpsMonitor() {
    Stop();
}

bool FpsMonitor::EnableProviderWithFilter(const GUID& provider, ULONGLONG matchAnyKeyword,
                                          const std::vector<USHORT>& eventIds) {
    if (!eventIds.empty()) {
        size_t filterSize = sizeof(EVENT_FILTER_EVENT_ID) + (eventIds.size() - 1) * sizeof(USHORT);
        std::vector<BYTE> filterBuf(filterSize, 0);
        auto* eidFilter = reinterpret_cast<EVENT_FILTER_EVENT_ID*>(filterBuf.data());
        eidFilter->FilterIn = TRUE;
        eidFilter->Count = static_cast<USHORT>(eventIds.size());
        for (size_t i = 0; i < eventIds.size(); ++i) {
            eidFilter->Events[i] = eventIds[i];
        }

        EVENT_FILTER_DESCRIPTOR desc = {};
        desc.Ptr = reinterpret_cast<ULONGLONG>(filterBuf.data());
        desc.Size = static_cast<ULONG>(filterBuf.size());
        desc.Type = EVENT_FILTER_TYPE_EVENT_ID;

        ENABLE_TRACE_PARAMETERS params = {};
        params.Version = ENABLE_TRACE_PARAMETERS_VERSION_2;
        params.EnableFilterDesc = &desc;
        params.FilterDescCount = 1;

        ULONG st = EnableTraceEx2(
            m_sessionHandle, &provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
            TRACE_LEVEL_VERBOSE, matchAnyKeyword, 0, 0, &params);
        if (st == ERROR_SUCCESS) {
            return true;
        }
    }

    // Fallback without kernel-side event ID filter
    ULONG st = EnableTraceEx2(
        m_sessionHandle, &provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
        TRACE_LEVEL_VERBOSE, matchAnyKeyword, 0, 0, nullptr);
    return (st == ERROR_SUCCESS);
}

bool FpsMonitor::Start() {
    Stop();

    s_instance = this;
    m_etwRunning = false;
    m_etwAccessDenied = false;

    const size_t nameBytes = (wcslen(kSessionName) + 1) * sizeof(wchar_t);
    const size_t propsSize = sizeof(EVENT_TRACE_PROPERTIES) + nameBytes;
    std::vector<BYTE> propsBuf(propsSize, 0);

    auto initProps = [&]() {
        std::fill(propsBuf.begin(), propsBuf.end(), static_cast<BYTE>(0));
        auto* p = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(propsBuf.data());
        p->Wnode.BufferSize = static_cast<ULONG>(propsSize);
        p->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
        p->Wnode.ClientContext = 1; // QPC clock resolution
        p->LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
        p->BufferSize = 4;          // 4 KB minimum buffer -> lowest real-time flush latency
        p->MinimumBuffers = 4;
        p->MaximumBuffers = 16;
        p->FlushTimer = 1;          // Flush at least every 1 second
        p->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
        memcpy(propsBuf.data() + p->LoggerNameOffset, kSessionName, nameBytes);
        return p;
    };

    // Stop any stale session left by a previous crash
    auto* stopProps = initProps();
    ControlTraceW(0, kSessionName, stopProps, EVENT_TRACE_CONTROL_STOP);

    auto* startProps = initProps();
    ULONG status = StartTraceW(&m_sessionHandle, kSessionName, startProps);
    if (status == ERROR_ACCESS_DENIED) {
        m_etwAccessDenied = true;
        m_statusText = L"ETW FPS needs Administrator or Performance Log Users";
        return false;
    }
    if (status != ERROR_SUCCESS) {
        wchar_t buf[128];
        swprintf_s(buf, L"ETW StartTrace failed (error %lu)", status);
        m_statusText = buf;
        return false;
    }

    // Enable DXGI (DX10/11/12 + Vulkan/GL DXGI interop), D3D9, and DxgKrnl (fallback for native GL/Vulkan)
    bool okDxgi = EnableProviderWithFilter(kDxgiProviderGuid, 0x2, { 42, 55 });
    bool okD3d9 = EnableProviderWithFilter(kD3d9ProviderGuid, 0x2, { 1 });
    bool okDxgk = EnableProviderWithFilter(kDxgKrnlProviderGuid, 0x1, { 184, 251 });

    if (!okDxgi && !okD3d9 && !okDxgk) {
        m_statusText = L"ETW providers failed to enable";
        Stop();
        return false;
    }

    EVENT_TRACE_LOGFILEW traceLog = {};
    traceLog.LoggerName = const_cast<LPWSTR>(kSessionName);
    traceLog.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD | PROCESS_TRACE_MODE_RAW_TIMESTAMP;
    traceLog.EventRecordCallback = &FpsMonitor::StaticEventCallback;

    m_traceHandle = OpenTraceW(&traceLog);
    if (m_traceHandle == INVALID_PROCESSTRACE_HANDLE) {
        DWORD err = GetLastError();
        if (err == ERROR_ACCESS_DENIED) {
            m_etwAccessDenied = true;
            m_statusText = L"ETW OpenTrace denied (run as Admin)";
        } else {
            wchar_t buf[128];
            swprintf_s(buf, L"ETW OpenTrace failed (error %lu)", err);
            m_statusText = buf;
        }
        Stop();
        return false;
    }

    m_running = true;
    m_etwRunning = true;
    m_statusText = L"ETW Active (DX9/11/12, Vulkan, OpenGL)";
    m_consumerThread = std::thread(&FpsMonitor::ConsumerThreadProc, this);
    return true;
}

void FpsMonitor::Stop() {
    m_running = false;
    m_etwRunning = false;

    if (m_traceHandle != INVALID_PROCESSTRACE_HANDLE) {
        CloseTrace(m_traceHandle);
        m_traceHandle = INVALID_PROCESSTRACE_HANDLE;
    }

    if (m_sessionHandle != 0) {
        const size_t nameBytes = (wcslen(kSessionName) + 1) * sizeof(wchar_t);
        const size_t propsSize = sizeof(EVENT_TRACE_PROPERTIES) + nameBytes;
        std::vector<BYTE> propsBuf(propsSize, 0);
        auto* p = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(propsBuf.data());
        p->Wnode.BufferSize = static_cast<ULONG>(propsSize);
        p->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
        memcpy(propsBuf.data() + p->LoggerNameOffset, kSessionName, nameBytes);
        ControlTraceW(m_sessionHandle, kSessionName, p, EVENT_TRACE_CONTROL_STOP);
        m_sessionHandle = 0;
    }

    if (m_consumerThread.joinable()) {
        m_consumerThread.join();
    }

    if (s_instance == this) {
        s_instance = nullptr;
    }
}

void FpsMonitor::ConsumerThreadProc() {
    // ProcessTrace blocks until CloseTrace or session stop
    ProcessTrace(&m_traceHandle, 1, nullptr, nullptr);
    m_etwRunning = false;
}

void WINAPI FpsMonitor::StaticEventCallback(PEVENT_RECORD eventRecord) {
    if (s_instance && eventRecord) {
        s_instance->OnEventRecord(eventRecord);
    }
}

void FpsMonitor::OnEventRecord(PEVENT_RECORD rec) {
    if (!m_running.load(std::memory_order_relaxed)) return;

    const DWORD pid = rec->EventHeader.ProcessId;
    if (pid == 0 || pid == 4) return;

    const GUID& prov = rec->EventHeader.ProviderId;
    const USHORT id = rec->EventHeader.EventDescriptor.Id;
    const int64_t qpc = rec->EventHeader.TimeStamp.QuadPart;

    if (IsEqualGUID(prov, kDxgiProviderGuid)) {
        if (id == 42 || id == 55) {
            // Skip DXGI_PRESENT_TEST (bit 0 of Flags) so occlusion tests aren't counted as frames
            const size_t ptrSize = (rec->EventHeader.Flags & EVENT_HEADER_FLAG_32_BIT_HEADER) ? 4 : 8;
            if (rec->UserData && rec->UserDataLength >= ptrSize + sizeof(uint32_t)) {
                uint32_t flags = 0;
                memcpy(&flags, static_cast<const BYTE*>(rec->UserData) + ptrSize, sizeof(uint32_t));
                if (flags & 0x1u) {
                    return;
                }
            }
            RecordPresent(pid, qpc, PresentSource::UserMode);
        }
    } else if (IsEqualGUID(prov, kD3d9ProviderGuid)) {
        if (id == 1) {
            RecordPresent(pid, qpc, PresentSource::UserMode);
        }
    } else if (IsEqualGUID(prov, kDxgKrnlProviderGuid)) {
        if (id == 184 || id == 251) {
            RecordPresent(pid, qpc, PresentSource::Kernel);
        }
    }
}

void FpsMonitor::RecordPresent(DWORD pid, int64_t qpc, PresentSource source) {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto& pf = m_procMap[pid];

    const int64_t twoSecTicks = static_cast<int64_t>(m_qpcFreq * 2.0);
    if (source == PresentSource::UserMode) {
        pf.lastUserModeQpc = qpc;
    } else {
        // Deduplicate: if this PID is emitting DXGI/D3D9 user-mode presents, ignore DxgKrnl
        if (pf.lastUserModeQpc != 0 && (qpc - pf.lastUserModeQpc) < twoSecTicks) {
            return;
        }
    }

    if (!pf.timestampsQpc.empty()) {
        int64_t deltaTicks = qpc - pf.timestampsQpc.back();
        if (deltaTicks <= 0) {
            // Duplicate / out-of-order timestamp from same instant -> skip
            return;
        }
        double deltaMs = (static_cast<double>(deltaTicks) * 1000.0) / m_qpcFreq;
        // Guard against absurd sub-0.1ms duplicate spikes (>10,000 FPS)
        if (deltaMs < 0.1) {
            return;
        }
        // Only add realistic frame delta (< 2000ms) to frametime stats
        if (deltaMs < 2000.0) {
            pf.frameDeltasMs.push_back(deltaMs);
            if (pf.frameDeltasMs.size() > 600) {
                pf.frameDeltasMs.pop_front();
            }
        }
    }

    pf.timestampsQpc.push_back(qpc);
    pf.lastAnyPresentQpc = qpc;

    // Trim timestamps older than 10 seconds
    const int64_t tenSecTicks = static_cast<int64_t>(m_qpcFreq * 10.0);
    while (!pf.timestampsQpc.empty() && (qpc - pf.timestampsQpc.front()) > tenSecTicks) {
        pf.timestampsQpc.pop_front();
    }

    // Periodically record a 0.5s FPS bucket for rolling 10s Min/Max
    const int64_t halfSecTicks = static_cast<int64_t>(m_qpcFreq * 0.5);
    if (pf.lastBucketQpc == 0 || (qpc - pf.lastBucketQpc) >= halfSecTicks) {
        pf.lastBucketQpc = qpc;
        // Count frames in the last 0.5s window
        int64_t cutoff = qpc - halfSecTicks;
        size_t count = 0;
        int64_t firstInWin = qpc;
        for (auto it = pf.timestampsQpc.rbegin(); it != pf.timestampsQpc.rend(); ++it) {
            if (*it < cutoff) break;
            firstInWin = *it;
            ++count;
        }
        if (count >= 2 && qpc > firstInWin) {
            double spanSec = static_cast<double>(qpc - firstInWin) / m_qpcFreq;
            double bucketFps = static_cast<double>(count - 1) / spanSec;
            pf.fpsBuckets.emplace_back(qpc, bucketFps);
        }
        while (!pf.fpsBuckets.empty() && (qpc - pf.fpsBuckets.front().first) > tenSecTicks) {
            pf.fpsBuckets.pop_front();
        }
    }
}

struct UwpChildSearch {
    DWORD hostPid;
    DWORD foundPid;
};

static BOOL CALLBACK EnumUwpChildProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<UwpChildSearch*>(lParam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != 0 && pid != ctx->hostPid) {
        ctx->foundPid = pid;
        return FALSE;
    }
    return TRUE;
}

DWORD FpsMonitor::ResolveForegroundPid(HWND fgHwnd) {
    if (!fgHwnd) return 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(fgHwnd, &pid);
    if (pid == 0) return 0;

    std::wstring name = QueryProcessBaseName(pid);
    std::wstring lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
    if (lower == L"applicationframehost.exe") {
        UwpChildSearch ctx{ pid, 0 };
        EnumChildWindows(fgHwnd, EnumUwpChildProc, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.foundPid != 0) {
            return ctx.foundPid;
        }
    }
    return pid;
}

std::wstring FpsMonitor::QueryProcessBaseName(DWORD pid) {
    if (pid == 0) return L"";
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return L"";
    wchar_t buf[MAX_PATH] = {};
    DWORD size = MAX_PATH;
    std::wstring result;
    if (QueryFullProcessImageNameW(hProc, 0, buf, &size)) {
        std::wstring full(buf, size);
        size_t pos = full.find_last_of(L"\\/");
        result = (pos != std::wstring::npos) ? full.substr(pos + 1) : full;
    }
    CloseHandle(hProc);
    return result;
}

bool FpsMonitor::IsIgnoredSystemProcess(const std::wstring& lowerName) {
    return lowerName.empty() ||
           lowerName == L"dwm.exe" ||
           lowerName == L"csrss.exe" ||
           lowerName == L"explorer.exe" ||
           lowerName == L"shellexperiencehost.exe" ||
           lowerName == L"searchhost.exe" ||
           lowerName == L"startmenuexperiencehost.exe" ||
           lowerName == L"textinputhost.exe" ||
           lowerName == L"applicationframehost.exe" ||
           lowerName == L"lockapp.exe";
}

bool FpsMonitor::IsWindowFullscreen(HWND hwnd, HMONITOR* outMonitor) {
    if (outMonitor) *outMonitor = nullptr;
    if (!hwnd || !IsWindow(hwnd) || IsIconic(hwnd)) return false;

    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (outMonitor) *outMonitor = mon;

    wchar_t cls[64] = {};
    GetClassNameW(hwnd, cls, 64);
    if (_wcsicmp(cls, L"Progman") == 0 || _wcsicmp(cls, L"WorkerW") == 0 || _wcsicmp(cls, L"Shell_TrayWnd") == 0) {
        return false;
    }

    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return false;

    RECT wr = {};
    if (!GetWindowRect(hwnd, &wr)) return false;

    int monW = mi.rcMonitor.right - mi.rcMonitor.left;
    int monH = mi.rcMonitor.bottom - mi.rcMonitor.top;
    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;

    // Covers the monitor (borderless fullscreen or exclusive fullscreen)
    return (winW >= monW - 4) && (winH >= monH - 4) &&
           (wr.left <= mi.rcMonitor.left + 4) && (wr.top <= mi.rcMonitor.top + 4);
}

FpsSnapshot FpsMonitor::Sample(DWORD ownPid) {
    FpsSnapshot snap;
    snap.etwRunning = m_etwRunning.load();
    snap.etwAccessDenied = m_etwAccessDenied.load();
    snap.statusText = m_statusText;

    LARGE_INTEGER nowLi = {};
    QueryPerformanceCounter(&nowLi);
    const int64_t nowQpc = nowLi.QuadPart;
    // Allow 2.5s slack for ETW real-time buffer flush cadence (FlushTimer = 1s)
    const int64_t activeTimeoutTicks = static_cast<int64_t>(m_qpcFreq * 2.5);
    const int64_t stalePruneTicks = static_cast<int64_t>(m_qpcFreq * 30.0);

    HWND fgHwnd = GetForegroundWindow();
    HMONITOR fgMon = nullptr;
    snap.isFullscreen = IsWindowFullscreen(fgHwnd, &fgMon);
    snap.activeMonitor = fgMon;

    DWORD fgPid = ResolveForegroundPid(fgHwnd);
    DWORD targetPid = 0;

    std::lock_guard<std::mutex> lock(m_mutex);

    // Prune very stale processes to keep memory tiny
    for (auto it = m_procMap.begin(); it != m_procMap.end(); ) {
        if ((nowQpc - it->second.lastAnyPresentQpc) > stalePruneTicks) {
            it = m_procMap.erase(it);
        } else {
            ++it;
        }
    }

    auto isPidActive = [&](DWORD pid) -> bool {
        if (pid == 0 || pid == ownPid) return false;
        auto it = m_procMap.find(pid);
        if (it == m_procMap.end()) return false;
        return (nowQpc - it->second.lastAnyPresentQpc) <= activeTimeoutTicks;
    };

    if (fgPid == ownPid) {
        // User is interacting with FramePulse Settings window -> keep tracking last active game/app
        if (isPidActive(m_lastTrackedPid)) {
            targetPid = m_lastTrackedPid;
        }
    } else if (isPidActive(fgPid)) {
        std::wstring name = QueryProcessBaseName(fgPid);
        std::wstring lower = name;
        std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
        if (!IsIgnoredSystemProcess(lower)) {
            targetPid = fgPid;
        }
    }

    // If foreground isn't presenting (e.g., borderless game on 2nd monitor or user clicked taskbar),
    // check if a recently active non-system 3D app is actively presenting right now.
    if (targetPid == 0 && fgPid == ownPid) {
        int64_t bestQpc = 0;
        for (const auto& kv : m_procMap) {
            if (kv.first == ownPid) continue;
            if ((nowQpc - kv.second.lastAnyPresentQpc) > activeTimeoutTicks) continue;
            if (kv.second.timestampsQpc.size() < 3) continue;
            std::wstring name = QueryProcessBaseName(kv.first);
            std::wstring lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
            if (IsIgnoredSystemProcess(lower)) continue;
            if (kv.second.lastAnyPresentQpc > bestQpc) {
                bestQpc = kv.second.lastAnyPresentQpc;
                targetPid = kv.first;
            }
        }
    }

    if (targetPid != 0) {
        if (targetPid != m_lastTrackedPid) {
            m_lastTrackedPid = targetPid;
            m_lastTrackedName = QueryProcessBaseName(targetPid);
            // Strip .exe for cleaner display
            if (m_lastTrackedName.size() > 4) {
                std::wstring tail = m_lastTrackedName.substr(m_lastTrackedName.size() - 4);
                std::transform(tail.begin(), tail.end(), tail.begin(), ::towlower);
                if (tail == L".exe") {
                    m_lastTrackedName.resize(m_lastTrackedName.size() - 4);
                }
            }
            m_fpsHistory.clear();
        }

        const auto& pf = m_procMap[targetPid];
        snap.hasActiveApp = true;
        snap.activePid = targetPid;
        snap.activeAppName = m_lastTrackedName;

        // Anchor the rolling 0.75s FPS window to the latest delivered ETW frame timestamp
        // (immune to ETW's 1s real-time buffer flush latency while keeping microsecond accuracy!)
        const int64_t anchorQpc = pf.timestampsQpc.empty() ? nowQpc : pf.timestampsQpc.back();
        const int64_t windowTicks = static_cast<int64_t>(m_qpcFreq * 0.75);
        const int64_t cutoff = anchorQpc - windowTicks;

        size_t winCount = 0;
        int64_t firstTs = 0;
        int64_t lastTs = 0;
        for (auto it = pf.timestampsQpc.rbegin(); it != pf.timestampsQpc.rend(); ++it) {
            if (*it < cutoff) break;
            if (winCount == 0) lastTs = *it;
            firstTs = *it;
            ++winCount;
        }

        if (winCount >= 2 && lastTs > firstTs) {
            double spanSec = static_cast<double>(lastTs - firstTs) / m_qpcFreq;
            snap.fps = static_cast<double>(winCount - 1) / spanSec;
            snap.frametimeMs = (snap.fps > 0.01) ? (1000.0 / snap.fps) : 0.0;
        } else if (winCount == 1) {
            snap.fps = 1.0;
            snap.frametimeMs = 1000.0;
        }

        // Min / Max FPS over rolling 10s buckets
        if (!pf.fpsBuckets.empty()) {
            double mn = 1e9, mx = 0.0;
            for (const auto& b : pf.fpsBuckets) {
                if (b.second < mn) mn = b.second;
                if (b.second > mx) mx = b.second;
            }
            if (snap.fps > 0.0) {
                if (snap.fps < mn) mn = snap.fps;
                if (snap.fps > mx) mx = snap.fps;
            }
            if (mx > 0.0 && mn < 1e8) {
                snap.fpsMin = mn;
                snap.fpsMax = mx;
            }
        } else if (snap.fps > 0.0) {
            snap.fpsMin = snap.fps;
            snap.fpsMax = snap.fps;
        }

        // 1% Low FPS from recent frametimes (99th percentile worst frametime)
        if (pf.frameDeltasMs.size() >= 10) {
            std::vector<double> sorted(pf.frameDeltasMs.begin(), pf.frameDeltasMs.end());
            std::sort(sorted.begin(), sorted.end());
            size_t idx = static_cast<size_t>(std::floor(0.99 * static_cast<double>(sorted.size() - 1)));
            double p99Ms = sorted[std::min(idx, sorted.size() - 1)];
            if (p99Ms > 0.01) {
                snap.fps1PctLow = 1000.0 / p99Ms;
            }
        } else {
            snap.fps1PctLow = snap.fpsMin;
        }
    } else {
        snap.hasActiveApp = false;
        snap.fps = 0.0;
    }

    // Update FPS sparkline history
    m_fpsHistory.push_back(static_cast<float>(snap.fps));
    if (m_fpsHistory.size() > kMaxHistory) {
        m_fpsHistory.pop_front();
    }
    snap.fpsHistory.assign(m_fpsHistory.begin(), m_fpsHistory.end());

    return snap;
}
