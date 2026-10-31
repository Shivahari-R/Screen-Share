#include "Common.h"
#include "DxgiCapturer.h"
#include "NvencEncoder.h"
#include "WebRtcServer.h"

#include <csignal>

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
}

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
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
    const uint32_t targetFps = 60;
    const uint32_t targetBitrateBps = 35'000'000; // 35 Mbps CBR
    const double targetFrameTimeMs = 1000.0 / targetFps;

    try {
        // 1. Initialize Screen Capture via DXGI Desktop Duplication on NVIDIA GPU
        rendu::DxgiCapturer capturer;
        if (!capturer.Initialize()) {
            LOG_ERROR("Failed to initialize DXGI capture engine.");
            return 1;
        }

        uint32_t width = capturer.GetWidth();
        uint32_t height = capturer.GetHeight();

        // 2. Initialize Hardware NVENC Encoder
        rendu::NvencEncoder encoder;
        if (!encoder.Initialize(capturer.GetDevice(), width, height, targetBitrateBps, targetFps)) {
            LOG_ERROR("Failed to initialize NVENC hardware encoder.");
            return 1;
        }

        // 3. Initialize WebRTC Signaling and Transport Server
        rendu::WebRtcServer server(port, "web");
        server.SetKeyframeCallback([&encoder]() {
            encoder.RequestKeyframe();
        });

        if (!server.Start()) {
            LOG_ERROR("Failed to start WebRTC / HTTP server on port " << port);
            return 1;
        }

        LOG_INFO("Ready for streaming! Open http://localhost:" << port << " in browser.");

        // High resolution timer setup for smooth 60 FPS pacing
        timeBeginPeriod(1);

        uint64_t totalFramesCaptured = 0;
        uint64_t totalFramesEncoded = 0;
        uint64_t totalBytesSent = 0;

        auto lastStatsTime = std::chrono::steady_clock::now();
        uint64_t framesSinceStats = 0;
        uint64_t bytesSinceStats = 0;
        uint64_t totalEncodeUs = 0;

        std::vector<uint8_t> bitstream;
        rendu::FrameData frameData;

        while (g_running.load()) {
            auto frameStart = std::chrono::steady_clock::now();

            // When no clients are connected, sleep to conserve GPU power
            if (!server.HasActiveClients()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }

            // Acquire next desktop frame (16ms timeout for 60 FPS target)
            bool acquired = capturer.AcquireFrame(frameData, 16);
            if (acquired && frameData.hasNewFrame) {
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

                    // Transmit NAL units over WebRTC H.264 track
                    server.SendVideoFrame(bitstream.data(), bitstream.size());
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

            // Precise 60 FPS frame pacing
            auto frameEnd = std::chrono::steady_clock::now();
            double frameDurationMs = std::chrono::duration<double, std::milli>(frameEnd - frameStart).count();
            double sleepRemainderMs = targetFrameTimeMs - frameDurationMs;

            if (sleepRemainderMs > 1.0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(static_cast<int>(sleepRemainderMs)));
            }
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
