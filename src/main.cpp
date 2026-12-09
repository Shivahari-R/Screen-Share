#include "Common.h"
#include "DxgiCapturer.h"
#include "NvencEncoder.h"
#include "WebRtcServer.h"

#include <csignal>
#include <condition_variable>
#include <filesystem>

namespace {
std::atomic<bool> g_running{true};

BOOL WINAPI ConsoleCtrlHandler(DWORD ctrlType) {
    if (ctrlType == CTRL_C_EVENT || ctrlType == CTRL_CLOSE_EVENT || ctrlType == CTRL_SHUTDOWN_EVENT) {
        LOG_INFO("Shutdown signal received. Exiting streaming loop...");
        g_running.store(false);
        return TRUE;
    }
    return FALSE;
}

std::string ResolveWebRoot() {
    wchar_t exePath[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len > 0) {
        std::filesystem::path exeDir = std::filesystem::path(exePath).parent_path();
        std::filesystem::path localWeb = exeDir / "web";
        if (std::filesystem::exists(localWeb / "index.html")) {
            return localWeb.string();
        }
    }
    return "web";
}
}

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::cout << R"(
===================================================================
   ___ _____ _   _ ____  _   _ 
  |  _ \ ____| \ | |  _ \| | | |
  | |_) |  _| |  \| | | | | | | |   Ultra-Low Latency Streaming Engine
  |  _ <| |___| |\  | |_| | |_| |   DirectX 11 + NVENC + WebRTC
  |_| \_\_____|_| \_|____/ \___/    Phase 1 Core Architecture
