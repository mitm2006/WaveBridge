# WaveBridge — Windows Virtual Audio Mixer

WaveBridge is a Windows 11 (x64) real-time virtual audio mixer that captures audio from individual applications and a physical microphone, mixes them with per-source volume/mute and soft limiting, and routes the combined signal to a virtual microphone input (plus optional headphone monitoring).

It pairs a low-latency **C++20 WASAPI audio engine** (`WaveBridge.Engine.exe`) with a **C# WPF desktop UI** (`WaveBridge.UI.exe`) communicating over a local Windows Named Pipe.

---

## Key Features
- **Per-Application Capture:** Enumerates active audio sessions (`IAudioSessionManager2`) across active render endpoints and captures specific process trees via WASAPI `AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK`.
- **Parent/Child Overlap Protection:** Tracks process trees (`CreateToolhelp32Snapshot`) to prevent double-capturing ancestor and descendant processes simultaneously.
- **Microphone Mixing:** Captures physical microphones or line-in devices via shared-mode WASAPI with independent gain, mute, and device disconnect recovery (`AUDCLNT_E_DEVICE_INVALIDATED`).
- **Low-Jitter Real-Time DSP:**
  - 32-bit float internal mixing at selectable `44.1 / 48 / 96 kHz`
  - `QueryPerformanceCounter`-paced mixer cadence with `20 ms` jitter pre-buffering and proportional drift compensation
  - 16-tap Blackman-windowed sinc polyphase resampling (`PolyphaseResampler`) and mono/surround-to-stereo mapping
  - Click-free gain ramping, soft-knee limiter (`SoftLimiter`), and smoothed stereo RMS/peak metering with clip detection
- **Virtual Mic & Headphone Monitoring:** Routes the mixed output to a virtual audio cable render endpoint (e.g., VB-Audio `CABLE Input`) and optionally to physical headphones (`MonitorOutput`) with feedback-loop validation.
- **Profiles:** Save and load JSON mixer profiles matching applications by executable path, with automatic binding when matching apps launch later.

---

## Requirements (End Users)
- **OS:** Windows 11 (x64) or Windows 10 (x64, build `20348` or newer for WASAPI process loopback).
- **Virtual Audio Driver:** [VB-Audio VB-Cable](https://vb-audio.com/Cable/) (or another virtual audio cable driver) installed so apps such as Discord, Zoom, and OBS see `CABLE Output (VB-Audio Virtual Cable)` as a microphone input.
- **Runtime:** Uses built-in `.NET Framework 4.8` and Windows UCRT — no separate C++ redistributable or `.NET` runtime download is needed.

---

## Installation (Prebuilt Release)
1. Download or copy `WaveBridgeSetup-v0.1.0-win64.exe` from Releases (or `dist/` after building).
2. Double-click `WaveBridgeSetup-v0.1.0-win64.exe` *(if Windows Defender SmartScreen prompts on an unsigned binary, choose **More info → Run anyway**)*.
3. Pick an install folder (defaults to `%LocalAppData%\Programs\WaveBridge`), choose shortcuts, and click **Install**.
4. In Discord / Zoom / OBS, choose **`CABLE Output (VB-Audio Virtual Cable)`** as your microphone input.

To uninstall, use **Windows Settings → Installed Apps → WaveBridge** or the **Uninstall WaveBridge** Start Menu shortcut.

---

## Building from Source

### Build Prerequisites
- **C++20 Toolchain:** MSYS2 UCRT64 (`g++`, `mingw32-make`) **or** Visual Studio 2022 + Windows 11 SDK (`10.0.22621.0`+) + CMake `3.20+`.
- **WPF UI & Installer:** `.NET Framework 4.8` MSBuild (`C:\Windows\Microsoft.NET\Framework64\v4.0.30319\MSBuild.exe`, included with Windows 10/11).

### One-Command Build & Test
```powershell
.\build.ps1 -RunTests
```

### Build Self-Contained Bundle & Windows Installer
```powershell
.\package.ps1
```
Outputs to `dist/`:
- `dist\WaveBridgeSetup-v0.1.0-win64.exe` — Single-file double-click Windows installer (embeds the full bundle + uninstaller).
- `dist\WaveBridge-v0.1.0-win64.zip` — Portable ZIP archive.
- `dist\WaveBridge\` — Unpacked portable folder (`WaveBridge.UI.exe`, `WaveBridge.Engine.exe`, `profiles/`, docs).

### Manual Build Commands
```powershell
# 1. C++ Audio Engine & Unit Tests (MSYS2 UCRT64)
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"
mingw32-make -j4 all test

# Or with CMake + MSVC:
cmake -B build
cmake --build build --config Release
ctest --test-dir build --output-on-failure

# 2. WPF Desktop UI & C# Integration Tests
$msbuild = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319\MSBuild.exe'
& $msbuild src\Desktop\WaveBridge.UI\WaveBridge.UI.csproj /p:Configuration=Release /p:Platform=x64
& $msbuild src\Desktop\WaveBridge.UI.Tests\WaveBridge.UI.Tests.csproj /p:Configuration=Release /p:Platform=x64
Copy-Item build\WaveBridge.Engine.exe build\Desktop\WaveBridge.Engine.exe -Force
.\build\Desktop\WaveBridge.UI.Tests.exe
```

---

## CLI Diagnostic Modes
`WaveBridge.Engine.exe` can be run standalone for headless testing:
- `--list-sessions` — List active audio-producing applications and PIDs.
- `--watch-sessions` — Watch live audio session creation/state updates.
- `--list-devices` — List active Windows render and capture audio endpoints.
- `--capture-pid <pid> --out <file.wav> [--seconds 10]` — Record a single app's process loopback stream to 32-bit float WAV.
- `--capture-mic [--device <id>] [--gain 1.0] --out <file.wav> [--seconds 10]` — Record microphone input to WAV.
- `--mix-test --pids <p1,p2> [--mic] [--out <file.wav>] [--render <devId>] [--seconds 10]` — Mix apps (+ optional mic) to WAV or a render device.

---

## Repository Structure
```text
├── src/
│   ├── AudioEngine/            # C++20 WASAPI engine, DSP mixer, Named Pipe IPC server
│   ├── Desktop/
│   │   ├── WaveBridge.UI/      # C# WPF desktop application (MVVM)
│   │   ├── WaveBridge.UI.Tests/# C# profile, ViewModel, and IPC framing tests
│   │   └── WaveBridge.Setup/   # Double-click Windows installer & uninstaller
│   └── VirtualDriver/          # Placeholder for future custom WDM/SysVAD driver work
├── tests/AudioEngineTests/     # C++ unit & Named Pipe IPC integration tests
├── profiles/                   # Default Gaming & Podcast JSON profile templates
├── docs/                       # Architecture, IPC protocol, and user guide
├── build.ps1                   # Build & test script
├── package.ps1                 # Full release bundle & setup.exe packager
├── CMakeLists.txt              # CMake build definition
└── Makefile                    # MSYS2 UCRT64 build definition
```

## Documentation
- [Architecture Overview](docs/ARCHITECTURE.md)
- [IPC Protocol Specification](docs/IPC_PROTOCOL.md)
- [User Guide](docs/USERGUIDE.md)

---

*build by Mit Mhatre*
