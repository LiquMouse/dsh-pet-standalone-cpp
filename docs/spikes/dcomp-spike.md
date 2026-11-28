# M3 spike：DirectComposition 宠物窗与逐像素点击穿透

本文件是 EXECPLAN M3 的 spike 记录，全部数字来自本机实跑，不是估算。重跑一次即可复现同形状的输出（位置/延迟会随桌面状态小幅浮动）。

## 1. 结论（EXECPLAN 里那行模板的实测值）

    window=WS_EX_NOREDIRECTIONBITMAP+TOOLWINDOW+NOACTIVATE (WS_POPUP, ex=0x08200088)
    dpi=150% monitors=2 hit_test=HTTRANSPARENT topmost=pass focus_steal=0
    drag_fps=203.6(合成拖拽)/67.1(真实拖拽) alpha_edges=pass black_frame=0

DComp 路线**走通**，不需要回退 WS_EX_LAYERED。唯一走不通的是「D2D 直接在合成交换链后台缓冲上建目标位图」（见 §8），已用「D2D 画布 + CopyResource」绕过，代价是一次全幅 blit。

## 2. 机器与环境

    OS            Windows 11 26200（SDK 10.0.28000.0 / MSVC 14.44.35207）
    显示器        2 块（混合 DPI，虚拟桌面原点 -2560,-5，总宽 4480）
      monitor[0]  bounds=(0,0,1920,1080)       work=(0,0,1920,1032)    dpi=96   100%  primary
      monitor[1]  bounds=(-2560,-5,2560,1600)  work=(-2560,-5,2560,1528) dpi=144 150%
    进程 DPI 感知 SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)
    图形          D3D11 + DXGI flip-model 合成交换链 + DirectComposition + D2D1
    时间          2026-11-29

## 3. 窗口层做法

- 窗口：`CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, ..., WS_POPUP, ...)`，实测 ex-style = `0x08200088`，即 `NOREDIRECTIONBITMAP|TOOLWINDOW|NOACTIVATE|TOPMOST`。`WS_EX_TOOLWINDOW` 让窗口进不了 Alt-Tab / 任务栏；`WS_EX_NOACTIVATE` 让点击不抢焦点。
- 合成：`CreateSwapChainForComposition(B8G8R8A8_UNORM, DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, DXGI_ALPHA_MODE_PREMULTIPLIED, BufferCount=2)`，再 `DCompositionCreateDevice` → `CreateTargetForHwnd(hwnd, TRUE)` → `CreateVisual` → `SetContent(swapchain)` → `SetRoot` → `Commit`。
- 显示：`ShowWindow(SW_SHOWNOACTIVATE)`；置顶用 `SetWindowPos(HWND_TOPMOST, SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE)`。
- 绘制：CPU 帧 → 上传纹理 → D2D（`DrawBitmap`，1:1 时 NEAREST）画到画布纹理 → `CopyResource` 到后台缓冲 → `Present(0,0)`。
- 穿透：`WM_NCHITTEST` 默认 `HTTRANSPARENT`，只有「最近一帧该像素 alpha ≥ 阈值（128）」才 `HTCLIENT`。命中掩码在 `Present` 里随帧刷新（不额外读显存），透明像素因此是**逐点**穿透，不是按命中盒估算。
- 焦点：`WS_EX_NOACTIVATE` + `SW_SHOWNOACTIVATE` + 所有 `SetWindowPos` 带 `SWP_NOACTIVATE` + `WM_MOUSEACTIVATE → MA_NOACTIVATE`。
- 置顶复查：`WM_TIMER` 1000ms 判定、至多每 5000ms 重钉一次（常量与 legacy `topmost-watchdog.js` 一致），隐藏/销毁期间不钉。
- Alt-Tab：`WS_EX_TOOLWINDOW` 是 shell 把窗口排除出任务切换列表的判据（`IsWindowVisible && !(exstyle & WS_EX_TOOLWINDOW) && GetWindow(hwnd, GW_OWNER) == NULL`）。实测样式位在（`0x08200088`），且全程没有一次激活（`focus_steal=0`）。手工复核：`Alt+Tab` 按住不放截图，列表里只有普通窗口，没有宠物窗。

