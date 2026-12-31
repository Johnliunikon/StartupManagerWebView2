# 开机自启动管理器 · StartupManager

面向 Windows 的**极致轻量化**开机自启动项管理器：C++ Win32 原生后端 + 系统 WebView2 内核，单文件 `StartupManager.exe` 仅 **0.473 MB**（495,616 字节，内含 11 尺寸应用图标），不携带 Chromium、不携带 Node.js 运行时。这个是我用腾讯的 Marvis 直接做的，它来上传的，除了这句话，我没有动任何的东西。，我没有做任何的代码，我只对它提了修改建议。然后底下图片上面的AI生成是Marvis产出图片都会有的一个标志，但是确实是软件的截屏。

> 同一套前端界面（`assets/index.html`）此前运行在 Electron 上，安装包 72.5 MB；改用系统 WebView2 后体积降到 0.473 MB，**体积减少约 99.35%**，同时保留完整的界面与交互。

---

## 界面截图

| 亮色 | 暗色 |
| --- | --- |
| ![亮色主题](docs/screenshot-light.png) | ![暗色主题](docs/screenshot-dark.png) |

截图取自 x64 Release 真机运行（1778 × 1004，视图筛选为「建议保留」，即默认受保护的关键自启动项）。

---

## 特性

| 能力 | 说明 |
| --- | --- |
| 只读扫描 | 一次性汇总注册表 `Run` / `Run32`（HKCU、HKLM，含 WOW64 32 位视图）、启动文件夹（当前用户 / 所有用户）、计划任务 2.0（递归子文件夹） |
| 无损启停 | 仅写 `StartupApproved` 审批位与任务 `Enabled` 状态，不删除任何注册表值、不删除任何文件、不改任务定义 |
| 离线图标提取 | 本地直接解析快捷方式目标并提取超大图标，转 PNG 缓存，全程不联网 |
| JSON 快照备份 / 还原 | 一键生成全量状态快照（最多保留 20 份）；还原前自动留存当前状态，可回滚 |
| 暂存批量保存 | 界面内先暂存多条启停意向，一次提交、逐条回读校验 |
| 建议保留保护 | 对安全软件、驱动、输入法、云同步等关键项标记为「建议保留」，操作前弹确认 |
| 搜索 / 筛选 | 关键词、状态、来源多维筛选，支持系统计划任务显隐 |
| 主题切换动画 | 明暗主题切换带旋转淡入淡出与全站配色过渡，遵循 `prefers-reduced-motion` |
| 管理员提权 | 页面内一键 `runas` 提权重启自身，提权后保留界面状态 |

## 技术选型

| 层 | 方案 |
| --- | --- |
| 窗口 / 逻辑 | C++17 + Win32 API，`wWinMain` 单实例（互斥量 + 窗口聚焦） |
| 界面渲染 | Microsoft Edge WebView2（`WebView2LoaderStatic.lib` 静态链接，无需附带 DLL） |
| 界面资源 | HTML/CSS/JS 以 `RCDATA` 编译进 exe，运行时从内存读取，磁盘上无散落前端文件 |
| 前后端通道 | 内置回环 HTTP 服务（默认端口 `18421`，占用时回落系统分配端口），前端 `fetch` 调用 `/api/*` |
| 图标 | `SHGetFileInfoW` + `SHGetImageList` + WIC 编码 PNG，FNV-1a 哈希做缓存键 |
| 计划任务 | Task Scheduler 2.0 COM（`ITaskService`） |
| 快照 | 纯 JSON，落盘于 `%LOCALAPPDATA%\StartupManagerWebView2\backups\` |

启动顺序：`HttpServerStart` → 创建 WebView2 环境 → 创建窗口 → 消息循环；退出时 `HttpServerStop` → 释放控制器 → `CoUninitialize`。

## 实测数据

测试机：Windows 11 Build 26300，WebView2 运行时 159.x，MSVC 14.44，x64 Release。

| 指标 | 数值 |
| --- | --- |
| exe 体积 | 495,616 字节（0.473 MB，含 11 尺寸图标资源），Release 目录仅 1 个文件 |
| 冷启动窗口可见 | 中位数 544 ms（min 531 / max 1073，首次含运行时首启） |
| 冷启动端口就绪 | 中位数 539 ms（min 529 / max 1056） |
| 热启动窗口可见 | 中位数 544 ms（min 537 / max 546） |
| 热启动端口就绪 | 中位数 530 ms（min 525 / max 537） |
| 主进程内存 | 工作集 40.6 MB / 私有 32.1 MB |
| WebView2 子进程 | 6 个，工作集合计 353.3 MB（共享 Chromium 运行时，属 WebView2 正常水平） |
| 全量内存合计 | 约 394 MB 工作集 |
| 只读扫描（默认视图 65 项） | 197 ms |
| 全量扫描（含系统任务 117 项） | 665 ms |
| 建议列表 | 190 ms |
| 20 项图标提取 | 69 ms |
| 快照写入（65 项） | 22,276 字节 JSON |

## 构建

### 依赖

- Windows 10/11（x64 或 ARM64）
- Visual Studio 2022（MSVC v143 或更高，需 C++ 桌面开发工具集）
- CMake ≥ 3.20
- WebView2 SDK（`Microsoft.Web.WebView2` NuGet 包）
- 运行期需要 WebView2 Runtime（Win11 已内置；Win10 可装 Evergreen Runtime）

### Windows 原生构建

```bat
:: 1. 解压 WebView2 SDK 到 third_party/webview2/
::    使 third_party/webview2/build/native/include/WebView2.h 存在
::    下载：https://www.nuget.org/packages/Microsoft.Web.WebView2
::    .nupkg 即 zip，改后缀解压即可

