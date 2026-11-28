# 打包与安装包（M8）

本文件记录 dsh-pet-ng 2.x 的两种 Windows 分发物、打包命令、实测产物与验证结果。
计划与里程碑由 `EXECPLAN.md` 维护，这里只写可复现的打包事实。

## 1. 交付物

| 产物 | 说明 | 大小 | SHA256 |
| --- | --- | --- | --- |
| `dist/dsh-pet-ng-2.0.0-win-x64-portable.zip` | 便携版，解压即用；数据跟着程序走 | 415,491,915 bytes (396.2 MiB) | `ebdf4c59cc8f6cfaa5a59fb1830d995df8925a586f419a38e836044060012c42` |
| `dist/dsh-pet-ng-2.0.0-win-x64-setup.exe` | Inno Setup 安装包，per-user 安装 | 417,099,418 bytes (397.8 MiB) | `1ad08a2276d251caf995afb6144000adf20124fc7aef2d1dab395e3185220752` |
| `dist/payload/dsh-pet-ng.exe` | 两种产物共用的同一份 Release exe | 1,179,648 bytes | `c48cc1733083b05697625079b81d5dd793233215e842484947a52de3eb6d64f7` |

命名规则：`dsh-pet-ng-<版本>-win-x64-portable.zip` / `dsh-pet-ng-<版本>-win-x64-setup.exe`；
版本号唯一来源是 `cpp/CMakeLists.txt` 的 `project(dsh-pet-ng VERSION ...)`，打包脚本自动读取。

本批产物由 commit `c110d0f` 的 Release 构建打出（exe `--version` 输出
`dsh-pet-ng 2.0.0 (Release, rev c110d0f, MSVC 194435227)`）。打包期间仓库 HEAD 仍在前移，
因此脚本会把两份产物都固定到 `dist/payload/` 里的同一份 exe；package-smoke 逐字节比对
便携包内 exe 与安装后的 exe（本次均为 `c48cc173...`），不一致直接 FAIL。

## 2. 工具链与获取方式

| 工具 | 实测版本 | 位置 |
| --- | --- | --- |
| Inno Setup | 6.7.3 | `%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe` |
| 7-Zip | 25.01 (x64) | `C:\Program Files\7-Zip\7z.exe` |
| CMake | 4.5.1 | `D:\Program Files\CMake\bin\cmake.exe` |
| MSVC | 19.44.35227（toolset 14.44.35207） | vcvars64.bat |
| Windows SDK | 10.0.28000.0 | 构建机 OS Windows 11 build 26200 |

### 2.1 安装 Inno Setup（本机实测命令）

构建机原本没有 Inno Setup 6。用 winget 以 per-user 方式安装，命令与关键输出：

```bat
winget install -e --id JRSoftware.InnoSetup --accept-package-agreements --accept-source-agreements --scope user --disable-interactivity
```

```text
Found Inno Setup 6 [JRSoftware.InnoSetup] Version 6.7.3
Downloading https://github.com/jrsoftware/issrc/releases/download/is-6_7_3/innosetup-6.7.3.exe
Successfully verified installer hash
Successfully installed
```

版本号从注册表 `HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1` 的
`DisplayVersion` 读取（ISCC.exe 自身的版本资源是 0.0.0.0，不能用）。

备选（离线/免 winget 时）：下载官方 `innosetup-6.7.3.exe` 后静默装到仓库内目录，
`package-installer.ps1` 也会在 `<repo>\.scratch\inno\ISCC.exe` 查找：

```bat
innosetup-6.7.3.exe /VERYSILENT /SUPPRESSMSGBOXES /CURRENTUSER /DIR=D:\dsh-pet-standalone-cpp\.scratch\inno
```

### 2.2 仓库内的安装器素材

- `cpp/installer/dsh-pet-ng.iss`：Inno 脚本（升级保数据、卸载清理、快捷方式、可选目录）。
- `cpp/installer/ChineseSimplified.isl`：简体中文向导语言文件，取自 Inno Setup 上游
  `https://raw.githubusercontent.com/jrsoftware/issrc/main/Files/Languages/ChineseSimplified.isl`
  （6.5.0+ 版本，UTF-8 with BOM，随仓库分发）。
