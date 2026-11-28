; dsh-pet-ng 安装包脚本（Inno Setup 6）
;
; 与旧版 Electron/NSIS 安装器对齐的语义：
;   - per-user 安装到 %LOCALAPPDATA%\Programs\dsh-petNG，不强制提权（PrivilegesRequired=lowest）
;   - 允许用户改安装目录；升级时默认复用旧目录（UsePreviousAppDir）
;   - 数据在 <安装目录>\data\dsh-pet-ng：升级/重装前把 data 改名到安装目录同级的
;     dsh-pet-ng-data-keep，装完再改回来（旧版 build/installer.nsh 的 customInit/customInstall）；
;   - 卸载删除整个 data 目录（等价于 electron-builder 的 deleteAppDataOnUninstall）
;
; 编译（由 scripts/package-installer.ps1 调用）：
;   ISCC.exe /DAppVersion=2.0.0 dsh-pet-ng.iss
; 单独编译：
;   "%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe" cpp\installer\dsh-pet-ng.iss
;
; 可选预处理器定义：
;   AppVersion   产品版本（默认 2.0.0，正式打包由脚本从 cpp/CMakeLists.txt 读取）
;   AppIdSuffix  AppId 后缀，仅用于 package-smoke.ps1 的隔离测试安装（默认空）
;   OutputDir    输出目录（默认 ..\..\dist）

#define AppName "dsh-petNG"
#define ExeName "dsh-pet-ng.exe"
#define Root "..\.."
#ifndef PayloadDir
  #define PayloadDir Root + "\build\windows-x64"
#endif
#ifndef AppVersion
  #define AppVersion "2.0.0"
#endif
#ifndef AppIdSuffix
  #define AppIdSuffix ""
#endif
#ifndef OutputDir
  #define OutputDir "..\..\dist"
#endif

