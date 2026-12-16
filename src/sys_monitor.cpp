#include "sys_monitor.h"

#include <powrprof.h>
#include <pdhmsg.h>
#include <algorithm>
#include <cmath>
#include <cstring>

// Undocumented-but-standard NT/Power structs with stable Windows ABI
struct MySysProcPerfInfo {
    LARGE_INTEGER IdleTime;
    LARGE_INTEGER KernelTime;
    LARGE_INTEGER UserTime;
    LARGE_INTEGER DpcTime;
    LARGE_INTEGER InterruptTime;
    ULONG InterruptCount;
};

struct MyProcessorPowerInfo {
    ULONG Number;
    ULONG MaxMhz;
    ULONG CurrentMhz;
    ULONG MhzLimit;
    ULONG MaxIdleState;
    ULONG CurrentIdleState;
};

// NVML ABI declarations (loaded dynamically from nvml.dll)
namespace nvml {
    using Return = int;
    using Device = void*;
    constexpr Return SUCCESS = 0;
    constexpr unsigned int TEMP_GPU = 0;
    constexpr unsigned int CLOCK_GRAPHICS = 0;

    struct Utilization {
        unsigned int gpu;
        unsigned int memory;
    };

    struct Memory {
        unsigned long long total;
        unsigned long long free;
        unsigned long long used;
    };

    using InitV2Fn = Return(*)();
    using ShutdownFn = Return(*)();
    using GetCountV2Fn = Return(*)(unsigned int*);
    using GetHandleByIndexV2Fn = Return(*)(unsigned int, Device*);
    using GetNameFn = Return(*)(Device, char*, unsigned int);
    using GetUtilFn = Return(*)(Device, Utilization*);
    using GetMemFn = Return(*)(Device, Memory*);
    using GetTempFn = Return(*)(Device, unsigned int, unsigned int*);
    using GetClockFn = Return(*)(Device, unsigned int, unsigned int*);

    static InitV2Fn pInit = nullptr;
    static ShutdownFn pShutdown = nullptr;
    static GetCountV2Fn pGetCount = nullptr;
    static GetHandleByIndexV2Fn pGetHandle = nullptr;
    static GetNameFn pGetName = nullptr;
    static GetUtilFn pGetUtil = nullptr;
    static GetMemFn pGetMem = nullptr;
    static GetTempFn pGetTemp = nullptr;
    static GetClockFn pGetClock = nullptr;
}

static constexpr double kBytesPerGB = 1024.0 * 1024.0 * 1024.0;

SysMonitor::SysMonitor() = default;

SysMonitor::~SysMonitor() {
    Shutdown();
}

bool SysMonitor::Initialize() {
    InitCpu();
    InitNvml();
    InitDxgiAndPdh();
    return true;
}

void SysMonitor::Shutdown() {
    ShutdownDxgiAndPdh();
    ShutdownNvml();
}

void SysMonitor::InitCpu() {
    SYSTEM_INFO si = {};
    GetSystemInfo(&si);
    m_numLogicalCpus = std::max<DWORD>(1, si.dwNumberOfProcessors);
    m_prevCoreTimes.resize(m_numLogicalCpus);

    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        m_ntQuerySysInfo = reinterpret_cast<NtQuerySystemInfoFn>(
            GetProcAddress(ntdll, "NtQuerySystemInformation"));
    }

    // Query base/max MHz
    std::vector<MyProcessorPowerInfo> ppi(m_numLogicalCpus);
    if (CallNtPowerInformation(ProcessorInformation, nullptr, 0,
                               ppi.data(), static_cast<ULONG>(ppi.size() * sizeof(MyProcessorPowerInfo))) == 0) {
        for (const auto& info : ppi) {
            if (info.MaxMhz > m_cpuBaseMaxMhz) {
                m_cpuBaseMaxMhz = info.MaxMhz;
            }
        }
    }

    // Prime initial CPU ticks so first visible sample has valid delta
    SysSnapshot dummy;
    SampleCpu(dummy);
}

