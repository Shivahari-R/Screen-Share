#pragma once

#include "Common.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <wincrypt.h>
#include <fstream>
#include <sstream>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "crypt32.lib")

namespace rendu {

class SignalingHttpServer;

class WsConnection : public std::enable_shared_from_this<WsConnection> {
public:
    WsConnection(SOCKET socket, std::string clientIp)
        : m_socket(socket), m_clientIp(std::move(clientIp)) {}

    ~WsConnection() {
        Close();
    }

    static bool SendAll(SOCKET s, const char* data, size_t len) {
        size_t sent = 0;
        while (sent < len) {
            int n = send(s, data + sent, static_cast<int>(len - sent), 0);
            if (n <= 0) return false;
            sent += static_cast<size_t>(n);
        }
        return true;
    }

    void SendFrame(uint8_t opcode, const uint8_t* data, size_t len) {
        std::lock_guard<std::mutex> lock(m_sendMutex);
        if (m_socket == INVALID_SOCKET) return;

        std::vector<uint8_t> frame;
        frame.reserve(10 + len);
        frame.push_back(static_cast<uint8_t>(0x80 | (opcode & 0x0F))); // FIN + opcode

        if (len <= 125) {
            frame.push_back(static_cast<uint8_t>(len));
        } else if (len <= 65535) {
            frame.push_back(126);
            frame.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
            frame.push_back(static_cast<uint8_t>(len & 0xFF));
        } else {
            frame.push_back(127);
            for (int i = 7; i >= 0; --i) {
                frame.push_back(static_cast<uint8_t>((len >> (i * 8)) & 0xFF));
            }
        }

        if (data && len > 0) {
            frame.insert(frame.end(), data, data + len);
        }
        SendAll(m_socket, reinterpret_cast<const char*>(frame.data()), frame.size());
    }

    void Send(const std::string& text) {
        SendFrame(0x01, reinterpret_cast<const uint8_t*>(text.data()), text.size());
    }

    void SendPong(const std::vector<uint8_t>& payload) {
        SendFrame(0x0A, payload.data(), payload.size());
    }

    void Close() {
        if (m_socket != INVALID_SOCKET) {
            closesocket(m_socket);
            m_socket = INVALID_SOCKET;
        }
    }

    bool IsOpen() const { return m_socket != INVALID_SOCKET; }
    const std::string& GetClientIp() const { return m_clientIp; }
    SOCKET GetSocket() const { return m_socket; }

private:
    SOCKET m_socket = INVALID_SOCKET;
    std::string m_clientIp;
    std::mutex m_sendMutex;
};

class SignalingHttpServer {
public:
    using MessageCallback = std::function<void(std::shared_ptr<WsConnection>, const std::string&)>;
    using ConnectionCallback = std::function<void(std::shared_ptr<WsConnection>)>;

    SignalingHttpServer(uint16_t port, std::string webRoot = "web")
        : m_port(port), m_webRoot(std::move(webRoot)) {}

    ~SignalingHttpServer() {
        Stop();
    }

    void OnWsMessage(MessageCallback cb) { m_onMessage = std::move(cb); }
    void OnWsConnect(ConnectionCallback cb) { m_onConnect = std::move(cb); }
    void OnWsDisconnect(ConnectionCallback cb) { m_onDisconnect = std::move(cb); }

    bool Start() {
        WSADATA wsaData;
        if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
            LOG_ERROR("WSAStartup failed.");
            return false;
        }

        m_listenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (m_listenSocket == INVALID_SOCKET) {
            LOG_ERROR("socket() failed: " << WSAGetLastError());
            return false;
        }

        BOOL reuse = TRUE;
        setsockopt(m_listenSocket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

        sockaddr_in serverAddr{};
        serverAddr.sin_family = AF_INET;
        serverAddr.sin_addr.s_addr = INADDR_ANY;
        serverAddr.sin_port = htons(m_port);

        if (bind(m_listenSocket, reinterpret_cast<sockaddr*>(&serverAddr), sizeof(serverAddr)) == SOCKET_ERROR) {
            LOG_ERROR("bind() on port " << m_port << " failed: " << WSAGetLastError());
            closesocket(m_listenSocket);
            m_listenSocket = INVALID_SOCKET;
            return false;
        }

        if (listen(m_listenSocket, SOMAXCONN) == SOCKET_ERROR) {
            LOG_ERROR("listen() failed: " << WSAGetLastError());
            closesocket(m_listenSocket);
            m_listenSocket = INVALID_SOCKET;
            return false;
        }

        m_running = true;
        m_serverThread = std::thread(&SignalingHttpServer::AcceptLoop, this);
        LOG_INFO("Signaling HTTP/WebSocket server listening on http://0.0.0.0:" << m_port);
        return true;
    }

