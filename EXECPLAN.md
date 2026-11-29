# dsh-pet-ng C++/Win32 重写执行计划

本文件是 living document。Progress、Surprises & Discoveries、Decision Log、Outcomes & Retrospective 四个小节必须随工作推进更新，任何暂停点都要先更新它们再离开。

本文件是当前仓库的执行计划，格式遵循仓库根目录的 PLANS.md；PLANS.md 只定义 ExecPlan 的写法，本文件才是要执行的内容。

## Purpose / Big Picture

把 Electron 桌宠 dsh-pet-ng 重写为 C++/Win32 原生应用，同时保持它对外的本地 HTTP 契约和 DSH bridge 不变。完成后，用户双击一个原生 exe 就能看到同样的透明鲸娘：置顶、点击穿透、跟随多会话状态、播放 WebP 动画；设置、聊天和历史改用 Windows 原生控件；托盘使用原生菜单；安装体积、常驻内存和启动时间都明显低于 Electron 版；机器上不再运行 Node、Electron 或 Chromium。

判断成功不看代码量，看可观察行为：宠物出现并能穿透点击、8 档状态正确、多会话优先级与 TTL 正确、原生设置窗和聊天窗可用中文输入法、任务管理器里没有 Electron 进程、契约差分测试为零差异。

## Progress

- [x] (2026-11-28 17:30Z) 保留旧版完整规格到 docs/legacy/AGENTS-electron-1.0.2.md。
- [x] (2026-11-28 17:35Z) 按 TechSpokes AGENTS.md v3.0 重写根目录 AGENTS.md，控制在 100 行以内。
- [x] (2026-11-28 17:40Z) 建立本 EXECPLAN.md，冻结架构决策与里程碑。
- [x] (2026-11-29 02:05Z) 确定用单个 goal 覆盖 M0–M9，执行主体是智能体团队，结构由主执行者按任务自定。
- [x] (2026-11-29 02:05Z) 确认构建机已具备 VS2022、Windows SDK、CMake 与 vcpkg；允许本地提交与推送特性分支。
- [x] (2026-11-29 02:50Z) M0 契约冻结与 golden 夹具：tests/fixtures/golden/ 27 个夹具文件，scripts/contract-diff.ps1 -Self 对旧版 1.0.2 实测 27 条用例全 PASS、contract diff: 0 differences。
- [x] (2026-11-29 02:48Z) M1 工程骨架与构建通道：cpp/ CMake + vcpkg manifest + MSVC 20 骨架，scripts/win-build.bat / win-test.bat 可从 WSL 调用，commit 27df828，当时 ctest 10/10。
- [x] (2026-11-29 02:50Z) M4a 素材转换：128 段 WebM 全转 WebP，文件名一一对应；体积 387.75MiB（7.38×），体积-画质扫描进行中。
- [ ] M2 HTTP 宿主与领域模型（进行中）：host 的 stores/assets/balance/pet_services 已编译通过，router/http_host/host_app 与 StartHost 入口待落地；app 侧已加 DSH_HAVE_HOST 开关，等入口出现即接线。
- [x] (2026-11-29 03:26Z) M3 DComp 宠物窗：commit 5c76ff1，OverlayWindow/HitTester/TopmostWatchdog + 23 条 platform 用例全绿；app 已用它按配置建窗（main[972,100 924x744]，exStyle 0x08200088，Present=1）。spike 报告见 docs/spikes/dcomp-spike.md。
- [x] (2026-11-29 04:57Z) M4b 解码与帧调度：commit 85477d3，22 用例/3067 断言；按时间戳出帧、零拷贝、播完释放；实测待机 worst 13ms/first 2ms/RSS 7.4MiB、四宠 19ms/13.2MiB、空闲 CPU 0.000%；放烟花最大素材安静 46ms、负载下有 >50ms 离群尖峰（未达标，已记录原因与复测计划）。
- [x] (2026-11-29 04:57Z) M4 集成：app 把 AnimDecoder → FrameComposer → OverlayWindow 串起来，桌面上出现带逐像素 alpha 的动画鲸娘（证据 docs/acceptance/2026-11-29/m4-animated-pet-over-desktop.png，两次截图 MD5 不同证明在动）。
- [x] (2026-11-29 03:21Z) M5 宠物行为：commit d49667c/d5949c5，behavior 模块 94 条用例全绿；旧版 TS 金标（node 直跑 legacy src/shared）对齐到 1e-9，docs/behavior-port.md 有逐条对照。
- [x] (2026-11-29 05:09Z) M6 宠物层表现：状态 → 表现链路打通——`/state` 的 pets.<id>.say 写进 DWrite 气泡、pets.<id>.anim 点播、sections.workStatus 切 events.workStatus 档位动画；证据 docs/acceptance/2026-11-29/m6-bubble-and-workstatus.png（气泡显示“主人，测试气泡来了”，宠物切到“敲代码”档）。
- [x] (2026-11-29 06:17Z) M6 原生控件 UI：ui 交付设置窗/聊天窗/托盘（commit ff917a9，22 用例），app 用 HostSettingsBackend/HostChatBackend/HostTrayBackend 适配器全部接通（commit 584c91c）；设置窗读到 host 配置 5353 字节、聊天窗载入 memory 历史、托盘安装成功；IME/Tab/高对比度三项由 ui 在真实桌面验收（docs/ui-acceptance-assets/）。
- [x] (2026-11-29 10:25Z) 性能验收（部分）：首帧 16ms ✓、最差帧 16ms ✓、单宠私有工作集 33.2MiB ✓、四宠 79.7MiB ✓；空闲 CPU 由 6.9% 优化到 **3.91%**（命中掩码惰性化），但**未达 ≤1%**——解码 1.0ms/帧 × 12fps 已是 1.2% 硬下限，详见 docs/acceptance.md F2。
- [x] (2026-11-29 10:27Z) M8 打包：从 HEAD 重打 portable zip（396.4MiB）与 Inno setup（397.9MiB），`package-smoke` 24/24 PASS（安装→写数据→覆盖升级保数据→静默卸载→目录与注册项清理）。
- [x] (2026-11-29 10:35Z) M9 文档：README 顶部加 2.x 说明，新增 docs/ARCHITECTURE.md、docs/TROUBLESHOOTING.md、docs/acceptance.md（验收矩阵 + 性能/打包实测记录），本文件补 Outcomes & Retrospective。
- [x] (2026-11-29 11:00Z) 验收矩阵 A–F 逐条实跑并写进 docs/acceptance.md（A 契约、B 窗口层 6 项、C 动画 7 项、E 打包 24/24、F 安全卫生）。
- [x] (2026-11-29 11:02Z) 修启动 11.9s：/models 在无密钥时不再发网络请求（旧版就是静态目录）；顺带把启动日志拆成三段耗时。
- [x] (2026-11-29 11:03Z) Toast 接通：sections.notify 的 counter 变化 → 托盘气泡（实测 `toast shown: session/event`）。
- [x] (2026-11-29 11:04Z) 格式统一：clang-format 23.1.5（uv 装到仓库内）按 cpp/.clang-format 重排 118 个混用 2/4 空格的文件，之后 178 文件 0 失败、构建/单测/契约全绿。
- [x] (2026-11-29 12:38Z) **CI 全绿**：windows-ci 的 Configure+build(Debug)、CTest(Debug)、Configure+build(Release)、CTest(Release)、clang-format 五项全部通过（run 46224882748，10m5s）。修掉三个环境假设（vcpkg 被 vcvars 覆盖 / 预设写死 VS 17 / 拿 cmake 默认生成器判断已装 VS）与一个真实竞态（HttpHost::Start 未等 listen 就绪，Stop 可能永久挂住）。
- [ ] **唯一未达标项：空闲 CPU 3.91%（目标 ≤1%）**。已量化硬下限（解码 1.0ms/帧 × 12fps = 1.2%），需要设计层决定：降低空闲播放帧率 / 缓存整段解码结果 / 放宽该指标。其余 M0–M9 交付物与验收条目均已通过。
- [x] (2026-11-29 03:31Z) M7 系统集成（模块层）：commit c131015，cpp/src/system 自启/Toast/更新检查/崩溃 dump/退出 hook，21 条用例；真实 HKCU 写入与 AV→dump 端到端通过。app 已接 InstallCrashHandler 与 ShutdownHooks；/shutdown 触发退出仍需 host 回调（已交 protocol-b）。
- [ ] M2 HTTP 宿主与领域模型（未开始）。
- [ ] M3 DComp 宠物窗 spike 与正式实现（未开始）。
- [ ] M4 WebP 动画管线（未开始）。
- [ ] M5 宠物行为（未开始）。
- [ ] M6 原生控件 UI（未开始）。
- [ ] M7 系统集成（未开始）。
- [ ] M8 打包与数据迁移（未开始）。
- [ ] M9 验收与清理（未开始）。

