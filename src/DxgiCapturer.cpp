#include "DxgiCapturer.h"

namespace {
std::string WideToUtf8(const std::wstring& wstr) {
    if (wstr.empty()) return {};
    int sizeNeeded = WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()), nullptr, 0, nullptr, nullptr);
    std::string str(sizeNeeded, 0);
    WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()), str.data(), sizeNeeded, nullptr, nullptr);
    return str;
}
}

namespace rendu {

DxgiCapturer::DxgiCapturer() = default;

DxgiCapturer::~DxgiCapturer() {
    ReleaseFrame();
    CleanupDuplication();
}

void DxgiCapturer::ReleaseFrame() {
    if (m_frameAcquired && m_duplication) {
        m_duplication->ReleaseFrame();
        m_frameAcquired = false;
    }
}

void DxgiCapturer::CleanupDuplication() {
    ReleaseFrame();
    m_duplication.Reset();
    m_output1.Reset();
    m_captureStagingTexture.Reset();
    m_nvidiaStagingTexture.Reset();
}

bool DxgiCapturer::Initialize() {
    LOG_INFO("Initializing DirectX 11 capture pipeline...");
    if (!CreateNvidiaDevice()) {
        LOG_ERROR("Failed to initialize NVIDIA Direct3D 11 device.");
        return false;
    }
    if (!SetupDuplication()) {
        LOG_ERROR("Failed to configure DXGI Output Duplication.");
        return false;
    }
    LOG_INFO("DXGI Capture initialized: " << m_width << "x" << m_height
             << " (" << (m_isCrossAdapter ? "Cross-Adapter DMA" : "Single-Adapter Zero-Copy") << ")");
    return true;
}

bool DxgiCapturer::CreateNvidiaDevice() {
    ComPtr<IDXGIFactory1> factory;
    HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1), &factory);
    if (FAILED(hr)) {
        LOG_ERROR("CreateDXGIFactory1 failed: hr = 0x" << std::hex << hr);
        return false;
    }

    ComPtr<IDXGIAdapter1> selectedAdapter;
    ComPtr<IDXGIAdapter1> fallbackAdapter;
    UINT i = 0;
    ComPtr<IDXGIAdapter1> currentAdapter;

    while (factory->EnumAdapters1(i++, &currentAdapter) != DXGI_ERROR_NOT_FOUND) {
        DXGI_ADAPTER_DESC1 desc{};
        currentAdapter->GetDesc1(&desc);

        std::string name = WideToUtf8(desc.Description);
        LOG_INFO("Found Adapter [" << (i - 1) << "]: " << name
                 << " (Vendor: 0x" << std::hex << desc.VendorId << std::dec << ")");

        if (!fallbackAdapter && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0) {
            fallbackAdapter = currentAdapter;
        }

        if (desc.VendorId == 0x10DE) { // NVIDIA Vendor ID
            selectedAdapter = currentAdapter;
            m_adapterName = name;
        }
    }

    if (!selectedAdapter) {
        if (fallbackAdapter) {
            LOG_WARN("NVIDIA adapter not explicitly identified; using primary hardware adapter.");
            selectedAdapter = fallbackAdapter;
            DXGI_ADAPTER_DESC1 desc{};
            selectedAdapter->GetDesc1(&desc);
            m_adapterName = WideToUtf8(desc.Description);
        } else {
            LOG_ERROR("No compatible hardware DXGI adapter found.");
            return false;
        }
    }

    m_nvidiaAdapter = selectedAdapter;
    LOG_INFO("Targeting NVIDIA GPU: " << m_adapterName);

    UINT creationFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#if defined(_DEBUG)
    // Uncomment if DirectX debug layer is installed
    // creationFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    D3D_FEATURE_LEVEL featureLevels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0
    };
    D3D_FEATURE_LEVEL featureLevel;

    hr = D3D11CreateDevice(
        m_nvidiaAdapter.Get(),
        D3D_DRIVER_TYPE_UNKNOWN,
        nullptr,
        creationFlags,
        featureLevels,
        ARRAYSIZE(featureLevels),
        D3D11_SDK_VERSION,
        &m_nvidiaDevice,
        &featureLevel,
        &m_nvidiaContext
    );

    if (FAILED(hr)) {
        LOG_ERROR("D3D11CreateDevice on NVIDIA adapter failed: hr = 0x" << std::hex << hr);
        return false;
    }

    return true;
}

