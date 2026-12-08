#include "WebRtcServer.h"

namespace rendu {

using json = nlohmann::json;

WebRtcServer::WebRtcServer(uint16_t port, std::string webRoot)
    : m_port(port), m_webRoot(std::move(webRoot)) {
    // Configure libdatachannel log level
    rtc::InitLogger(rtc::LogLevel::Warning);
}

WebRtcServer::~WebRtcServer() {
    Stop();
}

bool WebRtcServer::Start() {
    LOG_INFO("Starting WebRtcServer on port " << m_port << "...");

    m_signalingServer = std::make_unique<SignalingHttpServer>(m_port, m_webRoot);

    m_signalingServer->OnWsConnect([this](std::shared_ptr<WsConnection> ws) {
        OnClientConnected(ws);
    });

    m_signalingServer->OnWsDisconnect([this](std::shared_ptr<WsConnection> ws) {
        OnClientDisconnected(ws);
    });

    m_signalingServer->OnWsMessage([this](std::shared_ptr<WsConnection> ws, const std::string& msg) {
        OnSignalingMessage(ws, msg);
    });

    return m_signalingServer->Start();
}

void WebRtcServer::Stop() {
    LOG_INFO("Stopping WebRtcServer...");

    if (m_signalingServer) {
        m_signalingServer->Stop();
    }

    std::lock_guard<std::mutex> lock(m_peersMutex);
    for (auto& [sock, peer] : m_peers) {
        if (peer->pc) {
            peer->pc->close();
        }
    }
    m_peers.clear();
}

void WebRtcServer::OnClientConnected(std::shared_ptr<WsConnection> ws) {
    LOG_INFO("Signaling client connected from " << ws->GetClientIp());
    auto session = std::make_shared<PeerSession>();
    session->ws = ws;

    std::lock_guard<std::mutex> lock(m_peersMutex);
    m_peers[ws->GetSocket()] = session;
}

void WebRtcServer::OnClientDisconnected(std::shared_ptr<WsConnection> ws) {
    LOG_INFO("Signaling client disconnected from " << ws->GetClientIp());
    std::shared_ptr<PeerSession> session;
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        auto it = m_peers.find(ws->GetSocket());
        if (it != m_peers.end()) {
            session = it->second;
            m_peers.erase(it);
        }
    }

    if (session && session->pc) {
        session->pc->close();
    }
}

void WebRtcServer::OnSignalingMessage(std::shared_ptr<WsConnection> ws, const std::string& message) {
    try {
        auto j = json::parse(message);
        std::string type = j.value("type", "");

        if (type == "request") {
            HandleRequest(ws);
        } else if (type == "answer") {
            std::string sdp = j.value("sdp", "");
            HandleAnswer(ws, sdp);
        } else if (type == "candidate") {
            std::string cand = j.value("candidate", "");
            std::string mid = j.value("sdpMid", "");
            HandleCandidate(ws, cand, mid);
        }
    } catch (const std::exception& e) {
        LOG_WARN("Malformed signaling JSON from client: " << e.what());
    }
}

