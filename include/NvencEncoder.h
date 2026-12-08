#pragma once

#include "Common.h"
#include "../third_party/nvenc/nvEncodeAPI.h"

namespace rendu {

class NvencEncoder {
public:
    NvencEncoder();
    ~NvencEncoder();

    NvencEncoder(const NvencEncoder&) = delete;
    NvencEncoder& operator=(const NvencEncoder&) = delete;

    // Initializes NVENC hardware encoder session on the specified Direct3D 11 device.
    // Configures ultra-low latency preset (P1), infinite GOP, zero B-frames, CBR 30-50 Mbps.
    bool Initialize(ID3D11Device* d3d11Device,
                    uint32_t width,
                    uint32_t height,
                    uint32_t bitrateBps = 35'000'000,
                    uint32_t fps = 60);

    // Encodes a D3D11 VRAM texture into H.264 Annex-B NAL units with zero CPU copies.
    // Populates outBitstream with complete Annex-B NAL units.
    bool EncodeFrame(ID3D11Texture2D* texture,
                     std::vector<uint8_t>& outBitstream,
                     bool forceKeyframe = false);

    // Signals the encoder to force an IDR keyframe with SPS/PPS on the next frame.
    void RequestKeyframe();
    bool HasPendingKeyframeRequest() const { return m_forceIdrNextFrame.load(); }

    // Releases all NVENC resources and closes the session.
    void Shutdown();

    uint32_t GetWidth() const { return m_width; }
    uint32_t GetHeight() const { return m_height; }
    uint32_t GetBitrate() const { return m_bitrateBps; }
    uint32_t GetFps() const { return m_fps; }
    bool IsInitialized() const { return m_hEncoder != nullptr; }

private:
    std::string GetLastErrorString() const;

    HMODULE m_hNvencDll = nullptr;
    NV_ENCODE_API_FUNCTION_LIST m_nvenc{};
    void* m_hEncoder = nullptr;

    ID3D11Device* m_d3d11Device = nullptr;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    uint32_t m_bitrateBps = 35'000'000;
    uint32_t m_fps = 60;

    NV_ENC_REGISTERED_PTR m_registeredResource = nullptr;
    ID3D11Texture2D* m_registeredTexture = nullptr;
    NV_ENC_OUTPUT_PTR m_bitstreamBuffer = nullptr;

    uint64_t m_frameIndex = 0;
    std::atomic<bool> m_forceIdrNextFrame{true}; // Force IDR on first frame
};

} // namespace rendufy