:: 2. 配置 + 编译
call "<VS安装目录>\VC\Auxiliary\Build\vcvars64.bat"
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel 8
```

产物：`build\Release\StartupManager.exe`（单文件，无额外 DLL）。

ARM64 目标把 `-A x64` 换成 `-A ARM64` 即可：CMake 会按生成器平台自动挑选 SDK 里对应的 `arm64/WebView2LoaderStatic.lib`，也可用 `-DWEBVIEW2_ARCH=arm64` 显式指定。注意 ARM64 产物需在 ARM64 主机（或装了 MSVC ARM64 生成工具的机器）上构建。

若 SDK 不在默认位置，可用 `-DWEBVIEW2_SDK_DIR=<path>` 指定 `build/native` 目录。

### GitHub Actions

仓库内置 `.github/workflows/release.yml`：推送 `v*` 标签或手动触发时，按矩阵并行编译 x64（`windows-latest`）与 ARM64（`windows-11-arm`）两个 Release，每个架构编译出单文件 exe 后自动用 Inno Setup 打成安装包，标签触发时由 `publish` 任务统一附加到 Release：

| 产物 | 说明 |
| --- | --- |
| `StartupManager-x64.exe` / `StartupManager-arm64.exe` | 免安装单文件，双击即用 |
| `StartupManager-x64-Setup.exe` / `StartupManager-arm64-Setup.exe` | 安装包，含卸载项与开始菜单 / 桌面快捷方式，快捷方式与卸载项图标均取自包内 `app.ico` |
| `SHA256SUMS.txt` | 上述四个产物合并的校验和 |

手动触发只产出构建物（artifact），不创建 Release。

### 安装包

安装包由 Inno Setup 6 脚本 `installer/StartupManager.iss` 生成，安装时把 `StartupManager.exe` 与 `assets/app.ico` 一并落盘：

- 安装目录：默认 `%ProgramFiles%\StartupManager`，写入需要管理员权限
- 快捷方式：开始菜单（含卸载入口）+ 桌面（可选勾选），图标取自包内 `app.ico`
- 卸载项：在「程序和功能」中显示应用图标
- 前置检查：未检测到 WebView2 Runtime 时给出提示，可继续安装（Win11 已内置，Win10 需装 Evergreen Runtime）
- 架构限定：x64 包放行 x64 与 ARM64 上的 x64 模拟环境，ARM64 包仅放行 ARM64

本地自行打包（需先备好 exe 与 Inno Setup 6）：

```bat
"%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe" ^
  /DMyTargetArch=x64 /DMyAppVersion=1.1.1 ^
  /DSourceExe=dist\StartupManager-x64.exe /DOutputDir=dist ^
  installer\StartupManager.iss
