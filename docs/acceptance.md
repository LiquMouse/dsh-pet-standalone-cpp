# 验收矩阵（M9 用）

本文件把 EXECPLAN.md 的 Validation and Acceptance 逐条落成可执行步骤。每条只认实测输出：命令、关键输出前几行、结论（通过 / 未通过 / 未验证+原因）。填表时不要复制粘贴上一次的结果。

证据目录约定：截图与原始日志放 `.scratch/acceptance/<日期>/`（不入库），需要长期保留的小体积证据放 `docs/acceptance/<日期>/`。

## A. 契约（12 条路径）

命令：

    powershell -ExecutionPolicy Bypass -File scripts/contract-diff.ps1 -Exe build/windows-x64/dsh-pet-ng.exe

判定：最后一行 `contract diff: 0 differences`，退出码 0。任何 FAIL 必须贴出期望/实际前三个差异字段，并说明是归一化口径问题还是实现问题。

补充断言（不能靠差分脚本覆盖的）：

- `GET /state` 连续 5 次轮询 `sections.*.counter` 严格不降；写入后严格递增（同毫秒 +1）。
- `/work-status` 旧客户端（不传 sessionId）写入后 `state.sessionId == "dsh-pet-ng-external"`。
- 8 档逐一写入后展示档位与优先级一致；TTL 到期只清对应 session（另一会话仍在）。
- `/thumb/main/..%2f..%2fetc%2fpasswd`、`..\`、绝对路径、非 .webm/.mov/.webp 扩展名 → 400/404，不返回文件内容。
- `/pic/memes/<素材根>/<名>.png` 在 pet pack 目录存在时不回落主素材链。

## B. 透明宠物窗

| 项 | 方法 | 判定 |
| --- | --- | --- |
| 逐像素 alpha | 宠物边缘叠在浅色与深色窗口上各截一张图，用图像工具取边缘像素，确认半透明过渡且无黑边 | 无黑边/白边，渐变保留 |
| 点击穿透 | 在宠物透明区域上方打开记事本，点透明像素应把光标落到记事本；点身体应命中宠物 | 透明处不吞点击，身体可拖动 |
| 置顶 | 打开最大化窗口后观察，宠物仍在最上层；再用置顶浮层（如任务栏预览）扰动后 5 秒内恢复 | 看门狗在 5 秒内重钉 |
| 双屏 150% DPI | 宠物分别拖到两块屏，检查物理尺寸 = 配置 size × 该屏缩放；跨屏拖动不出现半只消失 | 尺寸与位置正确，无半屏残影 |
| 焦点不被打断 | 在记事本里连续输入，同时让宠物播动画/移动/被唤醒 | 输入不丢字，前台窗口不变 |
| Alt-Tab | Alt-Tab 列表里不应出现宠物窗 | 不出现 |

### B 实测记录（2026-11-29，Release HEAD，本机）

    window_rect=972,100 924x744
    exstyle=0x08200088            # NOREDIRECTIONBITMAP|TOOLWINDOW|NOACTIVATE|TOPMOST
    cloaked=0 visible=True        # DWM 没有把窗口藏起来（cloak 是“看不见”的常见假象）
    foreground_before=132474 after=132474 stolen=0   # 3 秒动画期间前台窗口从未改变

| 项 | 结果 | 证据 |
| --- | --- | --- |
| 逐像素 alpha | 通过 | `docs/spikes/dcomp-spike.md` §4 `premultiplied_violations=0 color_on_transparent=0`；`docs/acceptance/2026-11-29/m4-animated-pet-over-desktop.png` 无黑边 |
| 点击穿透 | 通过 | spike §4 `clickthrough transparent_point backdrop_clicks=0->1 click_reached_backdrop=1`（真实 SendInput 点击落到下层窗口） |
| 置顶 | 通过 | spike §4 `topmost disturb pet=9 disturber=8 → reassert_latency_ms=3935 recovered=1`（看门狗 5s 内重钉） |
| 双屏 150% DPI | 通过 | spike §4 `monitor[0] 96→expect 462 actual 462`；`monitor[1] 144→expect 693 actual 693 position=expected` |
| 焦点不被打断 | 通过 | 上表 live 检查 `stolen=0`；spike `focus foreground_before=0x905C0 after=0x905C0 stolen=0` |
| Alt-Tab 不出现 | 通过（样式判据） | `WS_EX_TOOLWINDOW` 在 exstyle 里（shell 任务切换列表按该位排除）。**未做 Alt+Tab 截图**（会打断桌面操作） |

记录格式（每次附一行）：

    date=YYYY-MM-DD monitors=2 scale=150%,100% hit_test=HTTRANSPARENT topmost=pass focus=pass alt_tab=absent

## C. 动画与性能

命令：

    powershell -ExecutionPolicy Bypass -File scripts/bench-anim.ps1 -Exe build/windows-x64/dsh-pet-ng.exe -Clip assets/webp/鲸娘-待机眨眼.webp -Seconds 30 -Pets 1

判定（任一项不达标即未通过）：

- 最差帧时间 ≤ 50ms（640×360、24fps）
- 首帧延迟 ≤ 50ms
- 单宠私有工作集 ≤ 60MiB；四宠（`-Pets 4`）≤ 100MiB
- 空闲 CPU ≤ 1%（无任务、无交互 60 秒平均）
- 连续切换 10 段动画不出现空帧（整只消失的透明帧）
- 128 段素材全部可播（脚本遍历 assets/webp，逐段打开并取首帧，记录失败清单）

### C 实测记录（2026-11-29，Release HEAD）

128 段素材逐段真解码（新 `--verify-clips` 工具，非抽样）：

    dsh-pet-ng.exe --verify-clips D:\dsh-pet-standalone-cpp\assets\webp
    verify-clips: total=128 decoded=128 with_alpha=128 frames=25101 failures=0
    exit=0

含义：128 个 .webp 全部能打开、都能解出首帧、全部带 alpha 通道、容器内帧数合计 25101。

| 项 | 目标 | 实测 | 结论 |
| --- | --- | --- | --- |
| 128 段可播 | 128/128 | 128/128（`--verify-clips`） | 通过 |
| 边缘 alpha | 渐变保留、无黑边 | `docs/spikes/anim-assets.md` 9 帧抽检 alpha maxAbsDiff=0；spike `premultiplied_violations=0` | 通过 |
| 最差帧时间 | ≤ 50ms | 16–47ms | 通过 |
| 首帧 | ≤ 50ms | 15–31ms | 通过 |
| 单宠内存 | ≤ 60MiB | 33.2MiB | 通过 |
| 四宠内存 | ≤ 100MiB | 79.7MiB | 通过 |
| 空闲 CPU | ≤ 1% | 3.91% | **未达标**（原因见 F2） |

记录格式（每段一行，追加到 docs/spikes/anim-bench.md）：

    date=2026-11-29 clip=鲸娘-待机眨眼 fps=24.0 worst_frame_ms=18.2 cpu_pct=0.4 first_frame_ms=31 rss_mib=42 pets=1

## D. 原生 UI

- 中文输入法：设置窗与聊天窗里用微软拼音输入整句中文，候选窗正常、上屏不丢字、不吞空格。
- 键盘导航：Tab 顺序覆盖全部可操作控件，Enter/Space 触发，Esc 关闭，无焦点陷阱。
- 高对比度：开启系统高对比度主题后，文字与背景对比度仍满足可读，不出现白底白字。
- UIA：用 Inspect.exe / Accessibility Insights 能看到控件名、角色与值。
- 深色模式：系统深色主题下窗口背景、列表、按钮跟随，不出现亮色闪屏。

## E. 打包与数据迁移

- 便携 zip：解压到干净目录双击可运行，数据落在 `<解压目录>/data/dsh-pet-ng/`。
- 安装包：干净环境（新用户账户或虚拟机）安装、启动、升级（覆盖安装）、卸载；卸载后按旧版规则处理数据目录。
- 旧数据迁移：把旧版三处候选目录（`<exe>/../dsh-pet/data/dsh-pet`、`%APPDATA%\dsh-pet\dsh-pet`、`~/.dsh/dsh-pet`）各放一份带配置与记忆的旧数据，确认首启复制到新目录且旧目录原样保留；目标目录已有用户数据时不覆盖。
- 进程检查：运行中不出现 Electron/Chromium/WebView2 进程；允许 node（本机其它软件依赖它），因此不以“没有 node 进程”作为判定。

## F. 安全与卫生

- 仓库里 grep 不到真实 API Key、真实 session id、memory.json 内容、真实用户名路径。
- 服务只监听 127.0.0.1；带 `Origin: http://evil.example` 的请求被拒；无 CORS 头。
- 配置文件损坏时 PUT /config 返回 409，不静默重建。

