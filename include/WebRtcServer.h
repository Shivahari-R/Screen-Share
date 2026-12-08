#pragma once

#include "Common.h"
#include "SignalingHttpServer.h"
#include "InputInjector.h"

#include <rtc/rtc.hpp>
#include <nlohmann/json.hpp>
#include <unordered_map>

namespace rendu {

class WebRtcServer {
public:
    using KeyframeRequestCallback = std::function<void()>;

    WebRtcServer(uint16_t port = 8080, std::string webRoot = "web");
    ~WebRtcServer();

    WebRtcServer(const WebRtcServer&) = delete;
    WebRtcServer& operator=(const WebRtcServer&) = delete;

    // Starts signaling HTTP/WebSocket server and initializes WebRTC subsystem
    bool Start();

    // Stops server and cleans up all active peer connections
    void Stop();

    // Packetizes and streams H.264 Annex-B NAL units to all connected WebRTC peers
    void SendVideoFrame(const uint8_t* data, size_t size, uint64_t timestampUs);

    // Registers callback invoked when a client connects or sends RTCP PLI
    void SetKeyframeCallback(KeyframeRequestCallback callback) {
        m_onKeyframeRequest = std::move(callback);
    }

    bool HasActiveClients() const;
    size_t GetClientCount() const;

private:
    struct PeerSession {
        std::shared_ptr<WsConnection> ws;
        std::shared_ptr<rtc::PeerConnection> pc;
        std::shared_ptr<rtc::Track> videoTrack;
        std::shared_ptr<rtc::DataChannel> inputChannel;
        std::shared_ptr<rtc::RtpPacketizationConfig> rtpConfig;
        std::shared_ptr<rtc::H264RtpPacketizer> packetizer;
        std::atomic<bool> isReady{false};
        std::atomic<bool> trackOpen{false};
    };

    void OnClientConnected(std::shared_ptr<WsConnection> ws);
    void OnClientDisconnected(std::shared_ptr<WsConnection> ws);
    void OnSignalingMessage(std::shared_ptr<WsConnection> ws, const std::string& message);

    void HandleRequest(std::shared_ptr<WsConnection> ws);
    void HandleAnswer(std::shared_ptr<WsConnection> ws, const std::string& sdp);
    void HandleCandidate(std::shared_ptr<WsConnection> ws, const std::string& candidate, const std::string& mid);

    uint16_t m_port;
    std::string m_webRoot;
    std::unique_ptr<SignalingHttpServer> m_signalingServer;
    InputInjector m_inputInjector;
    KeyframeRequestCallback m_onKeyframeRequest;

    mutable std::mutex m_peersMutex;
    std::unordered_map<SOCKET, std::shared_ptr<PeerSession>> m_peers;
};

} // namespace rendu

