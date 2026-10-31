# Phase 2: Headless Virtual Display Driver (VDD) Integration

## Objective
Decouple the video stream from the host's physical monitor. By integrating a software-defined Indirect Display Driver (IDD), the server creates an isolated, headless virtual monitor (e.g. 1920x1080 @ 60/120Hz). The capture loop from Phase 1 is updated to capture strictly this virtual screen, leaving the physical monitor completely unaffected by remote activity.

---

## Architecture & Technology Stack
* **Language**: C++20 (MSVC 2022)
* **Display Driver**: Microsoft Indirect Display Driver (IDD) architecture or open-source `Virtual-Display-Driver` (IddSampleDriver fork)
* **Display Control**: Windows Display API (`ChangeDisplaySettingsEx`, `EnumDisplayDevices`, `EnumDisplayMonitors`)
* **Capture Layer**: Updated `DxgiCapturer` from Phase 1 targeting non-primary `IDXGIOutput`

---

## Step-by-Step Implementation Tasks

### 1. Driver Installation & Integration (`scripts/install_driver.bat`)
* Reference the Microsoft `IddSampleDriver` or MikeTheTech's `Virtual-Display-Driver` release files (`usbmmidd.inf` / `IddSampleDriver.inf`).
* Provide automated installation and removal scripts using `pnputil.exe` or `devcon.exe`:
  ```cmd
  pnputil /add-driver IddSampleDriver.inf /install
  ```
* Include certificate staging for driver test-signing mode if deploying locally during development.

### 2. Programmatic Display Controller (`DisplayManager.cpp`)
* Implement a C++ controller that exposes:
  * `bool EnableVirtualDisplay(int width, int height, int refreshRate);`
  * `void DisableVirtualDisplay();`
  * `std::string GetVirtualDisplayDeviceName();`
* Implement driver communication via IOCTL control codes (or the driver's custom named pipe / registry interface) to dynamically plug in the virtual monitor when a client connects, and unplug it when the client disconnects.
* Verify the virtual monitor registers properly with the Windows Desktop Window Manager (DWM).

### 3. Targeted DXGI Capture Refactoring (`DxgiCapturer.cpp`)
* Modify the Phase 1 capture pipeline:
  * Enumerate all `IDXGIAdapter1` interfaces on the system.
  * For each adapter, enumerate all `IDXGIOutput` devices.
  * Query `DXGI_OUTPUT_DESC` to inspect the `DeviceName` string (matching the virtual display adapter, e.g., `\\.\DISPLAY2`).
  * Call `DuplicateOutput()` specifically on the virtual `IDXGIOutput` handle.
* Adjust mouse coordinate mapping:
  * Map incoming WebRTC client coordinates ($0$ to $1$) to the virtual display's specific desktop bounding rectangle (`rcMonitor`), ensuring injected clicks never cross over onto the physical display.

---

## Verification & Acceptance Criteria
1. Run the Phase 2 server.
2. Verify in Windows Display Settings (`ms-settings:display`) that a secondary virtual monitor appears as "Display 2".
3. Connect from the client browser:
   * The client sees the empty secondary desktop.
   * Moving the mouse in the browser moves the cursor on the virtual display only; the cursor on the physical display remains stationary.
4. Drag a window (or launch Blender/Unity) onto the virtual monitor: the application renders smoothly in the remote client while the host user continues working on Display 1.
5. Disconnect the client: the virtual display automatically unplugs, and Windows reverts to single-monitor configuration.