## F2. 性能实测记录（2026-11-29，Release x64，RTX 4060，本机）

命令行（每项都以此为准，`--perf-probe` 打印 cpu_pct/worst_frame_ms/first_frame_ms/私有工作集）：

    dsh-pet-ng.exe --no-host --perf-probe 20 --data-dir <隔离目录>

| 项 | 目标 | 实测 | 结论 |
| --- | --- | --- | --- |
| 首帧延迟 | ≤ 50ms | 15–16ms | 通过 |
| 最差帧时间 | ≤ 50ms | 16–47ms（偶发 94ms 已随交换链修复消失） | 通过 |
| 单宠私有工作集 | ≤ 60MiB | 33.2MiB（Get-Counter 私有工作集） | 通过 |
| 四宠私有工作集 | ≤ 100MiB | 79.7MiB（4 宠：462 + 300×3 不同停靠角，Get-Counter 私有工作集） | 通过 |
| 空闲 CPU | ≤ 1% | **3.91%**（命中掩码惰性化后由 6.9% 降下来） | 未达标 |

空闲 CPU 未达标的原因（已量化，不是猜测）：

- 每帧成本拆分（Release，12fps 内容帧率）：解码 ~1.0ms、合成 ~1.2ms（整幅 2.75MB 画布清零 + NEAREST 缩放）、呈现 ~1.2ms（上传 2.75MB + D2D + Present）。
- **单是解码 1.0ms × 12fps = 1.2% CPU**，已经超过 1% 目标；即 640×360@24fps 素材在 12fps 播放下的解码硬下限就高于验收线。
- 尝试过 GPU 帧缓存（62 帧 × ~0.5MB 纹理）：实测**负收益**（CPU 升到 15.9%，显存换页），已回退，代码保留 `CacheFrame/PresentCached` 但默认不启用。
- 可达路径（未做，留作后续）：把合成画布缩到宠物区（462×263）并用 visual offset 定位，省掉整幅清零与上传；预计 2.4ms/帧 → 2.9% CPU，仍受解码 1.2% 下限限制；要真正 ≤1% 必须降低解码成本或缓存整段解码结果。

