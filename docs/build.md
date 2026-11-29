# 构建与验证（C++/Win32 骨架）

本文件记录 M1 骨架的构建通道、实测版本与已知坑。EXECPLAN.md 的进度与决策由 lead 维护，
这里只写可复现的构建事实，不重复里程碑计划。

## 1. M1 验收结论（2026-11-29 实测）

- `scripts\win-build.bat`：配置 + 构建成功，产物 `build/windows-x64/dsh-pet-ng.exe`。
- `scripts\win-test.bat`：CTest 10/10 通过（8 个 Catch2 用例 + `cli/version` + `cli/help`，后两者
  直接运行真实 exe 并匹配输出与退出码）。
- `dsh-pet-ng.exe --version` 打印 `dsh-pet-ng 2.0.0 (Debug, rev <git>, MSVC 194435227)`。
- 日志写入解析出的数据目录：`<数据根>/dsh-pet-ng/app.log`（1 MiB 滚成 `app.log.1`）。
- 单实例：同数据目录第二次启动退出码 0，并通过命名事件唤醒第一次启动，两份进程都在 app.log 留痕。
- 默认数据根是 `<exe 目录>/data`（先 mkdir + 写探测文件，失败才回落 `%APPDATA%\dsh-petNG`）。

## 2. 实测工具链

| 组件 | 版本 | 位置 / 说明 |
| --- | --- | --- |
| CMake | 4.5.1 | `D:/Program Files/CMake/bin/cmake.exe` |
| 生成器 | Visual Studio 17 2022，x64 | `cpp/CMakePresets.json` 的 `windows-x64` |
| MSVC 编译器 | cl 19.44.35227（toolset 14.44.35207） | 由 `vcvars64.bat` 激活 |
| Windows SDK | 10.0.28000.0 | configure 选择；目标 `Windows 10.0.26200`（构建机 OS） |
| vcpkg | 2026-10-29-139f2e53438b1529e178f6295bc563f4e0de734f | `D:/vcpkg`，manifest 模式 |
| clang-format | 23.1.5 | **仅开发期**，uv 安装，不是产品依赖 |
| Node / Python | 不参与 C++ 构建 | 项目脚本只用 C++/bat/ps1/node，无 .py 与 pip 调用 |

## 3. 依赖（cpp/vcpkg.json，x64-windows）

| port | 解析到的版本 | 说明 |
| --- | --- | --- |
| libwebp | 1.6.0#3 | features: core,unicode,simd,nearlossless,libwebpmux；M4 用 webpdemux |
| cpp-httplib | 0.67.0 | `default-features: false`，不编 openssl / brotli / zlib |
| nlohmann-json | 3.12.0#2 | JSON/JSONC 解析 |
| spdlog | 1.17.0#1 | features: core,tz-offset,fmt |
| catch2 | 3.16.1 | 仅测试（`DSH_BUILD_TESTS=ON` 时 find_package 必需） |
| fmt | 12.2.1 | spdlog 的传递依赖 |

首次 `vcpkg install` 约 2.5 分钟（会先下载 vcpkg 自带的 PowerShell 7 / 7zip / pkgconf）。
之后命中 vcpkg 二进制缓存（本机 `D:\vcpkg\archives` 与 `%LOCALAPPDATA%\vcpkg\archives`）。
manifest 没有写 `builtin-baseline`，版本取本地 vcpkg 检出（上表即实测值）；要锁死版本时在
`cpp/vcpkg.json` 加 `"builtin-baseline": "<vcpkg commit>"`，并同步更新本表。

## 4. 构建与测试命令

Windows cmd（仓库根）：

```bat
scripts\win-build.bat                 :: Debug（默认）
scripts\win-test.bat                  :: ctest --preset windows-x64
scripts\win-build.bat Release         :: Release，build preset windows-x64-release
scripts\win-build.bat clean           :: 先删 build\windows-x64
scripts\win-build.bat fresh           :: configure 加 --fresh
```