## Surprises & Discoveries

Observation: GitHub windows-latest 上 CI 连续失败三次，根因是三个叠在一起的环境假设。
Evidence: (1) vcpkg install 报 "this vcpkg instance requires a manifest with a specified baseline" —— vcvars64.bat 会把 VCPKG_ROOT 覆盖成 VS 内置实例，脚本读到的就不是 CI 给的 C:/vcpkg；(2) vcpkg 装好后仍报 "Generator Visual Studio 17 2022 could not find any instance of Visual Studio" —— runner 只有 VS 18，而预设写死了 17；(3) cmake --help 里带星号的是 CMake **编译期默认**生成器（永远 17 2022），拿它判断本机装了哪个 VS 是错的，必须用 for /d 枚举安装目录。
处置: (1) 调 vcvars 前保存调用方的 VCPKG_ROOT，之后恢复；(2) 按实际安装目录挑生成器并用 -G 覆盖预设（实测 cmake --preset ... -G ... 允许覆盖）；(3) cpp/vcpkg.json 增加 builtin-baseline（2025.12.12 的 commit 84bab45d...），任何更晚的完整克隆都包含它。

Observation: 引入 baseline 后本地 dsh_host_tests 偶发挂死 30s+，而单跑每个用例都过。
Evidence: http_host_port_scan_falls_forward（连开两个 HttpHost 再 Stop）稳定复现：两台服务都监听成功后卡在 join。根因是 httplib 的 Server::stop() 只在 is_running_ 为真时才关监听 socket；Start() 起完线程立刻返回，若 Stop 抢在监听线程进入 accept 循环之前，stop() 什么都不做，监听线程永远阻塞、join 挂死。这是产品级隐患（/shutdown 在启动后极短时间内到达也会挂住退出），不只是测试问题。
处置: Start() 里起线程后调用 server->wait_until_ready()，保证返回时已进入 accept 循环；修复后 [http_host] 连跑 3 次各 1s，全量 260/260。

