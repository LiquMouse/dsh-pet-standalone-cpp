# M7 系统集成（system 模块）

本文件记录 `cpp/src/system/` 的接口、Toast 可行性 spike 结论、实测证据与接入方式。
计划进度与决策写在 EXECPLAN.md（lead 维护），这里只写系统集成的事实。

## 1. 模块边界

`cpp/src/system` 只依赖 `dsh_common` 与系统库（advapi32 / shell32 / winhttp / dbghelp / nlohmann-json），
不依赖窗口层与 host。app 只负责在对的时间点调用这里，不反向依赖。

| 头文件 | 职责 |
| --- | --- |
| `dsh/system/autostart.h` | HKCU Run 项的自启读/写/删，值名 `dsh-petNG` |
| `dsh/system/toast.h` | Toast 能力判定 + 在已有托盘图标上弹气泡 |
| `dsh/system/update_check.h` | 可配置更新源、版本解析/比较、WinHTTP GET（只提示，不替换文件） |
| `dsh/system/crash_dump.h` | MiniDumpWriteDump 崩溃转储 + 保留策略 |
| `dsh/system/shutdown_hooks.h` | 退出清理钩子（LIFO、只跑一次、异常隔离） |
| `dsh/system/wake.h` | 单实例唤醒后的动作路由（app 调 RequestWake，UI 注入 handler） |

## 2. 开机自启

- 位置：`HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run`。
- 值名：`dsh-petNG`（与 legacy Electron 版一致；`app.setLoginItemSettings` 落盘的就是这个位置）。
- 值：`"<exe 完整路径>" <args...>`。exe 始终加引号；参数按 `CommandLineToArgvW` 规则引用
  （空格/制表符才加引号，内部引号用 `2n+1` 个反斜杠转义，结尾反斜杠用 `2n` 转义）。
- `Query()` 永远重新读注册表，不缓存偏好：用户在任务管理器里禁用后不会谎报为开启。
- `SetEnabled()` 写完立刻回读校验；写不进去或删不掉都返回 false + `error`，不静默降级。
- 注册表访问用 `KEY_WOW64_64KEY`，避免 32 位进程重定向到 Wow6432Node。

实测（`dsh_system_tests`，真实 HKCU 写入 + 查询 + 删除，使用独立值名 `dsh-petNG-selftest-<pid>`，
结束时由 RAII 清理，不碰用户真实自启项）：

```text
autostart writes and removes a real HKCU Run value ... Passed
All tests passed (132 assertions in 21 test cases)
```

接入方式（app）：设置页的开关直接调 `AutoStart::SetEnabled`，读状态用 `AutoStart::Query`，
把 `target`/`command` 原样展示给用户（与 legacy 设置页同口径）。

## 3. Toast 通知 spike 结论

候选方案：

| 方案 | 结论 |
| --- | --- |
| `Windows.UI.Notifications`（WinRT Toast） | 需要 AppUserModelID + 打包/快捷方式、COM 初始化与 WinRT 依赖；对“提示一句”收益不成比例。 |
| 自定义无边框窗口 | 要自己做队列、超时、焦点助手适配；视觉与系统通知不一致。 |
| `Shell_NotifyIcon(NIM_MODIFY, NIF_INFO)` 托盘气泡 | **采用**。Windows 10 1809+ 由通知中心接管显示为 Toast；无额外依赖。 |

限制（已写进 `ToastCapability::limitation`）：

- 必须已经有一个 `NIM_ADD` 过的托盘图标，气泡复用同一 `(hWnd, uID)`；system 模块不创建图标。
- 焦点助手 / 通知设置可能吞掉气泡；应用无法感知是否真的展示。
- 点击回调属于 shell（点气泡只打开通知中心），要跳转设置页仍得靠托盘菜单（M6）。
- 需要 Windows 10 build 17763+；`DetectToastCapability()` 用 `RtlGetVersion` 读真实 build
  （不受 manifest 的 supportedOS 影响）。

接口：`ToastCapability DetectToastCapability()`、`bool ShowTrayBubble(HWND owner, unsigned icon_id, ...)`。
后者只做一次 `NIM_MODIFY`，不创建/销毁图标；托盘图标由 M6 的 `ui` 提供。

实测：`toast support starts at Windows 10 build 17763` 与 `toast capability matches the real OS build` 两条用例通过；
null owner 时 `ShowTrayBubble` 返回 false 且带错误信息（不崩）。

## 4. 更新检查

- **默认关闭**：`UpdateCheckOptions.url` 为空时 `CheckForUpdate` 直接返回 `Disabled`，不发起任何请求。
  默认 GitHub 源 `kDefaultUpdateApi` 只是常量，调用方（设置页/启动延迟任务）显式开启才用。
- URL 白名单：只允许 `https://`，或回环地址上的 `http://`（`127.0.0.1`、`localhost`、`[::1]`，
  可带端口）。其它 `http://`、`ftp://`、空 host、含空白字符一律拒绝且不发请求。
- 响应兼容 legacy 的两种形状：GitHub（`tag_name`/`html_url`）与简化（`version`/`url`）；
  `draft`/`prerelease` 忽略；URL 不是 http(s) 时回落到 releases 页面。
- 版本比较与 `src/main/update-check.ts` 同口径：`v` 前缀、三段数字、预发布同数字段视为更旧；
  解析失败按最旧处理（宁可不提示，也不误报）。
- 传输用 WinHTTP（Schannel），不引入 OpenSSL；回环地址强制直连，其余走系统代理。
- 只返回结果（`Latest`/`Newer`/`Error`），**不下载、不替换文件**；是否通知由调用方决定。

实测：

