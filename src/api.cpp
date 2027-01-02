#include "common.h"
#include "json.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <algorithm>
#include <cstdio>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")

// 由 main.cpp 提供
extern int g_serverPort;
extern volatile bool g_exitRequested;
extern void RequestAppExit();

namespace {

std::string ItemJson(const Item& it) {
    std::string o = "{";
    o += "\"id\":\"" + JsonEscW(it.logicalId) + "\"";
    o += ",\"logicalId\":\"" + JsonEscW(it.logicalId) + "\"";
    o += ",\"name\":\"" + JsonEscW(it.name) + "\"";
    o += ",\"kind\":\"" + JsonEscW(it.kind) + "\"";
    o += ",\"type\":\"" + JsonEscW(it.type) + "\"";
    o += ",\"source\":\"" + JsonEscW(it.source) + "\"";
    o += ",\"sourceLabel\":\"" + JsonEscW(it.sourceLabel) + "\"";
    o += ",\"group\":\"" + JsonEscW(it.sourceLabel) + "\"";
    o += ",\"scope\":\"" + JsonEscW(it.scope) + "\"";
    o += ",\"command\":\"" + JsonEscW(it.command) + "\"";
    o += ",\"exePath\":\"" + JsonEscW(it.exePath) + "\"";
    o += ",\"detail\":\"" + JsonEscW(it.detail) + "\"";
    o += ",\"taskPath\":\"" + JsonEscW(it.taskPath) + "\"";
    o += ",\"publisher\":\"" + JsonEscW(it.publisher) + "\"";
    o += std::string(",\"enabled\":") + (it.enabled ? "true" : "false");
    o += std::string(",\"exists\":") + (it.exists ? "true" : "false");
    o += std::string(",\"critical\":") + (it.critical ? "true" : "false");
    o += ",\"criticalReason\":\"" + JsonEscW(it.criticalReason) + "\"";
    o += "}";
    return o;
}

std::string ScanJson(const ScanResult& res, bool showSystemTasks) {
    std::string o = "{\"ok\":true,\"items\":[";
    for (size_t i = 0; i < res.items.size(); ++i) {
        if (i) o += ",";
        o += ItemJson(res.items[i]);
    }
    o += "],\"timestamp\":\"" + JsonEscW(res.timestamp) + "\"";
    o += ",\"elapsedMs\":" + std::to_string(res.elapsedMs);
    o += std::string(",\"showSystemTasks\":") + (showSystemTasks ? "true" : "false");

    // 分组统计（保持首次出现顺序）
    std::vector<std::wstring> order;
    std::map<std::wstring, int> counts;
    for (const auto& it : res.items) {
        if (counts.find(it.sourceLabel) == counts.end()) order.push_back(it.sourceLabel);
        counts[it.sourceLabel]++;
    }
    o += ",\"groups\":[";
    for (size_t i = 0; i < order.size(); ++i) {
        if (i) o += ",";
        o += "{\"label\":\"" + JsonEscW(order[i]) + "\",\"total\":" + std::to_string(counts[order[i]]) + "}";
    }
    o += "],\"warnings\":[";
    for (size_t i = 0; i < res.warnings.size(); ++i) {
        if (i) o += ",";
        o += "\"" + JsonEscW(res.warnings[i]) + "\"";
    }
    o += "]}";
    return o;
}

std::wstring QueryParam(const std::wstring& pq, const wchar_t* key) {
    std::wstring k = std::wstring(L"?") + key + L"=";
    size_t pos = pq.find(k);
    if (pos == std::wstring::npos) {
        k = std::wstring(L"&") + key + L"=";
        pos = pq.find(k);
        if (pos == std::wstring::npos) return L"";
    }
    pos += k.size();
    size_t end = pq.find(L'&', pos);
    std::wstring v = pq.substr(pos, end == std::wstring::npos ? std::wstring::npos : end - pos);
    return v;
}

std::string JsonError(const std::wstring& msg, int status) {
    (void)status;
    return "{\"ok\":false,\"error\":\"" + JsonEscW(msg) + "\"}";
}

bool RevealInExplorer(const std::wstring& rawPath) {
    std::wstring p = Trim(rawPath);
    if (p.empty()) return false;
    // 取存在的路径：文件 -> 选中；不存在则逐级上溯
    std::wstring target = p;
    while (!target.empty()) {
        DWORD attr = GetFileAttributesW(target.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES) {
            std::wstring args;
            if (attr & FILE_ATTRIBUTE_DIRECTORY) args = L"\"" + target + L"\"";
            else args = L"/select,\"" + target + L"\"";
            HINSTANCE r = ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
            return (INT_PTR)r > 32;
        }
        size_t pos = target.find_last_of(L'\\');
        if (pos == std::wstring::npos || pos == 0) break;
        target = target.substr(0, pos);
    }
    return false;
}

bool ElevateSelf(std::wstring& msg) {
    std::wstring exe = ExePath();
    SHELLEXECUTEINFOW sei = {0};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = L"--elevated";
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        DWORD e = GetLastError();
        if (e == ERROR_CANCELLED) {
            msg = L"已取消管理员授权";
            return false;
        }
        msg = L"提权失败，错误码 " + std::to_wstring(e);
        return false;
    }
    if (sei.hProcess) CloseHandle(sei.hProcess);
    msg = L"已以管理员身份重新启动";
    return true;
}

}  // namespace