- `cpp/installer/dsh-pet-ng.ico`：安装包与快捷方式图标，由 `assets/logo.png` 生成的 7 尺寸 ICO。
- `cpp/installer/README-便携版.txt`：便携包内使用说明（UTF-8 with BOM，Windows 记事本可直接打开）。

脚本里的 `.iss`、`.txt` 与 `.isl` 都必须是 UTF-8 with BOM；Inno Setup 与 Windows PowerShell 5.1
在没有 BOM 时会按系统 ANSI 代码页（CP936）解释，中文会乱码。

## 3. 打包命令

### 3.1 先构建 Release

```bat
scripts\win-build.bat Release
:: 或只打应用 target（共享构建树里 demo/test 被占用时更稳）
cmake --build build\windows-x64 --config Release --target dsh-pet-ng --parallel
```

打包脚本会自己检查 `build/windows-x64/dsh-pet-ng.exe` 是否为 Release（运行 `--version`）；
不是 Release 时会先尝试 `win-build.bat Release`，失败再只构建 `dsh-pet-ng` target。
如果构建树正被其他人改成 Debug 或源码半成品，脚本会明确失败，不会把 Debug exe 混进发布包。

### 3.2 便携 zip

```powershell
powershell -ExecutionPolicy Bypass -File scripts\package-portable.ps1
# 可选参数：-Version 2.0.0 -OutDir <目录> -SkipBuild -KeepStage
```

流程：校验 Release → 拷贝 exe + 5 个运行时 DLL + `assets\`（config.jsonc、logo.png、webp/、fonts/、
memes/、pic/）+ LICENSE + README → 7-Zip 打 zip → 用 .NET `ZipFile` 逐项校验（中文名不经过控制台
代码页）→ 打印 layout/exclusions/size/SHA256。

同时把 exe 与 DLL 写入 `dist/payload/`，供安装包复用同一份二进制：

```text
[package-portable] exe: dsh-pet-ng 2.0.0 (Release, rev c110d0f, MSVC 194435227)
[package-portable] exe sha256: c48cc1733083b05697625079b81d5dd793233215e842484947a52de3eb6d64f7
[package-portable] PASS layout: dsh-pet-ng.exe + assets (128 webp) + LICENSE + README-便携版.txt
[package-portable] PASS exclusions: no .pdb/.git/.scratch/tests/demo/webm/preview/debug DLLs
[package-portable] PASS entries: 179
[package-portable] size: 396.2 MiB (415491915 bytes)
[package-portable] sha256: ebdf4c59cc8f6cfaa5a59fb1830d995df8925a586f419a38e836044060012c42
```

### 3.3 安装包

```powershell
powershell -ExecutionPolicy Bypass -File scripts\package-installer.ps1
# 可选参数：-Version 2.0.0 -OutDir <目录> -IsccPath <ISCC.exe>
```

流程：校验 `dist/payload/`（缺失时自动构建 Release 并填充）→ 调用 ISCC → 打印 setup 大小/SHA256。
本机实测编译约 116 秒（400MB 素材、lzma2/max）：

```text
[package-installer] ISCC 6.7.3: C:\Users\<user>\AppData\Local\Programs\Inno Setup 6\ISCC.exe
[package-installer] exe: dsh-pet-ng 2.0.0 (Release, rev c110d0f, MSVC 194435227)
[package-installer] exe sha256: c48cc1733083b05697625079b81d5dd793233215e842484947a52de3eb6d64f7
  Successful compile (116.485 sec). Resulting Setup program filename is:
  D:\dsh-pet-standalone-cpp\dist\dsh-pet-ng-2.0.0-win-x64-setup.exe
