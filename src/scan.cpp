#include "common.h"
#include <initguid.h>
#include <knownfolders.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <taskschd.h>
#include <comdef.h>
#include <algorithm>

#pragma comment(lib, "taskschd.lib")
#pragma comment(lib, "shlwapi.lib")

namespace {

const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t* kApprovedRun = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
const wchar_t* kApprovedRun32 = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run32";
const wchar_t* kApprovedFolder = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\StartupFolder";

std::wstring Expand(const std::wstring& s) {
    if (s.find(L'%') == std::wstring::npos) return s;
    wchar_t buf[4096];
    DWORD n = ExpandEnvironmentStringsW(s.c_str(), buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    if (n == 0 || n > sizeof(buf) / sizeof(buf[0])) return s;
    return std::wstring(buf, n - 1);
}

// 从命令行中解析出可执行文件路径
std::wstring ParseExeFromCommand(const std::wstring& raw) {
    std::wstring cmd = Trim(raw);
    if (cmd.empty()) return L"";
    if (cmd[0] == L'"') {
        size_t end = cmd.find(L'"', 1);
        if (end != std::wstring::npos) return cmd.substr(1, end - 1);
        return cmd.substr(1);
    }
    std::wstring low = ToLower(cmd);
    size_t pos = low.find(L".exe");
    if (pos != std::wstring::npos) return cmd.substr(0, pos + 4);
    pos = low.find(L".com");
    if (pos != std::wstring::npos && pos <= 260) return cmd.substr(0, pos + 4);
    pos = low.find(L".bat");
    if (pos != std::wstring::npos && pos <= 260) return cmd.substr(0, pos + 4);
    size_t sp = cmd.find(L' ');
    if (sp != std::wstring::npos) return cmd.substr(0, sp);
    return cmd;
}

bool FileExists(const std::wstring& p) {
    if (p.empty()) return false;
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// StartupApproved 二进制状态：首字节 0x02/0x06 为启用，其余为禁用
bool ReadApproved(HKEY root, const wchar_t* sub, const std::wstring& valueName, bool& found) {
    found = false;
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) return true;
    BYTE data[64];
    DWORD cb = sizeof(data);
    DWORD type = 0;
    LONG r = RegQueryValueExW(k, valueName.c_str(), nullptr, &type, data, &cb);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || type != REG_BINARY || cb == 0) return true;
    found = true;
    BYTE b0 = data[0];
    return b0 == 0x02 || b0 == 0x06 || b0 == 0x00;
}

bool WriteApproved(HKEY root, const wchar_t* sub, const std::wstring& valueName, bool enable, std::wstring& err) {
    HKEY k = nullptr;
    LONG r = RegCreateKeyExW(root, sub, 0, nullptr, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &k, nullptr);
    if (r != ERROR_SUCCESS) {
        err = L"无法打开启动审批注册表键，错误码 " + std::to_wstring(r);
        return false;
    }
    BYTE data[12] = {0};
    if (enable) {
        data[0] = 0x02;
    } else {
        data[0] = 0x03;
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        memcpy(data + 4, &ft, 8);
    }
    r = RegSetValueExW(k, valueName.c_str(), 0, REG_BINARY, data, sizeof(data));
    RegCloseKey(k);
    if (r != ERROR_SUCCESS) {
        err = L"写入启动审批状态失败，错误码 " + std::to_wstring(r);
        return false;
    }
    // 回读校验，确保真正落盘
    bool found = false;
    bool now = ReadApproved(root, sub, valueName, found);
    if (!found || now != enable) {
        err = L"写入后校验失败，状态未生效";
        return false;
    }
    return true;
}

struct CriticalRule {
    const wchar_t* keyword;
    const wchar_t* reason;
};

const CriticalRule kCriticalRules[] = {
    {L"defender", L"系统安全防护，禁用后降低系统安全性"},
    {L"securityhealth", L"Windows 安全中心组件"},
    {L"antivirus", L"安全防护软件"},
    {L"kaspersky", L"安全防护软件"},
    {L"malwarebytes", L"安全防护软件"},
    {L"eset", L"安全防护软件"},
    {L"火绒", L"安全防护软件"},
    {L"nvidia", L"显卡驱动相关组件，禁用可能影响显示与游戏性能"},
    {L"amd", L"显卡/芯片组驱动相关组件"},
    {L"intel", L"芯片组/显卡驱动相关组件"},
    {L"realtek", L"声卡/网卡驱动组件"},
    {L"synaptics", L"触控板驱动"},
    {L"elan", L"触控板驱动"},
    {L"ime", L"输入法相关组件，禁用可能无法正常输入中文"},
    {L"ctfmon", L"输入法与系统文字服务"},
    {L"onedrive", L"文件同步客户端，禁用后云文件不再自动同步"},
    {L"icloud", L"文件同步客户端"},
    {L"dropbox", L"文件同步客户端"},
    {L"audio", L"音频驱动服务组件"},
    {L"dolby", L"音频增强组件"},
    {L"dts", L"音频增强组件"},
};

void ApplyCriticalRule(Item& it) {
    std::wstring hay = ToLower(it.name + L" " + it.exePath + L" " + it.command);
    for (const auto& rule : kCriticalRules) {
        if (hay.find(rule.keyword) != std::wstring::npos) {
            it.critical = true;
            it.criticalReason = rule.reason;
            return;
        }
    }
}

void ScanRunKey(HKEY root, REGSAM extra, const wchar_t* rootName, const wchar_t* viewName, const wchar_t* groupLabel,
                const wchar_t* approvedSub, std::vector<Item>& items, std::vector<std::wstring>& warnings) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, kRunKey, 0, KEY_READ | extra, &key) != ERROR_SUCCESS) return;

    for (DWORD idx = 0;; ++idx) {
        wchar_t nameBuf[1024];
        DWORD nameLen = (DWORD)(sizeof(nameBuf) / sizeof(nameBuf[0]));
        BYTE dataBuf[8192];
        DWORD dataLen = sizeof(dataBuf);
        DWORD type = 0;
        LONG r = RegEnumValueW(key, idx, nameBuf, &nameLen, nullptr, &type, dataBuf, &dataLen);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS) {
            if (idx > 4096) break;
            continue;
        }
        if (type != REG_SZ && type != REG_EXPAND_SZ) continue;

        Item it;
        it.kind = L"reg";
        it.source = L"注册表";
        it.sourceLabel = groupLabel;
        it.scope = (root == HKEY_LOCAL_MACHINE) ? L"machine" : L"user";
        it.regRoot = rootName;
        it.regView = viewName;
        it.valueName.assign(nameBuf, nameLen);
        it.name = it.valueName;
        it.command = Trim(std::wstring((const wchar_t*)dataBuf, dataLen / sizeof(wchar_t)));
        // 去掉尾部多余 NUL
        while (!it.command.empty() && it.command.back() == L'\0') it.command.pop_back();
        it.command = Expand(it.command);
        it.exePath = ParseExeFromCommand(it.command);
        it.exists = FileExists(it.exePath);
        it.detail = it.exists ? L"" : L"目标文件不存在";
        bool found = false;
        it.enabled = ReadApproved(root, approvedSub, it.valueName, found);
        bool foundDummy = false;
        (void)foundDummy;
        it.type = FileExists(it.exePath) ? L"exe" : L"unknown";
        ApplyCriticalRule(it);
        it.logicalId = L"reg|" + it.regRoot + L"|" + it.regView + L"|" + it.valueName;
        items.push_back(it);
    }
    RegCloseKey(key);
}