ApiResponse HandleApi(const std::string& method, const std::wstring& pq, const std::string& body,
                      const std::wstring& htmlAsset) {
    ApiResponse r;
    r.headers = "Cache-Control: no-store\r\n";

    std::wstring path = pq;
    size_t q = path.find(L'?');
    if (q != std::wstring::npos) path = path.substr(0, q);

    // 静态页面
    if (method == "GET" && (path == L"/" || path == L"/index.html")) {
        r.type = "text/html; charset=utf-8";
        r.body = U8(htmlAsset);
        r.headers = "Cache-Control: no-cache\r\n";
        return r;
    }

    // 状态变更接口只接受 POST：GET 等方法一律 405，
    // 避免 <img src> 这类简单请求触发保存/还原/提权/关闭。
    static const wchar_t* kPostOnly[] = {L"/api/toggle", L"/api/apply", L"/api/icons",
                                         L"/api/backup", L"/api/restore", L"/api/reveal",
                                         L"/api/elevate", L"/api/shutdown"};
    for (const wchar_t* pth : kPostOnly) {
        if (path == pth && method != "POST") {
            r.status = 405;
            r.headers = "Allow: POST\r\nCache-Control: no-store\r\n";
            r.body = JsonError(L"该接口只接受 POST", 405);
            return r;
        }
    }

    if (path == L"/api/info") {
        r.body = std::string("{\"ok\":true,\"isAdmin\":") + (ProcessIsElevated() ? "true" : "false") +
                 ",\"port\":" + std::to_string(g_serverPort) + ",\"node\":\"\",\"runtime\":\"C++ Win32 + WebView2\"" +
                 ",\"dataDir\":\"" + JsonEscW(DataDir()) + "\"}";
        return r;
    }

    if (path == L"/api/ping") {
        r.body = "{\"ok\":true,\"pong\":true}";
        return r;
    }

    if (path == L"/api/scan") {
        std::wstring sys = QueryParam(pq, L"showSystemTasks");
        bool showSys = (sys == L"1" || sys == L"true");
        ScanResult res = ScanAll(showSys);
        r.body = ScanJson(res, showSys);
        return r;
    }

    if (path == L"/api/toggle" || path == L"/api/apply") {
        js::Value root;
        if (!js::Parse(body, root)) {
            r.status = 400;
            r.body = JsonError(L"请求体不是合法 JSON", 400);
            return r;
        }

        struct Change {
            std::wstring id;
            bool enable;
        };
        std::vector<Change> changes;
        if (path == L"/api/toggle") {
            Change c;
            c.id = W(root.Str("id"));
            c.enable = root.Bool("enable", false);
            if (!c.id.empty()) changes.push_back(c);
        } else {
            const js::Value* arr = root.Find("changes");
            if (arr && arr->t == js::Value::ARR) {
                for (const auto& e : arr->arr) {
                    if (e.t != js::Value::OBJ) continue;
                    Change c;
                    c.id = W(e.Str("id"));
                    c.enable = e.Bool("enable", false);
                    if (!c.id.empty()) changes.push_back(c);
                }
            }
        }
        if (changes.empty()) {
            r.status = 400;
            r.body = JsonError(L"没有需要处理的变更", 400);
            return r;
        }

        ScanResult cur = ScanAll(true);
        std::map<std::wstring, Item> byId;
        for (const auto& it : cur.items) byId[it.logicalId] = it;

        std::string results = "[";
        int okCount = 0, failCount = 0;
        for (size_t i = 0; i < changes.size(); ++i) {
            if (i) results += ",";
            std::string entry = "{\"id\":\"" + JsonEscW(changes[i].id) + "\"";
            auto found = byId.find(changes[i].id);
            if (found == byId.end()) {
                entry += ",\"ok\":false,\"enabled\":false";
                entry += ",\"error\":\"未找到该项目，可能已被移除或正在被其他程序修改\"";
                failCount++;
            } else {
                std::wstring err;
                bool ok = SetItemState(found->second, changes[i].enable, err);
                if (ok) {
                    entry += ",\"ok\":true";
                    entry += std::string(",\"enabled\":") + (changes[i].enable ? "true" : "false");
                    okCount++;
                } else {
                    entry += ",\"ok\":false";
                    entry += std::string(",\"enabled\":") + (found->second.enabled ? "true" : "false");
                    entry += ",\"error\":\"" + JsonEscW(err) + "\"";
                    failCount++;
                }
            }
            entry += "}";
            results += entry;
        }
        results += "]";

        r.body = "{\"ok\":true,\"results\":" + results + ",\"applied\":" + std::to_string(okCount) +
                 ",\"failed\":" + std::to_string(failCount) + "}";
        return r;
    }

    if (path == L"/api/icons") {
        js::Value root;
        if (!js::Parse(body, root)) {
            r.status = 400;
            r.body = JsonError(L"请求体不是合法 JSON", 400);
            return r;
        }
        std::vector<std::wstring> targets;
        const js::Value* items = root.Find("items");
        if (items && items->t == js::Value::ARR) {
            for (const auto& e : items->arr) {
                if (e.t != js::Value::OBJ) continue;
                std::wstring t = Trim(W(e.Str("target")));
                if (!t.empty()) targets.push_back(t);
            }
        }
        if (targets.empty()) {
            r.body = "{\"ok\":true,\"keys\":{},\"results\":{}}";
            return r;
        }
        std::string keys, results;
        IconsForTargets(targets, keys, results);
        r.body = "{\"ok\":true,\"keys\":" + keys + ",\"results\":" + results + "}";
        return r;
    }

    if (path == L"/api/icon") {
        std::wstring k = QueryParam(pq, L"k");
        std::vector<BYTE> png;
        if (k.empty() || !IconPngByKey(U8(k), png)) {
            r.status = 404;
            r.type = "text/plain; charset=utf-8";
            r.body = "icon not found";
            return r;
        }
        r.type = "image/png";
        r.binary = true;
        r.bin = png;
        r.headers = "Cache-Control: max-age=86400\r\n";
        return r;
    }

    if (path == L"/api/backup") {
        std::wstring outPath, err;
        int total = 0;
        if (!CreateSnapshot(outPath, total, err)) {
            r.body = JsonError(err, 500);
            return r;
        }
        r.body = "{\"ok\":true,\"path\":\"" + JsonEscW(outPath) + "\",\"total\":" + std::to_string(total) + "}";
        return r;
    }

    if (path == L"/api/backups") {
        r.body = ListSnapshotsJson();
        return r;
    }

    if (path == L"/api/restore") {
        js::Value root;
        if (!js::Parse(body, root)) {
            r.status = 400;
            r.body = JsonError(L"请求体不是合法 JSON", 400);
            return r;
        }
        std::wstring p = W(root.Str("path"));
        if (p.empty()) {
            r.status = 400;
            r.body = JsonError(L"缺少快照路径", 400);
            return r;
        }
        int applied = 0, skipped = 0, failed = 0;
        std::wstring err;
        if (!RestoreSnapshot(p, applied, skipped, failed, err)) {
            r.body = JsonError(err, 500);
            return r;
        }
        r.body = "{\"ok\":true,\"applied\":" + std::to_string(applied) + ",\"skipped\":" + std::to_string(skipped) +
                 ",\"failed\":" + std::to_string(failed) + "}";
        return r;
    }

    if (path == L"/api/suggestions") {
        r.body = SuggestionsJson();
        return r;
    }

    if (path == L"/api/reveal") {
        js::Value root;
        std::wstring p;
        if (js::Parse(body, root)) p = W(root.Str("path"));
        if (p.empty()) {
            r.status = 400;
            r.body = JsonError(L"缺少路径", 400);
            return r;
        }
        bool ok = RevealInExplorer(p);
        r.body = std::string("{\"ok\":true,\"opened\":") + (ok ? "true" : "false") + "}";
        return r;
    }

    if (path == L"/api/elevate") {
        std::wstring msg;
        bool ok = ElevateSelf(msg);
        if (ok) RequestAppExit();
        r.body = std::string("{\"ok\":") + (ok ? "true" : "false") + ",\"message\":\"" + JsonEscW(msg) + "\"}";
        return r;
    }

    if (path == L"/api/shutdown") {
        RequestAppExit();
        r.body = "{\"ok\":true}";
        return r;
    }

    r.status = 404;
    r.type = "text/plain; charset=utf-8";
    r.body = "not found";
    return r;
}