[Setup]
; AppId 固定：升级识别、卸载注册表项都依赖它。字符串与 electron-builder 的 appId 一致。
AppId=cn.luoqingciya.dshpetng{#AppIdSuffix}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=luoqingciya
AppPublisherURL=https://github.com/luoqingciya/dsh-pet-ng
AppSupportURL=https://github.com/luoqingciya/dsh-pet-ng/issues
AppUpdatesURL=https://github.com/luoqingciya/dsh-pet-ng/releases
VersionInfoVersion={#AppVersion}
VersionInfoCompany=luoqingciya
VersionInfoDescription={#AppName} {#AppVersion} setup
VersionInfoProductName={#AppName}
VersionInfoProductVersion={#AppVersion}
DefaultDirName={localappdata}\Programs\dsh-petNG
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
UsePreviousAppDir=yes
AllowNoIcons=yes
OutputDir={#OutputDir}
OutputBaseFilename=dsh-pet-ng-{#AppVersion}-win-x64-setup
SetupIconFile=dsh-pet-ng.ico
UninstallDisplayIcon={app}\dsh-pet-ng.ico
UninstallDisplayName={#AppName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.17763
CloseApplications=yes
RestartApplications=no
Uninstallable=yes

[Languages]
; 中文放第一个：默认向导语言；英文作为回退。
Name: "chinesesimplified"; MessagesFile: "ChineseSimplified.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
; 程序与运行时 DLL（Release）：spdlog、fmt、libwebp/libwebpdemux/libsharpyuv。
Source: "{#PayloadDir}\{#ExeName}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\spdlog.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\fmt.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\libwebp.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\libwebpdemux.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\libsharpyuv.dll"; DestDir: "{app}"; Flags: ignoreversion
; 运行时素材：exe 从自己目录向上找 assets/config.jsonc，安装版必须与 exe 同级。
Source: "{#Root}\assets\config.jsonc"; DestDir: "{app}\assets"; Flags: ignoreversion
Source: "{#Root}\assets\logo.png"; DestDir: "{app}\assets"; Flags: ignoreversion
Source: "{#Root}\assets\webp\*"; DestDir: "{app}\assets\webp"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Root}\assets\fonts\*"; DestDir: "{app}\assets\fonts"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Root}\assets\memes\*"; DestDir: "{app}\assets\memes"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Root}\assets\pic\*"; DestDir: "{app}\assets\pic"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Root}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "dsh-pet-ng.ico"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#ExeName}"; WorkingDir: "{app}"; IconFilename: "{app}\dsh-pet-ng.ico"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#ExeName}"; WorkingDir: "{app}"; IconFilename: "{app}\dsh-pet-ng.ico"; Tasks: desktopicon

[Run]
Filename: "{app}\{#ExeName}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; 数据就在安装目录里：卸载时连 data 一起删（旧版 deleteAppDataOnUninstall: true）。
Type: filesandordirs; Name: "{app}\data"

[Code]
var
  DataGuardActive: Boolean;
  DataGuardKeepPath: string;

function GuardDataDir(): string;
begin
  Result := ExpandConstant('{app}') + '\data';
end;

function GuardKeepDir(): string;
begin
  Result := ExtractFileDir(ExpandConstant('{app}')) + '\dsh-pet-ng-data-keep';
end;

// ssInstall：数据先改名到安装目录同级。必须在任何文件写入之前调用。
procedure GuardUserData();
var
  DataDir: string;
  KeepDir: string;
begin
  DataDir := GuardDataDir();
  KeepDir := GuardKeepDir();
  DataGuardActive := False;
  DataGuardKeepPath := KeepDir;

  // 上次安装被取消/失败时可能残留 keep：只有 data 不存在时它才是真数据，先恢复。
  if DirExists(KeepDir) and not DirExists(DataDir) then
  begin
    if RenameFile(KeepDir, DataDir) then
      Log('dsh-pet-ng: recovered user data left by an aborted install: ' + KeepDir)
    else
      Log('dsh-pet-ng: cannot recover user data from ' + KeepDir);
  end;

  // keep 只服务一次升级；清掉恢复后仍残留的（旧版 NSIS customInit 同样先清）。
  if DirExists(KeepDir) then
    DelTree(KeepDir, True, True, True);

  if DirExists(DataDir) then
  begin
    if RenameFile(DataDir, KeepDir) then
    begin
      DataGuardActive := True;
      Log('dsh-pet-ng: user data moved aside: ' + DataDir + ' -> ' + KeepDir);
    end
    else
      // 挪不动（多半是应用还开着）：保持原样继续安装，不删也不复制。
      Log('dsh-pet-ng: cannot move user data aside (is dsh-pet-ng running?): ' + DataDir);
  end;
end;

// ssPostInstall：文件装完后把数据挪回 <安装目录>\data。
procedure RestoreUserData();
var
  DataDir: string;
  KeepDir: string;
begin
  if not DataGuardActive then
    Exit;
  DataDir := GuardDataDir();
  KeepDir := GuardKeepDir();
  if not DirExists(KeepDir) then
  begin
    DataGuardActive := False;
    Exit;
  end;
  if DirExists(DataDir) then
  begin
    // 目标已存在：不能覆盖也不能删 keep（里面是用户数据）。留在原地并提示。
    Log('dsh-pet-ng: user data kept at ' + KeepDir + ' because ' + DataDir + ' already exists');
    DataGuardActive := False;
    Exit;
  end;
  if RenameFile(KeepDir, DataDir) then
  begin
    DataGuardActive := False;
    Log('dsh-pet-ng: user data restored to ' + DataDir);
  end
  else
    Log('dsh-pet-ng: cannot restore user data; it remains at ' + KeepDir);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssInstall then
    GuardUserData();
  if CurStep = ssPostInstall then
    RestoreUserData();
end;

// 安装被取消或失败时把数据挪回原位，避免用户下次启动看起来“数据不见了”。
procedure DeinitializeSetup();
begin
  if DataGuardActive and DirExists(DataGuardKeepPath) then
  begin
    if RenameFile(DataGuardKeepPath, GuardDataDir()) then
      Log('dsh-pet-ng: user data restored on setup exit: ' + GuardDataDir())
    else
      Log('dsh-pet-ng: user data remains at ' + DataGuardKeepPath);
    DataGuardActive := False;
  end;
end;