WSL（cmd.exe 透传，构建机已验证）：

```bash
/mnt/c/Windows/System32/cmd.exe /c "D:/dsh-pet-standalone-cpp/scripts/win-build.bat"
/mnt/c/Windows/System32/cmd.exe /c "D:/dsh-pet-standalone-cpp/scripts/win-test.bat"
```

手动调用（等价于 bat 内部）：

```bat
cd /d D:\dsh-pet-standalone-cpp\cpp
set VCPKG_ROOT=D:\vcpkg
cmake --preset windows-x64
cmake --build --preset windows-x64 --parallel
ctest --preset windows-x64 --output-on-failure
```

注意：`CMakePresets.json` 在 `cpp/` 下，CMake 只在当前目录（或 `--preset` 所在目录）查找 preset，
所以在仓库根直接 `cmake --preset windows-x64` 找不到；请用 `scripts\win-build.bat`，或先 `cd cpp`。
EXECPLAN 的 Concrete Steps 已按此更新。

环境变量覆盖：`DSH_VCVARS`（vcvars64.bat 全路径）、`DSH_CMAKE`（cmake.exe 全路径）、
`VCPKG_ROOT`（bat 默认 `D:\vcpkg`）、`DSH_SKIP_MODULES`（见下）。

### 并行开发：跳过半成品模块

顶层 CMakeLists 按“`src/<module>/CMakeLists.txt` 存在即 add_subdirectory”纳管模块。某个模块
configure 还没写完时，可以显式跳过，避免阻塞其他人的构建与 ctest：

```bat
:: 例如 pet/behavior 还在写、host 也要暂时排除
set DSH_SKIP_MODULES=pet;host
scripts\win-build.bat
:: 想回到完整构建时不要带这个变量；必要时加 fresh 清掉缓存里的跳过列表
scripts\win-build.bat fresh
```

bat 会把变量透传成 `-DDSH_SKIP_MODULES=pet;host`；configure 输出会打印实际跳过的模块。
限制与注意：

- `DSH_SKIP_MODULES` 是 CMake 缓存变量：一旦写进 `build/windows-x64/CMakeCache.txt`，后续不带变量的 configure
  仍会沿用旧值；要恢复完整构建必须 `scripts\win-build.bat fresh`（或显式传空值）。
- 被跳过的模块不会链接进 `dsh-pet-ng.exe`，它自己的测试也不会构建/运行；因此只能用于“某模块半成品，
  先让其他人的构建与 ctest 保持绿”的临时场景，不能作为发布构建。
- `app` 不能跳过（应用入口，配置期直接报错）。
- ctest 只跑当前构建树里已注册的测试；跳过模块后测试数量会变少，别把这个结果当成全量验收。

## 5. 产物布局

```text
build/windows-x64/                     # gitignored
  CMakeCache.txt
  dsh-pet-ng.exe                       # 两类配置共用（RUNTIME_OUTPUT_DIRECTORY 压平）
  spdlogd.dll / fmtd.dll               # vcpkg applocal 自动复制（Release 为 spdlog.dll/fmt.dll）
  generated/dsh/common/version_generated.h
  tests/smoke/Debug/dsh_smoke_tests.exe
  vcpkg_installed/x64-windows/
```

VS 多配置生成器默认把 exe 放到 `<build>/<Config>/`；app 已显式压平到 `build/windows-x64/`，
所以 Debug 与 Release 互相覆盖同一个 exe（开发机够用；发布产物由 M8 另存）。

## 6. 数据目录与日志口径

数据根解析顺序（`cpp/src/common/src/paths.cpp`，与 lead 的 Decision Log 一致）：

