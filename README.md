# Rendu - Ultra-Low Latency GPU Desktop Streaming Engine

**Phase 1: Core GPU Capture, Hardware Encoding & Low-Latency Streaming**

Rendu is a high-performance C++20 real-time screen streaming engine built for Windows 10 and 11. It captures the desktop directly on the NVIDIA GPU via DirectX 11 Desktop Duplication, encodes frames with hardware NVENC (H.264 Annex-B, P1 ultra-low latency preset), streams video over WebRTC with sub-20ms glass-to-glass latency, and injects client mouse and keyboard inputs via Win32 `SendInput()`.

---

## Architecture Overview

```
+---------------------------------------------------------------+
|                      Windows 10 / 11 Host                     |
|                                                               |
|  [Desktop Output]  --->  [IDXGIOutputDuplication]             |
|                                 |                             |
|                        Direct3D 11 VRAM                       |
|                                 |                             |
|                     [NvencEncoder: Preset P1]                 |
|                   (Ultra-Low Latency, CBR 35M)                |
|                                 |                             |
|                         Annex-B H.264                         |
|                                 |                             |
|              [libdatachannel: H264RtpPacketizer]              |
|                                 |                             |
|                  +--------------+--------------+              |
|                  |                             |              |
|         SRTP Video Track             "input" DataChannel      |
|           (Port UDP)                    (Mouse/Keys)          |
|                  |                             |              |
+------------------|-----------------------------|--------------+
                   |                             |
            WebRTC Streaming             Input Injection
                   |                       (SendInput)
                   v                             ^
+------------------------------------------------|--------------+
|                         Web Client                            |
|                     (web/index.html)                          |
|                                                               |
|   * HTML5 <video> 60 FPS               * Mouse & Key Listeners|
|   * WebSocket Signaling (Port 8080)    * Pointer Lock & HUD   |
+---------------------------------------------------------------+
```

---

## Directory Structure

```
rendu/
├── CMakeLists.txt              # Production CMake build definition
├── vcpkg.json                  # vcpkg manifest for libdatachannel & dependencies
├── include/
│   ├── Common.h                # Utilities, ComPtr, high-precision timer, logging
│   ├── DxgiCapturer.h          # DirectX 11 capture engine header
│   ├── NvencEncoder.h          # NVENC zero-copy hardware encoder header
│   ├── SignalingHttpServer.h   # Dual HTTP static + RFC 6455 WebSocket server
│   ├── WebRtcServer.h          # WebRTC peer connection & RTP packetizer header
│   └── InputInjector.h         # Win32 SendInput coordinate mapper & injector
├── src/
│   ├── DxgiCapturer.cpp        # DirectX 11 Output Duplication & VRAM staging
│   ├── NvencEncoder.cpp        # Dynamic NVENC loading, P1 CBR session & encoding
│   ├── WebRtcServer.cpp        # PeerConnection lifecycle, track & input dispatch
│   ├── InputInjector.cpp       # Mouse / key mapping & Win32 SendInput execution
│   └── main.cpp                # 60 FPS streaming loop, frame pacing & stats HUD
├── third_party/
│   └── nvenc/
│       └── nvEncodeAPI.h       # NVIDIA Video Codec SDK header (v12.x)
└── web/
    └── index.html              # Responsive HTML5 WebRTC viewer & input forwarder
```

---

## Prerequisites & Toolchain

* **Operating System**: Windows 10 (1809+) or Windows 11 (x64)
* **Compiler**: Microsoft Visual C++ 2022 (MSVC 19.34+) with C++20 support
* **Build System**: CMake 3.20+ and Ninja or MSBuild
* **Package Manager**: [vcpkg](https://github.com/microsoft/vcpkg)
* **GPU**: NVIDIA GeForce GTX/RTX GPU with NVIDIA Display Driver 456.71+ (includes `nvEncodeAPI64.dll`)

---

## Step-by-Step Build Instructions

### 1. Bootstrap vcpkg (if not already installed)
```powershell
git clone https://github.com/microsoft/vcpkg.git D:\vcpkg
D:\vcpkg\bootstrap-vcpkg.bat -disableMetrics
```

### 2. Configure with CMake
Using Developer PowerShell for VS 2022:
```powershell
cmake -B build -S . -G "Visual Studio 17 2022" -A x64 -DCMAKE_TOOLCHAIN_FILE="D:/vcpkg/scripts/buildsystems/vcpkg.cmake"
```

### 3. Build Release Executable
```powershell
cmake --build build --config Release
```

The compiled binaries and assets will be output to `build\Release\`:
* `rendu.exe`
* `datachannel.dll`
* `libcrypto-3-x64.dll`
* `libssl-3-x64.dll`
* `juice.dll`
* `srtp2.dll`
* `web/index.html` (automatically deployed post-build)

---

## Running & Verification Guide

### 1. Launch Server on Host
```powershell
.\build\Release\rendu.exe
```

Expected startup output:
```
===================================================================
   ___ _____ _   _ ____  _   _ 
  |  _ \ ____| \ | |  _ \| | | |
  | |_) |  _| |  \| | | | | | | |   Ultra-Low Latency Streaming Engine
  |  _ <| |___| |\  | |_| | |_| |   DirectX 11 + NVENC + WebRTC
  |_| \_\_____|_| \_|____/ \___/    Phase 1 Core Architecture
===================================================================

[INFO]  Initializing DirectX 11 capture pipeline...
[INFO]  Targeting NVIDIA GPU: NVIDIA GeForce RTX 3050 Laptop GPU
[INFO]  DXGI Capture initialized: 1920x1080 (Single-Adapter / Cross-Adapter DMA)
[INFO]  Loading NVENC dynamic library (nvEncodeAPI64.dll)...
[INFO]  Opening NVENC encode session on Direct3D 11 device pointer...
[INFO]  Configuring NVENC ultra-low latency preset (P1, Ultra Low Latency tuning)...
[INFO]  NVENC hardware encoder successfully initialized: 1920x1080 @ 60 FPS, 35 Mbps CBR.
[INFO]  Starting WebRtcServer on port 8080...
[INFO]  Signaling HTTP/WebSocket server listening on http://0.0.0.0:8080
[INFO]  Ready for streaming! Open http://localhost:8080 in browser.
```

### 2. Connect from Client Browser
1. On the host or another PC on the same LAN, open Google Chrome or Microsoft Edge.
2. Navigate to:
   ```
   http://<host-ip>:8080
   ```
3. The page loads `web/index.html` directly from the embedded C++ server and automatically initiates WebRTC peer connection.
4. The desktop video stream renders at 60 FPS with glass-to-glass latency under 20ms.

### 3. Verify Remote Control & Input Injection
* Move mouse over the video viewer: the host cursor moves in real-time.
* Click left/right/middle buttons: buttons click host applications.
* Scroll mouse wheel: scrolls host pages and windows.
* Type on the keyboard: keystrokes (alphanumeric, function keys, arrows, Enter, Backspace) are dispatched into the active host window.
* Click **"Capture Mouse"** for browser Pointer Lock mode (enables raw relative mouse control and captures Esc/Tab).