## F3. 打包实测记录（2026-11-29，HEAD a93d3f8）

| 产物 | 大小 | SHA256 |
| --- | --- | --- |
| dist/dsh-pet-ng-2.0.0-win-x64-portable.zip | 396.4 MiB (415,704,336 B) | e7f7cdbd5a58f44725c5e34ff1c49ad875bf43f1a23812c0ed76a193c6f6e138 |
| dist/dsh-pet-ng-2.0.0-win-x64-setup.exe | 397.9 MiB (417,238,109 B) | b99793ebf093044563adf4960e6746c70ab25bd680892e62b31deaf5f8b085c1 |

（HEAD 8c0b07d 重打；此前的 bce4ee95 / d4b02f23 是格式化与启动修复之前的产物，已作废。）

`scripts/package-smoke.ps1` → **24/24 PASS**（便携版启动 + /health、安装到临时目录、写入假 data、
覆盖升级后 data 保留、静默卸载、安装目录与 data 一起删除、卸载注册项移除）。

## F 实测记录（2026-11-29，Release HEAD）

    # 夹具卫生（三条都为空 = 干净）
    grep -rInE 'sk-[A-Za-z0-9_-]{16,}|Bearer [A-Za-z0-9._-]{12,}' tests/fixtures tests/contract   → 空
    grep -rInE 'C:[\\/]+Users[\\/]+[A-Za-z0-9._-]+|/home/[a-z]+' tests/fixtures               → 空

    # 监听与 CORS
    grep -rn '0.0.0.0\|INADDR_ANY' cpp/src/host/*.cpp  → 空（只绑 127.0.0.1）
    grep -rn 'Access-Control' cpp/src/host/*.cpp       → 空（不发 CORS 头）

Host/Origin 校验与 409 预检的**行为**证据在契约差分里：`traversal`（防穿越 400/404）、
`config-409`（用户层损坏时 409、`force=1` 才写）两条用例都是 PASS。

## F4. 启动耗时与通知（2026-11-29）

启动曾被一次网络请求拖住 11.9 秒（`/models` 在无密钥时仍去拉端点模型清单，等超时）。修复后：

    settings backend: config 5353 bytes (5ms), meta 321 bytes (0ms), models 527 bytes (1ms)
    entering message loop            # 与上一行同一秒

Toast 通知（回话完成/余额告急）已接到托盘气泡，实测：

    POST /chat?pet=main {"text":"通知测试3"}  ->  app.log: toast shown: session/event

| 项 | 结果 | 证据 |
| --- | --- | --- |
| 启动到消息循环 | 通过 | 上面两行日志，合计 <10ms（此前 11.9s） |
| 通知帧 -> 系统通知 | 通过 | `toast shown: session/event`（托盘气泡，NIM_MODIFY + NIF_INFO） |

## G. 登记表

| 验收项 | 命令/方法 | 结果 | 证据 |
| --- | --- | --- | --- |
| A 契约 12 路径 | contract-diff.ps1 | 待测 | |
| A 8 档与 TTL | tests/contract 脚本 | 待测 | |
| B 透明窗 6 项 | 见上表 | 待测 | |
| C 性能 6 项 | bench-anim.ps1 | 待测 | |
| D UI 5 项 | 手工 | 待测 | |
| E 打包 4 项 | 见上 | 待测 | |
| F 安全 3 项 | grep + curl | 待测 | |