void ScanFolder(REFKNOWNFOLDERID id, const wchar_t* scopeTag, HKEY root, const wchar_t* groupLabel, std::vector<Item>& items,
                std::vector<std::wstring>& warnings) {
    wchar_t* path = nullptr;
    if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &path)) || !path) return;
    std::wstring dir = path;
    CoTaskMemFree(path);

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring full = JoinPath(dir, fd.cFileName);
        std::wstring low = ToLower(fd.cFileName);
        bool known = false;
        const wchar_t* exts[] = {L".lnk", L".url", L".exe", L".bat", L".cmd", L".vbs", L".ps1"};
        for (auto e : exts) {
            size_t n = wcslen(e);
            if (low.size() >= n && low.compare(low.size() - n, n, e) == 0) { known = true; break; }
        }
        if (!known) continue;

        Item it;
        it.kind = L"folder";
        it.source = L"启动文件夹";
        it.sourceLabel = groupLabel;
        it.scope = (root == HKEY_LOCAL_MACHINE) ? L"machine" : L"user";
        it.valueName = full;
        it.name = fd.cFileName;
        it.command = full;
        it.type = low.substr(low.find_last_of(L'.') + 1);

        // 解析快捷方式目标
        if (it.type == L"lnk") {
            IShellLinkW* link = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                           (void**)&link)) && link) {
                IPersistFile* pf = nullptr;
                if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, (void**)&pf)) && pf) {
                    if (SUCCEEDED(pf->Load(full.c_str(), STGM_READ))) {
                        wchar_t target[MAX_PATH * 2] = {0};
                        WIN32_FIND_DATAW wfd;
                        if (SUCCEEDED(link->GetPath(target, (int)(sizeof(target) / sizeof(target[0])), &wfd, 0)) &&
                            target[0]) {
                            it.exePath = Expand(target);
                            it.detail = L"-> " + it.exePath;
                        }
                    }
                    pf->Release();
                }
                link->Release();
            }
        } else {
            it.exePath = full;
        }
        it.exists = FileExists(it.exePath);
        bool found = false;
        it.enabled = ReadApproved(root, kApprovedFolder, full, found);
        ApplyCriticalRule(it);
        it.logicalId = std::wstring(L"folder|") + scopeTag + L"|" + full;
        items.push_back(it);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