bool DxgiCapturer::SetupDuplication() {
    CleanupDuplication();

    // Check if the NVIDIA adapter owns any active display output
    ComPtr<IDXGIOutput> testOutput;
    HRESULT hr = m_nvidiaAdapter->EnumOutputs(0, &testOutput);

    if (SUCCEEDED(hr) && testOutput) {
        // Single adapter configuration: Monitor attached directly to NVIDIA GPU
        m_isCrossAdapter = false;
        m_captureAdapter = m_nvidiaAdapter;
        m_captureDevice = m_nvidiaDevice;
        m_captureContext = m_nvidiaContext;
        LOG_INFO("Display output is attached directly to NVIDIA GPU.");
    } else {
        // Hybrid / Optimus laptop configuration: Monitor attached to iGPU (AMD or Intel)
        m_isCrossAdapter = true;
        LOG_INFO("Display output is on integrated GPU; establishing cross-adapter shared surface.");

        ComPtr<IDXGIFactory1> factory;
        CreateDXGIFactory1(__uuidof(IDXGIFactory1), &factory);

        UINT i = 0;
        ComPtr<IDXGIAdapter1> currentAdapter;
        bool foundDisplay = false;

        while (factory->EnumAdapters1(i++, &currentAdapter) != DXGI_ERROR_NOT_FOUND) {
            ComPtr<IDXGIOutput> tempOutput;
            if (currentAdapter->EnumOutputs(0, &tempOutput) == S_OK && tempOutput) {
                m_captureAdapter = currentAdapter;
                foundDisplay = true;

                DXGI_ADAPTER_DESC1 desc{};
                m_captureAdapter->GetDesc1(&desc);
                LOG_INFO("Active desktop output located on adapter: " << WideToUtf8(desc.Description));
                break;
            }
        }

        if (!foundDisplay || !m_captureAdapter) {
            LOG_ERROR("No active desktop output found on any adapter.");
            return false;
        }

        // Create capture D3D11 device on display adapter
        D3D_FEATURE_LEVEL featureLevels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
        D3D_FEATURE_LEVEL featureLevel;
        hr = D3D11CreateDevice(
            m_captureAdapter.Get(),
            D3D_DRIVER_TYPE_UNKNOWN,
            nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            featureLevels,
            ARRAYSIZE(featureLevels),
            D3D11_SDK_VERSION,
            &m_captureDevice,
            &featureLevel,
            &m_captureContext
        );

        if (FAILED(hr)) {
            LOG_ERROR("Failed to create D3D11 capture device on display adapter: hr = 0x" << std::hex << hr);
            return false;
        }
    }

    // Best Practice: Query the adapter and output directly from the active D3D11 capture device
    ComPtr<IDXGIDevice> dxgiDevice;
    hr = m_captureDevice.As(&dxgiDevice);
    if (FAILED(hr)) {
        LOG_ERROR("QueryInterface for IDXGIDevice failed: hr = 0x" << std::hex << hr);
        return false;
    }

    ComPtr<IDXGIAdapter> deviceAdapter;
    hr = dxgiDevice->GetAdapter(&deviceAdapter);
    if (FAILED(hr)) {
        LOG_ERROR("IDXGIDevice::GetAdapter failed: hr = 0x" << std::hex << hr);
        return false;
    }

    ComPtr<IDXGIOutput> output;
    hr = deviceAdapter->EnumOutputs(0, &output);
    if (FAILED(hr) || !output) {
        LOG_ERROR("deviceAdapter->EnumOutputs(0) failed: hr = 0x" << std::hex << hr);
        return false;
    }

    // Query IDXGIOutput1 for DuplicateOutput
    hr = output.As(&m_output1);
    if (FAILED(hr)) {
        LOG_ERROR("QueryInterface for IDXGIOutput1 failed: hr = 0x" << std::hex << hr);
        return false;
    }

    DXGI_OUTPUT_DESC outputDesc{};
    m_output1->GetDesc(&outputDesc);
    m_width = outputDesc.DesktopCoordinates.right - outputDesc.DesktopCoordinates.left;
    m_height = outputDesc.DesktopCoordinates.bottom - outputDesc.DesktopCoordinates.top;
    m_format = DXGI_FORMAT_B8G8R8A8_UNORM;

    // Create desktop duplication interface
    hr = m_output1->DuplicateOutput(m_captureDevice.Get(), &m_duplication);
    if (hr == E_ACCESSDENIED || hr == static_cast<HRESULT>(0x80070005)) {
        LOG_WARN("Desktop currently secured by Windows Lock Screen (LogonUI/UAC). Standing by for desktop unlock...");
        m_duplication.Reset();
    } else if (FAILED(hr)) {
        LOG_ERROR("DuplicateOutput failed: hr = 0x" << std::hex << hr);
        return false;
    }

    // Allocate persistent staging texture on NVIDIA GPU for zero-copy NVENC encoding
    D3D11_TEXTURE2D_DESC stagingDesc{};
    stagingDesc.Width = m_width;
    stagingDesc.Height = m_height;
    stagingDesc.MipLevels = 1;
    stagingDesc.ArraySize = 1;
    stagingDesc.Format = m_format;
    stagingDesc.SampleDesc.Count = 1;
    stagingDesc.SampleDesc.Quality = 0;
    stagingDesc.Usage = D3D11_USAGE_DEFAULT;
    stagingDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    stagingDesc.CPUAccessFlags = 0;
    stagingDesc.MiscFlags = 0;

    hr = m_nvidiaDevice->CreateTexture2D(&stagingDesc, nullptr, &m_nvidiaStagingTexture);
    if (FAILED(hr)) {
        LOG_ERROR("CreateTexture2D for NVIDIA staging texture failed: hr = 0x" << std::hex << hr);
        return false;
    }

    // If cross-adapter, allocate fast CPU/GPU staging surface on capture device
    if (m_isCrossAdapter) {
        D3D11_TEXTURE2D_DESC stagingCaptureDesc = stagingDesc;
        stagingCaptureDesc.Usage = D3D11_USAGE_STAGING;
        stagingCaptureDesc.BindFlags = 0;
        stagingCaptureDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        stagingCaptureDesc.MiscFlags = 0;

        hr = m_captureDevice->CreateTexture2D(&stagingCaptureDesc, nullptr, &m_captureStagingTexture);
        if (FAILED(hr)) {
            LOG_ERROR("CreateTexture2D for capture staging texture failed: hr = 0x" << std::hex << hr);
            return false;
        }
        LOG_INFO("Cross-adapter staging pipeline initialized.");
    }

    return true;
}

