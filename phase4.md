# Phase 4: 3D Productivity Input, Audio Separation & LAN Auto-Discovery

## Objective
Elevate the multi-seat streaming stack into a production-grade remote workstation for heavy creative tools (Blender, Unity, Unreal Engine, CAD, DaVinci Resolve) and games. Implement raw relative mouse input, full keyboard shortcut passthrough, per-session audio streaming via WASAPI, and local network auto-discovery (mDNS).

---

## Architecture & Technology Stack
* **Language**: C++20 (MSVC 2022) / WebRTC / WebAssembly or C++ Native Client
* **Audio Capture & Codec**: Windows Core Audio API (WASAPI Loopback Capture) + `libopus`
* **Raw Input API**: Windows Raw Input (`WM_INPUT`, `RegisterRawInputDevices`)
* **Service Discovery**: mDNS / DNS-SD (`libmicrodns` or Bonjour SDK)
* **Client App**: Standalone Desktop Client (C++/SDL2 or Electron/WebRTC)

---

## Step-by-Step Implementation Tasks

### 1. 3D Viewport Mouse Orbiting & Raw Input (`RawInputHandler.cpp`)
* Standard cursor position forwarding causes mouse orbiting in Blender (Middle Mouse Button) and Unity (Right Mouse Button) to halt when reaching the screen boundary.
* Implement Relative Mouse Mode:
  * On the client app, request cursor pointer lock (`requestPointerLock()` in HTML5/JS or `SDL_SetRelativeMouseMode(SDL_TRUE)` in native client).
  * Send relative delta packets: `{ type: "mousedelta", dx: int, dy: int }`.
  * In the host `InputInjector`, construct `MOUSEINPUT` with `MOUSEEVENTF_MOVE` (without `MOUSEEVENTF_ABSOLUTE`) so 3D camera rotation spins continuously without hitting edges.

### 2. Complete Shortcut & Key Capture (`KeyboardHandler.cpp`)
* Prevent the peer's local laptop OS from intercepting crucial creative hotkeys (`Alt+Tab`, `Windows Key`, `Ctrl+Shift+Z`, Function keys `F1–F12`, and Numpad digits).
* In the client app:
  * Intercept `keydown` / `keyup` events at the lowest window hook level.
  * Map client hardware scan codes directly to Windows Virtual-Key codes.
  * Inject events via `SendInput()` with `KEYEVENTF_SCANCODE` for 100% native compatibility across all games and DCC tools.

### 3. Per-Session Audio Isolation (`AudioStreamer.cpp`)
* Prevent the peer's application sound from playing over the host's physical speakers, and vice-versa.
* Implementation:
  * In Session 2, identify the session's active render endpoint using `IMMDeviceEnumerator::GetDefaultAudioEndpoint()`.
  * Initialize an `IAudioClient` in `AUDCLNT_STREAMFLAGS_LOOPBACK` mode to capture PCM audio samples generated strictly inside Session 2.
  * Encode raw PCM audio using `libopus` (48 kHz stereo, 128 kbps).
  * Package Opus audio packets into a WebRTC Audio Track alongside the video stream.

### 4. Zero-Config LAN Discovery (`LanDiscovery.cpp`)
* Eliminate manual IP address entry for office peers.
* On the host:
  * Broadcast service announcement over mDNS: `_gpushare._tcp.local` on port 8080 with metadata `{ "name": "Host-Rig", "gpu": "RTX-3080", "status": "available" }`.
* On the client app:
  * Listen for local `_gpushare._tcp.local` services.
  * Display a simple "Connect to Host-Rig" button with 1-click pairing.

---

## Verification & Acceptance Criteria
1. The peer opens the client app; the host appears automatically in the LAN server list.
2. The peer clicks "Connect" and enters the remote session.
3. In Blender:
   * Holding Middle Mouse Button orbits the 3D viewport smoothly for 360+ degrees without cursor locking or edge clipping.
   * Shortcut keys (`G`, `R`, `S`, `Alt+Click`, `Tab`, Numpad views) behave exactly like a local workstation.
4. In Unity Editor:
   * Right-click flythrough mode operates with zero hitching.
5. Audio check:
   * Peer plays a video or tests audio inside Session 2; audio plays through the laptop speakers.
   * Host plays music on Session 1; audio plays through host headphones. Zero cross-bleed between sessions.
