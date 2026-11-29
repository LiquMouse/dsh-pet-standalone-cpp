# 架构说明（C++/Win32 版 dsh-pet-ng）

本文件描述 2.x 原生实现的进程结构、模块边界与关键数据流。契约（HTTP 接口、数据目录、素材路径）与旧 Electron 版逐条一致，见 `openapi.yaml` / `API.md` / `docs/legacy/AGENTS-electron-1.0.2.md`。

## 1. 进程与模块

单进程、单 UI 线程 + 少量工作线程（HTTP 监听、宿主定时器、密钥/余额）。

| 模块 | 目录 | 职责 |
| --- | --- | --- |
| common | `cpp/src/common` | 日志（spdlog）、UTF-8/UTF-16、数据根解析、版本号 |
| app | `cpp/src/app` | 生命周期、参数、单实例、宠物窗口编排、运动胶水、UI 适配器 |
| host | `cpp/src/host` | HTTP 宿主、配置合并、状态叶子、8 档工作状态、记忆、DPAPI 密钥、LLM/余额、素材路由 |
| platform | `cpp/src/platform` | DirectComposition 透明窗、D3D11、逐像素命中、置顶看门狗、DPI/多屏几何 |
| pet/anim | `cpp/src/pet/anim` | 动态 WebP 解码（libwebp WebPAnimDecoder）、按时间戳出帧、动画状态机与权重 |
| pet/behavior | `cpp/src/pet/behavior` | 纯物理：弹簧拖拽、抛掷、多屏落点、多宠碰撞、睡眠状态机 |
| pet/overlay | `cpp/src/pet/overlay` | 画布合成：宠物帧缩放、DWrite 气泡、浮动菜单、tooltip |
| ui | `cpp/src/ui` | 原生设置窗、聊天窗（RichEdit）、托盘菜单；IME/高对比度/DPI |
| system | `cpp/src/system` | 开机自启（HKCU Run）、Toast 气泡、更新检查、崩溃 dump、退出钩子 |

## 2. 数据流

```
AnimDecoder(WebP) → FrameComposer(D2D/DWrite 合成画布) → OverlayWindow(DComp Present)
       ↑                        ↑                                  ↑
  /state.pets.<id>.anim   /state.pets.<id>.say            WM_NCHITTEST 逐像素命中
                          sections.workStatus
```

- 主循环是 `GetMessage` 阻塞 + `WM_TIMER` 帧节拍（真实窗口定时器）；帧节拍按“下一帧该出现的时刻”自适应。
- 每次合成只在内容变化时发生（帧序号或气泡/菜单状态变了才重画）。
- 宠物位置 = 窗口位置 + 固定余量；拖拽/抛掷由 `behavior` 的物理推进后调用 `SetWindowPos`。

## 3. 关键不变量（改代码前务必读）

1. **flip-model 交换链的后台缓冲必须用 `IDXGISwapChain3::GetCurrentBackBufferIndex()` 取**，不要用本地计数器——写错会整窗频闪（本项目踩过）。
2. 透明层只放自绘内容（宠物/气泡/菜单/tooltip）；设置、聊天、托盘是**不透明原生窗口**。
3. `WM_NCHITTEST` 默认 `HTTRANSPARENT`，命中宠物 alpha 或自绘菜单矩形才 `HTCLIENT`；命中掩码惰性计算（只在查询时算）。
4. 数据目录规则：`--data-dir` > `DSH_HOME` > `<exe>/data`（写探测）> `%APPDATA%\dsh-petNG`；桌宠数据在 `<数据根>/dsh-pet-ng/`。
5. 首启接管旧数据只在目标目录**没有用户数据**时发生，且只复制不移动；`DSH_PET_SKIP_MIGRATION=1` 关闭。
6. HTTP 只监听 127.0.0.1，端口 7340 起顺延（上限 7364，与 bridge 探测一致）；保留 Host/Origin 校验、不发 CORS 头。
7. 素材路由的素材根是**标识符**，含分隔符即 400；存在 `pet/<根>-animation/` 时只查该目录，绝不回落。

## 4. 线程模型

- UI 线程：窗口、D3D/D2D、动画合成、Present、命中测试、UI 消息。
- host 监听线程：httplib；业务调用回到共享状态（加锁）。
- host 定时线程：TTL 清理、终态老化、周期余额/碎碎念；碎碎念生成另起工作线程。
- 单实例唤醒：第二个进程 `PostThreadMessage` 到主线程，主线程打开设置窗。

## 5. 调试开关（都不影响发布行为）

| 开关 | 作用 |
| --- | --- |
| `--perf-probe <sec>` | 跑指定秒数后打印 cpu_pct / 帧耗时 / 内存摘要并退出 |
| `--capture-frame <dir>` | 把首帧合成画布写成 `<pet>.bgra` + `<pet>.txt`（像素证据） |
| `--test-pattern` | 宠物窗画软边圆盘（验证 alpha/穿透/置顶） |
| `--open-settings` / `--open-chat` / `--demo-menu` | 启动即打开对应界面（截图用） |
| `DSH_PET_SKIP_MIGRATION=1` | 跳过旧数据接管（自动化测试用） |
| `DSH_PET_MONITOR_INDEX=n` | 强制把宠物放到第 n 块屏 |
| `DSH_PET_PACKAGE_ROOT` | 指定 assets 所在包根 |
| `DSH_PET_DEBUG_COMPOSE=1` | 合成首帧打印 alpha 分布 |

## 6. 构建与测试

见 `docs/build.md`。常用：`scripts\win-build.bat`、`scripts\win-test.bat`、`scripts\contract-diff.ps1`、
`scripts\package-portable.ps1`、`scripts\package-installer.ps1`、`scripts\package-smoke.ps1`。
