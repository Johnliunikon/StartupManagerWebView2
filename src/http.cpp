#include "common.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>
#include <cstdio>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "bcrypt.lib")

namespace {

SOCKET g_listen = INVALID_SOCKET;
volatile bool g_stop = false;
std::wstring g_html;
std::string g_authToken;  // 每次启动随机生成，所有 /api/* 请求必须携带

// 用系统 CSPRNG 生成 32 字节随机 token（十六进制）
bool GenerateAuthToken(std::string& out) {
    unsigned char buf[32];
    NTSTATUS st = BCryptGenRandom(nullptr, buf, sizeof(buf), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (st != 0) return false;
    static const char* hex = "0123456789abcdef";
    out.clear();
    out.reserve(sizeof(buf) * 2);
    for (unsigned char b : buf) {
        out += hex[b >> 4];
        out += hex[b & 0xF];
    }
    return true;
}

// 常量时间比较，避免时序侧信道
bool TokenMatches(const std::string& given) {
    if (given.size() != g_authToken.size() || g_authToken.empty()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < given.size(); ++i) diff |= (unsigned char)(given[i] ^ g_authToken[i]);
    return diff == 0;
}

std::string LowerAscii(std::string v) {
    for (auto& c : v) c = (char)tolower((unsigned char)c);
    return v;
}

// 从请求头块里取某个头的值（大小写不敏感），没有返回空串
std::string HeaderValue(const std::string& headerPart, const std::string& nameLower) {
    std::string lower = LowerAscii(headerPart);
    std::string key = "\r\n" + nameLower + ":";
    size_t p = lower.find(key);
    if (p == std::string::npos) return "";
    p += key.size();
    size_t end = headerPart.find("\r\n", p);
    std::string v = headerPart.substr(p, end == std::string::npos ? std::string::npos : end - p);
    size_t b = v.find_first_not_of(" \t");
    size_t e = v.find_last_not_of(" \t");
    if (b == std::string::npos) return "";
    return v.substr(b, e - b + 1);
}

// Host 必须是回环地址，防 DNS rebinding
bool HostAllowed(const std::string& host) {
    std::string h = LowerAscii(host);
    size_t colon = h.rfind(':');
    std::string name = (colon == std::string::npos) ? h : h.substr(0, colon);
    return name == "127.0.0.1" || name == "localhost" || name == "[::1]";
}

// 从 target 的查询串里取 t 参数（页面首载与 <img> 图标无法带自定义头时用）
std::string QueryToken(const std::string& target) {
    size_t q = target.find('?');
    if (q == std::string::npos) return "";
    std::string qs = target.substr(q + 1);
    size_t pos = 0;
    while (pos < qs.size()) {
        size_t amp = qs.find('&', pos);
        std::string pair = qs.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
        if (pair.rfind("t=", 0) == 0) return pair.substr(2);
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return "";
}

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
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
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

    // ---- 鉴权：Host 必须是回环；页面与所有 /api/* 必须带本次启动的随机 token ----
    // token 优先走 X-Auth-Token 头；页面首载和 <img> 图标带不了自定义头，
    // 允许它们用查询串 ?t= 携带（token 本就只出现在本机 WebView 的地址里）。
    std::string pathOnly = target.substr(0, target.find('?'));
    bool needsAuth = pathOnly == "/" || pathOnly == "/index.html" ||
                     pathOnly.rfind("/api/", 0) == 0;
    ApiResponse resp;
    if (!HostAllowed(HeaderValue(headerPart, "host"))) {
        resp.status = 403;
        resp.body = "{\"ok\":false,\"error\":\"forbidden host\"}";
    } else if (needsAuth && !TokenMatches(HeaderValue(headerPart, "x-auth-token")) &&
               !TokenMatches(QueryToken(target))) {
        resp.status = 401;
        resp.body = "{\"ok\":false,\"error\":\"unauthorized\"}";
    } else {
        resp = HandleApi(method, W(target), body, g_html);
    }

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

bool HttpServerStart(const std::wstring& htmlAsset, unsigned short& outPort, std::wstring& outToken) {
    g_html = htmlAsset;
    if (!GenerateAuthToken(g_authToken)) return false;
    outToken = W(g_authToken);

    static bool wsaReady = false;
    if (!wsaReady) {
        WSADATA wsa = {0};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
        wsaReady = true;
    }

    if (g_listen != INVALID_SOCKET) return true;

    if (g_listen == INVALID_SOCKET) {
        bool ok = false;
        // 随机端口（绑 0 由系统分配），不给外部程序可预测的入口
        for (int attempt = 0; attempt < 2 && !ok; ++attempt) {
            SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (s == INVALID_SOCKET) return false;
            // 独占绑定，防止其他进程抢占同一地址端口冒充服务
            int exclusive = 1;
            setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&exclusive, sizeof(exclusive));

            sockaddr_in addr = {0};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            addr.sin_port = htons(0);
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