    void Stop() {
        if (!m_running.exchange(false)) return;

        if (m_listenSocket != INVALID_SOCKET) {
            closesocket(m_listenSocket);
            m_listenSocket = INVALID_SOCKET;
        }

        if (m_serverThread.joinable()) {
            m_serverThread.join();
        }

        std::lock_guard<std::mutex> lock(m_clientsMutex);
        for (auto& client : m_clients) {
            client->Close();
        }
        m_clients.clear();

        WSACleanup();
    }

private:
    static std::string ComputeAcceptKey(const std::string& clientKey) {
        std::string magic = clientKey + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
        HCRYPTPROV hProv = 0;
        HCRYPTHASH hHash = 0;
        BYTE hash[20];
        DWORD hashLen = sizeof(hash);

        if (CryptAcquireContextW(&hProv, nullptr, nullptr, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) {
            if (CryptCreateHash(hProv, CALG_SHA1, 0, 0, &hHash)) {
                CryptHashData(hHash, reinterpret_cast<const BYTE*>(magic.data()), static_cast<DWORD>(magic.size()), 0);
                CryptGetHashParam(hHash, HP_HASHVAL, hash, &hashLen, 0);
                CryptDestroyHash(hHash);
            }
            CryptReleaseContext(hProv, 0);
        }

        char base64[64]{};
        DWORD base64Len = sizeof(base64);
        CryptBinaryToStringA(hash, hashLen, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, base64, &base64Len);
        return std::string(base64);
    }

    void AcceptLoop() {
        while (m_running) {
            sockaddr_in clientAddr{};
            int clientAddrLen = sizeof(clientAddr);
            SOCKET clientSocket = accept(m_listenSocket, reinterpret_cast<sockaddr*>(&clientAddr), &clientAddrLen);

            if (clientSocket == INVALID_SOCKET) {
                if (!m_running) break;
                continue;
            }

            char ipStr[INET_ADDRSTRLEN]{};
            inet_ntop(AF_INET, &clientAddr.sin_addr, ipStr, sizeof(ipStr));
            std::string clientIp(ipStr);

            std::thread(&SignalingHttpServer::HandleClient, this, clientSocket, clientIp).detach();
        }
    }

    void HandleClient(SOCKET sock, std::string clientIp) {
        std::vector<char> buffer(4096);
        int bytesRead = recv(sock, buffer.data(), static_cast<int>(buffer.size()) - 1, 0);
        if (bytesRead <= 0) {
            closesocket(sock);
            return;
        }

        buffer[bytesRead] = '\0';
        std::string request(buffer.data(), bytesRead);

        std::istringstream reqStream(request);
        std::string reqLine;
        std::getline(reqStream, reqLine);

        // Check if WebSocket upgrade
        bool isWebSocket = false;
        std::string wsKey;

        std::string headerLine;
        while (std::getline(reqStream, headerLine) && headerLine != "\r" && !headerLine.empty()) {
            if (headerLine.back() == '\r') headerLine.pop_back();
            auto colonPos = headerLine.find(':');
            if (colonPos != std::string::npos) {
                std::string name = headerLine.substr(0, colonPos);
                std::string val = headerLine.substr(colonPos + 1);
                // trim
                while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.erase(val.begin());
                std::transform(name.begin(), name.end(), name.begin(), ::tolower);
                if (name == "upgrade" && val.find("websocket") != std::string::npos) {
                    isWebSocket = true;
                } else if (name == "sec-websocket-key") {
                    wsKey = val;
                }
            }
        }

        if (isWebSocket && !wsKey.empty()) {
            // Upgrade to WebSocket
            std::string acceptKey = ComputeAcceptKey(wsKey);
            std::string response =
                "HTTP/1.1 101 Switching Protocols\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Accept: " + acceptKey + "\r\n\r\n";

            send(sock, response.data(), static_cast<int>(response.size()), 0);

            auto conn = std::make_shared<WsConnection>(sock, clientIp);
            {
                std::lock_guard<std::mutex> lock(m_clientsMutex);
                m_clients.push_back(conn);
            }

            if (m_onConnect) m_onConnect(conn);

            RunWsFramingLoop(conn);

            if (m_onDisconnect) m_onDisconnect(conn);

            {
                std::lock_guard<std::mutex> lock(m_clientsMutex);
                m_clients.erase(
                    std::remove(m_clients.begin(), m_clients.end(), conn),
                    m_clients.end()
                );
            }
        } else {
            // Serve HTTP static content (index.html)
            std::string htmlContent = LoadHtmlContent();
            std::string response =
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: text/html; charset=utf-8\r\n"
                "Cache-Control: no-store, no-cache, must-revalidate\r\n"
                "Content-Length: " + std::to_string(htmlContent.size()) + "\r\n"
                "Connection: close\r\n\r\n" + htmlContent;

            WsConnection::SendAll(sock, response.data(), response.size());
            closesocket(sock);
        }
    }

    std::string LoadHtmlContent() {
        std::string path = m_webRoot + "/index.html";
        std::ifstream file(path, std::ios::binary);
        if (file.is_open()) {
            std::stringstream ss;
            ss << file.rdbuf();
            return ss.str();
        }
        return "<html><body><h1>Rendu Streaming Server</h1><p>index.html not found in " + path + "</p></body></html>";
    }

    void RunWsFramingLoop(std::shared_ptr<WsConnection> conn) {
        SOCKET s = conn->GetSocket();
        std::vector<uint8_t> fragmentedMessage;
        bool inFragmentedText = false;

        while (m_running && conn->IsOpen()) {
            uint8_t header[2];
            int res = recv(s, reinterpret_cast<char*>(header), 2, MSG_WAITALL);
            if (res <= 0) break;

            bool fin = (header[0] & 0x80) != 0;
            uint8_t opcode = header[0] & 0x0F;
            bool masked = (header[1] & 0x80) != 0;
            uint64_t payloadLen = header[1] & 0x7F;

            if (payloadLen == 126) {
                uint8_t lenBytes[2];
                if (recv(s, reinterpret_cast<char*>(lenBytes), 2, MSG_WAITALL) <= 0) break;
                payloadLen = (static_cast<uint64_t>(lenBytes[0]) << 8) | lenBytes[1];
            } else if (payloadLen == 127) {
                uint8_t lenBytes[8];
                if (recv(s, reinterpret_cast<char*>(lenBytes), 8, MSG_WAITALL) <= 0) break;
                payloadLen = 0;
                for (int i = 0; i < 8; ++i) {
                    payloadLen = (payloadLen << 8) | lenBytes[i];
                }
            }

            uint8_t mask[4]{};
            if (masked) {
                if (recv(s, reinterpret_cast<char*>(mask), 4, MSG_WAITALL) <= 0) break;
            }

            if (payloadLen > 10 * 1024 * 1024) { // 10MB limit
                break;
            }

            std::vector<uint8_t> payload(static_cast<size_t>(payloadLen));
            if (payloadLen > 0) {
                size_t totalRead = 0;
                while (totalRead < payloadLen) {
                    int chunk = recv(s, reinterpret_cast<char*>(payload.data() + totalRead),
                                     static_cast<int>(payloadLen - totalRead), 0);
                    if (chunk <= 0) break;
                    totalRead += chunk;
                }
                if (totalRead < payloadLen) break;

                if (masked) {
                    for (size_t i = 0; i < payloadLen; ++i) {
                        payload[i] ^= mask[i % 4];
                    }
                }
            }

            if (opcode == 0x08) { // Close
                break;
            } else if (opcode == 0x09) { // Ping -> Pong
                conn->SendPong(payload);
            } else if (opcode == 0x01) { // Text frame
                if (fin) {
                    std::string text(payload.begin(), payload.end());
                    if (m_onMessage) {
                        m_onMessage(conn, text);
                    }
                } else {
                    fragmentedMessage = std::move(payload);
                    inFragmentedText = true;
                }
            } else if (opcode == 0x00 && inFragmentedText) { // Continuation frame
                fragmentedMessage.insert(fragmentedMessage.end(), payload.begin(), payload.end());
                if (fin) {
                    std::string text(fragmentedMessage.begin(), fragmentedMessage.end());
                    fragmentedMessage.clear();
                    inFragmentedText = false;
                    if (m_onMessage) {
                        m_onMessage(conn, text);
                    }
                }
            }
        }

        conn->Close();
    }

    uint16_t m_port;
    std::string m_webRoot;
    std::atomic<bool> m_running{false};
    SOCKET m_listenSocket = INVALID_SOCKET;
    std::thread m_serverThread;

    MessageCallback m_onMessage;
    ConnectionCallback m_onConnect;
    ConnectionCallback m_onDisconnect;

    std::mutex m_clientsMutex;
    std::vector<std::shared_ptr<WsConnection>> m_clients;
};

} // namespace rendu