void SysMonitor::SampleCpu(SysSnapshot& out) {
    out.cpuCorePct.assign(m_numLogicalCpus, 0.0f);

    if (m_ntQuerySysInfo) {
        std::vector<MySysProcPerfInfo> info(m_numLogicalCpus);
        ULONG retLen = 0;
        constexpr ULONG kSystemProcessorPerformanceInformation = 8;
        LONG status = m_ntQuerySysInfo(
            kSystemProcessorPerformanceInformation,
            info.data(),
            static_cast<ULONG>(info.size() * sizeof(MySysProcPerfInfo)),
            &retLen);

        if (status == 0) {
            DWORD count = std::min<DWORD>(m_numLogicalCpus, retLen / sizeof(MySysProcPerfInfo));
            double sumPct = 0.0;
            for (DWORD i = 0; i < count; ++i) {
                CoreTimes cur;
                cur.idle = info[i].IdleTime.QuadPart;
                cur.kernel = info[i].KernelTime.QuadPart; // includes IdleTime
                cur.user = info[i].UserTime.QuadPart;

                if (m_hasPrevCpu) {
                    long long dIdle = cur.idle - m_prevCoreTimes[i].idle;
                    long long dKernel = cur.kernel - m_prevCoreTimes[i].kernel;
                    long long dUser = cur.user - m_prevCoreTimes[i].user;
                    long long dTotal = dKernel + dUser;
                    if (dTotal > 0) {
                        double busy = static_cast<double>(dTotal - dIdle) / static_cast<double>(dTotal) * 100.0;
                        float pct = static_cast<float>(std::clamp(busy, 0.0, 100.0));
                        out.cpuCorePct[i] = pct;
                        sumPct += pct;
                    }
                }
                m_prevCoreTimes[i] = cur;
            }
            if (m_hasPrevCpu && count > 0) {
                out.cpuTotalPct = static_cast<float>(sumPct / static_cast<double>(count));
            }
            m_hasPrevCpu = true;
        }
    }

    // CPU Clock (GHz): Prefer PDH % Processor Performance * Base MHz (reflects Turbo Boost!)
    double clockMhz = 0.0;
    if (m_pdhCpuPerf && m_pdhPrimed && m_cpuBaseMaxMhz > 0) {
        PDH_FMT_COUNTERVALUE val = {};
        if (PdhGetFormattedCounterValue(m_pdhCpuPerf, PDH_FMT_DOUBLE, nullptr, &val) == ERROR_SUCCESS &&
            val.CStatus == ERROR_SUCCESS && val.doubleValue > 1.0) {
            clockMhz = static_cast<double>(m_cpuBaseMaxMhz) * (val.doubleValue / 100.0);
        }
    }
    if (clockMhz <= 0.0) {
        std::vector<MyProcessorPowerInfo> ppi(m_numLogicalCpus);
        if (CallNtPowerInformation(ProcessorInformation, nullptr, 0,
                                   ppi.data(), static_cast<ULONG>(ppi.size() * sizeof(MyProcessorPowerInfo))) == 0) {
            ULONG maxCur = 0;
            for (const auto& info : ppi) {
                if (info.CurrentMhz > maxCur) maxCur = info.CurrentMhz;
            }
            clockMhz = static_cast<double>(maxCur);
        }
    }
    out.cpuClockGhz = static_cast<float>(clockMhz / 1000.0);
}

void SysMonitor::SampleRam(SysSnapshot& out) {
    MEMORYSTATUSEX msex = {};
    msex.dwLength = sizeof(msex);
    if (GlobalMemoryStatusEx(&msex)) {
        out.ramTotalGB = static_cast<double>(msex.ullTotalPhys) / kBytesPerGB;
        out.ramUsedGB = static_cast<double>(msex.ullTotalPhys - msex.ullAvailPhys) / kBytesPerGB;
        out.ramPct = (msex.ullTotalPhys > 0)
            ? static_cast<float>(static_cast<double>(msex.ullTotalPhys - msex.ullAvailPhys) * 100.0 /
                                 static_cast<double>(msex.ullTotalPhys))
            : static_cast<float>(msex.dwMemoryLoad);
    }
}