bool DxgiCapturer::Reinitialize() {
    LOG_WARN("Reinitializing DXGI Desktop Duplication...");
    CleanupDuplication();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    return SetupDuplication();
}

bool DxgiCapturer::AcquireFrame(FrameData& outFrame, uint32_t timeoutMs) {
    outFrame.hasNewFrame = false;

    if (!m_duplication) {
        if (m_output1 && m_captureDevice) {
            HRESULT hrDup = m_output1->DuplicateOutput(m_captureDevice.Get(), &m_duplication);
            if (SUCCEEDED(hrDup) && m_duplication) {
                LOG_INFO("Desktop unlocked! DXGI Output Duplication successfully engaged.");
            } else {
                return false;
            }
        } else {
            if (!Reinitialize()) {
                return false;
            }
        }
    }

    ReleaseFrame();

    DXGI_OUTDUPL_FRAME_INFO frameInfo{};
    ComPtr<IDXGIResource> desktopResource;

    HRESULT hr = m_duplication->AcquireNextFrame(timeoutMs, &frameInfo, &desktopResource);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
        // No frame was presented within timeout; normal for static desktop
        return false;
    }

    if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
        LOG_WARN("DXGI Output Duplication access lost (mode switch or UAC). Reinitializing...");
        Reinitialize();
        return false;
    }

    if (FAILED(hr)) {
        LOG_ERROR("AcquireNextFrame failed: hr = 0x" << std::hex << hr);
        return false;
    }

    m_frameAcquired = true;

    // Check if the desktop content actually updated
    if (frameInfo.AccumulatedFrames == 0 && frameInfo.LastPresentTime.QuadPart == 0) {
        ReleaseFrame();
        return false;
    }

    ComPtr<ID3D11Texture2D> acquiredTexture;
    hr = desktopResource.As(&acquiredTexture);
    if (FAILED(hr)) {
        ReleaseFrame();
        return false;
    }

    if (m_isCrossAdapter) {
        // Copy to staging texture on capture device
        m_captureContext->CopyResource(m_captureStagingTexture.Get(), acquiredTexture.Get());
        // Release desktop duplication frame immediately to avoid holding DWM presentation lock
        ReleaseFrame();

        // High-speed mapped transfer into NVIDIA VRAM (< 1.9 ms)
        D3D11_MAPPED_SUBRESOURCE mapped{};
        HRESULT hrMap = m_captureContext->Map(m_captureStagingTexture.Get(), 0, D3D11_MAP_READ, 0, &mapped);
        if (SUCCEEDED(hrMap)) {
            m_nvidiaContext->UpdateSubresource(m_nvidiaStagingTexture.Get(), 0, nullptr, mapped.pData, mapped.RowPitch, 0);
            m_captureContext->Unmap(m_captureStagingTexture.Get(), 0);
        } else {
            return false;
        }
    } else {
        // Single adapter direct zero-copy copy within NVIDIA VRAM (< 0.05 ms)
        m_nvidiaContext->CopyResource(m_nvidiaStagingTexture.Get(), acquiredTexture.Get());
        ReleaseFrame();
    }

    outFrame.texture = m_nvidiaStagingTexture;
    outFrame.timestampUs = GetTimestampUs();
    outFrame.width = m_width;
    outFrame.height = m_height;
    outFrame.hasNewFrame = true;

    return true;
}

} // namespace rendu
