#pragma once
// 公共类型与接口声明：开机自启动管理器（Win32 + WebView2 轻量版）
#include <windows.h>
#include <string>
#include <vector>
#include <map>

// 一条自启动项
struct Item {
    std::wstring logicalId;     // 稳定唯一标识
    std::wstring name;
    std::wstring kind;          // reg | folder | task
    std::wstring source;        // 注册表 / 启动文件夹 / 计划任务
    std::wstring sourceLabel;   // 分组标题
    std::wstring scope;         // user / machine / sys
    std::wstring command;
    std::wstring exePath;
    std::wstring detail;
    std::wstring taskPath;
    std::wstring type;
    std::wstring publisher;
    bool exists = false;
    bool enabled = true;
    bool critical = false;
    std::wstring criticalReason;

    // 内部字段（不输出到 JSON）
    std::wstring regRoot;       // HKCU / HKLM
    std::wstring regView;       // Run / Run32
    std::wstring valueName;     // 注册表值名 / 启动文件夹完整路径
};

struct ScanResult {
    std::vector<Item> items;
    std::vector<std::wstring> warnings;
    std::wstring timestamp;
    int elapsedMs = 0;
};

// ---------- 扫描与启停 ----------
ScanResult ScanAll(bool showSystemTasks);
bool SetItemState(const Item& it, bool enable, std::wstring& err);

// ---------- 快照 ----------
bool CreateSnapshot(std::wstring& outPath, int& total, std::wstring& err);
std::string ListSnapshotsJson();
bool RestoreSnapshot(const std::wstring& path, int& applied, int& skipped, int& failed, std::wstring& err);

// ---------- 图标 ----------
void IconsForTargets(const std::vector<std::wstring>& targets, std::string& keysJson, std::string& resultsJson);
bool IconPngByKey(const std::string& key, std::vector<BYTE>& out);

// ---------- 建议面板 ----------
std::string SuggestionsJson();

// ---------- 环境信息 ----------
bool ProcessIsElevated();
std::wstring DataDir();
std::wstring ExePath();

// ---------- HTTP 风格响应 ----------
struct ApiResponse {
    int status = 200;
    std::string type = "application/json; charset=utf-8";
    std::string body;            // 文本响应体（JSON / HTML）
    std::vector<BYTE> bin;       // 二进制响应体（图标）
    bool binary = false;
    std::string headers;         // 额外头（可空）
};

ApiResponse HandleApi(const std::string& method, const std::wstring& pathAndQuery,
                      const std::string& body, const std::wstring& htmlAsset);

// ---------- 工具函数 ----------
std::string U8(const std::wstring& w);
std::wstring W(const std::string& s);
std::string JsonEsc(const std::string& s);
std::string JsonEscW(const std::wstring& w);
std::wstring TimestampNowIso();
std::wstring FormatFileTime(const FILETIME& ft);
bool ReadWholeFile(const std::wstring& path, std::string& out);
bool WriteWholeFile(const std::wstring& path, const std::string& data);
bool EnsureDir(const std::wstring& path);
bool DirExists(const std::wstring& path);
std::wstring JoinPath(const std::wstring& a, const std::wstring& b);
std::wstring ExeDir();
void AppendUtf8(std::string& out, const std::wstring& w);
std::wstring Trim(const std::wstring& s);
std::wstring ToLower(const std::wstring& s);
std::wstring NowStampForFile();
