# Phase 1: Core GPU Capture, Hardware Encoding & Low-Latency Streaming

## Objective
Build the foundational streaming loop in C++20 on Windows 10/11. The application captures desktop frames from the NVIDIA GPU, encodes them with NVENC (H.264/HEVC), streams the video over WebRTC with sub-20ms latency, and injects mouse/keyboard input received from a client browser.

---

## Architecture & Technology Stack
* **Language**: C++20 (MSVC 2022)
* **Screen Capture**: DXGI Desktop Duplication API (`IDXGIOutputDuplication`)
* **Hardware Video Encoder**: NVIDIA Video Codec SDK (NVENC) or FFmpeg (`libavcodec` with `h264_nvenc`)
* **Network Transport**: `libdatachannel` (C++ WebRTC library for peer-to-peer data/video)
* **Input Injection**: Win32 `SendInput()` API
* **Client**: Single-file HTML5/JS WebRTC player (runs in Chrome/Edge on LAN)

---

## Step-by-Step Implementation Tasks

### 1. Direct GPU Frame Capture (`DxgiCapturer.cpp`)
* Initialize a DirectX 11 device (`D3D11CreateDevice`) targeting the high-performance NVIDIA adapter.
* Query `IDXGIOutput1` from the primary adapter and call `DuplicateOutput()` to obtain an `IDXGIOutputDuplication` interface.
* In the capture loop:
  * Call `AcquireNextFrame()` with a 16ms timeout (for 60 FPS target).
  * Access the desktop frame surface (`ID3D11Texture2D`).
  * If the frame has not updated, skip encoding to save GPU cycles.
  * Release the frame immediately with `ReleaseFrame()`.

### 2. Hardware Encoding with Zero-Copy (`NvencEncoder.cpp`)
* Initialize NVENC session using the Direct3D 11 device pointer directly (zero-copy GPU VRAM encoding).
* Configure low-latency real-time parameters:
  * Preset: `NV_ENC_PRESET_P1_GUID` (Fastest / Lowest Latency)
  * Tuning Info: `NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY`
  * Rate Control: Constant Bitrate (CBR) at 30–50 Mbps
  * GOP Length / Keyframe interval: Infinite (intra-refresh or IDR on demand)
  * Repeat SPS/PPS: Enabled on every IDR frame
* Feed the `ID3D11Texture2D` texture into NVENC and output H.264 Annex-B NAL units.

### 3. WebRTC Streaming & Input Handling (`WebRtcServer.cpp`)
* Integrate `libdatachannel` to manage WebSockets signaling on port `8080` and WebRTC PeerConnections.
* Create a H.264 Video Track and packetize NAL units into RTP packets.
* Open an unreliable WebRTC DataChannel named `"input"`:
  * Parse incoming JSON or binary input packets: `{ type: "mousemove"|"mousedown"|"keydown", ... }`.
  * Convert client coordinates to normalized desktop coordinates ($0$ to $65535$).
  * Dispatch input events using Win32 `SendInput()`.

### 4. Minimal Web Client (`web/index.html`)
* Build a responsive HTML5 page with a `<video id="remoteVideo" autoplay playsinline>` element.
* Connect to `ws://<host-ip>:8080`, exchange SDP Offer/Answer and ICE candidates.
* Listen for local `mousemove`, `mousedown`, `mouseup`, `keydown`, `keyup` events and transmit them over the `"input"` DataChannel.

---

## Verification & Acceptance Criteria
1. Launch the server executable on the Windows host with an NVIDIA GPU.
2. Open `http://<host-ip>:8080` on another machine on the LAN.
3. The video stream displays the host desktop at 1080p @ 60 FPS with glass-to-glass latency under 25ms.
4. Clicking and typing inside the browser moves the host cursor and types into host applications.
