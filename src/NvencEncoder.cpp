#include "NvencEncoder.h"

namespace rendu {

NvencEncoder::NvencEncoder() = default;

NvencEncoder::~NvencEncoder() {
    Shutdown();
}

std::string NvencEncoder::GetLastErrorString() const {
    if (m_hEncoder && m_nvenc.nvEncGetLastErrorString) {
        const char* err = m_nvenc.nvEncGetLastErrorString(m_hEncoder);
        if (err) return std::string(err);
    }
    return "Unknown NVENC error";
}

void NvencEncoder::RequestKeyframe() {
    m_forceIdrNextFrame.store(true);
}

void NvencEncoder::Shutdown() {
    if (!m_hEncoder) {
        if (m_hNvencDll) {
            FreeLibrary(m_hNvencDll);
            m_hNvencDll = nullptr;
        }
        return;
    }

    LOG_INFO("Shutting down NVENC encoder session...");

    if (m_registeredResource) {
        m_nvenc.nvEncUnregisterResource(m_hEncoder, m_registeredResource);
        m_registeredResource = nullptr;
        m_registeredTexture = nullptr;
    }

    if (m_bitstreamBuffer) {
        m_nvenc.nvEncDestroyBitstreamBuffer(m_hEncoder, m_bitstreamBuffer);
        m_bitstreamBuffer = nullptr;
    }

    m_nvenc.nvEncDestroyEncoder(m_hEncoder);
    m_hEncoder = nullptr;

    if (m_hNvencDll) {
        FreeLibrary(m_hNvencDll);
        m_hNvencDll = nullptr;
    }

    LOG_INFO("NVENC encoder shutdown complete.");
}

bool NvencEncoder::Initialize(ID3D11Device* d3d11Device,
                             uint32_t width,
                             uint32_t height,
                             uint32_t bitrateBps,
                             uint32_t fps) {
    if (!d3d11Device) {
        LOG_ERROR("NvencEncoder::Initialize called with null Direct3D 11 device.");
        return false;
    }

    m_d3d11Device = d3d11Device;
    m_width = width;
    m_height = height;
    m_bitrateBps = bitrateBps;
    m_fps = fps;

    LOG_INFO("Loading NVENC dynamic library (nvEncodeAPI64.dll)...");
    m_hNvencDll = LoadLibraryW(L"nvEncodeAPI64.dll");
    if (!m_hNvencDll) {
        LOG_ERROR("Failed to load nvEncodeAPI64.dll from system path. Please ensure NVIDIA display driver is installed.");
        return false;
    }

    typedef NVENCSTATUS(NVENCAPI *PNVENCODEAPICREATEINSTANCE)(NV_ENCODE_API_FUNCTION_LIST *);
    auto NvEncodeAPICreateInstance = reinterpret_cast<PNVENCODEAPICREATEINSTANCE>(
        GetProcAddress(m_hNvencDll, "NvEncodeAPICreateInstance")
    );

    if (!NvEncodeAPICreateInstance) {
        LOG_ERROR("Failed to locate NvEncodeAPICreateInstance symbol in nvEncodeAPI64.dll.");
        FreeLibrary(m_hNvencDll);
        m_hNvencDll = nullptr;
        return false;
    }

    m_nvenc = { NV_ENCODE_API_FUNCTION_LIST_VER };
    NVENCSTATUS status = NvEncodeAPICreateInstance(&m_nvenc);
    if (status != NV_ENC_SUCCESS) {
        LOG_ERROR("NvEncodeAPICreateInstance failed with status code " << status);
        FreeLibrary(m_hNvencDll);
        m_hNvencDll = nullptr;
        return false;
    }

    LOG_INFO("Opening NVENC encode session on Direct3D 11 device pointer...");
    NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS openSessionParams{};
    openSessionParams.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
    openSessionParams.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
    openSessionParams.device = m_d3d11Device;
    openSessionParams.apiVersion = NVENCAPI_VERSION;

    status = m_nvenc.nvEncOpenEncodeSessionEx(&openSessionParams, &m_hEncoder);
    if (status != NV_ENC_SUCCESS || !m_hEncoder) {
        LOG_ERROR("nvEncOpenEncodeSessionEx failed: status " << status << ", " << GetLastErrorString());
        FreeLibrary(m_hNvencDll);
        m_hNvencDll = nullptr;
        return false;
    }

    LOG_INFO("Configuring NVENC ultra-low latency preset (P1, Ultra Low Latency tuning)...");

    // Fetch baseline configuration for H.264 + P1 + Ultra Low Latency
    NV_ENC_PRESET_CONFIG presetConfig{};
    presetConfig.version = NV_ENC_PRESET_CONFIG_VER;
    presetConfig.presetCfg.version = NV_ENC_CONFIG_VER;

    status = m_nvenc.nvEncGetEncodePresetConfigEx(
        m_hEncoder,
        NV_ENC_CODEC_H264_GUID,
        NV_ENC_PRESET_P1_GUID,
        NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY,
        &presetConfig
    );

    if (status != NV_ENC_SUCCESS) {
        LOG_ERROR("nvEncGetEncodePresetConfigEx failed: status " << status << ", " << GetLastErrorString());
        Shutdown();
        return false;
    }

    NV_ENC_CONFIG config = presetConfig.presetCfg;

    // Rate Control: Constant Bitrate (CBR) with tight single-frame VBV for zero network spikes
    config.rcParams.rateControlMode = NV_ENC_PARAMS_RC_CBR;
    config.rcParams.averageBitRate = m_bitrateBps;
    config.rcParams.maxBitRate = m_bitrateBps;
    config.rcParams.vbvBufferSize = std::max(m_bitrateBps / std::max(1u, m_fps), 150'000u);
    config.rcParams.vbvInitialDelay = config.rcParams.vbvBufferSize;
    config.rcParams.enableMinQP = 0;
    config.rcParams.enableMaxQP = 0;
    config.rcParams.zeroReorderDelay = 1; // Zero frame reordering delay for real-time streaming

    // GOP Configuration: Infinite GOP with zero B-frames (IPPPPP...)
    config.profileGUID = NV_ENC_H264_PROFILE_BASELINE_GUID;
    config.gopLength = NVENC_INFINITE_GOPLENGTH;
    config.frameIntervalP = 1; // 1 = IPPP (0 B-frames)

    // H.264 Specific parameters (WebRTC Constrained Baseline compatible)
    config.encodeCodecConfig.h264Config.repeatSPSPPS = 1; // Repeat SPS/PPS on every IDR keyframe
    config.encodeCodecConfig.h264Config.idrPeriod = NVENC_INFINITE_GOPLENGTH; // IDR on demand only
    config.encodeCodecConfig.h264Config.maxNumRefFrames = 1; // Minimal reference frame footprint
    config.encodeCodecConfig.h264Config.entropyCodingMode = NV_ENC_H264_ENTROPY_CODING_MODE_CAVLC;
    config.encodeCodecConfig.h264Config.enableIntraRefresh = 0;

    // Initialize Encoder
    NV_ENC_INITIALIZE_PARAMS initParams{};
    initParams.version = NV_ENC_INITIALIZE_PARAMS_VER;
    initParams.encodeGUID = NV_ENC_CODEC_H264_GUID;
    initParams.presetGUID = NV_ENC_PRESET_P1_GUID;
    initParams.encodeWidth = m_width;
    initParams.encodeHeight = m_height;
    initParams.darWidth = m_width;
    initParams.darHeight = m_height;
    initParams.frameRateNum = m_fps;
    initParams.frameRateDen = 1;
    initParams.enablePTD = 1; // Hardware Picture Type Decision
    initParams.encodeConfig = &config;
    initParams.tuningInfo = NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY;

    status = m_nvenc.nvEncInitializeEncoder(m_hEncoder, &initParams);
    if (status != NV_ENC_SUCCESS) {
        LOG_ERROR("nvEncInitializeEncoder failed: status " << status << ", " << GetLastErrorString());
        Shutdown();
        return false;
    }

    // Allocate output bitstream buffer
    NV_ENC_CREATE_BITSTREAM_BUFFER createBs{};
    createBs.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
    status = m_nvenc.nvEncCreateBitstreamBuffer(m_hEncoder, &createBs);
    if (status != NV_ENC_SUCCESS) {
        LOG_ERROR("nvEncCreateBitstreamBuffer failed: status " << status << ", " << GetLastErrorString());
        Shutdown();
        return false;
    }
    m_bitstreamBuffer = createBs.bitstreamBuffer;

    m_forceIdrNextFrame.store(true);
    LOG_INFO("NVENC hardware encoder successfully initialized: "
             << m_width << "x" << m_height << " @ " << m_fps << " FPS, "
             << (m_bitrateBps / 1'000'000) << " Mbps CBR.");
    return true;
}

bool NvencEncoder::EncodeFrame(ID3D11Texture2D* texture,
                              std::vector<uint8_t>& outBitstream,
                              bool forceKeyframe) {
    outBitstream.clear();

    if (!m_hEncoder || !texture) {
        LOG_ERROR("NvencEncoder::EncodeFrame called without valid encoder or texture.");
        return false;
    }

    // Register input texture if not registered or if changed
    if (m_registeredTexture != texture) {
        if (m_registeredResource) {
            m_nvenc.nvEncUnregisterResource(m_hEncoder, m_registeredResource);
            m_registeredResource = nullptr;
        }

        NV_ENC_REGISTER_RESOURCE regRes{};
        regRes.version = NV_ENC_REGISTER_RESOURCE_VER;
        regRes.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
        regRes.resourceToRegister = texture;
        regRes.width = m_width;
        regRes.height = m_height;
        regRes.pitch = 0; // Must be 0 for DirectX resources per NVENC API spec
        regRes.bufferFormat = NV_ENC_BUFFER_FORMAT_ARGB;
        regRes.bufferUsage = NV_ENC_INPUT_IMAGE;

        NVENCSTATUS status = m_nvenc.nvEncRegisterResource(m_hEncoder, &regRes);
        if (status != NV_ENC_SUCCESS) {
            LOG_ERROR("nvEncRegisterResource failed: status " << status << ", " << GetLastErrorString());
            return false;
        }

        m_registeredResource = regRes.registeredResource;
        m_registeredTexture = texture;
    }

    // Map input DirectX resource for NVENC access
    NV_ENC_MAP_INPUT_RESOURCE mapRes{};
    mapRes.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
    mapRes.registeredResource = m_registeredResource;

    NVENCSTATUS status = m_nvenc.nvEncMapInputResource(m_hEncoder, &mapRes);
    if (status != NV_ENC_SUCCESS) {
        LOG_ERROR("nvEncMapInputResource failed: status " << status << ", " << GetLastErrorString());
        return false;
    }

    // Prepare picture encode parameters
    NV_ENC_PIC_PARAMS picParams{};
    picParams.version = NV_ENC_PIC_PARAMS_VER;
    picParams.inputBuffer = mapRes.mappedResource;
    picParams.bufferFmt = NV_ENC_BUFFER_FORMAT_ARGB;
    picParams.inputWidth = m_width;
    picParams.inputHeight = m_height;
    picParams.outputBitstream = m_bitstreamBuffer;
    picParams.inputTimeStamp = m_frameIndex++;
    picParams.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;

    bool isIdr = forceKeyframe || m_forceIdrNextFrame.exchange(false);
    if (isIdr) {
        picParams.encodePicFlags = NV_ENC_PIC_FLAG_FORCEIDR | NV_ENC_PIC_FLAG_OUTPUT_SPSPPS;
    }

    // Submit frame to NVENC hardware
    status = m_nvenc.nvEncEncodePicture(m_hEncoder, &picParams);
    
    // Unmap resource immediately
    m_nvenc.nvEncUnmapInputResource(m_hEncoder, mapRes.mappedResource);

    if (status != NV_ENC_SUCCESS) {
        LOG_ERROR("nvEncEncodePicture failed: status " << status << ", " << GetLastErrorString());
        return false;
    }

    // Lock bitstream buffer to retrieve encoded Annex-B NAL units
    NV_ENC_LOCK_BITSTREAM lockBs{};
    lockBs.version = NV_ENC_LOCK_BITSTREAM_VER;
    lockBs.outputBitstream = m_bitstreamBuffer;
    lockBs.doNotWait = 0; // Wait synchronously for completion (typically < 2 ms on P1 preset)

    status = m_nvenc.nvEncLockBitstream(m_hEncoder, &lockBs);
    if (status != NV_ENC_SUCCESS) {
        LOG_ERROR("nvEncLockBitstream failed: status " << status << ", " << GetLastErrorString());
        return false;
    }

    const uint8_t* pData = reinterpret_cast<const uint8_t*>(lockBs.bitstreamBufferPtr);
    outBitstream.assign(pData, pData + lockBs.bitstreamSizeInBytes);

    m_nvenc.nvEncUnlockBitstream(m_hEncoder, m_bitstreamBuffer);

    return true;
}

} // namespace rendu