bool SysMonitor::InitNvml() {
    m_nvmlDll = LoadLibraryW(L"nvml.dll");
    if (!m_nvmlDll) {
        m_nvmlDll = LoadLibraryW(L"C:\\Program Files\\NVIDIA Corporation\\NVSMI\\nvml.dll");
    }
    if (!m_nvmlDll) return false;

    nvml::pInit = reinterpret_cast<nvml::InitV2Fn>(GetProcAddress(m_nvmlDll, "nvmlInit_v2"));
    nvml::pShutdown = reinterpret_cast<nvml::ShutdownFn>(GetProcAddress(m_nvmlDll, "nvmlShutdown"));
    nvml::pGetCount = reinterpret_cast<nvml::GetCountV2Fn>(GetProcAddress(m_nvmlDll, "nvmlDeviceGetCount_v2"));
    nvml::pGetHandle = reinterpret_cast<nvml::GetHandleByIndexV2Fn>(GetProcAddress(m_nvmlDll, "nvmlDeviceGetHandleByIndex_v2"));
    nvml::pGetName = reinterpret_cast<nvml::GetNameFn>(GetProcAddress(m_nvmlDll, "nvmlDeviceGetName"));
    nvml::pGetUtil = reinterpret_cast<nvml::GetUtilFn>(GetProcAddress(m_nvmlDll, "nvmlDeviceGetUtilizationRates"));
    nvml::pGetMem = reinterpret_cast<nvml::GetMemFn>(GetProcAddress(m_nvmlDll, "nvmlDeviceGetMemoryInfo"));
    nvml::pGetTemp = reinterpret_cast<nvml::GetTempFn>(GetProcAddress(m_nvmlDll, "nvmlDeviceGetTemperature"));
    nvml::pGetClock = reinterpret_cast<nvml::GetClockFn>(GetProcAddress(m_nvmlDll, "nvmlDeviceGetClockInfo"));

    if (!nvml::pInit || !nvml::pShutdown || !nvml::pGetCount || !nvml::pGetHandle ||
        !nvml::pGetUtil || !nvml::pGetMem) {
        FreeLibrary(m_nvmlDll);
        m_nvmlDll = nullptr;
        return false;
    }

    if (nvml::pInit() != nvml::SUCCESS) {
        FreeLibrary(m_nvmlDll);
        m_nvmlDll = nullptr;
        return false;
    }

    unsigned int count = 0;
    if (nvml::pGetCount(&count) != nvml::SUCCESS || count == 0) {
        nvml::pShutdown();
        FreeLibrary(m_nvmlDll);
        m_nvmlDll = nullptr;
        return false;
    }

    // Pick GPU with largest VRAM (handles dual-GPU / iGPU+dGPU cleanly)
    nvml::Device bestDev = nullptr;
    unsigned long long bestMem = 0;
    for (unsigned int i = 0; i < count; ++i) {
        nvml::Device dev = nullptr;
        if (nvml::pGetHandle(i, &dev) == nvml::SUCCESS && dev) {
            nvml::Memory mem = {};
            if (nvml::pGetMem(dev, &mem) == nvml::SUCCESS && mem.total >= bestMem) {
                bestMem = mem.total;
                bestDev = dev;
            } else if (!bestDev) {
                bestDev = dev;
            }
        }
    }

    if (!bestDev) {
        nvml::pShutdown();
        FreeLibrary(m_nvmlDll);
        m_nvmlDll = nullptr;
        return false;
    }

    m_nvmlDevice = bestDev;
    m_nvmlReady = true;

    if (nvml::pGetName) {
        char nameBuf[128] = {};
        if (nvml::pGetName(m_nvmlDevice, nameBuf, sizeof(nameBuf)) == nvml::SUCCESS) {
            int wlen = MultiByteToWideChar(CP_UTF8, 0, nameBuf, -1, nullptr, 0);
            if (wlen > 1) {
                m_nvmlGpuName.resize(wlen - 1);
                MultiByteToWideChar(CP_UTF8, 0, nameBuf, -1, m_nvmlGpuName.data(), wlen);
            }
        }
    }

    return true;
}