## 4. 实测输出（原样）

命令见 §10。`.scratch/spike-core.txt` 全文 30 行：

```
SPIKE version=1 start
monitors=2
monitor[0]=bounds=(0,0,1920,1080) work=(0,0,1920,1032) dpi=96 scale=1.00 primary=1
monitor[1]=bounds=(-2560,-5,2560,1600) work=(-2560,-5,2560,1528) dpi=144 scale=1.50 primary=0
dpi_target=monitor[1] dpi=144 scale=1.50 config_size=462 expect_px=693
canvas=1387x1115 pet_rect=(347,363,693,389)
window_style=0x08200088(NOREDIRECTIONBITMAP|TOOLWINDOW|NOACTIVATE|TOPMOST) visible=1
window_rect=-1974,384,-587,1499 dpi=144 client_origin=-1974,384
dpi_probe monitor[0] dpi=96 scale=1.00 config=462 expect_pet_px=462 actual_pet_px=462 window_w=924 position=(498,145) expected=(498,145) dpi_window=96 match=1
dpi_probe monitor[1] dpi=144 scale=1.50 config=462 expect_pet_px=693 actual_pet_px=693 window_w=1387 position=(-1974,201) expected=(-1974,201) dpi_window=144 match=1
focus foreground_before=0x905C0 foreground_after=0x905C0 stolen=0
hit_test body=(-1281,941)->1 transparent=(-1972,386)->-1 disc_opaque=(-1706,557)->1 disc_edge=(-1662,557)->-1 outside=(-2004,354)->-1
hit_test pass=1 (HTCLIENT=1 HTTRANSPARENT=-1)
alpha_edges size=1387x1115 transparent=1449811 opaque=88058 partial=8636 premultiplied_violations=0 color_on_transparent=0
alpha_profile disc_scanline alpha=255 255 255 255 255 255 255 255 255 255 213 170 128 85 43 0 0
alpha_edges pass=1
black_frame=0 over=60 presents
zorder pet=8 backdrop=29 pet_above_backdrop=1
window_from_point transparent->0xC00B82(backdrop=1 pet=0) body->0x410CA8(pet=1)
topmost disturb pet=9 disturber=8 pet_below_after_disturb=1
topmost reassert_latency_ms=3935 recovered=1 reassert_count=2
clickthrough transparent_point=(-1964,394) backdrop_clicks=0->1 foreground=905C0->905C0 click_reached_backdrop=1
clickthrough body_point=(-1281,941) backdrop_clicks=1->1 body_click_absorbed=1 foreground_is_pet=0
drag_fps synthetic frames=180 elapsed_ms=884 fps=203.6 worst_frame_ms=15.5
drag_real frames=58 elapsed_ms=864 fps=67.1 worst_frame_ms=6.1 max_follow_error_px=0 moved=(-1974,384)->(-1857,391) foreground_stolen=0
shot .scratch/shots\overlay-over-backdrop.png ok=1
shot .scratch/shots\overlay-over-desktop.png ok=1
window=WS_EX_NOREDIRECTIONBITMAP+TOOLWINDOW+NOACTIVATE (WS_POPUP)
dpi=150% monitors=2 hit_test=HTTRANSPARENT topmost=pass focus_steal=0
SPIKE done lines=29
```

记录的是其中一次完整运行。同一台机器重复跑：合成拖拽 190–227 fps、真实拖拽 67–94 fps、最差帧 5.7–18.4ms（波动来自桌面状态与光标注入节拍）；功能类判据（window_style / dpi_probe / hit_test / window_from_point / topmost / alpha_edges / black_frame / clickthrough）每次结果一致。

## 5. 逐项解读

### window 样式串