[package-installer] size: 397.8 MiB (417099418 bytes)
[package-installer] sha256: 1ad08a2276d251caf995afb6144000adf20124fc7aef2d1dab395e3185220752
```

同一份输入连续编译两次得到相同的 setup SHA256（`1ad08a22...`），Inno 的输出是可复现的；

### 3.4 一键验证

```powershell
powershell -ExecutionPolicy Bypass -File scripts\package-smoke.ps1
# -SkipPackage 复用 dist\ 里已有产物；-Port 指定端口；-KeepTemp 保留 %TEMP% 工作目录
```

`package-smoke.ps1` 需要机器上**没有**已注册的 dsh-petNG 安装（它用生产 AppId 做真实安装/升级/卸载）；
检测到 `HKCU\...\Uninstall\cn.luoqingciya.dshpetng_is1` 会直接失败，避免踩掉用户真实安装。

## 4. 包内布局

### 4.1 便携 zip（174 个文件 + 5 个目录项）

```text
dsh-pet-ng.exe
spdlog.dll / fmt.dll / libwebp.dll / libwebpdemux.dll / libsharpyuv.dll
assets/
  config.jsonc
  logo.png
  webp/            128 个 .webp（与 assets/webp 一一对应）
  fonts/           1 个 .ttf
  memes/           27 个 .png
  pic/             8 个 .png