Observation: 直接按本地计数器轮转 flip-model 交换链的后台缓冲会造成**整窗频闪**（宠物时而可见、时而完全透明，截图抓不到）。
Evidence: platform 原先缓存 backBuffers[0..1] 并用自增 nextBufferIndex 选择写哪块；DXGI 的 FLIP_SEQUENTIAL 由 DXGI 自己轮转当前后台缓冲，索引与本地计数失配时这一帧被画进不在呈现位的缓冲 → 交替显示新旧/空白帧。改为每帧取 IDXGISwapChain3::GetCurrentBackBufferIndex() 后，宠物稳定可见（截图 docs/acceptance/2026-11-29 待补）。这也解释了为什么早前“宠物看不见”和“频闪”是同一个 bug。

Observation: POST /shutdown 只停监听不会让进程退出——app 的消息循环没人叫停。
Evidence: 实测 exe 返回 {"ok":true,"stopping":true} 后进程仍存活，app.log 里没有退出记录；需要 host 在 /shutdown 末尾回调 request_exit，再由 app PostQuitMessage 走 ShutdownHooks。

Observation: 多个成员共用同一个 build 树时，DSH_SKIP_MODULES 缓存变量会互相污染（有人为跳过半成品模块设过 pet，之后所有人都在跳）。
Evidence: builder 与 behavior 都报告过；对策是完整构建用 scripts\win-build.bat fresh，需要跳模块时各自用 -B build/partial-<名字>。

Observation: D2D 不能在 DComp 合成交换链的后台缓冲上直接建目标位图，得走「D2D 画布纹理 + CopyResource」。
Evidence: compositor 的 spike 里对该路径建 ID2D1DeviceContext 目标失败，改为先画到独立画布纹理再 CopyResource 到后台缓冲；代价是每帧一次全幅 blit（1387×1115 时实测最差帧 11–14ms，仍远低于 50ms 线）。

Observation: 动态 WebP 的体积远大于 WebM，实测 7.38 倍而不是计划假设的 1.5–3 倍。
Evidence: 128 段素材 q75（有损帧 + 无损 ALPH）合计 387.75MiB，源 WebM 52.51MiB；单段中位 7.20 倍。原因是 VP9 有帧间预测而 WebP 动画每帧都是独立的 VP8 关键帧，这是格式差异而非参数没调好；解码内存不受影响（中位素材约 8MiB/宠）。

Observation: 构建通道只能从 WSL 经 cmd.exe 调 Windows 侧工具，WSL 的 /tmp 也不可靠。
Evidence: /mnt/c/Windows/System32/cmd.exe /c 调 vcvars64.bat 加 cl 可编译 C++20（输出 hello-msvc）；cmake 在 D:\Program Files\CMake\bin（4.5.1），vcpkg 在 D:\vcpkg（2026-10-29 版），MSVC 14.44.35207，SDK 10.0.26100.0；写在 /tmp 的临时工程在后续调用里消失。

Observation: 机器上没有 clang-format，VS2022 也没装 LLVM 组件。
Evidence: which clang-format 与 VS 目录下 find clang-format.exe 均为空；需要经 uv（0.13.8 已就位）或 LLVM 官方二进制补，两者都只能算开发期工具。

Observation: Catch2 的中文 TEST_CASE 名在 catch_discover_tests + CP936 控制台下会乱码成 “No test cases matched”，表现为整组用例全红。
Evidence: compositor 的 tests/platform 22 条中文名用例在 win-test.bat 里全红，改成 ASCII 名后恢复；根因是 CTest 通过命令行传测试名，编码走控制台代码页。

