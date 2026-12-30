#include "common.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <cstdio>

#pragma comment(lib, "ws2_32.lib")

namespace {

SOCKET g_listen = INVALID_SOCKET;
volatile bool g_stop = false;
std::wstring g_html;

std::string ReadRequest(SOCKET s, std::string& rest) {
    std::string buf;
    char tmp[8192];
    while (buf.find("\r\n\r\n") == std::string::npos) {
        int n = recv(s, tmp, sizeof(tmp), 0);
        if (n <= 0) return buf;
        buf.append(tmp, n);
        if (buf.size() > 1024 * 1024) break;
    }
    return buf;
}

void WriteAll(SOCKET s, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int n = send(s, data + sent, (int)(len - sent), 0);
        if (n <= 0) break;
        sent += n;
    }
}

std::string StatusText(int code) {
    switch (code) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 500: return "Internal Server Error";
        default: return "OK";
    }
}

void HandleConnection(SOCKET client) {
    std::string head = ReadRequest(client, head);
    if (head.empty()) {
        closesocket(client);
        return;
    }

    size_t headEnd = head.find("\r\n\r\n");
    std::string headerPart = (headEnd == std::string::npos) ? head : head.substr(0, headEnd);
    std::string body = (headEnd == std::string::npos) ? std::string() : head.substr(headEnd + 4);

    // 首行
    size_t lineEnd = headerPart.find("\r\n");
    std::string requestLine = (lineEnd == std::string::npos) ? headerPart : headerPart.substr(0, lineEnd);
    std::string method, target;
    {
        size_t s1 = requestLine.find(' ');
        if (s1 == std::string::npos) {
            closesocket(client);
            return;
        }
        method = requestLine.substr(0, s1);
        size_t s2 = requestLine.find(' ', s1 + 1);
        target = (s2 == std::string::npos) ? requestLine.substr(s1 + 1)
                                           : requestLine.substr(s1 + 1, s2 - s1 - 1);
    }

    // Content-Length
    long long contentLength = 0;
    {
        std::string lower = headerPart;
        for (auto& c : lower) c = (char)tolower((unsigned char)c);
        size_t p = lower.find("content-length:");
        if (p != std::string::npos) {
            p += 15;
            while (p < lower.size() && (lower[p] == ' ' || lower[p] == '\t')) p++;
            contentLength = atoll(headerPart.c_str() + p);
        }
    }
    while ((long long)body.size() < contentLength) {
        char tmp[8192];
        int n = recv(client, tmp, sizeof(tmp), 0);
        if (n <= 0) break;
        body.append(tmp, n);
        if (body.size() > 32 * 1024 * 1024) break;
    }
    if (contentLength > 0 && (long long)body.size() > contentLength) body.resize((size_t)contentLength);

    ApiResponse resp = HandleApi(method, W(target), body, g_html);

    char headBuf[512];
    const char* type = resp.type.c_str();
    const void* payload = resp.binary ? (const void*)resp.bin.data() : (const void*)resp.body.data();
    size_t payloadLen = resp.binary ? resp.bin.size() : resp.body.size();
    int n = sprintf_s(headBuf, sizeof(headBuf),
                      "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %llu\r\n%s\r\n",
                      resp.status, StatusText(resp.status).c_str(), type, (unsigned long long)payloadLen,
                      resp.headers.c_str());
    if (n > 0) WriteAll(client, headBuf, (size_t)n);
    if (payloadLen) WriteAll(client, (const char*)payload, payloadLen);

    shutdown(client, SD_SEND);
    closesocket(client);
}

DWORD WINAPI AcceptLoop(LPVOID) {
    while (!g_stop) {
        SOCKET client = accept(g_listen, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            if (g_stop) break;
            Sleep(20);
            continue;
        }
        HANDLE th = CreateThread(nullptr, 0, [](LPVOID param) -> DWORD {
            SOCKET s = (SOCKET)(intptr_t)param;
            HandleConnection(s);
            return 0;
        }, (LPVOID)(intptr_t)client, 0, nullptr);
        if (th) CloseHandle(th);
        else {
            closesocket(client);
        }
    }
    return 0;
}

}  // namespace

bool HttpServerStart(const std::wstring& htmlAsset, unsigned short& outPort) {
    g_html = htmlAsset;

    static bool wsaReady = false;
    if (!wsaReady) {
        WSADATA wsa = {0};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
        wsaReady = true;
    }

    if (g_listen != INVALID_SOCKET) return true;

    if (g_listen == INVALID_SOCKET) {
        bool ok = false;
        // 优先固定端口 18421，被占用时回落到系统分配端口
        const int preferred[2] = {18421, 0};
        for (int attempt = 0; attempt < 2 && !ok; ++attempt) {
            SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (s == INVALID_SOCKET) return false;
            int reuse = 1;
            setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&reuse, sizeof(reuse));

            sockaddr_in addr = {0};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            addr.sin_port = htons((u_short)preferred[attempt]);
            if (bind(s, (sockaddr*)&addr, sizeof(addr)) != 0 || listen(s, 32) != 0) {
                closesocket(s);
                continue;
            }
            int len = sizeof(addr);
            if (getsockname(s, (sockaddr*)&addr, &len) != 0) {
                closesocket(s);
                continue;
            }
            g_listen = s;
            outPort = ntohs(addr.sin_port);
            ok = true;
        }
        if (!ok) return false;
    }

    g_stop = false;
    HANDLE th = CreateThread(nullptr, 0, AcceptLoop, nullptr, 0, nullptr);
    if (th) CloseHandle(th);
    return true;
}

void HttpServerStop() {
    g_stop = true;
    if (g_listen != INVALID_SOCKET) {
        closesocket(g_listen);
        g_listen = INVALID_SOCKET;
    }
}
