# Screen-Share

A lightweight, ultra-low-latency LAN screen mirroring server for Windows built in C++20. **Screen-Share** captures your primary display directly from GPU memory using DXGI Desktop Duplication, encodes frames in hardware via NVIDIA NVENC, and streams real-time video to any browser on your local network over WebRTC.

Unlike full remote desktop tools, **Screen-Share** is strictly **view-only mirroring**—it does not inject remote mouse or keyboard input, create virtual displays, or modify Windows user sessions.

---

## Key Features

* **Hardware Video Encoding**: Encodes frames on dedicated NVIDIA NVENC silicon (`NV_ENC_PRESET_P1_GUID`, `ULTRA_LOW_LATENCY`, CBR) to emit H.264 Annex-B NAL units with minimal CPU overhead.
* **Sub-25ms WebRTC Streaming**: Streams RTP video packets over WebRTC using `libdatachannel` with built-in HTTP/WebSocket signaling on port `8080`.
* **Zero-Install Browser Client**: Viewers connect from any laptop, tablet, or phone on the LAN by opening `http://<host-ip>:8080` in Chrome, Edge, or Safari.
* **View-Only Isolation**: Strictly mirrors the host screen without accepting remote cursor or keyboard control.

---

## Project Structure

```text
Screen-Share/
├── include/
│   ├── Common.h                 # Shared types, logging, and COM helpers
│   ├── DxgiCapturer.h           # DXGI Desktop Duplication interface
│   ├── NvencEncoder.h           # Zero-copy D3D11-to-NVENC encoder wrapper
│   ├── SignalingHttpServer.h    # Embedded HTTP & WebSocket signaling server
│   └── WebRtcServer.h           # libdatachannel PeerConnection & RTP video track
├── src/
│   ├── DxgiCapturer.cpp
│   ├── NvencEncoder.cpp
│   ├── WebRtcServer.cpp
│   └── main.cpp                 # Capture -> Encode -> Stream loop
├── third_party/
│   └── nvenc/
│       └── nvEncodeAPI.h        # NVIDIA Video Codec SDK header
├── web/
│   └── index.html               # Single-file HTML5 WebRTC mirror viewer
├── .gitignore
└── CMakeLists.txt
```

---

## Requirements

* **OS**: Windows 10 or Windows 11 (64-bit)
* **GPU**: NVIDIA GPU with NVENC support (GTX 16xx / RTX 20xx or newer recommended)
* **Toolchain**: Visual Studio 2022 (MSVC C++20) and CMake 3.20+
* **Dependencies**: `libdatachannel` (managed via CMake / `vcpkg`), DirectX 11 (`d3d11.lib`, `dxgi.lib`)

---

## Build Instructions

Open **Developer PowerShell for VS 2022** (or ensure `cmake` is in your system `PATH`) and run:

```powershell
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

---

## Usage

1. **Start the Host Server**:
   Run the compiled executable from `build\Release\`:
   ```powershell
   .\build\Release\rendu.exe
   ```
   *(Ensure Windows Firewall allows inbound TCP/UDP traffic on port `8080` for your local private network.)*

2. **Find Your Host LAN IP**:
   ```powershell
   ipconfig
   ```
   Note your local IPv4 address (e.g., `192.168.1.42`).

3. **Connect from Any Peer Device**:
   Open a browser on another device on the same Wi-Fi/Ethernet network and navigate to:
   ```text
   http://your.ip:8080
   ```
   The mirrored screen will begin streaming automatically at 60 FPS.

---

## Architecture Pipeline

```text
[Host Desktop]
     │  IDXGIOutputDuplication (Zero-Copy ID3D11Texture2D in VRAM)
     ▼
[DxgiCapturer] ──> [NvencEncoder (H.264 Annex-B)] ──> [WebRtcServer (RTP)]
                                                              │
                                                              ▼ (LAN / Port 8080)
                                                    [Peer Browser (index.html)]
```
