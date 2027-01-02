// 开机自启动管理器 - 轻量版入口（Win32 + WebView2，无 Electron / Node.js / PowerShell）
#include "common.h"
#include <wrl.h>
#include <WebView2.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")

using namespace Microsoft::WRL;

#define IDR_HTML 101

int g_serverPort = 0;
volatile bool g_exitRequested = false;

static HWND g_hwnd = nullptr;
static ICoreWebView2Controller* g_controller = nullptr;

bool HttpServerStart(const std::wstring& htmlAsset, unsigned short& outPort, std::wstring& outToken);
void HttpServerStop();

void RequestAppExit() {
    g_exitRequested = true;
    if (g_hwnd) PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
}

namespace {

std::wstring LoadHtmlResource() {
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_HTML), RT_RCDATA);
    if (!res) return L"<html><body><h3>资源缺失</h3></body></html>";
    DWORD size = SizeofResource(nullptr, res);
    HGLOBAL mem = LoadResource(nullptr, res);
    if (!mem || size == 0) return L"<html><body><h3>资源读取失败</h3></body></html>";
    const char* data = (const char*)LockResource(mem);
    if (!data) return L"<html><body><h3>资源锁定失败</h3></body></html>";
    // 跳过 UTF-8 BOM
    size_t offset = 0;
    if (size >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB &&
        (unsigned char)data[2] == 0xBF) {
        offset = 3;
    }
    int wlen = MultiByteToWideChar(CP_UTF8, 0, data + offset, (int)(size - offset), nullptr, 0);
    if (wlen <= 0) return L"";
    std::wstring out((size_t)wlen, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, data + offset, (int)(size - offset), &out[0], wlen);
    return out;
}

void ShowRuntimeMissingTip(const std::wstring& detail) {
    std::wstring msg =
        L"未检测到 Microsoft Edge WebView2 运行时，界面无法启动。\n\n"
        L"请先安装 WebView2 运行时（Evergreen Bootstrapper）：\n"
        L"https://developer.microsoft.com/microsoft-edge/webview2/\n\n"
        L"Windows 11 通常已内置该运行时；如已安装仍出现此提示，请确认系统组件完整。\n\n"
        L"详细信息：";
    msg += detail;
    MessageBoxW(g_hwnd, msg.c_str(), L"缺少 WebView2 运行时", MB_ICONERROR | MB_OK);
}

void ResizeWebView() {
    if (!g_controller || !g_hwnd) return;
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    g_controller->put_Bounds(rc);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SIZE:
            ResizeWebView();
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

void CreateWebView(HWND hwnd, const std::wstring& url, const std::wstring& userDataDir) {
    auto controllerHandler = Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
        [hwnd, url](HRESULT hr, ICoreWebView2Controller* controller) -> HRESULT {
            if (FAILED(hr) || !controller) {
                ShowRuntimeMissingTip(L"创建 WebView2 控制器失败");
                return hr;
            }
            g_controller = controller;
            g_controller->AddRef();
            g_controller->put_IsVisible(TRUE);
            RECT rc;
            GetClientRect(hwnd, &rc);
            g_controller->put_Bounds(rc);

            ICoreWebView2* webview = nullptr;
            if (SUCCEEDED(controller->get_CoreWebView2(&webview)) && webview) {
                ICoreWebView2Settings* settings = nullptr;
                if (SUCCEEDED(webview->get_Settings(&settings)) && settings) {
                    settings->put_AreDefaultContextMenusEnabled(FALSE);
                    settings->put_IsStatusBarEnabled(FALSE);
                    settings->put_AreDevToolsEnabled(FALSE);
                    settings->Release();
                }
                webview->Navigate(url.c_str());
                webview->Release();
            }
            return S_OK;
        });

    auto envHandler = Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
        [hwnd, userDataDir, controllerHandler](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
            if (FAILED(hr) || !env) {
                wchar_t buf[64];
                swprintf_s(buf, L"HRESULT 0x%08X", (unsigned)hr);
                ShowRuntimeMissingTip(buf);
                RequestAppExit();
                return hr;
            }
            env->CreateCoreWebView2Controller(hwnd, controllerHandler.Get());
            return S_OK;
        });

    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, userDataDir.c_str(), nullptr, envHandler.Get());
    if (FAILED(hr)) {
        wchar_t buf[64];
        swprintf_s(buf, L"HRESULT 0x%08X", (unsigned)hr);
        ShowRuntimeMissingTip(buf);
        RequestAppExit();
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR lpCmdLine, int nCmdShow) {
    (void)lpCmdLine;


    // 单实例
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\StartupManagerWebView2.SingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND prev = FindWindowW(L"StartupManagerWv2Window", nullptr);
        if (prev) {
            ShowWindow(prev, SW_RESTORE);
            SetForegroundWindow(prev);
        }
        return 0;
    }

    // DPI 感知
    typedef BOOL(WINAPI * SetDpiFn)(HANDLE);
    if (HMODULE u32 = GetModuleHandleW(L"user32.dll")) {
        auto fn = (SetDpiFn)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
        if (fn) fn((HANDLE)-4);  // PER_MONITOR_AWARE_V2
    }


    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(co) && co != RPC_E_CHANGED_MODE) return 1;

    std::wstring html = LoadHtmlResource();

    unsigned short port = 0;
    std::wstring authToken;
    if (!HttpServerStart(html, port, authToken)) {
        MessageBoxW(nullptr, L"本地服务启动失败，无法监听回环端口。", L"启动失败", MB_ICONERROR | MB_OK);
        return 1;
    }
    g_serverPort = (int)port;

    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR | LR_SHARED);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"StartupManagerWv2Window";
    RegisterClassExW(&wc);

    int w = 1400, h = 920;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"开机自启动管理器", WS_OVERLAPPEDWINDOW, (sw - w) / 2,
                             (sh - h) / 2, w, h, nullptr, nullptr, hInst, nullptr);
    if (!g_hwnd) return 1;

    ShowWindow(g_hwnd, nCmdShow);
    UpdateWindow(g_hwnd);

    std::wstring userData = JoinPath(DataDir(), L"WebView2");
    EnsureDir(userData);
    // token 只经初始 URL 注入本机 WebView，前端读出后放进 API 请求头
    std::wstring url = L"http://127.0.0.1:" + std::to_wstring(port) + L"/?t=" + authToken;
    CreateWebView(g_hwnd, url, userData);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    HttpServerStop();
    if (g_controller) {
        g_controller->Release();
        g_controller = nullptr;
    }
    if (SUCCEEDED(co)) CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return 0;
}
