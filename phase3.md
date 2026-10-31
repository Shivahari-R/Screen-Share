# Phase 3: Windows Multi-Seat Concurrency & Session Isolation

## Objective
Enable true simultaneous dual-user operation on a single Windows 10/11 machine. Configure Windows to allow two concurrent logged-in accounts without locking the console. Build a Windows Service daemon that logs in the secondary peer account into an independent background session (Session 2), attaches the virtual display from Phase 2, and spawns the Phase 1 streaming engine inside that session.

---

## Architecture & Technology Stack
* **Language**: C++20 (MSVC 2022)
* **Windows Terminal Services**: Windows Station (`winsta.dll`), Terminal Services API (`wtsapi32.lib`)
* **Process Token Impersonation**: `WTSQueryUserToken()`, `DuplicateTokenEx()`, `CreateProcessAsUserW()`
* **Multi-Session Engine**: Integration with open-source multi-session hooks (e.g., TermWrap / RDP Wrapper logic on `termsrv.dll`)
* **Host Architecture**: Windows Service (`HostService.exe`) managing worker process lifecycles

---

## Step-by-Step Implementation Tasks

### 1. Multi-Session Windows Concurrency (`scripts/setup_multiseat.bat`)
* Implement or script multi-session unlocking on Windows:
  * Consumer Windows client editions limit active interactive logins to a single session.
  * Utilize the memory-patching technique used by `TermWrap` (from Duo) or `RDPWrap` to patch `termsrv.dll` in RAM to permit concurrent user logins without modifying system files on disk.
* Create a dedicated local Windows user account for the peer (e.g., `LocalPeerUser`, member of `Users` group).

### 2. Host Windows Service (`HostService.cpp`)
* Implement a native Windows Service running under the `NT AUTHORITY\SYSTEM` account:
  * Listens for remote client connection requests on a secure TCP/WebSocket control port.
  * Checks if the `LocalPeerUser` session already exists using `WTSEnumerateSessionsW()`.
  * If no session exists, initiate session creation and logon via `WTSConnectSession` or scripted remote terminal session handshake.

### 3. Session Impersonation & Worker Spawner (`SessionSpawner.cpp`)
* Inside `HostService`, once the secondary session ID (e.g., `Session 2`) is active:
  * Obtain the user token: `WTSQueryUserToken(targetSessionId, &hUserToken)`.
  * Duplicate the token with `TOKEN_ALL_ACCESS` using `DuplicateTokenEx()`.
  * Set token session ID to `targetSessionId`.
  * Initialize `STARTUPINFOEX` with `lpDesktop = L"Winsta0\\Default"` to attach to the interactive window station of the secondary session.
  * Call `CreateProcessAsUserW()` to launch `StreamWorker.exe` (the Phase 1 & 2 capture/encoder executable) directly within the peer's security context.

### 4. Headless Session Display Attachment
* Ensure the Virtual Display Driver (Phase 2) attaches specifically to the desktop topology of Session 2.
* Verify that hardware acceleration (WDDM DirectX/Vulkan) is active in the background session without needing an active RDP client connected.

---

## Verification & Acceptance Criteria
1. Host user is logged in as `UserA` working on the physical monitor.
2. Launch `HostService.exe`.
3. Client initiates connection: `HostService` logs in `LocalPeerUser` into Session 2 in the background.
4. The client receives the interactive desktop stream of `LocalPeerUser`.
5. Run a simultaneous test:
   * Host user opens a game or browser on the physical monitor and moves the mouse.
   * Remote peer opens Blender or Unity in their client window and sculpts/navigates.
   * Both users work concurrently with zero cursor collision, zero window bleeding, and full GPU hardware acceleration.
