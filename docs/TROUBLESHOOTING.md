# 故障排查

## 宠物看不见 / 一闪一闪

1. 先确认进程与窗口：`Get-Process dsh-pet-ng`、`app.log` 里应有 `pet windows: N (...)` 与 `animation pipeline: N pet(s), first frame presented on N window(s)`。
2. `first frame presented on 0 window(s)` = 窗口层没接受这一帧；看紧随其后的 `compose failed` / `animation clip open failed`。
3. 一闪一闪（频闪）= 交换链后台缓冲索引用错。必须用 `IDXGISwapChain3::GetCurrentBackBufferIndex()`，不要用本地计数器（本项目 2026-11-29 修过一次）。
4. 素材名是中文时，路径必须经 `PathFromUtf8` 转宽字符；直接用 `std::filesystem::path` 的窄串构造会走 ANSI 变乱码，表现为 `animation clip open failed: ... .webp`。

## 透明区域挡住了下层窗口

- 命中判定默认逐像素 alpha；若整窗都挡，检查 `HitTester::SetFrame` 是否被喂了不透明帧（`hasAlpha=false` 走 `SetOpaque`，整窗命中）。
- 自绘菜单/气泡需要可点时，由 app 的 `hit_test` 回调返回 true，不需要改窗口样式。

## 端口被占用 / bridge 找不到服务

- 服务端口从 7340 起顺延，最多到 7364（与 `bridge/README.md` 的扫描上限一致）。
- `GET /health` 返回 `name=dsh-petNG`，bridge 靠它确认；`port` 字段必须是真实监听端口。
- 用 `--port` 或 `DSH_PET_APP_PORT` 固定端口。

## 契约差分失败


    powershell -ExecutionPolicy Bypass -File scripts/contract-diff.ps1 -Exe build/windows-x64/dsh-pet-ng.exe

- 差分脚本会用隔离数据目录并设 `DSH_PET_SKIP_MIGRATION=1`；如果你手工起服务比对，记得也设它，否则会读到真实旧数据（历史 `chat-get` 失败就是这个原因）。
- 失败会打印期望/实际前三个差异字段；夹具在 `tests/fixtures/golden/`，只读，需重新录制时走 `scripts/capture-golden.mjs`。

## 旧数据没被接管

- 只在目标目录**没有用户数据**时接管（`app.log` / `app.log.1` / `.initialized` 不算用户数据）。
- 候选顺序：`<exe>/../dsh-pet/data/dsh-pet` → `%APPDATA%\dsh-pet\dsh-pet` → `~/.dsh/dsh-pet`；`app.log` 里有每个候选 exists/absent 记录。

## 设置窗/聊天窗打不开

- `settings backend: config N bytes` 若为 0，说明宿主未启动或配置读不到；先看 `http host listening`。
- 中文输入法候选窗飘到屏幕左上角 = `ImmSetCompositionWindow` 没生效（ui 模块已处理，改代码时别删）。

## 崩溃

- 崩溃转储在 `<数据根>/dsh-pet-ng/crash-<时间>-<pid>.dmp`，保留最近 3 个 / 64MiB。
- 用 WinDbg / VS 打开 dmp，符号指向本仓库构建的 pdb（`build/windows-x64/*.pdb`）。

## 性能

- `--perf-probe 20` 打印帧耗时、CPU、私有工作集；`docs/acceptance.md` 的 F2 节记录当前实测与已知缺口。
- 空闲 CPU 未达 1% 的原因已在 F2 量化（解码 1.0ms/帧 × 12fps 即 1.2%）。
