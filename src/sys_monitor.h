#pragma once

#include <windows.h>
#include <pdh.h>
#include <dxgi1_4.h>
#include <string>
#include <vector>

struct SysSnapshot {
    // CPU
    float cpuTotalPct = 0.0f;
    std::vector<float> cpuCorePct;   // Per logical processor (0..100)
    float cpuClockGhz = 0.0f;
    bool cpuTempAvailable = false;
    int cpuTempC = 0;

    // RAM
    double ramUsedGB = 0.0;
    double ramTotalGB = 0.0;
    float ramPct = 0.0f;

    // GPU
    bool gpuAvailable = false;
    bool gpuTempAvailable = false;
    bool gpuClockAvailable = false;
    std::wstring gpuName;
    float gpuUtilPct = 0.0f;
    double vramUsedGB = 0.0;
    double vramTotalGB = 0.0;
    float vramPct = 0.0f;
    int gpuTempC = 0;
    int gpuClockMhz = 0;
};

class SysMonitor {
public:
    SysMonitor();
    ~SysMonitor();

    bool Initialize();
    void Shutdown();

    SysSnapshot Sample(bool wantCpuTemp = true);

private:
    struct CoreTimes {
        long long idle = 0;
        long long kernel = 0;
        long long user = 0;
    };

    void InitCpu();
    void SampleCpu(SysSnapshot& out);
    void SampleCpuTemp(SysSnapshot& out);
    bool TryReadHWiNFOCpuTemp(int& outTempC);
    bool TryReadAfterburnerCpuTemp(int& outTempC);
    bool TryReadCoreTempCpuTemp(int& outTempC);
    bool TryReadAcpiThermalZoneTemp(int& outTempC);
    void SampleRam(SysSnapshot& out);

    bool InitNvml();
    void ShutdownNvml();
    bool SampleNvml(SysSnapshot& out);

    void InitDxgiAndPdh();
    void ShutdownDxgiAndPdh();
    void SampleFallbackGpu(SysSnapshot& out);

    // CPU state
    DWORD m_numLogicalCpus = 1;
    std::vector<CoreTimes> m_prevCoreTimes;
    bool m_hasPrevCpu = false;
    ULONG m_cpuBaseMaxMhz = 0;

    // NTDLL function pointer
    using NtQuerySystemInfoFn = LONG(WINAPI*)(ULONG, PVOID, ULONG, PULONG);
    NtQuerySystemInfoFn m_ntQuerySysInfo = nullptr;

    // NVML state (NVIDIA)
    HMODULE m_nvmlDll = nullptr;
    void* m_nvmlDevice = nullptr;
    bool m_nvmlReady = false;
    std::wstring m_nvmlGpuName;

    // DXGI + PDH state (Universal fallback + CPU Turbo clock)
    IDXGIAdapter3* m_dxgiAdapter = nullptr;
    double m_dxgiTotalVramGB = 0.0;
    std::wstring m_dxgiGpuName;

    PDH_HQUERY m_pdhQuery = nullptr;
    PDH_HCOUNTER m_pdhCpuPerf = nullptr;
    PDH_HCOUNTER m_pdhGpu3d = nullptr;
    PDH_HCOUNTER m_pdhGpuVram = nullptr;
    bool m_pdhPrimed = false;

    // Lazy ACPI thermal zone fallback (only opened if no shared-memory sensor provider is running)
    PDH_HQUERY m_acpiPdhQuery = nullptr;
    PDH_HCOUNTER m_acpiThermal = nullptr;
    bool m_acpiAttempted = false;
};
