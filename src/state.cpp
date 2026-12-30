#include "common.h"
#include "json.h"
#include <shlobj.h>
#include <algorithm>
#include <cstdio>

namespace {

const int kMaxBackups = 20;

std::wstring BackupDir() {
    std::wstring dir = JoinPath(DataDir(), L"backups");
    EnsureDir(dir);
    return dir;
}

std::string ItemLine(const Item& it) {
    std::string o = "{";
    o += "\"logicalId\":\"" + JsonEscW(it.logicalId) + "\"";
    o += ",\"name\":\"" + JsonEscW(it.name) + "\"";
    o += ",\"kind\":\"" + JsonEscW(it.kind) + "\"";
    o += ",\"source\":\"" + JsonEscW(it.source) + "\"";
    o += ",\"scope\":\"" + JsonEscW(it.scope) + "\"";
    o += ",\"valueName\":\"" + JsonEscW(it.valueName) + "\"";
    o += ",\"regRoot\":\"" + JsonEscW(it.regRoot) + "\"";
    o += ",\"regView\":\"" + JsonEscW(it.regView) + "\"";
    o += ",\"taskPath\":\"" + JsonEscW(it.taskPath) + "\"";
    o += ",\"command\":\"" + JsonEscW(it.command) + "\"";
    o += std::string(",\"enabled\":") + (it.enabled ? "true" : "false");
    o += "}";
    return o;
}

int CountItemsInSnapshot(const std::string& text) {
    int n = 0;
    const std::string needle = "\"logicalId\"";
    size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::string::npos) { n++; pos += needle.size(); }
    return n;
}

struct SnapFile {
    std::wstring path;
    std::wstring name;
    std::wstring createdAt;
    int total = 0;
    long long size = 0;
    FILETIME ft{};
};