1. `--data-dir <path>`：显式覆盖，`<path>` 即数据根。
2. `DSH_HOME` 环境变量：测试或外部宿主拉起时用来隔离数据目录。
3. `<exe 目录>/data`：`mkdir` + 写探测文件，成功即用（打包/便携形态）。
4. `%APPDATA%\dsh-petNG`：上一步不可写时回落。
5. `%USERPROFILE%\.dsh`：最后兜底。

桌宠数据目录固定为 `<数据根>/dsh-pet-ng/`，文件名与 legacy 版一致：
`app-config.json`、`secrets.json`、`memory.json`、`main-config.jsonc`、`pet/`、`main-animation/`。
M1 只创建目录与 `app.log`；其余文件由 M2 的 store 落盘。

日志：`<数据根>/dsh-pet-ng/app.log`，UTF-8，同时写 `OutputDebugString`；超过 1 MiB 滚成
`app.log.1`（只留一代）。文件 sink 用 `CreateFileW` 打开宽路径，中文用户名不会因为 ANSI 代码页丢日志。

实测：

```text
D:\dsh-pet-standalone-cpp\.scratch\run-data\dsh-pet-ng\app.log
[2026-11-29 02:42:18.285] [info] [41740] dsh-pet-ng starting: dsh-pet-ng 2.0.0 (Debug, rev 6edcf76, MSVC 194435227) (pid 42368)
[2026-11-29 02:42:18.287] [info] [41740] data root: kind=explicit dsh_home=D:\dsh-pet-standalone-cpp\.scratch\run-data pet_data=D:\dsh-pet-standalone-cpp\.scratch\run-data\dsh-pet-ng
```

不带参数运行时（数据根是 exe 同级 data）：`data root: kind=exe-data dsh_home=<build>\data ...`。

## 7. 命令行

```text
dsh-pet-ng.exe [--port <1-65535>] [--data-dir <path>] [--version|-V] [--help|-h]
```

- `--port` 只记录进日志，M1 不监听；M2 的 host 从 `AppOptions::port` 起服务（默认 7340，占用顺延）。
- `--data-dir` 覆盖 DSH_HOME 数据根，桌宠数据仍落在 `<path>\dsh-pet-ng\`。
- `--version` / `--help` 在 GUI 子系统进程里 `AttachConsole(父进程)` 后写 stdout，重定向也能拿到。
- 未知参数与非法值只记 warn 并继续启动（legacy 版对 `--user-data-dir=...` 等同样宽松）。

## 8. CI

`.github/workflows/windows-ci.yml`（与 legacy Electron 的 `build.yml` 并存）：

- `windows-latest`，`VCPKG_ROOT=C:\vcpkg`（runner 自带 vcpkg）。
- 缓存 `build/windows-x64/vcpkg_installed`，key 取 `cpp/vcpkg.json` 的 hash。
- Debug、Release 各跑一遍 `scripts\win-build.bat` + `scripts\win-test.bat`。
- clang-format 步骤用 `uv tool install 'clang-format==23.1.5'`；装不上或 runner 没有 uv 时
  **打印原因并跳过**（`::warning::`），不会伪造成功。

## 9. clang-format（仅开发期工具）

```bash
uv tool install 'clang-format==23.1.5'
clang-format --dry-run --Werror --style=file cpp/src/...
```

本机会话里 `/home` 只读时，可把 uv 的缓存与工具目录指到仓库内（已 gitignore）：

```bash
UV_CACHE_DIR=.scratch/uv-cache UV_TOOL_DIR=.scratch/uv-tools UV_TOOL_BIN_DIR=.scratch/uv-bin \
  uv tool install 'clang-format==23.1.5'