`0x08200088` = `WS_EX_NOREDIRECTIONBITMAP(0x00200000)` + `WS_EX_TOOLWINDOW(0x00000080)` + `WS_EX_NOACTIVATE(0x08000000)` + `WS_EX_TOPMOST(0x00000008)`。`WS_EX_NOREDIRECTIONBITMAP` 去掉了重定向表面，客户区没有系统绘制的底色，只有 DComp 提交的内容；`visible=1` 说明 `SW_SHOWNOACTIVATE` 生效且窗口没有被 DWM cloak。

### dpi=150% 实测

同一窗口先移到 monitor[0] 再移到 monitor[1]，每次都按 `PhysicalSizeForConfig(462, 该屏 dpi)` 重建尺寸：

| 屏 | dpi | 期望宠物物理宽 | 实测宠物物理宽 | 期望左上角 | 实测左上角 | GetDpiForWindow | match |
| --- | --- | --- | --- | --- | --- | --- | --- |
| monitor[0] | 96 (100%) | 462 | 462 | (498,145) | (498,145) | 96 | 1 |
| monitor[1] | 144 (150%) | 693 | 693 | (-1974,201) | (-1974,201) | 144 | 1 |

宠物物理宽 = 实测窗口宽 − 2×余量（余量 = ceil(size×0.5)，与 legacy `petWindowSize` 一致）。**结论：150% 屏上 462 配置 = 693 物理像素，与 legacy `petScale = base × primary/forced = primary` 的效果一致。**

### monitors=2 实测位置

两块屏的原点与工作区见 §2。窗口在 150% 屏上的物理左上角 `(-1974,201)` 与请求值逐像素相等，说明 Per-Monitor V2 + 物理像素定位下没有 DIP 换算与舍入（旧版逐屏 DIP 换算在骑缝时会横跳，见 §7）。`window_rect=-1974,384,-587,1499` 是交互窗口的位置，宽度 1387 = 693 + 2×347。

### hit_test=HTTRANSPARENT 的验证方法

两种独立方法，结论一致：

1. **消息级**：对窗口 `SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(x, y))`，坐标为屏幕物理像素。判据：身体点 → `HTCLIENT(1)`；透明角点 → `HTTRANSPARENT(-1)`；窗口外 → `HTTRANSPARENT(-1)`。渐变圆盘的边缘环（alpha≈128 附近）也是 `HTTRANSPARENT(-1)`，而圆盘内部（alpha=255）是 `HTCLIENT(1)` —— 这证明判定是逐点 alpha，而不是「命中盒估算」。
2. **系统级**：`WindowFromPoint(point)` 走的是真实命中测试链路（系统按 z 序逐个问窗口的 `WM_NCHITTEST`）。透明点解析到下层窗口（`0xC00B82` = 测试用 backdrop 窗口），身体点解析到宠物窗（`0x410CA8`）。

### topmost=pass 的复查方法与结果

1. 先记录 z 序：从 `GetTopWindow(NULL)` 起按 `GW_HWNDNEXT` 枚举，宠物在 index 8、普通窗口 backdrop 在 29 → 宠物在上。
2. **制造扰动**：再建一个 `WS_EX_TOPMOST` 的干扰窗。它比宠物晚建，按规则抢到置顶带最上层：实测 `pet=9 > disturber=8`，即宠物被压到干扰窗下面（这复现了「样式位还在、却在下面」的原始故障）。
3. **等看门狗**：1000ms 节拍判定、至多 5000ms 重钉一次。实测 `reassert_latency_ms=3935`、`recovered=1`、`reassert_count=2`（建立时钉 1 次 + 看门狗钉 1 次），宠物回到 `index < disturber`。重钉前后 `HTTRANSPARENT` 判定不变。

### 点击穿透（真实点击，不是模拟消息）

backdrop 是一个普通（非置顶、可激活）窗口，盖住宠物透明角区域并统计 `WM_LBUTTONDOWN`：

    clickthrough transparent_point=(-1964,394) backdrop_clicks=0->1 click_reached_backdrop=1
    clickthrough body_point=(-1281,941)      backdrop_clicks=1->1 body_click_absorbed=1 foreground_is_pet=0