std::vector<SnapFile> ListSnapFiles() {
    std::vector<SnapFile> out;
    std::wstring dir = BackupDir();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(JoinPath(dir, L"*.json").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        SnapFile sf;
        sf.name = fd.cFileName;
        sf.path = JoinPath(dir, fd.cFileName);
        sf.size = ((long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        sf.ft = fd.ftLastWriteTime;
        sf.createdAt = FormatFileTime(fd.ftLastWriteTime);
        std::string text;
        if (ReadWholeFile(sf.path, text)) sf.total = CountItemsInSnapshot(text);
        out.push_back(sf);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(out.begin(), out.end(), [](const SnapFile& a, const SnapFile& b) {
        return CompareFileTime(&a.ft, &b.ft) > 0;
    });
    return out;
}

void PruneBackups() {
    auto list = ListSnapFiles();
    for (size_t i = kMaxBackups; i < list.size(); ++i) DeleteFileW(list[i].path.c_str());
}

}  // namespace

bool CreateSnapshot(std::wstring& outPath, int& total, std::wstring& err) {
    ScanResult res = ScanAll(false);
    std::string body;
    body.reserve(res.items.size() * 260 + 128);
    body += "{\"version\":2,\"createdAt\":\"" + JsonEscW(res.timestamp) + "\",\"items\":[";
    for (size_t i = 0; i < res.items.size(); ++i) {
        if (i) body += ",";
        body += ItemLine(res.items[i]);
    }
    body += "]}";

    std::wstring dir = BackupDir();
    std::wstring name = L"snapshot_" + NowStampForFile() + L".json";
    outPath = JoinPath(dir, name);
    if (!WriteWholeFile(outPath, body)) {
        err = L"无法写入快照文件：" + outPath;
        return false;
    }
    total = (int)res.items.size();
    PruneBackups();
    return true;
}

std::string ListSnapshotsJson() {
    auto list = ListSnapFiles();
    std::string body = "{\"ok\":true,\"backups\":[";
    for (size_t i = 0; i < list.size(); ++i) {
        if (i) body += ",";
        body += "{\"name\":\"" + JsonEscW(list[i].name) + "\"";
        body += ",\"path\":\"" + JsonEscW(list[i].path) + "\"";
        body += ",\"createdAt\":\"" + JsonEscW(list[i].createdAt) + "\"";
        body += ",\"total\":" + std::to_string(list[i].total);
        body += ",\"size\":" + std::to_string(list[i].size) + "}";
    }
    body += "]}";
    return body;
}

bool RestoreSnapshot(const std::wstring& path, int& applied, int& skipped, int& failed, std::wstring& err) {
    std::string text;
    if (!ReadWholeFile(path, text)) {
        err = L"无法读取快照文件";
        return false;
    }
    js::Value root;
    if (!js::Parse(text, root) || root.t != js::Value::OBJ) {
        err = L"快照文件格式无效";
        return false;
    }
    const js::Value* items = root.Find("items");
    if (!items || items->t != js::Value::ARR) {
        err = L"快照中没有可还原的条目";
        return false;
    }

    // 还原前自动留存当前状态
    std::wstring autoPath;
    int autoTotal = 0;
    std::wstring autoErr;
    CreateSnapshot(autoPath, autoTotal, autoErr);

    ScanResult current = ScanAll(true);
    std::map<std::wstring, Item> byId;
    for (const auto& it : current.items) byId[it.logicalId] = it;

    applied = skipped = failed = 0;
    for (const auto& entry : items->arr) {
        if (entry.t != js::Value::OBJ) { skipped++; continue; }
        std::wstring id = W(entry.Str("logicalId"));
        if (id.empty()) { skipped++; continue; }
        auto found = byId.find(id);
        if (found == byId.end()) { skipped++; continue; }
        bool want = entry.Bool("enabled", true);
        if (found->second.enabled == want) { skipped++; continue; }
        std::wstring e;
        if (SetItemState(found->second, want, e)) applied++;
        else failed++;
    }
    return true;
}

std::string SuggestionsJson() {
    ScanResult res = ScanAll(false);
    int total = (int)res.items.size();
    int off = 0, missing = 0, keep = 0;
    std::vector<const Item*> disabledList, missingList;
    for (const auto& it : res.items) {
        if (!it.enabled) { off++; disabledList.push_back(&it); }
        if (!it.exists) { missing++; missingList.push_back(&it); }
        if (it.critical) keep++;
    }
    auto snaps = ListSnapFiles();

    std::string o = "{\"ok\":true,\"suggestions\":[";
    auto sep = [&o](int i) { if (i) o += ","; };

    sep(0);
    o += "{\"id\":\"s1\",\"title\":\"总览：共 " + std::to_string(total) + " 项自启动，其中 " + std::to_string(off) +
         " 项已禁用\","
         "\"desc\":\"禁用不等于删除，随时可在这里重新启用，系统层面的注册表项与快捷方式都保持原样。\","
         "\"meta\":\"扫描耗时 " +
         std::to_string(res.elapsedMs) + " ms · 建议保留 " + std::to_string(keep) + " 项\","
         "\"acts\":[{\"act\":\"panel-backup\",\"label\":\"查看快照\",\"primary\":false}],"
         "\"more\":\"<p>自启动项越少，登录后系统越轻快。建议只保留安全软件、输入法、显卡与音频驱动组件；"
         "聊天工具、游戏平台、下载器等可以禁用，需要时手动打开即可。</p>\"}";

    sep(1);
    o += "{\"id\":\"s2\",\"title\":\"清理失效路径项\",\"desc\":\"有 " + std::to_string(missing) +
         " 项的指向文件已不存在，属于卸载残留。\","
         "\"meta\":\"残留项仍会拖慢登录时的 Shell 初始化\","
         "\"acts\":[";
    if (!missingList.empty()) {
        o += "{\"act\":\"reveal\",\"label\":\"打开所在位置\",\"path\":\"" +
             JsonEscW(missingList[0]->exePath.empty() ? missingList[0]->command : missingList[0]->exePath) + "\"},";
    }
    o += "{\"act\":\"expand\",\"label\":\"查看做法\"}],"
         "\"more\":\"<p>在自启动列表中筛选「路径失效」，逐项关闭开关后点击保存即可停用；"
         "如需彻底删除，请在注册表编辑器或启动文件夹中手动移除对应条目。</p>\"}";

    sep(2);
    o += "{\"id\":\"s3\",\"title\":\"保留安全与驱动组件\",\"desc\":\"识别到 " + std::to_string(keep) +
         " 项建议保留项（安全软件、输入法、显卡/音频驱动）。\","
         "\"meta\":\"禁用后可能影响系统安全性或硬件功能\","
         "\"acts\":[{\"act\":\"expand\",\"label\":\"查看做法\"}],"
         "\"more\":\"<p>列表中以「建议保留」标记的条目，关闭前请确认其作用。"
         "安全防护类组件关闭后系统可能失去实时防护。</p>\"}";

    sep(3);
    o += "{\"id\":\"s4\",\"title\":\"先做一次状态快照\",\"desc\":\"当前目录已有 " + std::to_string(snaps.size()) +
         " 份快照，可在调整前再备份一次。\","
         "\"meta\":\"快照只记录启用状态，不包含任何账号或隐私数据\","
         "\"acts\":[{\"act\":\"backup\",\"label\":\"立即备份\",\"primary\":true},"
         "{\"act\":\"panel-backup\",\"label\":\"快照列表\"}],"
         "\"more\":\"<p>还原快照只会把启用状态写回系统，不会新增或删除任何自启动项。</p>\"}";

    sep(4);
    o += "{\"id\":\"s5\",\"title\":\"批量保存更快\",\"desc\":\"多选改动后一次保存，写入"
         "只在点击保存时发生。\","
         "\"meta\":\"原生实现，单项写入通常在数毫秒内完成\","
         "\"acts\":[{\"act\":\"expand\",\"label\":\"查看做法\"}],"
         "\"more\":\"<p>改动先进入暂存区，点击「保存变更」（或 Ctrl + S）才写入系统；"
         "放弃改动不会影响系统当前设置。</p>\"}";

    o += "]}";
    return o;
}
