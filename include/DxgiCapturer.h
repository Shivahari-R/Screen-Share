#pragma once

#include "Common.h"

namespace rendu {

struct FrameData {
    ComPtr<ID3D11Texture2D> texture;
    uint64_t timestampUs = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    bool hasNewFrame = false;
};

class DxgiCapturer {
public:
    DxgiCapturer();
    ~DxgiCapturer();

    DxgiCapturer(const DxgiCapturer&) = delete;
    DxgiCapturer& operator=(const DxgiCapturer&) = delete;

    // Initializes DirectX 11 device on NVIDIA adapter, binds to primary desktop output,
    // and creates the IDXGIOutputDuplication interface.
    bool Initialize();

    // Acquires the next frame from IDXGIOutputDuplication with timeoutMs.
    // Returns true if a new frame was captured and copied to NVIDIA VRAM.
    bool AcquireFrame(FrameData& outFrame, uint32_t timeoutMs = 16);

    // Populates outFrame with the most recent valid NVIDIA VRAM texture.
    // Useful for encoding an immediate keyframe on client connect or PLI when desktop is static.
    bool GetLastFrame(FrameData& outFrame);

    // Pipelined Cross-Adapter Capture (Thread-safe split: capture thread -> encode thread):
    // Captures next frame on display adapter into a CPU staging buffer (returns true if new frame).
    bool CaptureToStagingBuffer(std::vector<uint8_t>& outCpuBuffer,
                                uint64_t& outTimestampUs,
                                uint32_t timeoutMs = 16);

    // Uploads CPU staging buffer into NVIDIA VRAM texture for NVENC encoding.
    bool UploadStagingBuffer(const std::vector<uint8_t>& cpuBuffer);

    // Releases currently acquired frame to prevent DWM presentation stalls.
    void ReleaseFrame();

    // Reinitializes duplication on DXGI_ERROR_ACCESS_LOST (e.g., resolution change, UAC).
    bool Reinitialize();

    ID3D11Device* GetDevice() const { return m_nvidiaDevice.Get(); }
    ID3D11DeviceContext* GetContext() const { return m_nvidiaContext.Get(); }
    ComPtr<ID3D11Texture2D> GetPersistentTexture() const { return m_nvidiaStagingTexture; }

    uint32_t GetWidth() const { return m_width; }
    uint32_t GetHeight() const { return m_height; }
    uint32_t GetRefreshRate() const { return m_refreshRate; }
    DXGI_FORMAT GetFormat() const { return m_format; }
    const std::string& GetAdapterName() const { return m_adapterName; }
    bool IsCrossAdapter() const { return m_isCrossAdapter; }

private:
    bool CreateNvidiaDevice();
    bool SetupDuplication();
    void CleanupDuplication();
    bool CaptureInitialGdiFrame();
    void UpdatePointerInfo(const DXGI_OUTDUPL_FRAME_INFO& frameInfo);
    void CompositePointer(std::vector<uint8_t>& bgraBuffer) const;

    // NVIDIA Device (runs NVENC)
    ComPtr<IDXGIAdapter1> m_nvidiaAdapter;
    ComPtr<ID3D11Device> m_nvidiaDevice;
    ComPtr<ID3D11DeviceContext> m_nvidiaContext;
    std::string m_adapterName;

    // Capture Device (same as NVIDIA if monitor is on dGPU, or iGPU if hybrid laptop)
    bool m_isCrossAdapter = false;
    ComPtr<IDXGIAdapter1> m_captureAdapter;
    ComPtr<ID3D11Device> m_captureDevice;
    ComPtr<ID3D11DeviceContext> m_captureContext;

    // Duplication interfaces
    ComPtr<IDXGIOutput1> m_output1;
    ComPtr<IDXGIOutputDuplication> m_duplication;
    bool m_frameAcquired = false;
    bool m_hasValidFrame = false;

    // VRAM Textures
    ComPtr<ID3D11Texture2D> m_captureStagingTexture; // On capture device (if cross-adapter)
    ComPtr<ID3D11Texture2D> m_nvidiaStagingTexture;  // Primary NVENC input texture in NVIDIA VRAM

    int32_t m_outputLeft = 0;
    int32_t m_outputTop = 0;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    uint32_t m_refreshRate = 60;
    DXGI_FORMAT m_format = DXGI_FORMAT_B8G8R8A8_UNORM;
    std::mutex m_nvidiaCtxMutex;

    // Clean desktop frame + DXGI hardware cursor state for zero-drop cursor compositing
    std::vector<uint8_t> m_cleanFrameBuffer;
    std::vector<uint8_t> m_pointerShapeBuffer;
    DXGI_OUTDUPL_POINTER_SHAPE_INFO m_pointerShapeInfo{};
    int32_t m_pointerX = 0;
    int32_t m_pointerY = 0;
    bool m_pointerVisible = false;
    bool m_hasPointerShape = false;
};

} // namespace rendu
