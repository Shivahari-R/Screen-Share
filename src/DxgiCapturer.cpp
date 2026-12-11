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
    m_hasValidFrame = false;
    m_cleanFrameBuffer.clear();
    m_pointerShapeBuffer.clear();
    m_hasPointerShape = false;
    m_pointerVisible = false;
}

bool DxgiCapturer::Initialize() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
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
    m_outputLeft = outputDesc.DesktopCoordinates.left;
    m_outputTop = outputDesc.DesktopCoordinates.top;
    m_width = outputDesc.DesktopCoordinates.right - outputDesc.DesktopCoordinates.left;
    m_height = outputDesc.DesktopCoordinates.bottom - outputDesc.DesktopCoordinates.top;
    m_format = DXGI_FORMAT_B8G8R8A8_UNORM;

    DEVMODEW devMode{};
    devMode.dmSize = sizeof(devMode);
    if (EnumDisplaySettingsExW(outputDesc.DeviceName, ENUM_CURRENT_SETTINGS, &devMode, 0) &&
        devMode.dmDisplayFrequency > 0) {
        m_refreshRate = devMode.dmDisplayFrequency;
    } else {
        m_refreshRate = 60;
    }
    LOG_INFO("Output display mode: " << m_width << "x" << m_height << " @ " << m_refreshRate << " Hz");

    // Create desktop duplication interface
    hr = m_output1->DuplicateOutput(m_captureDevice.Get(), &m_duplication);
    if (hr == E_ACCESSDENIED || hr == static_cast<HRESULT>(0x80070005)) {
        LOG_WARN("Desktop currently secured by Windows Lock Screen (LogonUI/UAC). Standing by for desktop unlock...");
        m_duplication.Reset();
    } else if (FAILED(hr)) {
        LOG_ERROR("DuplicateOutput failed: hr = 0x" << std::hex << hr);
        return false;
    }

    if (m_duplication) {
        DXGI_OUTDUPL_DESC duplDesc{};
        m_duplication->GetDesc(&duplDesc);
        if (duplDesc.ModeDesc.Width > 0 && duplDesc.ModeDesc.Height > 0) {
            m_width = duplDesc.ModeDesc.Width;
            m_height = duplDesc.ModeDesc.Height;
        }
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

bool DxgiCapturer::CaptureInitialGdiFrame() {
    if (!m_nvidiaStagingTexture || !m_nvidiaContext || m_width == 0 || m_height == 0) {
        return false;
    }

    HDC screenDC = GetDC(nullptr);
    if (!screenDC) return false;

    HDC memDC = CreateCompatibleDC(screenDC);
    if (!memDC) {
        ReleaseDC(nullptr, screenDC);
        return false;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = static_cast<LONG>(m_width);
    bmi.bmiHeader.biHeight = -static_cast<LONG>(m_height); // Top-down BGRA
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* pBits = nullptr;
    HBITMAP hBitmap = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &pBits, nullptr, 0);
    if (!hBitmap || !pBits) {
        DeleteDC(memDC);
        ReleaseDC(nullptr, screenDC);
        return false;
    }

    HGDIOBJ oldObj = SelectObject(memDC, hBitmap);
    BOOL bltOk = BitBlt(memDC, 0, 0, m_width, m_height, screenDC, m_outputLeft, m_outputTop, SRCCOPY | CAPTUREBLT);
    SelectObject(memDC, oldObj);

    if (bltOk) {
        std::lock_guard<std::mutex> lock(m_nvidiaCtxMutex);
        m_nvidiaContext->UpdateSubresource(m_nvidiaStagingTexture.Get(), 0, nullptr, pBits, m_width * 4, 0);
        m_hasValidFrame = true;
    }

    DeleteObject(hBitmap);
    DeleteDC(memDC);
    ReleaseDC(nullptr, screenDC);
    return bltOk != FALSE;
}

bool DxgiCapturer::GetLastFrame(FrameData& outFrame) {
    if (!m_hasValidFrame) {
        CaptureInitialGdiFrame();
    }
    if (!m_hasValidFrame || !m_nvidiaStagingTexture) {
        outFrame.hasNewFrame = false;
        return false;
    }
    outFrame.texture = m_nvidiaStagingTexture;
    outFrame.timestampUs = GetTimestampUs();
    outFrame.width = m_width;
    outFrame.height = m_height;
    outFrame.hasNewFrame = true;
    return true;
}

bool DxgiCapturer::AcquireFrame(FrameData& outFrame, uint32_t timeoutMs) {
    outFrame.hasNewFrame = false;

    if (!m_duplication) {
        if (m_output1 && m_captureDevice) {
            HRESULT hrDup = m_output1->DuplicateOutput(m_captureDevice.Get(), &m_duplication);
            if (SUCCEEDED(hrDup) && m_duplication) {
                LOG_INFO("Desktop unlocked! DXGI Output Duplication successfully engaged.");
                DXGI_OUTDUPL_DESC duplDesc{};
                m_duplication->GetDesc(&duplDesc);
                if (duplDesc.ModeDesc.Width != m_width || duplDesc.ModeDesc.Height != m_height) {
                    Reinitialize();
                    return false;
                }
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

    D3D11_TEXTURE2D_DESC acqDesc{};
    acquiredTexture->GetDesc(&acqDesc);
    if (acqDesc.Width != m_width || acqDesc.Height != m_height) {
        LOG_WARN("Acquired texture dimensions (" << acqDesc.Width << "x" << acqDesc.Height
                 << ") differ from staging (" << m_width << "x" << m_height << "). Reinitializing...");
        ReleaseFrame();
        Reinitialize();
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

    m_hasValidFrame = true;
    outFrame.texture = m_nvidiaStagingTexture;
    outFrame.timestampUs = GetTimestampUs();
    outFrame.width = m_width;
    outFrame.height = m_height;
    outFrame.hasNewFrame = true;

    return true;
}

void DxgiCapturer::UpdatePointerInfo(const DXGI_OUTDUPL_FRAME_INFO& frameInfo) {
    if (frameInfo.LastMouseUpdateTime.QuadPart != 0) {
        m_pointerVisible = (frameInfo.PointerPosition.Visible != FALSE);
        m_pointerX = frameInfo.PointerPosition.Position.x;
        m_pointerY = frameInfo.PointerPosition.Position.y;
    }

    if (frameInfo.PointerShapeBufferSize > 0 && m_duplication) {
        m_pointerShapeBuffer.resize(frameInfo.PointerShapeBufferSize);
        UINT requiredSize = 0;
        HRESULT hrShape = m_duplication->GetFramePointerShape(
            frameInfo.PointerShapeBufferSize,
            m_pointerShapeBuffer.data(),
            &requiredSize,
            &m_pointerShapeInfo
        );
        if (SUCCEEDED(hrShape)) {
            m_hasPointerShape = true;
        }
    }
}

void DxgiCapturer::CompositePointer(std::vector<uint8_t>& bgraBuffer) const {
    if (!m_pointerVisible || !m_hasPointerShape || m_pointerShapeBuffer.empty()) {
        return;
    }

    const int32_t ptrW = static_cast<int32_t>(m_pointerShapeInfo.Width);
    const int32_t ptrH = (m_pointerShapeInfo.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME)
                             ? static_cast<int32_t>(m_pointerShapeInfo.Height / 2)
                             : static_cast<int32_t>(m_pointerShapeInfo.Height);
    if (ptrW <= 0 || ptrH <= 0) return;

    const int32_t pitch = static_cast<int32_t>(m_pointerShapeInfo.Pitch);
    const int32_t dstW = static_cast<int32_t>(m_width);
    const int32_t dstH = static_cast<int32_t>(m_height);

    for (int32_t y = 0; y < ptrH; ++y) {
        const int32_t dy = m_pointerY + y;
        if (dy < 0 || dy >= dstH) continue;

        for (int32_t x = 0; x < ptrW; ++x) {
            const int32_t dx = m_pointerX + x;
            if (dx < 0 || dx >= dstW) continue;

            uint8_t* dstPx = bgraBuffer.data() + (static_cast<size_t>(dy) * dstW + dx) * 4;

            if (m_pointerShapeInfo.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME) {
                const size_t andIdx = static_cast<size_t>(y) * pitch + (x / 8);
                const size_t xorIdx = static_cast<size_t>(y + ptrH) * pitch + (x / 8);
                if (xorIdx >= m_pointerShapeBuffer.size()) continue;

                const uint8_t bitMask = static_cast<uint8_t>(0x80u >> (x & 7));
                const bool andBit = (m_pointerShapeBuffer[andIdx] & bitMask) != 0;
                const bool xorBit = (m_pointerShapeBuffer[xorIdx] & bitMask) != 0;

                if (!andBit) {
                    dstPx[0] = xorBit ? 255 : 0;
                    dstPx[1] = xorBit ? 255 : 0;
                    dstPx[2] = xorBit ? 255 : 0;
                    dstPx[3] = 255;
                } else if (xorBit) {
                    dstPx[0] ^= 255;
                    dstPx[1] ^= 255;
                    dstPx[2] ^= 255;
                }
            } else if (m_pointerShapeInfo.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR) {
                const size_t srcIdx = static_cast<size_t>(y) * pitch + static_cast<size_t>(x) * 4;
                if (srcIdx + 3 >= m_pointerShapeBuffer.size()) continue;

                const uint8_t sb = m_pointerShapeBuffer[srcIdx + 0];
                const uint8_t sg = m_pointerShapeBuffer[srcIdx + 1];
                const uint8_t sr = m_pointerShapeBuffer[srcIdx + 2];
                const uint8_t sa = m_pointerShapeBuffer[srcIdx + 3];
                if (sa == 0) continue;

                if (sa == 255) {
                    dstPx[0] = sb;
                    dstPx[1] = sg;
                    dstPx[2] = sr;
                } else {
                    const uint32_t invA = 255u - sa;
                    dstPx[0] = static_cast<uint8_t>((sb * sa + dstPx[0] * invA) / 255u);
                    dstPx[1] = static_cast<uint8_t>((sg * sa + dstPx[1] * invA) / 255u);
                    dstPx[2] = static_cast<uint8_t>((sr * sa + dstPx[2] * invA) / 255u);
                }
                dstPx[3] = 255;
            } else if (m_pointerShapeInfo.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MASKED_COLOR) {
                const size_t srcIdx = static_cast<size_t>(y) * pitch + static_cast<size_t>(x) * 4;
                if (srcIdx + 3 >= m_pointerShapeBuffer.size()) continue;

                const uint8_t sb = m_pointerShapeBuffer[srcIdx + 0];
                const uint8_t sg = m_pointerShapeBuffer[srcIdx + 1];
                const uint8_t sr = m_pointerShapeBuffer[srcIdx + 2];
                const uint8_t maskFlag = m_pointerShapeBuffer[srcIdx + 3];
                if (maskFlag != 0) {
                    dstPx[0] ^= sb;
                    dstPx[1] ^= sg;
                    dstPx[2] ^= sr;
                } else {
                    dstPx[0] = sb;
                    dstPx[1] = sg;
                    dstPx[2] = sr;
                }
                dstPx[3] = 255;
            }
        }
    }
}

bool DxgiCapturer::CaptureToStagingBuffer(std::vector<uint8_t>& outCpuBuffer,
                                          uint64_t& outTimestampUs,
                                          uint32_t timeoutMs) {
    if (!m_duplication) {
        if (m_output1 && m_captureDevice) {
            HRESULT hrDup = m_output1->DuplicateOutput(m_captureDevice.Get(), &m_duplication);
            if (SUCCEEDED(hrDup) && m_duplication) {
                LOG_INFO("Desktop unlocked! DXGI Output Duplication successfully engaged.");
                DXGI_OUTDUPL_DESC duplDesc{};
                m_duplication->GetDesc(&duplDesc);
                if (duplDesc.ModeDesc.Width != m_width || duplDesc.ModeDesc.Height != m_height) {
                    Reinitialize();
                    return false;
                }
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
    UpdatePointerInfo(frameInfo);

    const bool hasDesktopUpdate = (frameInfo.AccumulatedFrames > 0 || frameInfo.LastPresentTime.QuadPart != 0);
    const bool hasPointerUpdate = (frameInfo.LastMouseUpdateTime.QuadPart != 0);

    if (!hasDesktopUpdate) {
        ReleaseFrame();
        if (m_isCrossAdapter && hasPointerUpdate && !m_cleanFrameBuffer.empty()) {
            outCpuBuffer.resize(m_cleanFrameBuffer.size());
            std::memcpy(outCpuBuffer.data(), m_cleanFrameBuffer.data(), m_cleanFrameBuffer.size());
            CompositePointer(outCpuBuffer);
            outTimestampUs = GetTimestampUs();
            return true;
        }
        return false;
    }

    ComPtr<ID3D11Texture2D> acquiredTexture;
    hr = desktopResource.As(&acquiredTexture);
    if (FAILED(hr)) {
        ReleaseFrame();
        return false;
    }

    D3D11_TEXTURE2D_DESC acqDesc{};
    acquiredTexture->GetDesc(&acqDesc);
    if (acqDesc.Width != m_width || acqDesc.Height != m_height) {
        ReleaseFrame();
        Reinitialize();
        return false;
    }

    if (!m_isCrossAdapter) {
        std::lock_guard<std::mutex> lock(m_nvidiaCtxMutex);
        m_nvidiaContext->CopyResource(m_nvidiaStagingTexture.Get(), acquiredTexture.Get());
        ReleaseFrame();
        m_hasValidFrame = true;
        outTimestampUs = GetTimestampUs();
        return true;
    }

    m_captureContext->CopyResource(m_captureStagingTexture.Get(), acquiredTexture.Get());
    ReleaseFrame();

    D3D11_MAPPED_SUBRESOURCE mapped{};
    HRESULT hrMap = m_captureContext->Map(m_captureStagingTexture.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hrMap)) {
        return false;
    }

    const size_t rowBytes = static_cast<size_t>(m_width) * 4;
    const size_t totalBytes = rowBytes * m_height;
    m_cleanFrameBuffer.resize(totalBytes);

    if (mapped.RowPitch == rowBytes) {
        std::memcpy(m_cleanFrameBuffer.data(), mapped.pData, totalBytes);
    } else {
        const uint8_t* src = reinterpret_cast<const uint8_t*>(mapped.pData);
        uint8_t* dst = m_cleanFrameBuffer.data();
        for (uint32_t y = 0; y < m_height; ++y) {
            std::memcpy(dst + y * rowBytes, src + y * mapped.RowPitch, rowBytes);
        }
    }

    m_captureContext->Unmap(m_captureStagingTexture.Get(), 0);

    outCpuBuffer.resize(totalBytes);
    std::memcpy(outCpuBuffer.data(), m_cleanFrameBuffer.data(), totalBytes);
    CompositePointer(outCpuBuffer);
    outTimestampUs = GetTimestampUs();
    return true;
}

bool DxgiCapturer::UploadStagingBuffer(const std::vector<uint8_t>& cpuBuffer) {
    if (!m_nvidiaStagingTexture || !m_nvidiaContext) return false;
    if (m_isCrossAdapter) {
        const uint32_t rowBytes = m_width * 4;
        if (cpuBuffer.size() < static_cast<size_t>(rowBytes) * m_height) return false;
        std::lock_guard<std::mutex> lock(m_nvidiaCtxMutex);
        m_nvidiaContext->UpdateSubresource(m_nvidiaStagingTexture.Get(), 0, nullptr, cpuBuffer.data(), rowBytes, 0);
    }
    m_hasValidFrame = true;
    return true;
}

} // namespace rendu