void ScanTasks(bool showSystemTasks, std::vector<Item>& items, std::vector<std::wstring>& warnings) {
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hrInit);

    ITaskService* svc = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService, (void**)&svc);
    if (FAILED(hr) || !svc) {
        warnings.push_back(L"无法连接任务计划程序服务，已跳过计划任务来源");
        if (needUninit) CoUninitialize();
        return;
    }
    VARIANT empty;
    VariantInit(&empty);
    hr = svc->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) {
        warnings.push_back(L"任务计划程序连接失败，已跳过计划任务来源");
        svc->Release();
        if (needUninit) CoUninitialize();
        return;
    }

    ITaskFolder* root = nullptr;
    BSTR rootPath = SysAllocString(L"\\");
    hr = svc->GetFolder(rootPath, &root);
    SysFreeString(rootPath);
    if (FAILED(hr) || !root) {
        svc->Release();
        if (needUninit) CoUninitialize();
        return;
    }

    std::vector<ITaskFolder*> stack;
    stack.push_back(root);
    int guard = 0;
    while (!stack.empty() && guard++ < 512) {
        ITaskFolder* folder = stack.back();
        stack.pop_back();

        IRegisteredTaskCollection* tasks = nullptr;
        if (SUCCEEDED(folder->GetTasks(TASK_ENUM_HIDDEN, &tasks)) && tasks) {
            LONG count = 0;
            tasks->get_Count(&count);
            for (LONG i = 1; i <= count; ++i) {
                VARIANT idx;
                VariantInit(&idx);
                idx.vt = VT_I4;
                idx.lVal = i;
                IRegisteredTask* task = nullptr;
                if (FAILED(tasks->get_Item(idx, &task)) || !task) continue;

                BSTR bpath = nullptr;
                BSTR bname = nullptr;
                task->get_Path(&bpath);
                task->get_Name(&bname);
                std::wstring path = bpath ? bpath : L"";
                std::wstring name = bname ? bname : L"";
                if (bpath) SysFreeString(bpath);
                if (bname) SysFreeString(bname);

                bool isSystem = ToLower(path).rfind(L"\\microsoft\\windows\\", 0) == 0;
                if (isSystem && !showSystemTasks) {
                    task->Release();
                    continue;
                }

                VARIANT_BOOL enabled = VARIANT_TRUE;
                task->get_Enabled(&enabled);

                Item it;
                it.kind = L"task";
                it.source = L"计划任务";
                it.scope = isSystem ? L"sys" : L"user";
                it.sourceLabel = isSystem ? L"计划任务 · 系统" : L"计划任务";
                it.name = name;
                it.taskPath = path;
                it.enabled = (enabled != VARIANT_FALSE);

                ITaskDefinition* def = nullptr;
                if (SUCCEEDED(task->get_Definition(&def)) && def) {
                    // 仅保留登录/开机触发的任务，与旧版 PowerShell 版本语义保持一致
                    bool bootLike = false;
                    ITriggerCollection* triggers = nullptr;
                    if (SUCCEEDED(def->get_Triggers(&triggers)) && triggers) {
                        LONG tc = 0;
                        triggers->get_Count(&tc);
                        for (LONG ti = 1; ti <= tc && !bootLike; ++ti) {
                            ITrigger* trg = nullptr;
                            if (FAILED(triggers->get_Item(ti, &trg)) || !trg) continue;
                            TASK_TRIGGER_TYPE2 ttype = TASK_TRIGGER_EVENT;
                            if (SUCCEEDED(trg->get_Type(&ttype)) &&
                                (ttype == TASK_TRIGGER_LOGON || ttype == TASK_TRIGGER_BOOT)) {
                                bootLike = true;
                            }
                            trg->Release();
                        }
                        triggers->Release();
                    }
                    if (!bootLike) {
                        def->Release();
                        task->Release();
                        continue;
                    }
                    IActionCollection* actions = nullptr;
                    if (SUCCEEDED(def->get_Actions(&actions)) && actions) {
                        LONG ac = 0;
                        actions->get_Count(&ac);
                        for (LONG ai = 1; ai <= ac && it.command.empty(); ++ai) {
                            IAction* action = nullptr;
                            if (FAILED(actions->get_Item(ai, &action)) || !action) continue;
                            TASK_ACTION_TYPE at = TASK_ACTION_EXEC;
                            action->get_Type(&at);
                            if (at == TASK_ACTION_EXEC) {
                                IExecAction* ex = nullptr;
                                if (SUCCEEDED(action->QueryInterface(IID_IExecAction, (void**)&ex)) && ex) {
                                    BSTR epath = nullptr;
                                    BSTR eargs = nullptr;
                                    ex->get_Path(&epath);
                                    ex->get_Arguments(&eargs);
                                    std::wstring p = epath ? epath : L"";
                                    std::wstring a = eargs ? eargs : L"";
                                    if (epath) SysFreeString(epath);
                                    if (eargs) SysFreeString(eargs);
                                    it.exePath = Expand(p);
                                    it.command = it.exePath + (a.empty() ? L"" : (L" " + a));
                                    ex->Release();
                                }
                            }
                            action->Release();
                        }
                        actions->Release();
                    }
                    BSTR author = nullptr;
                    IRegistrationInfo* regInfo = nullptr;
                    if (SUCCEEDED(def->get_RegistrationInfo(&regInfo)) && regInfo) {
                        regInfo->get_Author(&author);
                        if (author) {
                            it.publisher = author;
                            SysFreeString(author);
                        }
                        regInfo->Release();
                    }
                    def->Release();
                }
                if (it.exePath.empty()) it.command = path;
                it.type = L"task";
                it.exists = FileExists(it.exePath);
                it.detail = path;
                ApplyCriticalRule(it);
                it.logicalId = L"task|" + path;
                items.push_back(it);
                task->Release();
            }
            tasks->Release();
        }

        ITaskFolderCollection* subs = nullptr;
        if (SUCCEEDED(folder->GetFolders(0, &subs)) && subs) {
            LONG sc = 0;
            subs->get_Count(&sc);
            for (LONG i = 1; i <= sc; ++i) {
                VARIANT idx;
                VariantInit(&idx);
                idx.vt = VT_I4;
                idx.lVal = i;
                ITaskFolder* sub = nullptr;
                if (SUCCEEDED(subs->get_Item(idx, &sub)) && sub) stack.push_back(sub);
            }
            subs->Release();
        }
        folder->Release();
    }

    svc->Release();
    if (needUninit) CoUninitialize();
}

}  // namespace

