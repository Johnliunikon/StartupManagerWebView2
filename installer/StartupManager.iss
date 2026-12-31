; StartupManager Inno Setup script
; 编译示例（x64）:
;   ISCC.exe /DMyTargetArch=x64 /DMyAppVersion=1.1.1 /DSourceExe=..\dist\StartupManager-x64.exe
; 图标（assets\app.ico）随安装包一起落盘，用于开始菜单/桌面快捷方式与卸载项。

#ifndef MyAppVersion
  #define MyAppVersion "1.1.1"
#endif

#ifndef MyTargetArch
  #define MyTargetArch "x64"
#endif

#ifndef SourceExe
  #if MyTargetArch == "arm64"
    #define SourceExe "..\dist\StartupManager-arm64.exe"
  #else
    #define SourceExe "..\dist\StartupManager-x64.exe"
  #endif
#endif

#ifndef OutputDir
  #define OutputDir "..\dist"
#endif

#if MyTargetArch == "arm64"
  #define AllowedArch "arm64"
  #define InstallIn64 "arm64"
#else
  #define AllowedArch "x64compatible"
  #define InstallIn64 "x64compatible"
#endif

[Setup]
AppId={{9F3C1A52-7B4D-4E86-9C2A-1D5B8E7F4A03}
AppName=StartupManager
AppVersion={#MyAppVersion}
AppVerName=StartupManager {#MyAppVersion} ({#MyTargetArch})
AppPublisher=finestudio
AppPublisherURL=https://github.com/Johnliunikon/StartupManagerWebView2
AppSupportURL=https://github.com/Johnliunikon/StartupManagerWebView2/issues
AppUpdatesURL=https://github.com/Johnliunikon/StartupManagerWebView2/releases
VersionInfoVersion={#MyAppVersion}.0
VersionInfoProductName=StartupManager
VersionInfoProductVersion={#MyAppVersion}
DefaultDirName={autopf}\StartupManager
DefaultGroupName=StartupManager
DisableProgramGroupPage=yes
LicenseFile=..\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename=StartupManager-{#MyTargetArch}-Setup
SetupIconFile=..\assets\app.ico
UninstallDisplayIcon={app}\app.ico
UninstallDisplayName=StartupManager
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
ArchitecturesAllowed={#AllowedArch}
ArchitecturesInstallIn64BitMode={#InstallIn64}
MinVersion=10.0
CloseApplications=yes
RestartApplications=no
AllowNoIcons=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"; GroupDescription: "附加任务:"; Flags: checkedonce

[Files]
Source: {#SourceExe}; DestDir: "{app}"; DestName: "StartupManager.exe"; Flags: ignoreversion
Source: "..\assets\app.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\StartupManager"; Filename: "{app}\StartupManager.exe"; IconFilename: "{app}\app.ico"; WorkingDir: "{app}"
Name: "{group}\卸载 StartupManager"; Filename: "{uninstallexe}"
Name: "{autodesktop}\StartupManager"; Filename: "{app}\StartupManager.exe"; IconFilename: "{app}\app.ico"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\StartupManager.exe"; Description: "启动 StartupManager"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: filesandordirs; Name: "{app}\logs"

[Code]
function WebView2RuntimeMissing(): Boolean;
var
  Version: String;
begin
  Result := True;
  if RegQueryStringValue(HKLM64, 'SOFTWARE\WOW6432Node\Microsoft\EdgeUpdate\Clients\{F1E7F2A1-6A28-4A25-9E3B-1D2C46EE6B1C}', 'pv', Version) and (Version <> '') then
    Result := False
  else if RegQueryStringValue(HKLM64, 'SOFTWARE\Microsoft\EdgeUpdate\Clients\{F1E7F2A1-6A28-4A25-9E3B-1D2C46EE6B1C}', 'pv', Version) and (Version <> '') then
    Result := False;
end;

function InitializeSetup(): Boolean;
begin
  Result := True;
  if WebView2RuntimeMissing() then
  begin
    if MsgBox('未检测到 Microsoft Edge WebView2 运行时。' + #13#10 +
              '本程序界面依赖该运行时，Windows 11 已内置；Windows 10 可从微软官网安装 Evergreen Runtime。' + #13#10#13#10 +
              '是否仍继续安装？', mbConfirmation, MB_YESNO) = IDNO then
      Result := False;
  end;
end;