===================================================================
)" << std::endl;

    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);

    const uint16_t port = 8080;
    const uint32_t targetBitrateBps = 20'000'000; // 20 Mbps CBR with single-frame VBV

    try {
        // Elevate process & main thread priority for real-time frame pacing
        SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

        // 1. Initialize Screen Capture via DXGI Desktop Duplication on NVIDIA GPU
        rendu::DxgiCapturer capturer;
        if (!capturer.Initialize()) {
            LOG_ERROR("Failed to initialize DXGI capture engine.");
            return 1;
        }

        uint32_t width = capturer.GetWidth();
        uint32_t height = capturer.GetHeight();
        uint32_t targetFps = std::clamp(capturer.GetRefreshRate(), 60u, 144u);

        // 2. Initialize Hardware NVENC Encoder
        rendu::NvencEncoder encoder;
        if (!encoder.Initialize(capturer.GetDevice(), width, height, targetBitrateBps, targetFps)) {
            LOG_ERROR("Failed to initialize NVENC hardware encoder.");
            return 1;
        }

        // 3. Initialize WebRTC Signaling and Transport Server
        std::string webRoot = ResolveWebRoot();
        rendu::WebRtcServer server(port, webRoot);

        // Latest-frame mailbox for pipelined cross-adapter capture -> encode
        struct FrameMailbox {
            std::mutex mtx;
            std::condition_variable cv;
            std::vector<uint8_t> latestBuffer;
            uint64_t timestampUs = 0;
            bool hasFrame = false;
            bool keyframeWake = false;
        } mailbox;

        server.SetKeyframeCallback([&encoder, &mailbox]() {
            encoder.RequestKeyframe();
            {
                std::lock_guard<std::mutex> lock(mailbox.mtx);
                mailbox.keyframeWake = true;
            }
            mailbox.cv.notify_one();
        });

        if (!server.Start()) {
            LOG_ERROR("Failed to start WebRTC / HTTP server on port " << port);
            return 1;
        }

        LOG_INFO("Ready for streaming (" << targetFps << " Hz VSync-paced)! Open http://localhost:" << port << " in browser.");
        {
            char hostName[256]{};
            if (gethostname(hostName, sizeof(hostName)) == 0) {
                addrinfo hints{};
                hints.ai_family = AF_INET;
                hints.ai_socktype = SOCK_STREAM;
                addrinfo* res = nullptr;
                if (getaddrinfo(hostName, nullptr, &hints, &res) == 0 && res) {
                    for (addrinfo* p = res; p != nullptr; p = p->ai_next) {
                        auto* sin = reinterpret_cast<sockaddr_in*>(p->ai_addr);
                        char ipBuf[INET_ADDRSTRLEN]{};
                        inet_ntop(AF_INET, &sin->sin_addr, ipBuf, sizeof(ipBuf));
                        if (std::string(ipBuf) != "127.0.0.1") {
                            LOG_INFO("Phone / LAN URL: http://" << ipBuf << ":" << port);
                        }
                    }
                    freeaddrinfo(res);
                }
            }
        }

        // High resolution timer setup
        timeBeginPeriod(1);

        uint64_t totalFramesCaptured = 0;
        uint64_t totalFramesEncoded = 0;
        uint64_t totalBytesSent = 0;

        auto lastStatsTime = std::chrono::steady_clock::now();
        uint64_t framesSinceStats = 0;
        uint64_t bytesSinceStats = 0;
        uint64_t totalEncodeUs = 0;

        const uint64_t streamStartUs = rendu::GetTimestampUs();
        const uint32_t acquireTimeoutMs = std::max(4u, 1000u / targetFps);

        // Launch dedicated capture thread when running cross-adapter pipeline so
        // iGPU readback runs concurrently with NVIDIA NVENC encode + WebRTC SRTP send.
        std::thread captureThread;
        if (capturer.IsCrossAdapter()) {
            captureThread = std::thread([&]() {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
                std::vector<uint8_t> localBuf;
                uint64_t tsUs = 0;

                while (g_running.load()) {
                    if (!server.HasActiveClients()) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(25));
                        continue;
                    }

                    if (capturer.CaptureToStagingBuffer(localBuf, tsUs, acquireTimeoutMs)) {
                        {
                            std::lock_guard<std::mutex> lock(mailbox.mtx);
                            std::swap(mailbox.latestBuffer, localBuf);
                            mailbox.timestampUs = tsUs;
                            mailbox.hasFrame = true;
                        }
                        mailbox.cv.notify_one();
                    }
                }
            });
        }

        std::vector<uint8_t> encodeUploadBuf;
        std::vector<uint8_t> bitstream;
        rendu::FrameData frameData;

        while (g_running.load()) {
            if (!server.HasActiveClients()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
                continue;
            }

            bool readyToEncode = false;
            uint64_t frameTimestampUs = 0;

            if (capturer.IsCrossAdapter()) {
                std::unique_lock<std::mutex> lock(mailbox.mtx);
                mailbox.cv.wait_for(lock, std::chrono::milliseconds(acquireTimeoutMs), [&]() {
                    return mailbox.hasFrame || mailbox.keyframeWake || !g_running.load();
                });

                if (!g_running.load()) break;

                if (mailbox.hasFrame) {
                    std::swap(encodeUploadBuf, mailbox.latestBuffer);
                    frameTimestampUs = mailbox.timestampUs;
                    mailbox.hasFrame = false;
                    mailbox.keyframeWake = false;
                    lock.unlock();

                    if (capturer.UploadStagingBuffer(encodeUploadBuf)) {
                        frameData.texture = capturer.GetPersistentTexture();
                        frameData.timestampUs = frameTimestampUs;
                        frameData.hasNewFrame = true;
                        readyToEncode = true;
                    }
                } else if (mailbox.keyframeWake || encoder.HasPendingKeyframeRequest()) {
                    mailbox.keyframeWake = false;
                    lock.unlock();
                    if (capturer.GetLastFrame(frameData)) {
                        frameTimestampUs = frameData.timestampUs;
                        readyToEncode = true;
                    }
                }
            } else {
                // Single-adapter: zero-copy directly inside NVIDIA VRAM
                bool acquired = capturer.AcquireFrame(frameData, acquireTimeoutMs);
                if ((!acquired || !frameData.hasNewFrame) && encoder.HasPendingKeyframeRequest()) {
                    acquired = capturer.GetLastFrame(frameData);
                }
                if (acquired && frameData.hasNewFrame) {
                    frameTimestampUs = frameData.timestampUs;
                    readyToEncode = true;
                }
            }

            if (readyToEncode && frameData.texture) {
                totalFramesCaptured++;

                uint64_t encodeStartUs = rendu::GetTimestampUs();

                // Zero-copy encode from Direct3D 11 VRAM texture
                bool encoded = encoder.EncodeFrame(frameData.texture.Get(), bitstream);
                if (encoded && !bitstream.empty()) {
                    uint64_t encodeDurationUs = rendu::GetTimestampUs() - encodeStartUs;
                    totalEncodeUs += encodeDurationUs;

                    totalFramesEncoded++;
                    totalBytesSent += bitstream.size();
                    bytesSinceStats += bitstream.size();
                    framesSinceStats++;

                    // Transmit NAL units over WebRTC H.264 track with monotonic timestamp
                    uint64_t relTimestampUs = (frameTimestampUs >= streamStartUs)
                                                  ? (frameTimestampUs - streamStartUs)
                                                  : 0;
                    server.SendVideoFrame(bitstream.data(), bitstream.size(), relTimestampUs);
                }
            }

            // Periodic performance reporting
            auto now = std::chrono::steady_clock::now();
            auto statsElapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastStatsTime).count();
            if (statsElapsed >= 5000) {
                double currentFps = (framesSinceStats * 1000.0) / statsElapsed;
                double currentMbps = (bytesSinceStats * 8.0) / (statsElapsed * 1000.0);
                double avgEncodeMs = framesSinceStats > 0 ? (totalEncodeUs / (framesSinceStats * 1000.0)) : 0.0;
                size_t activePeers = server.GetClientCount();

                LOG_INFO("[Stats] Stream: " << std::fixed << std::setprecision(1) << currentFps << " FPS | "
                         << currentMbps << " Mbps | NVENC Latency: " << std::setprecision(2) << avgEncodeMs
                         << " ms | Peers: " << activePeers << " | Frames: " << totalFramesEncoded);

                framesSinceStats = 0;
                bytesSinceStats = 0;
                totalEncodeUs = 0;
                lastStatsTime = now;
            }
        }

        mailbox.cv.notify_all();
        if (captureThread.joinable()) {
            captureThread.join();
        }

        timeEndPeriod(1);

        LOG_INFO("Stopping services...");
        server.Stop();
        encoder.Shutdown();
        LOG_INFO("Engine shutdown cleanly.");

    } catch (const std::exception& e) {
        LOG_ERROR("Fatal application exception: " << e.what());
        return 1;
    }

    return 0;
}