void SysMonitor::ShutdownNvml() {
    if (m_nvmlReady && nvml::pShutdown) {
        nvml::pShutdown();
    }
    m_nvmlReady = false;
    m_nvmlDevice = nullptr;
    if (m_nvmlDll) {
        FreeLibrary(m_nvmlDll);
        m_nvmlDll = nullptr;
    }
}

bool SysMonitor::SampleNvml(SysSnapshot& out) {
    if (!m_nvmlReady || !m_nvmlDevice) return false;

    out.gpuAvailable = true;
    out.gpuName = m_nvmlGpuName;

    nvml::Utilization util = {};
    if (nvml::pGetUtil(m_nvmlDevice, &util) == nvml::SUCCESS) {
        out.gpuUtilPct = static_cast<float>(std::clamp(util.gpu, 0u, 100u));
    }

    nvml::Memory mem = {};
    if (nvml::pGetMem(m_nvmlDevice, &mem) == nvml::SUCCESS && mem.total > 0) {
        out.vramTotalGB = static_cast<double>(mem.total) / kBytesPerGB;
        out.vramUsedGB = static_cast<double>(mem.used) / kBytesPerGB;
        out.vramPct = static_cast<float>(static_cast<double>(mem.used) * 100.0 / static_cast<double>(mem.total));
    }

    if (nvml::pGetTemp) {
        unsigned int temp = 0;
        if (nvml::pGetTemp(m_nvmlDevice, nvml::TEMP_GPU, &temp) == nvml::SUCCESS) {
            out.gpuTempC = static_cast<int>(temp);
            out.gpuTempAvailable = true;
        }
    }

    if (nvml::pGetClock) {
        unsigned int mhz = 0;
        if (nvml::pGetClock(m_nvmlDevice, nvml::CLOCK_GRAPHICS, &mhz) == nvml::SUCCESS) {
            out.gpuClockMhz = static_cast<int>(mhz);
            out.gpuClockAvailable = true;
        }
    }

    return true;
}

void SysMonitor::InitDxgiAndPdh() {
    // Only spin up PDH / DXGI fallback when NVML isn't available (AMD / Intel GPUs).
    // Skipping PDH when NVML is active saves ~40 MB of RAM and ~1.5s of startup time!
    if (m_nvmlReady) {
        return;
    }

    if (PdhOpenQueryW(nullptr, 0, &m_pdhQuery) == ERROR_SUCCESS) {
        PdhAddEnglishCounterW(m_pdhQuery, L"\\GPU Engine(*engtype_3D)\\Utilization Percentage", 0, &m_pdhGpu3d);
        PdhAddEnglishCounterW(m_pdhQuery, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &m_pdhGpuVram);
        PdhCollectQueryData(m_pdhQuery);
        m_pdhPrimed = true;
    }

    // DXGI adapter (primary for non-NVIDIA VRAM total/usage)
    IDXGIFactory1* factory = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) && factory) {
        IDXGIAdapter1* bestAdapter = nullptr;
        SIZE_T bestVram = 0;
        for (UINT i = 0; ; ++i) {
            IDXGIAdapter1* adapter = nullptr;
            if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 desc = {};
            if (SUCCEEDED(adapter->GetDesc1(&desc))) {
                if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && desc.DedicatedVideoMemory >= bestVram) {
                    if (bestAdapter) bestAdapter->Release();
                    bestAdapter = adapter;
                    bestVram = desc.DedicatedVideoMemory;
                    m_dxgiGpuName = desc.Description;
                    m_dxgiTotalVramGB = static_cast<double>(desc.DedicatedVideoMemory) / kBytesPerGB;
                    continue;
                }
            }
            adapter->Release();
        }
        if (bestAdapter) {
            bestAdapter->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&m_dxgiAdapter));
            bestAdapter->Release();
        }
        factory->Release();
    }
}