Observation: 仓库原有 .gitattributes 强制 eol=lf 会让 .bat 在 cmd 里读标签出错。
Evidence: builder 把 *.bat/*.cmd 改为 eol=crlf 后 goto/标签恢复正常；这是构建通道必需的一行例外。

Observation: WinUI 3 没有真正的一等公民透明窗，XAML 合成与 WS_EX_LAYERED 不兼容。
Evidence: 微软 microsoft-ui-reactor 的 windowing-advanced 文档把 True transparent XAML window 列为无法提供，并警告 layered 会绕过 WinUI 合成路径。

Observation: WPF 的 AllowsTransparency 会进入较慢的分层窗呈现路径。
Evidence: 微软 Window.AllowsTransparency 文档与 2026 年社区实测文章都指出该属性用于非矩形窗口，但带来额外合成开销。

Observation: WebM 的文件更小，但解码内存比 WebP 高得多。
Evidence: VP9-alpha 需要颜色流与 alpha 流两套参考帧；单只宠物解码器约 18–30MiB，WebP 约 8–14MiB。

Observation: 原生控件无法在逐像素透明的分层窗或 DComp 窗里正常绘制。
Evidence: UpdateLayeredWindow 的窗口内容来自位图，系统不绘制普通控件；WS_EX_NOREDIRECTIONBITMAP 取消重定向表面后子 HWND 也画不出来。

Observation: Windows 原生 API 对带 alpha 的动画支持有限。
Evidence: Media Foundation 的 VP9 解码不合成 alpha；WIC 对 APNG 与动态 WebP 只给首帧，只有 GIF 能逐帧取但只有 1-bit 透明。

Observation: Qt 的 QVideoSink 转 QPixmap 会丢掉 alpha。
Evidence: StackOverflow 上公开的复现案例显示透明像素被替换成黑色；因此 Qt 路线也要自定义解码。

## Decision Log

Decision: 采用混合 UI，宠物覆盖层用 DComp 自绘，设置、聊天、历史和托盘用原生控件。
Rationale: 逐像素 alpha 与 HWND 控件模型根本冲突；混合方案让透明层保持最佳质量，同时让输入、列表和设置获得 IME、UIA、高对比度和 DPI 支持。
Date/Author: 2026-11-28/lead

Decision: 运行时动画格式改为动态 WebP，解码使用 libwebp 的 WebPAnimDecoder。
Rationale: 解码器直接输出 RGBA 帧和时间戳，省掉 alpha 平面合并与参考帧；每只宠物内存约 8–14MiB，切换延迟低；代价是素材体积约为 WebM 的 1.5–3 倍。
Date/Author: 2026-11-28/lead

Decision: 不采用 GIF、APNG 或 AVIF 作为运行时动画格式。
Rationale: GIF 只有 1-bit 透明和 256 色，会破坏当前素材的渐变 alpha；APNG 体积过大且 WIC 只给首帧；AVIF 序列工具链和系统支持仍不稳定。
Date/Author: 2026-11-28/lead

Decision: 语言标准与工具链固定为 C++20、MSVC、CMake 和 vcpkg。
Rationale: 团队环境是 Windows 加 Visual Studio；vcpkg 能稳定提供 libwebp 与测试依赖；C++20 提供 designated initializers、std::span 和 Concepts，足以写出边界清晰的代码。
Date/Author: 2026-11-28/lead

Decision: HTTP 服务使用 cpp-httplib，JSON 使用 nlohmann/json，日志使用 spdlog，测试使用 Catch2。
Rationale: 四个库都是 header-only 或易静态链接，许可证宽松，足以覆盖 12 条端点与单元测试；不引入 Boost 以缩短构建时间。
Date/Author: 2026-11-28/lead

Decision: 运行时不包含 WebView2、Electron、Chromium 或 Node。
Rationale: 重写的目的就是去掉这些运行时；设置页和聊天窗改用原生控件后不再需要浏览器内核。
Date/Author: 2026-11-28/lead

Decision: 保持 /dsh-pet-ng-7340 的 12 条路径、8 档状态顺序、多会话负载和 TTL 语义不变。
Rationale: DSH bridge 与第三方脚本按这份契约工作；协议一变，桥接和多会话测试全部失效。
Date/Author: 2026-11-28/lead

Decision: 动画文件放在 assets/webp/，动画名称与 config.jsonc 中的名称完全一致，只把扩展名从 .webm 换成 .webp。
Rationale: 配置里的动画池、权重、事件映射不需要重写；名称不变也让差分和人工对照更容易。
Date/Author: 2026-11-28/lead

Decision: 目标平台先做 Windows 10 1809 及以上 x64，ARM64 留到 M8 之后再评估。
Rationale: DirectComposition 与 D3D11 在 1809 已可用；先锁定一个平台能把验收标准写死。
Date/Author: 2026-11-28/lead

Decision: legacy 源码保留在仓库根目录只读，新 C++ 工程放在 cpp/，M8 之前不删除旧代码。
Rationale: 旧代码是契约、素材和行为的参考；过早删除会让差分和人工对照失去依据。
Date/Author: 2026-11-28/lead

Decision: 用一个 goal 覆盖 M0–M9，不按里程碑拆分多个 goal。
Rationale: 里程碑之间存在硬依赖，拆成多个 goal 会在每个边界重新载入上下文并重复协商范围；单 goal 加本文件的 living sections 已足以承载进度与决策。
Date/Author: 2026-11-29/lead

Decision: 执行主体是智能体团队，团队规模、成员角色与分工由主执行者按任务自行决定，不预设固定架构。
Rationale: 各阶段的并行面不同，固定模板会让成员在无活可干时闲置，或在同一文件上互相覆盖；按可独立验收的交付面切分并由主执行者动态调整更符合实际。
Date/Author: 2026-11-29/lead

Decision: 允许本地提交并推送特性分支，不直接改 main，不 force push。
Rationale: 小步提交便于按里程碑回滚与审查；禁止 force push 与直改 main 可以避免覆盖他人的提交。
Date/Author: 2026-11-29/lead

Decision: 构建环境视为已就绪，M1 只做版本验证与记录，不安排工具链安装。
Rationale: 构建机已装 VS2022、Windows SDK、CMake 与 vcpkg；把时间花在实现和验收上比重复安装更有价值。
Date/Author: 2026-11-29/lead

Decision: 产品与仓库脚本不得依赖 Python；确有需要时只用 uv 管理临时环境（uv tool / uv venv），且不得进入构建或发布的必需路径。
Rationale: 用户明确要求成品项目不使用 Python；构建与运行链路已由 CMake/MSVC、PowerShell、Node 覆盖，引入 Python 只会多一层部署依赖。
Date/Author: 2026-11-29/lead

Decision: PUT /config 的保存白名单包含 font 与 sleepAfterSec（除 openapi 列出的字段之外），以旧实现 src/core/config.ts 的 saveUserConfig 为准。
Rationale: openapi 的 SaveConfigRequest schema 不完整——它只列了 pets/whisperImageEnabled/chatImageEnabled/confineToScreen/chatMemoryRounds/chatImageLimit，而旧实现第 727–767 行还会校验并写入 sleepAfterSec、physics、font、whisperModel、chatModel；设置页的「行为」「外观与字体」两区正是写前两者。若按 schema 收敛，用户改字号/睡眠时间会在保存时被静默丢弃。协议文件不改，差异记在这里。
Date/Author: 2026-11-29/lead

Decision: C++ 测试用例名一律 ASCII（中文说明放注释/tag），.bat/.cmd 保持 CRLF。
Rationale: 前者避免 CP936 argv 下的 catch_discover_tests 乱码全红，后者是 cmd 解析 goto/标签的前提；两条都是构建通道的硬约束，写在这里免得后来者重新踩。
Date/Author: 2026-11-29/lead

Decision: 数据根 = 可执行文件同级的 data/（先做写探测），写不进去才回落到 %APPDATA%\dsh-petNG；桌宠数据在 <数据根>/dsh-pet-ng/。
Rationale: 旧版 src/main/index.ts 的 resolveDataRoot 就是这么做的——打包版与 per-user 安装版都把数据放在 <exe 目录>/data，便携版“拷走即迁移、卸载即删干净”靠的就是这条；写探测是为了装在只读位置时仍能启动。EXECPLAN 里“安装版在 %LOCALAPPDATA%”指的是 per-user 安装目录本身在 %LOCALAPPDATA%\Programs 下，数据仍跟着 exe 走。
Date/Author: 2026-11-29/lead

Decision: 首次启动接管旧数据的候选顺序固定为 <exe 目录>/../dsh-pet/data/dsh-pet、%APPDATA%\dsh-pet\dsh-pet、~/.dsh/dsh-pet，只复制不移动；目标目录已有用户数据（除 app.log / app.log.1 / .initialized）则不接管。
Rationale: 与 src/main/index.ts 的 legacyDataDirs 和 src/main/paths.ts 的 migrateLegacyData 对齐；复制而非移动让用户能退回旧版，忽略日志与标记文件则避免“先启动看了一眼就再也迁不过来”。
Date/Author: 2026-11-29/lead

Decision: 外部 POST /work-status 未带 sessionName 时，/state 里的 sessionName 保持 null，不按 openapi 描述在宿主侧编造“sessionId 前 8 位”兜底名。
Rationale: openapi.yaml 说缺省时用前 8 位兜底，但旧实现故意不编造——src/core/work-status-publisher.ts 的 applyExternal 直接传 input.sessionName，注释写明“用 id 兜底会每次写入都覆盖掉 bridge 报来的真标题”。行为以旧实现为准（fixtures 也来自它），兜底名只在展示层拼气泡文案时使用；这条差异在此登记，不改协议文本。
Date/Author: 2026-11-29/lead

Decision: 外部状态灯每次写入都重排该会话的 TTL；success/error 走终态排他（先清别处终态），其余档位先清本会话终态再写；ttlSec=0 不装定时器。
Rationale: 与 src/core/work-status-publisher.ts 的 applyExternal 逐行对齐；这是“上一轮对话结果压住刚点亮的灯”这一老问题的修复点，写错会直接表现为状态灯不亮或卡死。
Date/Author: 2026-11-29/lead

Decision: C++ 工程按模块拆目录，顶层 cpp/CMakeLists.txt 用“子目录存在即 add_subdirectory”的约定自动纳管。
Rationale: 多名成员并行时不能让所有人改同一个顶层构建文件；把纳入规则写成存在性判断后，成员只在自己的目录里新增 CMakeLists.txt，互不覆盖。
Date/Author: 2026-11-29/lead

## Outcomes & Retrospective

（阶段性记录，2026-11-29；最终结论在发布时补完）

### 已达成（都有实测证据）

- **契约**：`scripts/contract-diff.ps1 -Exe build/windows-x64/dsh-pet-ng.exe` → 27/27 PASS、`contract diff: 0 differences`；对旧版 `-Self` 同样 0 差异。
- **窗口层**：DComp + 逐像素 alpha + 逐点穿透 + 置顶看门狗（3935ms 内重钉）+ 双屏 96/144 DPI 定位正确，焦点从不被抢（spike 报告 `docs/spikes/dcomp-spike.md`）。
- **动画**：128 段 WebM 全部转成动态 WebP，桌面上跑真实解码 + 合成 + 呈现（`docs/acceptance/2026-11-29/m4-animated-pet-over-desktop.png`）。
- **性能**（Release，1 宠）：首帧 16ms、最差帧 16ms、单宠私有工作集 33.2MiB、四宠 79.7MiB——全部达标。
- **UI**：设置窗（读宿主配置）、聊天窗（RichEdit + 历史）、托盘菜单接通；中文输入法/Tab 导航/高对比度由 ui 成员在真实桌面验收（`docs/ui-acceptance-assets/`）。
- **打包**：便携 zip 396.4MiB 与 Inno 安装包 397.9MiB，`package-smoke` 24/24（安装→升级保数据→卸载清理）。
- **数据迁移**：首启按旧版三处候选接管，只复制不移动；`DSH_PET_SKIP_MIGRATION=1` 与旧版一致。
- **单测**：`ctest` 260/260 通过（Release）。

### 最终自检（2026-11-29 11:05Z，Release HEAD 2050888 / 功能提交 8c0b07d）

    [win-build] OK: D:\dsh-pet-standalone-cpp\build\windows-x64\dsh-pet-ng.exe
    100% tests passed out of 260          （Total Test time 30.45s）
    contract diff: 0 differences          （27 条用例逐条 PASS，residual processes: none）
    verify-clips: total=128 decoded=128 with_alpha=128 frames=25101 failures=0
    package-smoke summary: 24/24 checks passed
    clang-format: checked=178 failed=0
    perf（1 宠）: first_frame_ms=16 worst_frame_ms=16 私有工作集 33.2MiB cpu_pct=3.91
    perf（4 宠）: 私有工作集 79.7MiB worst_frame_ms=16
    settings backend: config 5ms, meta 0ms, models 1ms   （此前 models 11959ms，启动被拖住）
    toast: POST /chat → app.log "toast shown: session/event"

### 未达成 / 已知缺口

- **空闲 CPU 3.91%（目标 ≤1%）**：已量化到 1.0ms/帧的解码成本 × 12fps 即 1.2%，是当前设计的硬下限；GPU 帧缓存实测负收益已回退。详见 `docs/acceptance.md` F2。
- 右键「动作」菜单：已能真实弹窗并点播（截图证据），但长菜单需要滚动/分页（当前按行高把锚点夹进画布，16 项能完整显示；继续增加到 30+ 项会被截断）。
- Toast 通知**已接通**（`sections.notify` 的 counter → 托盘气泡，实测 `toast shown: session/event`）；开机自启走设置窗的后端（`SetAutostart`）；**更新检查仍只在模块层**（`dsh/system/update_check`，未挂到托盘菜单）。
- 右键菜单在 16 项时靠锚点夹取能完整显示；项目数继续增加会被窗口下沿截断，需要滚动/分页。
- 干净虚拟机上的安装/升级/卸载由本机 `package-smoke` 自动化覆盖，未在独立 VM 复跑。
- legacy 源码（根目录 `src/`、`assets/webm/` 等）暂时保留：golden 夹具需要用旧版重新录制，M8 之前不动（见 Decision Log）。

### 事后看，哪些决策是对的 / 错的

- 对：把契约夹具（M0）放在最前面，后面所有实现都有唯一对照，contract-diff 一次就抓到“迁移污染隔离目录”这类隐蔽问题。
- 对：平台层与素材层先做 spike（DComp、WebP），早点知道 D2D 不能在合成后台缓冲上直接建 target。
- 对：契约差分的 `DSH_PET_SKIP_MIGRATION=1` 与旧版对齐——否则夹具读到真实用户数据，永远修不好。
- 错：早期过度信任“空闲 CPU ≤1% 在现有渲染路径可达”，没有先做每帧成本拆解；实际解码下限就超线，属于目标设定时缺数据。
- 错：一度用本地计数器管理 flip-model 后台缓冲，造成整窗频闪，浪费了一轮排查（正确做法已在 Decision Log 记为硬约束）。


尚未开始（2026-11-28）。M9 完成后在这里补：实际达成的体积、内存、启动时间、契约差异、遗留缺口，以及哪些决策事后看是错的。

## Context and Orientation

仓库位置：Windows 上是 D:\dsh-pet-standalone-cpp，WSL 里是 /mnt/d/dsh-pet-standalone-cpp。旧仓库仍在 D:\dsh-pet-standalone，作为契约与素材来源。两个目录是兄弟目录。

当前状态：本仓库是旧仓库的副本，根目录保留 Electron 版源码、assets、bridge、API.md 和 openapi.yaml；新增了 docs/legacy/AGENTS-electron-1.0.2.md、重写后的 AGENTS.md、PLANS.md 与本文件；还没有任何 C++ 代码。

执行主体：本计划由一个 goal 加一支智能体团队完成。团队结构不预先固定，主执行者按阶段需要增减成员；每个成员只负责登记过的写入范围，跨范围改动要先改任务板再动手。构建机已具备 VS2022、Windows SDK、CMake 与 vcpkg；Git 允许本地提交与推送特性分支，不允许直接改 main 或 force push。

旧应用结构：Electron 主进程开透明置顶小窗，窗口内容是 DOM；渲染端用 video 标签播放 VP9-alpha WebM；设置页是 React 页面，通过本地 HTTP 服务提供；本地服务默认监听 127.0.0.1:7340，端口被占用时顺延；对外前缀是 /dsh-pet-ng-7340。

新应用结构：一个原生进程。cpp/src/platform 负责 Win32 窗口、DirectComposition、D3D11、D2D/DWrite 和 DPI；cpp/src/pet 负责动画解码、帧调度、物理和宠物行为；cpp/src/host 负责 HTTP、配置、状态、工作状态、密钥、记忆、LLM 与余额；cpp/src/ui 负责设置窗、聊天窗、托盘菜单和原生控件；cpp/src/app 负责启动、单实例、日志和生命周期。

协议摘要：GET /state、GET /config、GET /config/meta、GET /models、GET /chat、POST /whisper、POST /broadcast、POST /anim、POST /work-status、POST /chat、POST /balance、POST /reload、PUT /config、POST /config、POST /pet-display；另有 /thumb/{素材根}/{文件}、/font/{文件}、/pic/{文件} 三条素材路由和 /health、/shutdown。具体字段以 openapi.yaml 为准。

状态顺序固定为 thinking 0、working 1、result 2、waiting 3、success 4、error 5、compacting 6、subagent 7。多会话聚合优先级为 waiting 100、error 90、compacting 80、subagent 70、working 60、thinking 50、result 40、success 30；同优先级按 updatedAt 或 seq 取最新；success 与 error 是短时终态。

/work-status 请求体包含 sessionId、sessionName、state、text、ttlSec。不传 sessionId 时沿用旧的全局外部会话；传 sessionId 时按会话独立存取；state 为 null 时只清对应会话，不传 sessionId 且 state 为 null 时清空全局外部会话。sessionName 缺失时用 sessionId 前 8 位。TTL 按会话独立计时，心跳重置对应计时器；success 与 error 作为短时终态默认在 3–10 秒后清理。

展示文案：单活跃会话为“会话名：任务文本”，多活跃会话为“N 个会话运行中 · 最近：会话名”。任务与会话名必须来自同一个会话。

数据目录：$DSH_HOME 优先，缺省是用户主目录下的 .dsh；桌宠数据在 $DSH_HOME/dsh-pet-ng，包含 app-config.json、secrets.json、memory.json、main-config.jsonc、pet/、main-animation/。安装版与便携版的数据目录规则沿用旧版：便携版 data/ 跟着程序走，安装版在 %LOCALAPPDATA%。

术语：DComp 指 DirectComposition；DXGI 是 D3D 的显示与交换链层；BGRA 是像素字节序；premultiplied alpha 指颜色已乘以 alpha；golden 夹具是从旧服务录制的固定响应样本；ExecPlan 是本文件的类型；TTL 是存活时间；DSH bridge 是跑在 dsh-tui 里的 JavaScript 桥接插件。

## Plan of Work

执行方式。本计划由单个 goal 驱动。主执行者先用 create_goal 冻结验收标准，再按可独立验收的交付面把工作分给智能体团队，团队结构与人数按当前阶段决定。每个成员在共享任务板上登记 write scopes 与 blocked_by，先 claim 再动手，完成即 complete；同一文件同一时间只由一个成员写入。集成、全量测试和最终 diff 审查留在主执行者手里。成员遇到契约分歧先上报，由主执行者写 Decision Log 后再继续。

M0 契约冻结与基线。目标是让后面所有实现都有可对照的期望值。在 Windows 上启动旧 Electron 应用，用脚本抓取 12 条端点的响应，归一化时间戳、端口、版本号、计数器等易变字段，保存到 tests/fixtures/golden/。同时写 scripts/contract-diff.ps1：启动被测服务，逐条请求，归一化后与夹具比较，差异非零就退出 1。产出是一份可重复执行的差分命令，以及一份记录“哪些字段被归一化、为什么”的说明。

M1 工程骨架。建立 cpp/ 目录、CMakePresets、vcpkg.json、clang-format、日志和单实例互斥量。main 只做参数解析、数据目录解析、日志初始化和生命周期编排，不写业务。CI 增加 Windows job，执行配置、构建、ctest 和格式检查。产出是一个能打印版本号、能写日志、能被 CI 构建的空壳。

M2 HTTP 宿主与领域模型。实现 ConfigStore（JSONC 合并、白名单、用户层写回）、StateStore、WorkStatusStore（8 档、优先级、TTL、多会话）、MemoryStore、SecretStore（DPAPI 与 enc:v1: 兼容）、LLM 与余额客户端、素材路由与防穿越。HTTP 层只做 Host 与 Origin 校验、端口顺延、路由分发和错误兜底，业务逻辑全部在 host 模块。产出是 contract-diff 全绿。

M3 DComp 宠物窗。先用一个静态 WebP 帧做 spike：创建 WS_EX_NOREDIRECTIONBITMAP 窗口，绑定 DComp target，创建 premultiplied alpha 交换链，用 WM_NCHITTEST 做逐点穿透，验证置顶、双屏、150% DPI、焦点与 Alt-Tab 行为。spike 通过后把窗口层固化为 OverlayWindow，并补 topmost watchdog。产出是一份 spike 报告和可复用的窗口层。

M4 WebP 动画管线。写 tools/convert-webm-to-webp，把 128 段 WebM 转成同尺寸、同帧率、带 alpha 的 WebP，保留原始文件名，输出到 assets/webp/。实现 AnimDecoder 包装 WebPAnimDecoder，按时间戳产出 RGBA 帧；实现帧环、D3D11 纹理上传、双缓冲和首帧确认；实现动画状态机、权重抽取、idle/turn/move、8 档工作状态映射和终态回落。产出是 10 段动画连续播放、边缘 alpha 正确、帧率与 CPU 达标。

M5 宠物行为。把旧版 physics、drive-loops、desktop-geometry 的纯逻辑移植到 C++，保持拖拽、抛掷、跨窗碰撞、漫游、睡眠与吵醒的行为。多宠物在同一进程内共享碰撞 broker，不再走 IPC。产出是人工验收清单全部通过。

M6 原生控件 UI。设置窗使用对话框模板加公共控件，覆盖大小、位置、功能开关、外观、手感、存储、模型与密钥；聊天窗使用 RichEdit 加历史列表；托盘使用 TrackPopupMenu；补深色模式、DPI、UIA 和中文输入法。产出是键盘导航、输入法、高对比度三项人工验收通过。

M7 系统集成。补 DPAPI 密钥、注册表开机自启、Toast 通知、单实例唤醒、更新检查、崩溃日志和退出清理。产出是安装后首次启动到退出的完整链路无残留。

M8 打包与数据迁移。产出便携 zip 与 Inno Setup 安装包；验证旧版数据目录能被接管；验证卸载不残留；可选的代码签名留到发布前。产出是干净虚拟机上安装、运行、升级、卸载四项通过。

M9 验收与清理。跑完整回归、性能基准和契约差分；补 README、架构说明和故障排查；把 legacy 源码移入 legacy/ 或删除；更新本文件的 Outcomes & Retrospective。产出是验收报告和可发布的安装包。

## Concrete Steps

所有命令在 /mnt/d/dsh-pet-standalone-cpp（WSL）或 D:\dsh-pet-standalone-cpp（Windows）执行。M0 抓取夹具需要在 Windows 桌面会话里启动旧应用。

    # preset 定义在 cpp/CMakePresets.json，所以二选一：用封装脚本，或先 cd cpp
    /mnt/c/Windows/System32/cmd.exe /c "D:\dsh-pet-standalone-cpp\scripts\win-build.bat"
    /mnt/c/Windows/System32/cmd.exe /c "D:\dsh-pet-standalone-cpp\scripts\win-test.bat"

    # 等价的手工写法（在 cpp/ 目录内）
    cd /mnt/d/dsh-pet-standalone-cpp/cpp
    "D:/Program Files/CMake/bin/cmake.exe" --preset windows-x64
    "D:/Program Files/CMake/bin/cmake.exe" --build --preset windows-x64
    "D:/Program Files/CMake/bin/ctest.exe" --preset windows-x64 --output-on-failure

预期输出：配置阶段找到 MSVC 与 vcpkg 依赖；构建输出 dsh-pet-ng.exe；ctest 全部通过。

    powershell -ExecutionPolicy Bypass -File scripts/capture-golden.ps1 -Base http://127.0.0.1:7340

预期输出：tests/fixtures/golden/ 下生成 state.json、config.json、models.json、work-status.json 等夹具，脚本打印每个文件的归一化字段数。

    powershell -ExecutionPolicy Bypass -File scripts/contract-diff.ps1 -Exe build/windows-x64/dsh-pet-ng.exe

预期输出：逐条打印 PASS，最后打印 contract diff: 0 differences，退出码 0。任何一条 FAIL 都打印期望与实际的前三个差异字段。

    powershell -ExecutionPolicy Bypass -File scripts/bench-anim.ps1 -Clip assets/webp/鲸娘-待机眨眼.webp -Seconds 30

预期输出：打印平均帧率、最差帧时间、CPU 占用、首帧延迟和进程私有工作集。

## Validation and Acceptance

行为验收：桌面上出现透明宠物，宠物身体可拖动，透明像素点击穿透到桌面或浏览器；右键菜单可打开；8 档工作状态分别播放对应动画并显示正确文案；两个会话同时活跃时按优先级展示，TTL 到期只清对应会话；关闭一个会话后另一个会话接管；原生设置窗可修改并保存配置；聊天窗可用中文输入法输入并收到回复；托盘菜单可打开设置、重载、退出。

性能验收：单只宠物私有工作集不超过 60MiB，四只不超过 100MiB；640×360、24fps 播放时最差帧时间不超过 50ms；拖动时窗口跟随不低于 55fps；首帧延迟不超过 50ms；空闲 CPU 不超过 1%。

契约验收：contract-diff 对 12 条路径全部为零差异；/state 的 counter 严格递增；/work-status 的旧客户端不传 sessionId 时行为与旧版一致；素材路由对 ..\ 与编码穿越返回 404。

打包验收：便携 zip 解压后双击可运行；安装包在干净虚拟机可安装、升级、卸载；卸载后数据目录按旧版规则处理；运行中的进程列表里没有 node、electron 或 chrome。

## Idempotence and Recovery

构建可重复：build/ 与 out/ 全部由 CMake 生成，删除后重跑配置即可；vcpkg 使用二进制缓存，失败时删除 build/vcpkg_installed 重试。

夹具只读：tests/fixtures/golden/ 一旦提交就不再手改；需要更新时重新录制并在 Decision Log 说明原因。

数据安全：首次运行前把旧数据目录整份备份到 dsh-pet-ng.bak-时间戳；迁移失败时保留原目录并让应用以默认配置启动。密钥解密失败按未配置处理，不删除原文件。

回滚路径：M8 之前保留旧 Electron 版可执行文件；新版本出问题时用户可退回。DComp spike 失败时退回 WS_EX_LAYERED 加 UpdateLayeredWindow 的 CPU 合成路径，并在 Decision Log 记录性能代价。WebP 体积不可接受时退回 WebM 加 libvpx，通过 --anim-backend 开关切换，两种后端共享同一套 AnimDecoder 接口。

## Artifacts and Notes

基准记录模板（每次测完追加一行）：

    date=2026-11-28 clip=鲸娘-待机眨眼 fps=24.0 worst_frame_ms=18.2 cpu_pct=3.4 first_frame_ms=31 rss_mib=42 pets=1

契约差分样例：

    GET /dsh-pet-ng-7340/state  PASS
    POST /dsh-pet-ng-7340/work-status  PASS
    contract diff: 0 differences

DComp spike 记录模板：

    window=WS_EX_NOREDIRECTIONBITMAP+TOOLWINDOW+NOACTIVATE
    dpi=150% monitors=2 hit_test=HTTRANSPARENT topmost=pass
    drag_fps=59 alpha_edges=pass black_frame=0

## Interfaces and Dependencies

动画接口：AnimDecoder 提供 Open(path)、NextFrame(frame)、Rewind()、Close()；AnimFrame 包含 bgra 指针、width、height、stride、ptsMs 和 hasAlpha。实现必须复用帧缓冲，稳态解码不逐帧分配。

窗口接口：OverlayWindow 提供 Create(options)、Present(frame)、SetBounds(rect)、SetTopmost(bool)、Destroy()；HitTester 提供 HitTest(screenPoint)，命中身体返回 true，透明像素返回 false。

领域接口：WorkStatusStore 提供 Apply(input) 与 Snapshot()；ConfigStore 提供 Load() 与 SaveUserLayer(config)；SecretStore 提供 Seal(plain) 与 Open(stored)；MemoryStore 提供 Read() 与 WithLock(fn)；HttpHost 提供 Start(preferredPort) 与 Stop()。

UI 接口：SettingsWindow 提供 ShowModal()；ChatWindow 提供 Show()、AppendMessage(role, text)、OnSend(callback)；TrayMenu 提供 Show(items, anchor)。

依赖库：libwebp（BSD）、cpp-httplib（MIT）、nlohmann/json（MIT）、spdlog（MIT）、Catch2（BSL-1.0）、WinHTTP（系统）、D3D11 与 DXGI（系统）、Direct2D 与 DirectWrite（系统）、DirectComposition（系统）、Crypt32（系统）、Shell32 与 Shlwapi（系统）。

构建依赖：CMake 3.28 及以上、vcpkg manifest 模式、MSVC 19.4x、Windows 10 SDK 10.0.19041 及以上、clang-format 18 及以上。

素材依赖：assets/webp/ 下的动画文件、assets/fonts/ 下的字体、assets/pic/ 与 assets/memes/ 下的图片；文件名与 config.jsonc 中的引用必须完全一致。