```

## 接口契约

前端与后端全部通过回环 HTTP 通信，无 `postMessage`，便于替换调试界面。

| 方法 | 路径 | 说明 |
| --- | --- | --- |
| GET | `/api/scan?showSystemTasks=1\|0` | 返回 `items[]`、`groups[]`、`warnings[]`、`timestamp` |
| POST | `/api/apply` | `{changes:[{id,enable,name}]}` → `{results[],applied,failed}` |
| POST | `/api/icons` | `{items:[{target}]}` → `{keys{},results{}}` |
| GET | `/api/icon?k=<key>` | PNG 图标流 |
| POST | `/api/backup` | 生成快照 → `{path,total}` |
| GET | `/api/backups` | `{backups:[{name,createdAt,total,size,path}]}` |
| POST | `/api/restore` | `{path}` → `{applied,skipped,failed}` |
| GET | `/api/suggestions` | 建议卡片数据 |
| POST | `/api/reveal` | 在资源管理器中定位文件 |
| POST | `/api/elevate` | `ShellExecuteEx` + `runas` 提权重启自身 |
| POST | `/api/shutdown` | 退出服务并关闭进程 |
| GET | `/api/info` | `{isAdmin,port,runtime,dataDir}` |

## 安全说明

本工具会修改系统启动配置，请务必先读本节。

1. **只写审批位，不删内容。** 禁用一项时，写入的是 `StartupApproved` 审批位（`0x02` 启用 / `0x03` + FILETIME 禁用）或计划任务的 `Enabled` 标志；注册表值、快捷方式、任务定义均**保持原样**，随时可在本工具或系统「任务管理器 → 启动」中恢复。
2. **不做破坏性清理。** 不提供任何"删除启动项"操作；对失效路径只做标记提示，不自动移除。
3. **快照可回滚。** 每次还原前自动把当前状态另存为一份新快照，最多保留 20 份，误操作可回溯。
4. **建议保留保护。** 安全软件、驱动、输入法、系统组件等关键项带「建议保留」标记，批量应用中会单独提示。
5. **提权显式触发。** 非管理员可正常只读浏览；只有写操作需要提权，且必须由用户点击触发 `runas` 重启动，无静默提权。
6. **本地回环，不联网。** HTTP 服务只监听 `127.0.0.1`，无外网通信、无遥测、无账号体系；图标提取完全离线。
7. **数据位置。** 快照与 WebView2 用户数据位于 `%LOCALAPPDATA%\StartupManagerWebView2\`，卸载时可直接删除该目录。
8. **请自行评估风险。** 禁用系统关键启动项可能影响安全防护或硬件功能，操作前请确认条目用途，或先用系统还原点 / 本工具快照备份。

建议首次使用流程：打开 → 点「备份」生成基线快照 → 再调整启动项。

## 已知限制

- 支持 Windows x64 与 ARM64，分架构发行各自独立的单文件二进制（不做单 EXE 双架构）；x86 可用 `-A Win32` 自行构建但未测试。
- 计划任务的隐藏任务默认不展示，需在界面勾选「显示系统计划任务」。
- 首次启动需初始化 WebView2 用户数据目录，会比后续热启动慢（首启含运行时冷加载）。
- 快照格式版本为 2，跨大版本还原会做字段兼容但可能跳过无法识别的条目。

## 目录结构

```
.
├─ src/                  # C++ 后端
│  ├─ main.cpp           # 入口、窗口、WebView2 宿主
│  ├─ api.cpp            # /api/* 路由分发
│  ├─ http.cpp           # 回环 HTTP 服务
│  ├─ scan.cpp           # 注册表 / 启动文件夹 / 计划任务扫描与写回
│  ├─ state.cpp          # 快照创建、列举、还原
│  ├─ icon.cpp           # 图标解析与 PNG 编码
│  ├─ json.h             # 轻量 JSON 解析器
│  ├─ util.cpp           # 路径、编码、时间等工具
│  └─ common.h           # 公共结构体与声明
├─ assets/index.html     # 界面（编译进 exe 的 RCDATA）
├─ assets/app.ico        # 应用图标（编译进 exe；安装包内用于快捷方式与卸载项）
├─ assets/icons/         # 首字母兜底图标（23 个 PNG）
├─ app.rc                # 资源脚本
├─ installer/StartupManager.iss  # Inno Setup 安装包脚本
├─ docs/                 # README 截图
├─ CMakeLists.txt
├─ .github/workflows/release.yml
├─ .gitignore
├─ LICENSE
└─ README.md
```

## 许可

[MIT](LICENSE)
