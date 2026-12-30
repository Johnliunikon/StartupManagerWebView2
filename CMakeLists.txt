cmake_minimum_required(VERSION 3.20)

project(StartupManagerWebView2 VERSION 2.0.0 LANGUAGES CXX RC)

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
    "${WEBVIEW2_SDK_DIR}/x64/WebView2LoaderStatic.lib"
    user32 gdi32 shell32 shlwapi advapi32 ole32 oleaut32 uuid windowscodecs ws2_32)

set_target_properties(StartupManager PROPERTIES
    OUTPUT_NAME "StartupManager"
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