ScanResult ScanAll(bool showSystemTasks) {
    ScanResult res;
    res.timestamp = TimestampNowIso();
    DWORD t0 = GetTickCount();

    ScanRunKey(HKEY_CURRENT_USER, 0, L"HKCU", L"Run", L"注册表 · 当前用户", kApprovedRun, res.items, res.warnings);
    ScanRunKey(HKEY_LOCAL_MACHINE, 0, L"HKLM", L"Run", L"注册表 · 所有用户", kApprovedRun, res.items, res.warnings);
    ScanRunKey(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, L"HKLM", L"Run32", L"注册表 · 32 位视图", kApprovedRun32,
               res.items, res.warnings);

    ScanFolder(FOLDERID_Startup, L"user", HKEY_CURRENT_USER, L"启动文件夹 · 当前用户", res.items, res.warnings);
    ScanFolder(FOLDERID_CommonStartup, L"common", HKEY_LOCAL_MACHINE, L"启动文件夹 · 所有用户", res.items,
               res.warnings);

    ScanTasks(showSystemTasks, res.items, res.warnings);

    std::stable_sort(res.items.begin(), res.items.end(), [](const Item& a, const Item& b) {
        if (a.sourceLabel != b.sourceLabel) return a.sourceLabel < b.sourceLabel;
        return a.name < b.name;
    });

    res.elapsedMs = (int)(GetTickCount() - t0);
    return res;
}

