# FramePulse

A modern, ultra-lightweight (~255 KB native C++17 / Win32 / Direct2D) real-time framerate and hardware performance overlay for Windows 10/11. Works with **all** games — Steam, Epic, Battle.net, Xbox Game Pass / UWP, GOG, standalone titles, and emulators — without injecting DLLs or triggering anti-cheat.

**[Download Latest Release (`FramePulse.exe`)](https://github.com/bajisci/FramePulse/releases/latest)**

![FramePulse Settings](docs/settings.png)

## Highlights

- **Ultra-Lightweight Footprint**: Single ~250 KB statically linked native x64 binary, ~0.04% total CPU usage, 0% GPU usage, and 0 MB VRAM allocated by the overlay.
- **Anti-Cheat Safe (Zero DLL Injection)**: Tracks framerates via Windows Event Tracing (ETW) (`Microsoft-Windows-DXGI`, `Microsoft-Windows-D3D9`, `Microsoft-Windows-DxgKrnl`) with kernel-side event-ID filtering — never hooks or injects into game processes.
- **Broad API & Store Support**: Measures **DirectX 9, 10, 11, 12, Vulkan, and OpenGL** games, including Xbox Game Pass / Microsoft Store (`ApplicationFrameHost.exe` child-window resolution).
- **G-Sync / VRR Friendly**: Renders via software Direct2D / DirectWrite into a per-pixel-alpha layered window (`UpdateLayeredWindow`) with no extra DXGI swapchain to interfere with variable refresh rate displays.

## Metrics (All Individually Toggleable)

| Category | Available Metrics |
|---|---|
| **Framerate** | Current FPS, Rolling 10s `↓Min / ↑Max` FPS, 1% Low FPS, Frametime (ms), Live FPS History Graph, Active Process Name |
| **CPU** | Overall CPU Utilization (%), Per-Core CPU Usage Bar Graph (highlights bottlenecked threads), CPU Clock Speed (GHz), CPU Temperature (°C) *(user-mode via HWiNFO64, MSI Afterburner, Core Temp shared memory, or Windows ACPI thermal zones — zero kernel drivers)* |
| **GPU** | GPU Utilization (%), Dedicated VRAM Usage (GB), GPU Temperature (°C), GPU Clock (MHz) *(NVIDIA NVML primary; universal DXGI + PDH fallback for AMD & Intel)* |
| **Memory** | System RAM Usage (Used / Total GB & %) |

## Customization & Hotkeys

- **Layouts**: Compact **Horizontal Bar** or stacked **Vertical Panel**.
- **Themes**: `Vivid`, `Clean White`, `Retro Yellow`, `Neon Green`, and `Amber HUD`.
- **Detail Presets**: `FPS Only (Minimal)`, `FPS Details`, `FPS + CPU & GPU`, `Full Details`, or `Custom`.
- **Sizing & Placement**:
  - Smooth sliders **and** direct numeric text input for **Text Size** (`10–48 pt`, tabular numerals so digits never jitter), **Background Opacity** (`0–100%`), **Text Opacity** (`30–100%`), and **Margin X/Y** (`0–2000 px`).
  - 6 screen snap positions (`Top-Left`, `Top-Center`, `Top-Right`, `Bottom-Left`, `Bottom-Center`, `Bottom-Right`), **multi-monitor tracking** (follows the active game monitor by default), plus **Unlock Overlay Position** to drag the overlay anywhere with your mouse.
- **System Tray**: Runs quietly in the tray (`FP` icon) with optional **Games Only (Hide on Desktop)** mode and **Start with Windows**. Settings auto-save to `%APPDATA%\FramePulse\config.ini`.

| Hotkey | Action |
|---|---|
| `F12` | Toggle overlay visibility on/off |
| `F11` | Cycle screen corner / position |
| `F10` | Cycle detail preset |

## Building from Source

Requires Windows 10/11 and Visual Studio 2019+ (MSVC x64 C++ Build Tools + Windows 10 SDK):

```bat
git clone https://github.com/bajisci/FramePulse.git
cd FramePulse
build.bat
```

This produces a standalone, statically linked `bin\FramePulse.exe` with zero external runtime dependencies.

## Notes on Fullscreen Games & Permissions

- **Fullscreen Games**: Works automatically on top of **Borderless Windowed**, **DX12 Flip Model**, **Vulkan DXGI Interop**, and **DX11 with Fullscreen Optimizations** (Windows 10/11 default). If an older DX9/DX11 title runs in legacy *true exclusive fullscreen* (bypassing Windows DWM), switch the game to Borderless Windowed or ensure Windows *Fullscreen Optimizations* is enabled on the game's `.exe`.
- **ETW Permissions**: Reading Windows ETW Present events requires your account to belong to the `Performance Log Users` group or running FramePulse as Administrator. If access is denied, FramePulse surfaces a one-click **Restart as Admin** button in both the Settings window and tray menu.

## Project Structure

```text
├── build.bat               # One-step MSVC x64 Release build script
└── src/
    ├── main.cpp            # Entry point, single-instance guard, tray icon, hotkeys
    ├── fps_monitor.h/.cpp  # ETW DXGI/D3D9/DxgKrnl Present tracker & FPS statistics
    ├── sys_monitor.h/.cpp  # Per-core CPU, RAM, NVML + DXGI/PDH GPU telemetry
    ├── overlay_window.*    # Click-through topmost Direct2D/DirectWrite layered HUD
    ├── settings_window.*   # High-DPI Win32 configuration UI with live preview
    ├── config.h/.cpp       # Presets, INI persistence, Windows startup integration
    ├── resource.h          # Control, tray menu, and hotkey IDs
    ├── framepulse.ico      # Multi-resolution application icon
    ├── framepulse.rc       # Win32 icon resource script
    └── framepulse.manifest # Per-Monitor V2 DPI & ComCtl32 v6 manifest
```

## License

Licensed under the [MIT License](LICENSE).