LICENSE
README-便携版.txt
```

| 目录/文件 | 文件数 | 解压后字节 |
| --- | ---: | ---: |
| `dsh-pet-ng.exe` | 1 | 1,179,648 |
| 运行时 DLL | 5 | 835,584 |
| `assets/config.jsonc` + `logo.png` | 2 | 145,652 |
| `assets/webp/` | 128 | 406,583,154 |
| `assets/fonts/` | 1 | 4,083,908 |
| `assets/memes/` | 27 | 4,854,395 |
| `assets/pic/` | 8 | 264,402 |
| `LICENSE` + `README-便携版.txt` | 2 | 2,292 |
| **合计** | **174** | **417,949,035** |

不含 `assets/webm/`（旧格式源素材）、`assets/preview/`、`.pdb`、测试 exe、demo exe、`.git`、`.scratch`。
需要完整清单时（包内所有条目）：

```powershell
7z l dist\dsh-pet-ng-2.0.0-win-x64-portable.zip
```

### 4.2 安装后的目录

默认 `%LOCALAPPDATA%\Programs\dsh-petNG`（可在向导里改）：

```text
dsh-pet-ng.exe
spdlog.dll / fmt.dll / libwebp.dll / libwebpdemux.dll / libsharpyuv.dll
dsh-pet-ng.ico
assets\...（同便携包）
LICENSE
unins000.exe / unins000.dat
data\dsh-pet-ng\        <- 首次运行时由应用创建（配置/密钥/记忆/日志）
```

数据目录规则沿用旧版：可执行文件同级 `data\` 优先（写探测），不可写才回落
`%APPDATA%\dsh-petNG`；桌宠数据在 `<数据根>\dsh-pet-ng\`。

## 5. 安装器行为（与旧版 NSIS 对齐）

- `AppId=cn.luoqingciya.dshpetng`（与 electron-builder 的 appId 相同，固定不变）。
- `PrivilegesRequired=lowest`：per-user 安装，不强制提权；默认目录
  `{localappdata}\Programs\dsh-petNG`，`UsePreviousAppDir=yes`，允许改目录。
- 开始菜单快捷方式总是创建；桌面快捷方式是可选项（`desktopicon` 任务，默认不勾选）。
- `ArchitecturesAllowed=x64os`、`MinVersion=10.0.17763`：只允许 Windows 10 1809+ 真 x64，
  ARM64 上会拒绝安装（ARM64 支持未做，见第 8 节）。
- 向导默认简体中文（`ChineseSimplified.isl`），英文为回退语言。
- 不签名：SmartScreen 会提示“未知发布者”。
- `UninstallDisplayIcon` 与快捷方式图标使用 `{app}\dsh-pet-ng.ico`。

### 5.1 升级/重装保数据（[Code] 的 CurStepChanged）

数据在 `<安装目录>\data`，而安装器会覆盖该目录。脚本在 `CurStepChanged(ssInstall)`（任何文件写入前）
把 `{app}\data` 改名为安装目录同级的 `dsh-pet-ng-data-keep`，在 `ssPostInstall` 再改回来；
与旧版 `build/installer.nsh` 的 `customInit`/`customInstall` 语义一致。细节：

- 上一次安装被取消/失败留下的 keep：若 `data` 不存在则先恢复（真数据只在 keep 里），再继续。
- 若改名失败（应用还开着、文件被占用）：只记录日志并继续安装，不删除、不复制用户数据。
- `DeinitializeSetup` 兜底：安装被取消时把 keep 改回 `data`。
- 目标 `data` 已存在时不覆盖、不删除 keep，原数据留在 keep 并写日志。

实测 guard 日志（package-smoke 升级步骤）：

```text
2026-11-29 04:37:29.961   dsh-pet-ng: user data moved aside: ...\install\data -> ...\dsh-pet-ng-data-keep
2026-11-29 04:37:40.562   dsh-pet-ng: user data restored to ...\install\data
```

### 5.2 卸载

`[UninstallDelete]` 递归删除 `{app}\data`，等价于旧版 `deleteAppDataOnUninstall: true`；
安装器自身的文件与开始菜单快捷方式由 Inno 正常清理，安装目录随之删除。
注意：仅当应用回落到 `%APPDATA%\dsh-petNG` 时那一份数据不在卸载范围内（安装目录可写时不会发生）。

## 6. 验证（实测）

`scripts\package-smoke.ps1` 在 Windows 11 build 26200 构建机上跑通，**24/24 checks passed**，退出码 0：

```text
[package-smoke] temp root: C:\Users\<user>\AppData\Local\Temp\dsh-pet-ng-smoke-f499ae8a
[package-smoke] dsh-pet-ng 2.0.0
PASS artifacts exist (portable zip + setup)
[package-smoke] STEP 2/8 extract portable zip
PASS portable layout: exe + assets + LICENSE + README
[package-smoke] STEP 3/8 start portable exe on 127.0.0.1:61941
[package-smoke] health: {"name":"dsh-petNG","version":"2.0.0","port":61941,"uptimeSec":0}
PASS portable /health responds (name=dsh-petNG version=2.0.0 port=61941)
[package-smoke] STEP 4/8 check portable data location
PASS portable data dir is <unzip>\data\dsh-pet-ng
PASS portable process stopped
[package-smoke] STEP 5/8 silent install into temp directory
PASS installer exit code 0 (exit=0)
PASS installed layout: exe + assets + unins000.exe
PASS portable exe and installed exe are the same build (portable=C48CC1733083 installed=C48CC1733083)
PASS uninstall registry entry created
[package-smoke] health: {"name":"dsh-petNG","version":"2.0.0","port":61941,"uptimeSec":0}
PASS installed /health responds (name=dsh-petNG version=2.0.0 port=61941)
PASS installed data dir created under install dir
PASS installed process stopped
[package-smoke] STEP 6/8 write fake data into the install dir
[package-smoke] fixture written: ...\install\data\dsh-pet-ng
PASS fake data written (main-config.jsonc + memory.json)
[package-smoke] STEP 7/8 install again (upgrade) and verify data survived
PASS upgrade installer exit code 0 (exit=0)
PASS user data survives the upgrade (fixture hashes unchanged)
PASS data-keep staging dir cleaned up
PASS installer data guard ran (move aside + restore)
[package-smoke] start upgraded exe on 127.0.0.1:61941
PASS upgraded exe /health responds (name=dsh-petNG version=2.0.0 port=61941)
PASS data still present after the upgrade launch
PASS upgraded process stopped
[package-smoke] STEP 8/8 silent uninstall
PASS uninstaller exit code 0 (exit=0)
PASS install directory removed
PASS data directory removed with the install dir
PASS uninstall registry entry removed