bool SetItemState(const Item& it, bool enable, std::wstring& err) {
    if (it.kind == L"reg") {
        HKEY root = (it.regRoot == L"HKLM") ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
        const wchar_t* sub = (it.regView == L"Run32") ? kApprovedRun32 : kApprovedRun;
        return WriteApproved(root, sub, it.valueName, enable, err);
    }
    if (it.kind == L"folder") {
        HKEY root = (it.scope == L"machine") ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
        return WriteApproved(root, kApprovedFolder, it.valueName, enable, err);
    }
    if (it.kind == L"task") {
        HRESULT hrInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool needUninit = SUCCEEDED(hrInit);
        ITaskService* svc = nullptr;
        HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService, (void**)&svc);
        if (FAILED(hr) || !svc) {
            err = L"无法连接任务计划程序服务";
            if (needUninit) CoUninitialize();
            return false;
        }
        VARIANT empty;
        VariantInit(&empty);
        hr = svc->Connect(empty, empty, empty, empty);
        if (FAILED(hr)) {
            svc->Release();
            if (needUninit) CoUninitialize();
            err = L"任务计划程序连接失败";
            return false;
        }

        std::wstring fullPath = it.taskPath;
        size_t pos = fullPath.find_last_of(L'\\');
        std::wstring folderPath = (pos == std::wstring::npos) ? L"\\" : fullPath.substr(0, pos);
        if (folderPath.empty()) folderPath = L"\\";
        std::wstring taskName = (pos == std::wstring::npos) ? fullPath : fullPath.substr(pos + 1);

        ITaskFolder* folder = nullptr;
        BSTR bFolder = SysAllocString(folderPath.c_str());
        hr = svc->GetFolder(bFolder, &folder);
        SysFreeString(bFolder);
        if (FAILED(hr) || !folder) {
            svc->Release();
            if (needUninit) CoUninitialize();
            err = L"未找到计划任务所在目录：" + folderPath;
            return false;
        }

        IRegisteredTask* task = nullptr;
        BSTR bName = SysAllocString(taskName.c_str());
        hr = folder->GetTask(bName, &task);
        if (FAILED(hr) || !task) {
            SysFreeString(bName);
            folder->Release();
            svc->Release();
            if (needUninit) CoUninitialize();
            err = L"未找到计划任务：" + taskName;
            return false;
        }

        // IRegisteredTask::put_Enabled 直接持久化启用/禁用状态，等价于任务计划程序界面的启用/禁用
        HRESULT hrEnable = task->put_Enabled(enable ? VARIANT_TRUE : VARIANT_FALSE);
        bool ok = false;
        if (SUCCEEDED(hrEnable)) {
            VARIANT_BOOL cur = VARIANT_FALSE;
            if (SUCCEEDED(task->get_Enabled(&cur)) && ((cur != VARIANT_FALSE) == enable)) {
                ok = true;
            } else {
                err = L"任务状态回读不一致，可能被系统策略覆盖";
            }
        } else {
            wchar_t msg[192];
            swprintf_s(msg, L"设置任务状态失败，错误码 0x%08X（非管理员身份通常无法修改系统级任务）",
                       (unsigned)hrEnable);
            err = msg;
        }

        SysFreeString(bName);
        task->Release();
        folder->Release();
        svc->Release();
        if (needUninit) CoUninitialize();
        return ok;
    }
    err = L"未知的启动项类型";
    return false;
}