```

本机 WSL 侧已用 uv 安装 23.1.5，并对 builder 自持的 `.h`/`.cpp` 全部跑过 `--dry-run --Werror`（通过）。
Windows 构建机没有 LLVM/clang-format，本地 Windows 侧“未验证”，由 CI 步骤兜底（装不上就跳过并打印原因）。
它是**仅开发期临时工具，非产品依赖**：不进入任何交付物，也不作为构建/CI 的必需步骤。
`cpp/cmake/*.h.in` 是 CMake 模板（`@VAR@` 会被 clang-format 改写），已从格式检查里排除。

## 10. 已知坑

- **vcpkg 首次编译慢**：约 2.5 分钟，主要花在下载工具与 libwebp/spdlog 的 dbg+rel 两次编译；
  失败时删 `build/windows-x64/vcpkg_installed` 重试，源码与下载缓存会复用。
- **CMake 4.x 兼容性**：4.5.1 已移除对 `cmake_minimum_required(<3.5)` 的兼容；本项目要求 3.28+，
  vcpkg 的 libwebp / spdlog / Catch2 port 在 4.5.1 下均构建通过（见第 3 节版本）。
- **preset 与目录**：preset 文件在 `cpp/`；在仓库根跑 `cmake --preset` 会报“找不到 preset”。
- **exe 路径压平**：Debug/Release 共用一个 `build/windows-x64/dsh-pet-ng.exe`；要并行比较两配置，
  用 `cmake -S cpp -B build/windows-x64-release` 另开构建树。
- **模块并行**：模块自己的 CMakeLists 必须用 `cpp/cmake/DshModule.cmake` 的 `dsh_add_module`
  （或用 `set_property(GLOBAL APPEND PROPERTY DSH_MODULE_TARGETS <target>)` 登记），否则 app 链接不到。
- **WSL 的 /tmp 不可靠**：临时脚本/截图放仓库 `.scratch/`（已 gitignore）。
- **GUI 子系统无控制台**：双击启动看不到 stdout；排查先看 `app.log` 与 DebugView。
- **批处理必须 CRLF**：`.gitattributes` 默认 `eol=lf`，已为 `*.bat`/`*.cmd` 加 `eol=crlf` 例外；
  否则 checkout 出来的 win-build.bat 在 cmd 里读标签会出错。
- **bat 的 `%0` 会被 shift 前移**：脚本在任何参数 shift 之前先把 `%~dp0` 存进 `SCRIPT_DIR`，
  否则 `%~dp0` 会退化成当前驱动器根目录（踩过：ROOT 变成 `D:\`，cpp 目录解析失败）。

## 11. M1 范围与后续接入

M1 的 `dsh::app::Run()` 只做：参数解析 → 数据目录解析 → 日志初始化 → 单实例/唤醒 → 消息循环 →
退出清理。HTTP 宿主（M2，`src/host`）、宠物窗（M3，`src/platform` + `src/pet`）、原生 UI（M6，
`src/ui`）、系统集成（M7，`src/system`）各自在自己模块的 CMakeLists 里用 `dsh_add_module` 接入；
顶层按目录存在与否自动纳管，不需要改 `cpp/CMakeLists.txt`。

## 12. 格式检查（开发期工具，不是产品依赖）

`cpp/.clang-format` 是唯一风格来源（Google 基底 + 4 空格 + 110 列）。本机没有 clang-format 时
可以用 uv 装到仓库内目录（不污染系统环境，也不进入任何交付物）：

    export UV_CACHE_DIR=$PWD/.scratch/uv-cache UV_TOOL_DIR=$PWD/.scratch/uv-tools UV_TOOL_BIN_DIR=$PWD/.scratch/uv-bin
    uv tool install clang-format==23.1.5

全仓库检查（应从 0 个失败开始）：

    for f in $(find cpp/src cpp/tests -name '*.cpp' -o -name '*.hpp' -o -name '*.h'); do
      .scratch/uv-bin/clang-format --dry-run --Werror "$f" || echo "NEEDS: $f"
    done

2026-11-29 实测：混用 2/4 空格的 118 个文件已按配置统一重排，随后复验
`checked=178 failed=0`、`win-build.bat Release` OK、`ctest 260/260`、`contract diff: 0 differences`。
