cmake_minimum_required(VERSION 3.20)

project(StartupManagerWebView2 VERSION 1.0.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# ---- WebView2 SDK ----
# 可通过 -DWEBVIEW2_SDK_DIR=<path> 覆盖；默认使用 third_party/webview2/build/native
set(WEBVIEW2_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2/build/native"
    CACHE PATH "Path to Microsoft.Web.WebView2 build/native directory")

if(NOT EXISTS "${WEBVIEW2_SDK_DIR}/include/WebView2.h")
    message(FATAL_ERROR
        "未找到 WebView2 SDK。请将 NuGet 包 Microsoft.Web.WebView2 解压到 "
        "third_party/webview2/（使 third_party/webview2/build/native/include/WebView2.h 存在），"
        "或通过 -DWEBVIEW2_SDK_DIR=... 指定路径。")
endif()

# ---- Target architecture (x64 / arm64 / x86) ----
# Auto-derived from the generator platform (-A x64 / -A ARM64 / -A Win32);
# override with -DWEBVIEW2_ARCH=arm64 when the generator does not set one.
set(WEBVIEW2_ARCH "" CACHE STRING "WebView2 loader arch: x64 / arm64 / x86 (empty = auto)")

if(NOT WEBVIEW2_ARCH)
    if(CMAKE_GENERATOR_PLATFORM)
        set(_arch_hint "${CMAKE_GENERATOR_PLATFORM}")
    else()
        set(_arch_hint "${CMAKE_SYSTEM_PROCESSOR}")
    endif()
    string(TOLOWER "${_arch_hint}" _arch_hint)
    if(_arch_hint MATCHES "^(arm64|aarch64)$")
        set(WEBVIEW2_ARCH arm64)
    elseif(_arch_hint MATCHES "^(x64|amd64|x86_amd64)$")
        set(WEBVIEW2_ARCH x64)
    elseif(_arch_hint MATCHES "^(x86|win32|i[3-6]86)$")
        set(WEBVIEW2_ARCH x86)
    else()
        message(FATAL_ERROR
            "Cannot detect target architecture (GENERATOR_PLATFORM='${CMAKE_GENERATOR_PLATFORM}', "
            "SYSTEM_PROCESSOR='${CMAKE_SYSTEM_PROCESSOR}'). Pass -DWEBVIEW2_ARCH=x64|arm64|x86.")
    endif()
    set(WEBVIEW2_ARCH "${WEBVIEW2_ARCH}" CACHE STRING "WebView2 loader arch" FORCE)
endif()

set(WEBVIEW2_LOADER_LIB "${WEBVIEW2_SDK_DIR}/${WEBVIEW2_ARCH}/WebView2LoaderStatic.lib")
if(NOT EXISTS "${WEBVIEW2_LOADER_LIB}")
    message(FATAL_ERROR
        "WebView2 loader for ${WEBVIEW2_ARCH} not found: ${WEBVIEW2_LOADER_LIB}. "
        "Make sure the SDK is fully extracted (x64 / arm64 / x86) or set -DWEBVIEW2_ARCH=...")
endif()
message(STATUS "Target architecture: ${WEBVIEW2_ARCH} -> ${WEBVIEW2_LOADER_LIB}")
set(APP_SOURCES
    src/main.cpp
    src/api.cpp
    src/http.cpp
    src/scan.cpp
    src/state.cpp
    src/icon.cpp
    src/util.cpp
    app.rc)

add_executable(StartupManager WIN32 ${APP_SOURCES})

target_include_directories(StartupManager PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${WEBVIEW2_SDK_DIR}/include")

target_compile_definitions(StartupManager PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS)

if(MSVC)
    target_compile_options(StartupManager PRIVATE
        /W3 /O2 /Gy /Gw /GL /GR- /EHsc /utf-8 /permissive-)
    target_compile_options(StartupManager PRIVATE
        "$<$<COMPILE_LANGUAGE:RC>:/I${CMAKE_CURRENT_SOURCE_DIR}>")
    target_link_options(StartupManager PRIVATE
        /LTCG /OPT:REF /OPT:ICF /INCREMENTAL:NO /DYNAMICBASE /NXCOMPAT)
endif()

target_link_libraries(StartupManager PRIVATE
    "${WEBVIEW2_LOADER_LIB}"
    user32 gdi32 shell32 shlwapi advapi32 ole32 oleaut32 uuid windowscodecs ws2_32 bcrypt)

set_target_properties(StartupManager PROPERTIES
    OUTPUT_NAME "StartupManager"
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