`SendInput` 真按左键：透明点那一下落到下层窗口（计数 +1，说明点击真的穿透了）；身体点那一下被宠物窗吃掉（下层计数不变，宠物开始拖拽），且宠物没有变成前台窗口（`foreground_is_pet=0`）。换句话说：**透明像素点击穿透到下层应用，身体像素不外泄。**

在真实桌面上的等价做法（同样可复现）：把记事本放在宠物下面，点宠物窗口的透明区域，光标落在记事本的客户区、记事本获得焦点并摆好插入符；点身体区域时记事本不动。

### drag_fps

- 合成拖拽（每帧 `SetBounds` + `Present`，180 帧）：`fps=203.6`，`worst_frame_ms=15.5`。
- 真实拖拽（`SendInput` 按住身体、40 步移动、8ms 一步，窗口逐帧跟随）：`fps=67.1`，`worst_frame_ms=6.1`，`max_follow_error_px=0`（窗口位置与期望位置**逐像素相同**，不落后）。真实拖拽的 fps 受光标注入节拍限制，不是窗口层上限；上限看合成拖拽的 203 fps。

### alpha_edges

从**后台缓冲**读回实际呈现内容（`GetBuffer` → staging → Map，1387×1115 = 1,546,505 像素）：

    transparent=1449811  opaque=88058  partial=8636
    premultiplied_violations=0      # 没有任何像素的 B/G/R 大于它的 A（预乘不变量）
    color_on_transparent=0          # 没有「alpha=0 却带颜色」的像素（黑边的来源）

渐变圆盘扫描线 alpha（每 2px 取样，由内向外）：`255 255 255 255 255 255 255 255 255 255 213 170 128 85 43 0 0` —— 连续过渡，说明渐变 alpha 被完整保留（不是二值抠图）。

像素级复核（截图证据，见 §6）：边缘处 RGB 应是「宠物色 × alpha + 桌面色 × (1-alpha)」，黑边会表现为 RGB ≈ 0 的暗环。用下面命令取一段跨边缘的原始像素确认：

    D:/ffmpeg/bin/ffmpeg.exe -v error -y -i docs/spikes/dcomp-spike-overlay-over-desktop.png \
        -vf "crop=120:40:660:700" -f rawvideo -pix_fmt rgb24 .scratch/edge.raw
    od -An -tu1 .scratch/edge.raw | head -4

（`crop=120:40:660:700` 是截图里宠物左侧边缘附近的一条横带；输出里不应出现成片的 `0 0 0` 三连。）

### black_frame=0

连续 60 次 `Present`，每帧读回身体中心像素：`alpha > 0` 在**每一帧**成立（`black_frame=0`），即不存在「整只宠物消失一帧」的黑帧。配合 `partial=8636`（确有半透明像素）可排除「全透明空帧但判定通过」。

## 6. 截图与复拍

仓库内（都 < 300KB）：

| 文件 | 内容 |
| --- | --- |
| `docs/spikes/dcomp-spike-overlay-over-backdrop.png` | 宠物压在浅色 backdrop 上：透明处能看到 backdrop，边缘无黑框；左上角是渐变 alpha 探针圆盘 |
| `docs/spikes/dcomp-spike-overlay-over-desktop.png` | 宠物压在真实桌面上（同一窗口、同一帧） |

spike 自己用 `BitBlt` 抓屏 + WIC 编码 PNG，目录由 `--shots=` 指定（默认 `.scratch/shots`）。重拍：

    build/windows-x64/dsh-pet-dcomp-spike.exe --shots=.scratch/shots

## 7. DPI：原生不做「线性化 + petScale 补偿」，但结果对齐