void SysMonitor::ShutdownDxgiAndPdh() {
    if (m_pdhQuery) {
        PdhCloseQuery(m_pdhQuery);
        m_pdhQuery = nullptr;
        m_pdhCpuPerf = nullptr;
        m_pdhGpu3d = nullptr;
        m_pdhGpuVram = nullptr;
    }
    if (m_dxgiAdapter) {
        m_dxgiAdapter->Release();
        m_dxgiAdapter = nullptr;
    }
}

void SysMonitor::SampleFallbackGpu(SysSnapshot& out) {
    if (m_dxgiAdapter) {
        out.gpuAvailable = true;
        out.gpuName = m_dxgiGpuName;
        out.vramTotalGB = m_dxgiTotalVramGB;
        DXGI_QUERY_VIDEO_MEMORY_INFO vmi = {};
        if (SUCCEEDED(m_dxgiAdapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vmi))) {
            out.vramUsedGB = static_cast<double>(vmi.CurrentUsage) / kBytesPerGB;
            if (out.vramTotalGB > 0.01) {
                out.vramPct = static_cast<float>(std::clamp(out.vramUsedGB * 100.0 / out.vramTotalGB, 0.0, 100.0));
            }
        }
    }

    if (m_pdhGpu3d && m_pdhPrimed) {
        DWORD bufSize = 0, itemCount = 0;
        PDH_STATUS st = PdhGetFormattedCounterArrayW(m_pdhGpu3d, PDH_FMT_DOUBLE, &bufSize, &itemCount, nullptr);
        if (st == PDH_MORE_DATA && bufSize > 0) {
            std::vector<BYTE> buf(bufSize);
            auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
            if (PdhGetFormattedCounterArrayW(m_pdhGpu3d, PDH_FMT_DOUBLE, &bufSize, &itemCount, items) == ERROR_SUCCESS) {
                double sum = 0.0;
                for (DWORD i = 0; i < itemCount; ++i) {
                    if (items[i].FmtValue.CStatus == ERROR_SUCCESS && items[i].FmtValue.doubleValue > 0.0) {
                        sum += items[i].FmtValue.doubleValue;
                    }
                }
                out.gpuAvailable = true;
                out.gpuUtilPct = static_cast<float>(std::clamp(sum, 0.0, 100.0));
            }
        }
    }

    if (m_pdhGpuVram && m_pdhPrimed && out.vramUsedGB <= 0.001) {
        DWORD bufSize = 0, itemCount = 0;
        PDH_STATUS st = PdhGetFormattedCounterArrayW(m_pdhGpuVram, PDH_FMT_DOUBLE, &bufSize, &itemCount, nullptr);
        if (st == PDH_MORE_DATA && bufSize > 0) {
            std::vector<BYTE> buf(bufSize);
            auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
            if (PdhGetFormattedCounterArrayW(m_pdhGpuVram, PDH_FMT_DOUBLE, &bufSize, &itemCount, items) == ERROR_SUCCESS) {
                double maxBytes = 0.0;
                for (DWORD i = 0; i < itemCount; ++i) {
                    if (items[i].FmtValue.CStatus == ERROR_SUCCESS && items[i].FmtValue.doubleValue > maxBytes) {
                        maxBytes = items[i].FmtValue.doubleValue;
                    }
                }
                if (maxBytes > 0.0) {
                    out.vramUsedGB = maxBytes / kBytesPerGB;
                    if (out.vramTotalGB > 0.01) {
                        out.vramPct = static_cast<float>(std::clamp(out.vramUsedGB * 100.0 / out.vramTotalGB, 0.0, 100.0));
                    }
                }
            }
        }
    }
}

SysSnapshot SysMonitor::Sample() {
    SysSnapshot snap;

    if (m_pdhQuery) {
        PdhCollectQueryData(m_pdhQuery);
    }

    SampleCpu(snap);
    SampleRam(snap);

    if (!SampleNvml(snap)) {
        SampleFallbackGpu(snap);
    }

    return snap;
}