void WebRtcServer::HandleRequest(std::shared_ptr<WsConnection> ws) {
    LOG_INFO("Received stream request from client " << ws->GetClientIp() << "; creating SDP Offer...");

    std::shared_ptr<PeerSession> session;
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        auto it = m_peers.find(ws->GetSocket());
        if (it != m_peers.end()) {
            session = it->second;
        }
    }

    if (!session) return;

    if (session->pc) {
        session->pc->close();
        session->isReady = false;
        session->trackOpen = false;
    }

    rtc::Configuration config;
    config.iceServers.emplace_back("stun:stun.l.google.com:19302");
    config.disableAutoNegotiation = true;

    session->pc = std::make_shared<rtc::PeerConnection>(config);

    // Setup H.264 SendOnly Video Track
    const uint8_t payloadType = 96;
    const uint32_t ssrc = 1;
    const std::string cname = "rendu-screen";
    const std::string msid = "rendu-stream";

    rtc::Description::Video video("video", rtc::Description::Direction::SendOnly);
    video.addH264Codec(payloadType);
    video.addSSRC(ssrc, cname, msid, cname);
    video.addExtMap(rtc::Description::Media::ExtMap(
        1, "http://www.webrtc.org/experiments/rtp-hdrext/playout-delay",
        rtc::Description::Direction::SendOnly));
    auto track = session->pc->addTrack(video);
    session->videoTrack = track;

    auto rtpConfig = std::make_shared<rtc::RtpPacketizationConfig>(
        ssrc, cname, payloadType, rtc::H264RtpPacketizer::ClockRate
    );
    rtpConfig->playoutDelayId = 1;
    rtpConfig->playoutDelayMin = 0;
    rtpConfig->playoutDelayMax = 0;
    session->rtpConfig = rtpConfig;

    auto packetizer = std::make_shared<rtc::H264RtpPacketizer>(
        rtc::NalUnit::Separator::StartSequence, rtpConfig
    );
    session->packetizer = packetizer;

    auto srReporter = std::make_shared<rtc::RtcpSrReporter>(rtpConfig);
    packetizer->addToChain(srReporter);

    auto nackResponder = std::make_shared<rtc::RtcpNackResponder>();
    packetizer->addToChain(nackResponder);

    auto pliHandler = std::make_shared<rtc::PliHandler>([this]() {
        LOG_INFO("RTCP PLI keyframe request received from peer.");
        if (m_onKeyframeRequest) {
            m_onKeyframeRequest();
        }
    });
    packetizer->addToChain(pliHandler);
    track->setMediaHandler(packetizer);

    track->onOpen([this, session]() {
        LOG_INFO("Video track opened for peer " << session->ws->GetClientIp() << "! Requesting IDR keyframe...");
        session->trackOpen = true;
        if (m_onKeyframeRequest) {
            m_onKeyframeRequest();
        }
    });

    track->onClosed([session]() {
        session->trackOpen = false;
    });

    // Create unreliable DataChannel for low-latency input events
    rtc::DataChannelInit dcInit{};
    dcInit.reliability.unordered = true;
    dcInit.reliability.maxRetransmits = 0;
    auto dc = session->pc->createDataChannel("input", dcInit);
    session->inputChannel = dc;

    dc->onOpen([session]() {
        LOG_INFO("DataChannel 'input' opened for peer " << session->ws->GetClientIp());
    });

    dc->onMessage([this](auto msg) {
        if (std::holds_alternative<std::string>(msg)) {
            m_inputInjector.ProcessInputPacket(std::get<std::string>(msg));
        }
    });

    session->pc->onLocalCandidate([ws](rtc::Candidate candidate) {
        json j = {
            { "type", "candidate" },
            { "candidate", candidate.candidate() },
            { "sdpMid", candidate.mid() }
        };
        ws->Send(j.dump());
    });

    session->pc->onLocalDescription([ws](rtc::Description desc) {
        json j = {
            { "type", desc.typeString() },
            { "sdp", desc.generateSdp() }
        };
        ws->Send(j.dump());
    });

    session->pc->onStateChange([this, session](rtc::PeerConnection::State state) {
        LOG_INFO("PeerConnection state: " << state);
        if (state == rtc::PeerConnection::State::Connected) {
            session->isReady = true;
            LOG_INFO("WebRTC PeerConnection established! Triggering immediate IDR keyframe...");
            if (m_onKeyframeRequest) {
                m_onKeyframeRequest();
            }
        } else if (state == rtc::PeerConnection::State::Disconnected ||
                   state == rtc::PeerConnection::State::Failed ||
                   state == rtc::PeerConnection::State::Closed) {
            session->isReady = false;
            session->trackOpen = false;
        }
    });

    // Generate and emit local SDP Offer
    session->pc->setLocalDescription();
}

void WebRtcServer::HandleAnswer(std::shared_ptr<WsConnection> ws, const std::string& sdp) {
    LOG_INFO("Received SDP Answer from client " << ws->GetClientIp());

    std::shared_ptr<PeerSession> session;
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        auto it = m_peers.find(ws->GetSocket());
        if (it != m_peers.end()) {
            session = it->second;
        }
    }

    if (session && session->pc) {
        session->pc->setRemoteDescription(rtc::Description(sdp, "answer"));
    }
}

void WebRtcServer::HandleCandidate(std::shared_ptr<WsConnection> ws, const std::string& candidate, const std::string& mid) {
    std::shared_ptr<PeerSession> session;
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        auto it = m_peers.find(ws->GetSocket());
        if (it != m_peers.end()) {
            session = it->second;
        }
    }

    if (session && session->pc && !candidate.empty()) {
        session->pc->addRemoteCandidate(rtc::Candidate(candidate, mid));
    }
}

void WebRtcServer::SendVideoFrame(const uint8_t* data, size_t size, uint64_t timestampUs) {
    if (!data || size == 0) return;

    std::vector<std::shared_ptr<rtc::Track>> activeTracks;
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        activeTracks.reserve(m_peers.size());
        for (const auto& [sock, peer] : m_peers) {
            if ((peer->isReady || peer->trackOpen) && peer->videoTrack && peer->videoTrack->isOpen()) {
                activeTracks.push_back(peer->videoTrack);
            }
        }
    }

    if (activeTracks.empty()) return;

    const rtc::FrameInfo frameInfo(std::chrono::duration<double, std::micro>(static_cast<double>(timestampUs)));
    const auto* bytePtr = reinterpret_cast<const rtc::byte*>(data);

    for (size_t i = 0; i < activeTracks.size(); ++i) {
        try {
            activeTracks[i]->sendFrame(bytePtr, size, frameInfo);
        } catch (const std::exception& e) {
            LOG_WARN("Exception sending video frame: " << e.what());
        }
    }
}

bool WebRtcServer::HasActiveClients() const {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    for (const auto& [sock, peer] : m_peers) {
        if ((peer->isReady || peer->trackOpen) && peer->videoTrack && peer->videoTrack->isOpen()) {
            return true;
        }
    }
    return false;
}

size_t WebRtcServer::GetClientCount() const {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    size_t count = 0;
    for (const auto& [sock, peer] : m_peers) {
        if ((peer->isReady || peer->trackOpen) && peer->videoTrack && peer->videoTrack->isOpen()) {
            count++;
        }
    }
    return count;
}

} // namespace rendu