```text
update url allows https and loopback http only ................ Passed
version parsing and comparison mirror the legacy rules ........ Passed
latest release JSON accepts GitHub and simplified shapes ...... Passed
update check fetches a loopback endpoint through WinHTTP ...... Passed
```

集成建议（app/UI）：启动后延迟若干秒、之后每 12 小时一次；有新版只写日志 + 弹一条托盘气泡
（或设置页提示），点击跳 releases 页面；自动检查失败静默，只有手动检查才展示错误。

## 5. 崩溃 dump

- `InstallCrashHandler({directory, max_dumps=3, max_total_bytes=64MiB})` 安装
  `SetUnhandledExceptionFilter`；dump 文件名 `crash-YYYYMMDD-HHMMSS-<pid>.dmp`（本地时间）。
- 写 dump 用 `MiniDumpWriteDump(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory)`，
  链接 `dbghelp.lib`；Windows 10 自带 dbghelp.dll，不需要随包分发。
- 保留策略：按最后写入时间保留最新 3 个，同时保证总字节不超过 64MiB；两者任一超限都从最旧删。
- 写完后把异常交回之前的过滤器（没有则 `EXCEPTION_EXECUTE_HANDLER`），不改变默认崩溃语义。
- 只覆盖“未处理异常”；CRT abort / fail-fast / 被其它进程终止不会产生 dump（可后续接 WER 注册）。

实测（端到端：真的让 `dsh_crash_probe.exe` 触发 AV，确认 dump 生成后由 CMake 脚本清理）：

```text
      Start 28: system/crash-dump-end-to-end
  1/1 Test #28: system/crash-dump-end-to-end .....   Passed    0.98 sec
100% tests passed, 0 tests failed out of 1
```

接入方式（app）：日志初始化成功之后、创建窗口之前调用一次：

```cpp
dsh::system::CrashDumpOptions crash;
crash.directory = data_root.petDataDirectory;  // <数据根>/dsh-pet-ng
std::string crash_error;
dsh::system::InstallCrashHandler(crash, &crash_error);
```

## 6. 退出清理

`ShutdownHooks` 提供 `Register(name, hook)` / `Unregister(token)` / `RunAll()`：

- 后注册先执行（LIFO）：host 停 HTTP 服务要先于窗口层释放资源。
- 只执行一次；`RunAll` 之后注册的钩子不会被执行（进程正在退出，不值得再起线程）。
- 单个钩子抛异常被吞掉并继续执行剩余钩子，保证清理链不因一处失败而中断。
- `ScopedShutdownHook` 用于函数作用域的临时清理。

实测：`shutdown hooks run in reverse registration order exactly once`、
`shutdown hooks can be unregistered and tolerate exceptions`、
`scoped shutdown hook removes itself on destruction` 三条通过。

接入方式（app）：`Run()` 里持有一个 `ShutdownHooks`，退出路径（消息循环结束、WM_ENDSESSION、
`--version` 之外的所有正常退出）统一调用 `RunAll()`；host/UI 各自注册自己的清理。

## 7. 单实例唤醒接口

app 已有命名互斥量 + 唤醒事件（`cpp/src/app/src/single_instance.cpp`，lead 持有）。
收到唤醒后要做什么由 `system::WakeRouter` 决定：

```cpp
// app：构造一个 WakeRouter，在唤醒回调里调用
wake_router.RequestWake();   // 从消息循环线程调用

// ui / app 初始化时注入具体动作
wake_router.SetHandler([&]() { settings_window.ShowAndFocus(); });
```

handler 为空时 `RequestWake()` 安全忽略；替换 handler 线程安全。system 不直接包含 ui 头文件。

## 8. app 接入清单（给 lead 的调用点）

按顺序（都在数据目录/日志解析之后）：

1. `InstallCrashHandler(<数据根>/dsh-pet-ng, ...)`：越早越好，日志可用之后即可。
2. `ShutdownHooks hooks;` 挂在 `Run()` 作用域；退出前 `hooks.RunAll()`。
3. `WakeRouter`：把现有单实例唤醒回调改为 `router.RequestWake()`；UI 起来后 `SetHandler`。
4. 设置页：`AutoStart`（enable/disable/query）、`DetectToastCapability`、`CheckForUpdate` 手动触发。
5. 托盘建立后：用 `ShowTrayBubble(hwnd, icon_id, ...)` 发通知（M6 接线）。

## 9. 测试与命令

```bat
scripts\win-build.bat
scripts\win-test.bat
:: 只跑系统集成相关（Catch2 用例名 + 崩溃 e2e）
ctest --test-dir build\windows-x64 -C Debug -R "autostart|crash|shutdown|toast|update|wake|system/" --output-on-failure
```

本次实测（并行开发期间，构建树里 pet/ui 半成品会挡住整体 configure，所以用
`DSH_SKIP_MODULES=pet;ui` 的独立构建树验证 system 模块；完整树的验收由 lead 在模块都落地后跑）：

```text
dsh_system_tests.exe
All tests passed (132 assertions in 21 test cases)
```

## 10. 已知限制

- 崩溃 dump 只处理未处理异常；不注册 WER 本地 dump，也不清理崩溃后可能残留的半截文件。
- Toast 依赖托盘图标；M6 托盘未落地前只能在设置页展示能力，不弹气泡。
- 更新检查没有 UI、没有后台定时器（属于 app/ui 的编排）；本模块只提供一次查询。
- 自启只写 HKCU Run；不处理组策略禁用、任务管理器“禁用启动项”的历史值清理。
- system 模块尚未接进 app.cpp（该文件归 lead）；上面的接入清单即待办的调用点。
