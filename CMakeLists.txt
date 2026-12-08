cmake_minimum_required(VERSION 3.20)
project(rendu VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# MSVC specific compiler options
if(MSVC)
    add_compile_options(
        /W4
        /permissive-
        /utf-8
        /EHsc
        /MP
    )
    add_definitions(
        -D_CRT_SECURE_NO_WARNINGS
        -DWIN32_LEAN_AND_MEAN
        -DNOMINMAX
        -DUNICODE
        -D_UNICODE
    )
endif()

# Locate LibDataChannel and nlohmann_json via vcpkg or system
find_package(LibDataChannel CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

# Project Source Files
set(HEADERS
    include/Common.h
    include/DxgiCapturer.h
    include/NvencEncoder.h
    include/SignalingHttpServer.h
    include/WebRtcServer.h
    include/InputInjector.h
    third_party/nvenc/nvEncodeAPI.h
)

set(SOURCES
    src/DxgiCapturer.cpp
    src/NvencEncoder.cpp
    src/WebRtcServer.cpp
    src/InputInjector.cpp
    src/main.cpp
)

add_executable(rendu ${SOURCES} ${HEADERS})

target_include_directories(rendu PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nvenc
)

# Link Required Dependencies
target_link_libraries(rendu PRIVATE
    LibDataChannel::LibDataChannel
    nlohmann_json::nlohmann_json
    d3d11.lib
    dxgi.lib
    ws2_32.lib
    crypt32.lib
    winmm.lib
)

# Post-build: Ensure web client assets are copied adjacent to the binary
add_custom_command(TARGET rendu POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:rendu>/web
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_CURRENT_SOURCE_DIR}/web/index.html
        $<TARGET_FILE_DIR:rendu>/web/index.html
    COMMENT "Deploying web viewer assets to output directory"
)

