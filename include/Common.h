#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <timeapi.h>
#include <wrl/client.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dxgi1_3.h>

#include <cstdint>
#include <string>
#include <vector>
#include <memory>
#include <functional>
#include <chrono>
#include <thread>
#include <atomic>
#include <mutex>
#include <queue>
#include <sstream>
#include <iomanip>
#include <iostream>
#include <algorithm>
#include <stdexcept>
#include <comdef.h>

using Microsoft::WRL::ComPtr;

namespace rendu {

inline void ThrowIfFailed(HRESULT hr, const std::string& message) {
    if (FAILED(hr)) {
        _com_error err(hr);
        std::stringstream ss;
        ss << message << " failed with HRESULT 0x" 
           << std::hex << std::uppercase << std::setfill('0') << std::setw(8) << (uint32_t)hr;

        const auto* errMsg = err.ErrorMessage();
        if (errMsg) {
#ifdef UNICODE
            char buf[512]{};
            WideCharToMultiByte(CP_UTF8, 0, errMsg, -1, buf, sizeof(buf), nullptr, nullptr);
            ss << " (" << buf << ")";
#else
            ss << " (" << errMsg << ")";
#endif
        }
        throw std::runtime_error(ss.str());
    }
}

inline std::string FormatTimestamp() {
    auto now = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    auto timer = std::chrono::system_clock::to_time_t(now);
    std::tm bt{};
    localtime_s(&bt, &timer);
    std::stringstream ss;
    ss << std::put_time(&bt, "%H:%M:%S") << '.' << std::setfill('0') << std::setw(3) << ms.count();
    return ss.str();
}

#define LOG_INFO(msg)  std::cout << "[" << rendu::FormatTimestamp() << "][INFO]  " << msg << std::endl
#define LOG_WARN(msg)  std::cout << "[" << rendu::FormatTimestamp() << "][WARN]  " << msg << std::endl
#define LOG_ERROR(msg) std::cerr << "[" << rendu::FormatTimestamp() << "][ERROR] " << msg << std::endl
#define LOG_DEBUG(msg) std::cout << "[" << rendu::FormatTimestamp() << "][DEBUG] " << msg << std::endl

inline uint64_t GetTimestampUs() {
    static LARGE_INTEGER freq = []() {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return static_cast<uint64_t>((counter.QuadPart * 1'000'000) / freq.QuadPart);
}

} // namespace rendu