旧版（legacy `src/desktop/dpi-linearization.js`）在 Windows 上启动前加 `--force-device-scale-factor=1`，把 Chromium 的逐显示器 DIP 换算塌缩成物理像素，再用 `petScale = base × primary/forced`（forced=1，故 = primary）把宠物放大回去；否则宠物在 150% 屏上会小 1/1.5。它是**绕开 Chromium 逐屏 DIP 仿射变换**（窗口骑缝时 `DIPToScreenRect` 在两套坐标系间横跳 → 「分身闪烁」）的补丁。

原生实现不需要这套绕行：进程声明 Per-Monitor V2，窗口位置/尺寸直接用物理像素，`GetDpiForWindow`/`GetDpiForMonitor` 只在「配置像素 → 物理像素」这一步用一次（`PhysicalSizeForConfig(size, dpi) = round(size × dpi/96)`）。可观察结果与旧版一致：**宠物在 150% 屏上的物理尺寸 = 配置 size × 该屏缩放**（462 → 693，见 §5 表格）。

一处刻意的行为选择：`WM_DPICHANGED` 里**不采纳**系统给的 suggested rect。系统那个矩形按 DIP 语义算，采纳会改掉上层刚设定的物理尺寸；这里只更新缓存 DPI 并回调 `OnDpiChanged`，尺寸仍由上层按物理像素决定。

## 8. 踩到的坑与决策

**D2D 不能在合成交换链后台缓冲上建目标位图。** 对 `CreateSwapChainForComposition` 的 `GetBuffer(0..1)` 得到的 `IDXGISurface` 调 `ID2D1DeviceContext::CreateBitmapFromDxgiSurface`，四种组合（`TARGET|CANNOT_DRAW` 或 `TARGET`）×（预乘 alpha 或 `IGNORE`）全部返回 `E_INVALIDARG(0x80070057)`。surface 本身可用（能 `CopyResource`、能当交换链缓冲），只是不能当 D2D target。

决策：呈现路径改成两段 —— CPU 帧 → `uploadTexture` →（D2D `DrawBitmap` 到普通 D3D 纹理 `canvasTexture`）→ `CopyResource(canvas → 后台缓冲)` → `Present`。代价：每帧多一次全幅 GPU blit（1387×1115 ≈ 6.2MB，实测摊进 6.1ms 的最差帧里看不出来）。收益：D2D/DWrite 在宠物层（气泡、文字）里可用，M6 不需要再换渲染栈。若某台机器连普通纹理的 D2D target 都建不出来，`CanvasMode()` 变成 1 并自动退回「帧尺寸 == 缓冲尺寸时直接 CopyResource」。

**素材侧发现（不属于 M3，但影响 M4/M5，已上报 lead）。** 仓库 `assets/webm/` 的 128 段素材实测 `ffprobe -select_streams v:0 -show_entries stream=pix_fmt` 全部是 `yuv420p`，且每段只有 1 条视频流 —— **没有 alpha 通道**；首帧是「白卡片 + 黑边柱」的不透明画面（像素取样：卡片内 `(255,255,255)`、柱外 `(0,0,0)`）。本 spike 因此用「白/黑连通背景洪水填 → alpha=0」从真实首帧抠出宠物轮廓来演示，这个抠图**只用于 spike**，不代表运行时做法。M4 转换 WebP 前必须先解决素材 alpha（找回带 alpha 的母版，或在转换流程里做同样的抠像并验收边缘）。帧构造见 `cpp/src/platform/spike/spike_main.cpp` 的 `BuildCanvasFromFrame`。

## 9. 回退方案（本次未启用）

若 DComp 在某台机器上走不通（交换链或合成器报错），按 EXECPLAN 切 `WS_EX_LAYERED + UpdateLayeredWindow`：CPU 合成 + 每次更新整窗位图，代价是「每帧一次全窗 memcpy + 系统同步拷贝」，高 DPI 大窗口下明显更慢；且 `WS_EX_LAYERED` 与 DWM 硬件合成叠加有已知缺陷（拖拽黑边、大小透明窗互相覆盖丢内容，见 legacy `windows.js` 头部注释）。本次实测没有触发回退；`OverlayWindow::Create` 的失败路径会把 stage + HRESULT 写进 error 串，便于定位。