package-smoke summary: 24/24 checks passed
```

它覆盖的验收项：

1. Release 构建 → 便携 zip → 解压后双击 exe 起服务（`/health` 200）→ 数据落在 `<解压目录>\data\dsh-pet-ng`。
2. ISCC 编译成功 → 静默安装到临时目录 → 安装版 exe 能起服务。
3. 伪造 `data\dsh-pet-ng\main-config.jsonc` 与 `memory.json` → 叠加安装升级 → 哈希不变、keep 目录已清理。
4. `unins000.exe /VERYSILENT` → 安装目录、`data`、HKCU 卸载项全部消失。
5. 包内容校验：无 `.pdb`/`.git`/`.scratch`/测试 exe/demo exe/`webm`/`preview`/Debug DLL。

手动复核命令（PowerShell）：

```powershell
# 便携版
7z x dist\dsh-pet-ng-2.0.0-win-x64-portable.zip -o$env:TEMP\pet-portable
$p = Start-Process $env:TEMP\pet-portable\dsh-pet-ng.exe -ArgumentList '--port','7399' -WorkingDirectory $env:TEMP\pet-portable -PassThru
Invoke-RestMethod http://127.0.0.1:7399/health
# 安装/升级/卸载
dist\dsh-pet-ng-2.0.0-win-x64-setup.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /DIR=$env:TEMP\pet-install
& $env:TEMP\pet-install\unins000.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART
```

## 7. 与计划/契约的对应

- 监听只在 `127.0.0.1`，端口从 7340 起顺延；打包不改变 `/dsh-pet-ng-7340` 前缀、8 档状态与多会话 TTL。
- 安装器只做文件分发，不写业务配置；数据目录结构仍是 `<数据根>\dsh-pet-ng\`。
- 产物不含 Node/Electron/Chromium，也不需要 WebView2。

## 8. 已知限制

- **未签名**：exe 与 setup 都没有 Authenticode 签名，首次运行 SmartScreen 会提示“未知发布者”；
  代码签名留到发布前（需要证书，M8 不做）。
- **ARM64 未做**：`ArchitecturesAllowed=x64os` 直接拒绝 ARM64；x64 模拟运行未验证。
- **干净虚拟机验证**：本机验证覆盖安装/升级/卸载与数据保护；干净 VM 的四项复核（安装、运行、
  升级、卸载）按计划由 lead 在 M9 完成。
- **exe 图标**：安装包、快捷方式、卸载项使用 `dsh-pet-ng.ico`；但 exe 自身没有嵌入图标资源
  （需要给 `cpp/src/app` 加 `.rc`，属源码范围，M8 不改产品源码），资源管理器里显示默认 exe 图标。
- **共享构建树**：多人同时构建时 `build/windows-x64/dsh-pet-ng.exe` 会在 Debug/Release 间切换。
  打包脚本已做三重防护：只接受 Release、打包前把二进制复制到 `dist/payload`、smoke 比对两份产物
  的 exe 哈希。发布时应先 `scripts\win-build.bat Release`，再按顺序跑两个打包脚本。
- **体积**：WebP 素材 128 段共 387.8 MiB，占包体 99% 以上；zip 与 setup 都约 397 MB。
- **安装器语言**：简体中文来自随仓库分发的官方上游翻译文件；如果以后升级 Inno 主版本，需要同步更新该 .isl。

## 9. 故障排查

| 现象 | 原因与处理 |
| --- | --- |
| `ISCC.exe not found` | 按 2.1 安装 Inno Setup，或 `-IsccPath` 指定；也可放到 `.scratch\inno\ISCC.exe`。 |
| `exe is not a Release build` | `build/windows-x64/dsh-pet-ng.exe` 是 Debug；跑 `scripts\win-build.bat Release` 后重试。 |
| 打包时 `LNK1104` / `Permission denied` | 共享构建树被其他构建/运行占用；等对方结束或只构建 `dsh-pet-ng` target。 |
| smoke 报 `existing dsh-petNG installation` | 先卸载机器上已注册的 dsh-petNG，smoke 不碰真实安装。 |
| 升级后 `data` 不见了 | 看安装日志里的 `dsh-pet-ng: user data ...` 行；keep 目录在安装目录同级，日志会写明恢复位置。 |
| 首次启动 SmartScreen 拦截 | 未签名属预期；“更多信息”→“仍要运行”。正式发布前做代码签名。 |
| 安装版把数据写到 `%APPDATA%` | 安装目录不可写（例如装到 Program Files 且无权限）；改回 `%LOCALAPPDATA%` 下的目录。 |