## 10. 复现命令

    # WSL：走项目 CMake，spike 是独立 target（默认 OFF）
    "/mnt/d/Program Files/CMake/bin/cmake.exe" --preset windows-x64 -DDSH_BUILD_SPIKE=ON
    /mnt/c/Windows/System32/cmd.exe /c "D:/dsh-pet-standalone-cpp/scripts/win-build.bat"
    /mnt/c/Windows/System32/cmd.exe /c "cd /d D:/dsh-pet-standalone-cpp && build/windows-x64/dsh-pet-dcomp-spike.exe --log=.scratch/spike-core.txt"

注意：spike 会移动真实光标（`SendInput` 点击与拖拽），跑的时候别动鼠标、别锁屏。

参数：

    --log=<path>      日志文件（默认 .scratch/spike-core.txt；每次重写）
    --shots=<dir>     截图目录（默认 .scratch/shots）
    --frame=<png>     用作宠物首帧的 PNG（默认 .scratch/frame0.png）
    --hold-ms=<ms>    跑完测量后保持窗口 N 毫秒，便于外部手工点/拖/截图

抽首帧（素材是 VP9 无 alpha，抽到的是不透明帧，spike 再做背景抠像）：

    D:/ffmpeg/bin/ffmpeg.exe -y -v error -i assets/webm/鲸娘-待机眨眼.webm -frames:v 1 .scratch/frame0.png

低层直编（不依赖 CMake，改代码时更快）：

    /mnt/c/Windows/System32/cmd.exe /c "D:/dsh-pet-standalone-cpp/.scratch/build-spike.bat"

## 11. 接口与单测

`cpp/src/platform/include/dsh/platform/overlay_window.h`：

    struct FrameView { const void* bgra; int width; int height; int stride; bool hasAlpha; };
    OverlayWindow::Create(Options, Status*, std::wstring* error)
    Present(FrameView)      // 稳态不分配：尺寸不变时复用纹理/位图；同时刷新命中掩码
    SetBounds(Rect)         // 物理像素定位，不抢焦点、不改 z 序
    SetTopmost(bool)        // SetWindowPos(HWND_TOPMOST/HWND_NOTOPMOST, SWP_NOACTIVATE)
    Destroy()
    HitTest(Point)          // 与 WM_NCHITTEST 同一判定，可单独查询
    RequestCapture()/TakeCapture()   // 自检用：读回刚呈现的那一帧

宠物层若要在自绘气泡/菜单上开可点区域，用 `OverlayWindowEvents::OnHitTest(screen, defaultResult)` 覆盖默认判定（返回 `defaultResult` 就是沿用逐像素 alpha）。`hasAlpha=false` 的帧走 `HitTester::SetOpaque`，整窗命中、不做逐点扫描。

`cpp/src/platform` 只依赖系统库（d3d11/dxgi/dcomp/d2d1/windowscodecs/shcore），**不依赖 anim 模块**：帧只管「像素 + 尺寸 + stride」，解码是 pet/anim 的事。

单测（`cpp/tests/platform`，Catch2，纯逻辑不碰 Win32，测试名保持 ASCII 以避开 CP936 argv 问题）：

    ctest --preset windows-x64 -R platform

覆盖：alpha 阈值边界、stride 填充不被误读、不透明包围盒、整帧不透明路径、屏幕坐标换算（含负原点双屏）、非法输入清空、阈值夹紧、命中盒与 legacy `spriteHitRect` 对齐（浮点参考，每条边四舍五入到整数像素、误差 ≤0.5px）；DPI 缩放（96/120/144/168/192）、配置像素 → 物理像素、屏归属/最近屏、工作区外接矩形与夹取、DPI 变化检测；看门狗常量（1000/5000）、到点边界（4999/5000）、时钟回拨、隐藏/销毁/暂停不钉。
