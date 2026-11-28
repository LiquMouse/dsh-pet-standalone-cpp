# M5b/M6b 宠物层合成：气泡、菜单、tooltip

目标（EXECPLAN M5/M6）：把 animator 解出的 640×360 宠物帧缩放进窗口内的宠物矩形，再叠加
气泡、悬浮提示与浮动菜单，输出**与窗口等大的预乘 BGRA 画布**交给 `platform::OverlayWindow::Present`。

- 代码：`cpp/src/pet/overlay/`（`dsh_overlay` 静态库）
- 单测：`cpp/tests/overlay/`（54 个用例，ASCII 名）
- 验收工装：`cpp/src/pet/overlay/demo/overlay_demo.cpp`（`-DDSH_BUILD_OVERLAY_DEMO=ON`，默认不构建）
- 截图：`docs/spikes/overlay-compose.png`（924×744，101,568 字节，取自真实 OverlayWindow 的 DComp 后台缓冲）

## 1. 合成流程

```text
animator                        本模块 (FrameComposer)                       platform
 640×360 BGRA(预乘)  ──►  ① 清空画布（memset）
                         ② NEAREST 贴到 petRect + bottomPad
                         ③ 覆盖层（气泡/菜单/提示）按内容哈希缓存；
                            变了才用 D2D/DWrite 重画到 WIC 位图，
                            然后按脏矩形做预乘 over 合成
                         ④ outW/outH = canvas 尺寸      ──►  OverlayWindow::Present(FrameView)
```

分层与理由：

1. **宠物帧每帧重贴、零分配**（`compose_geometry.cpp:BlitPetNearest`）：动画本来每帧都在变，
   逐像素 NEAREST 拷进输出缓冲是最便宜的一步（924×744 画布约 0.5–1ms，CPU 单线程）。
2. **覆盖层单独一层**（WIC 位图 + `ID2D1RenderTarget`，软件渲染，与 D3D 交换链解耦）：
   文本排版/度量是重活，按内容哈希缓存后只有「气泡文字/菜单项/高亮/字号/DPI/画布尺寸」变化时才重画；
   稳态（气泡不变、动画播放中）每帧只做 ①+②+③的脏矩形合成。实测演示场景 `overlay_redraws=1`
   （一次合成两帧 Present，覆盖层只画了 1 次）。
3. **预乘 alpha 全链路**：D2D 目标是 `B8G8R8A8_UNORM + PREMULTIPLIED`，合成用
   `dst = src + dst×(1−srcA)`，避免半透明白底/阴影在 DComp 上出现发光边。
4. 画布复用：`std::vector` 输出缓冲尺寸不变时只 `memset`，不重新分配（单测 `composer_keeps_output_buffer…`
   断言两次 Compose 拿到同一块 `data()`）。

## 2. 缩放策略（像素画必须 NEAREST）

- **统一 NEAREST**（`BlitPetNearest` 的整数映射：`sx = (x−dest.x)×srcW/dest.w`），
  与旧版观感的差别只在「video 元素缩放」vs「点采样」，像素画放大必须是点采样，否则块边糊成渐变。
- 目标尺寸是源尺寸整数倍时（例如 640×360 → 1280×720），每个源像素正好变成 k×k 的实心方块；
  `PetPlacement.integerScale` 记录这种情况，单测 `nearest_blit_keeps_pixel_art_blocks_at_integer_scale`
  逐像素断言 2×2 → 8×8 的四个色块。
- 默认配置（size=462）是**缩小**（640→462，0.72×）：NEAREST 会丢掉部分源像素，
  这是有意选择（与「像素画不糊」同一取舍的一半）；旧版 Chromium 对 `<video>` 默认是双线性，
  观感更软。要不要在非整倍缩小时换双线性属于视觉决策，见 §8 的待定项。
- 源帧若声明 `premultiplied=false`（WebP/WIC 解出的直通 alpha），贴图时逐像素乘 alpha 再写；
  单测 `nearest_blit_premultiplies_straight_alpha_source` 断言 (255,128,64,128) → (128,64,32,128)。

## 3. 气泡度量（逐条对齐 legacy `src/shared/fonts.ts` + `index.html` 的 CSS）

基准 = 气泡正文最终字号 `f`（`ResolveFontPixels`，物理像素）：

| 项 | 系数 | 旧版出处 |
| --- | --- | --- |
| 正文字号 | `0.0455×462 × (font.size/21) × (followPet ? 宠物宽/462 : dpiScale)` | `resolveFontPx` |
| 行高 | `1.6 f` | `.pet-bubble{line-height:1.6}` |
| 内边距 | `0.4835 f / 0.6593 f`（上下/左右） | `.pet-bubble{padding:…}` |
| 圆角 | `0.7692 f` | `.pet-bubble{border-radius:…}` |
| 次要行 | `0.7692 f` 字号、行高 `1.6×次要字号` | `.pet-bub-sub` |
| 最小内容宽 | `5.7143 f`（有配图时取消） | `min-width` / `.has-img{min-width:0}` |
| 最大内容宽 | `min(10.989 f, 0.5×宠物宽)` | `max-width:min(calc(var(--f)*10.989),100%)` |
| 尾巴 | 高 `0.3736 f`、宽 `2×高`，挂在面板下方 | `.pet-bubble::after` |
| 气泡底边锚 | `宠物盒顶边 + 0.108×宠物宽` | `bottom:calc(100% - size*0.108)` |
| 配图 | 宽 `7.4725 f`（不超过内容宽）、高 ≤ 宽（比例上限 1）、下边距 `0.3736 f` | `MEME_BUBBLE_CSS` |
| 配色 | 底 `rgba(255,255,255,.92)`、正文 `#2b2b2b`、次要行 `rgba(43,43,43,.6)` | 同上 |

`0.0455 × 10.989 ≈ 0.5`，所以「最大宽度 = 半个宠物宽」与旧版的 `10.989 f` 是同一条口径（单测
`bubble_metrics_follow_legacy_css_coefficients` 同时断言两者）。

**窗口上边距**：`BubbleTopMarginPx(font, 宠物宽, dpiScale)` 直接对应 legacy `bubbleTopMarginPx`
= `ceil(bubbleMaxHeightPx − 0.108×宠物宽)`；默认配置（462px / 21px）算得 **195px**（与旧版注释一致），
`BubbleMaxHeightPx` 算得 **≈244.7px**。app 侧只需 `ComputeStageMetrics(size, BubbleTopMarginPx(...))`，
不要在 app 里重复实现（本模块已导出，lead 已确认接这一份）。

行数预算：正文最多两行；**有次要行时正文只占一行**（合计两行，与 `bubbleMaxHeightPx` 的两行预算一致），
放不下的尾巴补 `…`（U+2026）。断行规则对齐 CSS `white-space:normal + overflow-wrap:break-word`：
拉丁词整体断行、整词超宽按码点硬断、CJK 逐字可断、行首空格丢弃、行尾不留空格。

## 4. 菜单与悬浮提示度量

菜单（旧版 `MENU_CSS` 全是 DIP，这里统一 × dpiScale）：字号 13、行高 1.5、面板内边距 4、
行内边距 5×12、行高 `ceil(2×5 + 19.5)=30`、面板宽 `[150, 240]`、面板圆角 8、行圆角 6、
边框 1px `rgba(0,0,0,.12)`、底色 `rgba(255,255,255,.98)`、高亮 `rgba(43,99,255,.14)`、
阴影 `0 8 28 rgba(0,0,0,.2)`。摆位：弹出点右下 → 右缘放不下翻左 → 下缘放不下翻上 → 夹进
「窗口 ∩ 屏幕」矩形（`clampRect`，边距 4px），行数放不下一屏时按 `scrollRows` 翻页并报 `hiddenRows`。

悬浮提示（旧版 `tooltip.ts`）：字号 `tip`（默认 12.01）、行高 1.4、内边距 `0.010/0.021×宠物宽`、
圆角 `0.016×宠物宽`、最大宽 `0.8×宠物宽`、光标间隙 `0.022×宠物宽`、底 `rgba(255,255,255,.96)`、
文字 `#1f1f1f`、1px 边框 `rgba(0,0,0,.12)`；单行 + 省略号；摆位逐条移植 `tooltipPlacement`
（右下优先 → 翻左 → 翻上 → 夹回 bounds），`bounds` = 「窗口 ∩ 光标所在屏」由调用方传入。

## 5. 预乘 alpha、阴影与圆角（DComp 上的发光边来源）

- 所有半透明色都交给 D2D 写进**预乘**目标，`BlendOverlay` 只做预乘 over，不会再乘一次 alpha。
- 阴影：D2D 基础渲染目标没有模糊滤镜（`CLSID_D2D1Shadow` 需要 `ID2D1DeviceContext` + D3D 设备），
  这里用「由外到内 6 圈逐渐收窄的半透明圆角矩形」近似 CSS 的 `box-shadow` 柔边；实测气泡包围盒内
  有 **19,976** 个 `0<alpha<255` 的像素（min=1 / max=255），说明边缘与阴影确实按预乘半透明写回，
  不是硬边也不是发光边。
- 圆角：面板/尾巴/菜单都走 `FillRoundedRectangle` / `FillGeometry`，角落像素 alpha=3（见 §6），
  即抗锯齿的半透明边。

## 6. 验收证据（真实运行，未手改数据）

### 6.1 演示场景

真实 `OverlayWindow`（924×744 @ (200,120)，`0x08200088(NOREDIRECTIONBITMAP|TOOLWINDOW|NOACTIVATE|TOPMOST)`），
宠物帧取自 `assets/webp/鲸娘-待机眨眼.webp` 第 0 帧（libwebp demux，`MODE_BGRA`，640×360，带 alpha）；
气泡 = 「正在跑测试」+ 次要行「像素鲸娘 · working」+ 配图 `memes/可爱.png`；菜单 6 项（第 2 行高亮）；
右下角是悬浮提示「像素鲸娘」。截图 `overlay-compose.png` 是 `OverlayWindow::RequestCapture/TakeCapture`
从 DComp 后台缓冲读回的像素（不是手工截图、不是合成预览）：

![overlay-compose](overlay-compose.png)

### 6.2 像素抽检（`dsh-pet-overlay-demo` 标准输出，原样摘录）

```text
frame_load=ok (webp demux frame 0 (libwebp, MODE_BGRA)) size=640x360
overlay_window=924x744 at (200,120) exstyle=0x08200088(NOREDIRECTIONBITMAP|TOOLWINDOW|NOACTIVATE|TOPMOST) dpi=96 canvas_mode=0
compose=ok canvas=924x744 bytes=2749824 font_family=SSRuanTangTi bundled_font=yes
capture=ok size=924x744
probe bubble_rect=(370,36,185,245)
probe bubble_fill_alpha=236 (expect ~235 = rgba(255,255,255,.92))
probe bubble_edge_alpha=3 (圆角抗锯齿处，1..254 表示预乘半透明边)
probe bubble_straight_edge_alpha=236 (直边内侧)
probe subtext_alpha=247 (次要行仍落在白底上)
probe bubble_partial_pixels=19976 min=1 max=255
probe text_darkest_rgb=(5,5,5) text_contrast=17.10:1
probe pet_center_alpha=255 (宠物帧不透明)
probe canvas_corner_alpha=0 (窗口角落必须逐像素透明)
probe menu_fill_alpha=250 (expect ~250 = rgba(255,255,255,.98))
hit_test transparent_corner=-1 pet=1 bubble=1 (HTTRANSPARENT=-1, HTCLIENT=1)
menu_hit_row1=2 (期望 actionId=2)
overlay_redraws=1
result=OK
```

读法：

- **气泡填充 alpha 236** ≈ 0.92×255（预乘白底正确，没有二次乘 alpha）；
- **圆角边 alpha 3 / 直边 236**：只有抗锯齿的角上出现半透明，直边是实心，说明圆角没有漏白；
- **19,976 个部分透明像素**：阴影与圆角过渡区在预乘路径上（旧版若直接非预乘写回，这里会出现
  比值 > 1 的发光边，DComp 合成到桌面时表现为一圈白边）；
- **文字对比度 17.10:1**：正文最暗像素 `#050505` 与白底（0.92 白合成后 #EBEBEB）的 WCAG 比值，
  远高于 4.5:1 的可读下限（旧版 CSS 文字色 `#2b2b2b`，DWrite 灰度抗锯齿压暗了像素，属正常）；
- **pet_center_alpha=255 / canvas_corner_alpha=0**：宠物不透明、窗口角落逐像素透明（点击穿透的前提）；
- **命中测试**：透明角落 `HTTRANSPARENT(-1)`、宠物与气泡实心区 `HTCLIENT(1)`；菜单命中第 2 行
  返回 `actionId=2`（菜单项的 actionId 由外部传入，本模块只做几何与命中）。

### 6.3 字体（实测，不静默回落）

`assets/fonts/上首软糖体.ttf` 用 `IDWriteFactory5::CreateFontSetBuilder → AddFontFile →
CreateFontCollectionFromFontSet` 加载成功，字体文件内部族名是 **SSRuanTangTi**（不是 CSS 别名
`ShangshouSoftCandy`），`bundled_font=yes`。加载失败时回落 `Microsoft YaHei` 并把原因记进
`fontNote`（`candy` 预设找不到内嵌字体、或系统没有配置里选的预设族时同样回落）。

## 7. 复跑 / 复拍命令

```bash
# 1) 配置 + 构建（Demo 默认关闭，验收时打开）
/mnt/c/Windows/System32/cmd.exe /c "D:/dsh-pet-standalone-cpp/.scratch/overlay-build.bat --configure ON dsh-pet-overlay-demo"
#    （等价的通用命令：cmake --preset windows-x64 -DDSH_BUILD_OVERLAY_DEMO=ON + 构建目标 dsh-pet-overlay-demo）

# 2) 单测（54 个用例；也在 win-test.bat 的 ctest 列表里）
/mnt/c/Windows/System32/cmd.exe /c "D:\dsh-pet-standalone-cpp\build\windows-x64\tests\overlay\Debug\dsh_overlay_tests.exe"

# 3) 拍图 + 像素抽检（会在桌面上真实显示 7 秒，再读回后台缓冲写 PNG）
/mnt/c/Windows/System32/cmd.exe /c "cd /d D:\dsh-pet-standalone-cpp && build\windows-x64\dsh-pet-overlay-demo.exe --assets D:/dsh-pet-standalone-cpp/assets --shot D:/dsh-pet-standalone-cpp/docs/spikes/overlay-compose.png --log D:/dsh-pet-standalone-cpp/.scratch/overlay-demo.log --alive-ms 7000"

# 4) 全量测试（本机实测 238 个用例全绿）
/mnt/c/Windows/System32/cmd.exe /c "D:/dsh-pet-standalone-cpp/scripts/win-test.bat"
```

说明：宠物帧路径不写在命令行里（cmd.exe 控制台代码页会把 CJK 参数弄坏），demo 自己用
`FindFirstFileW` 在 `assets/webp/` 里优先挑 `鲸娘-待机眨眼.webp`，否则取第一个 `.webp`；
解码走 libwebp 动图 demux（`MODE_BGRA`，带 alpha），不走 ffmpeg 的 WebM 默认解码。

## 8. 已知偏差与待定项（不藏）

1. **配图圆角未做**：旧版 `.pet-bub-img{border-radius:0.5714f}`，这里用 `DrawBitmap` 直接贴矩形。
   要圆角得给 D2D 基础渲染目标加几何遮罩层（`CreateLayer + PushLayer`），留作后续微调。
2. **阴影是 6 圈近似**，不是真高斯模糊；视觉上贴 CSS `box-shadow`，像素证据见 §6.2。
3. **非整倍缩小的观感**：默认 462 宽（0.72×）用 NEAREST 会比旧版 Chromium 的双线性更「脆」。
   按任务要求「像素画必须 NEAREST」保持现状；若产品侧要回软，只改 `BlitPetNearest` 一处即可
   （建议另开 spike 对比 0.72× 的两种插值，别在这里悄悄改）。
4. **菜单不做滚动条/级联子菜单**：菜单项由外部传入（本模块不读配置、不拼动作树），
   一屏放不下时按 `scrollRows` 翻页。级联子菜单若需要，由 app 侧多层 `ComposeInput` 组合。
5. **`bottomPad` 只影响宠物图，不影响气泡锚点**：与 legacy DOM 一致（`transform: translateY` 不改
   包含块），单测 `bottom_pad_shifts_frame_not_bubble_anchor` 固定这条语义。

## 9. 单测清单（54 个用例，ASCII 名）

| 文件 | 覆盖 |
| --- | --- |
| `overlay_metrics_test.cpp` | 字号换算（21.021 / 12.012）、followPet 关时的 DPI 缩放、非法配置不产出 0/NaN、`bubbleMaxHeightPx≈244.7`、`bubbleTopMarginPx=195`、`max-width = min(10.989f, 0.5×宠物宽)`、菜单/提示度量与 DPI、字体预设映射 |
| `text_layout_test.cpp` | 拉丁词断行、两行截断+省略号、整词超宽硬断、CJK 逐字断行、行首行尾空格、空文本、单行省略、宽度估算 |
| `bubble_layout_test.cpp` | 空文本不画、尾巴几何、水平居中 + `0.108×宠物宽` 锚点、0.5×最大宽、次要行压正文为一行、配图在文本上方/比例 ≤1、`petRect` 出画布时夹取不崩、`bottomPad` 不影响锚点 |
| `menu_layout_test.cpp` | 空列表关闭、最小宽/行高、行矩形堆叠、命中返回 actionId、禁用行可命中但不可点、贴边翻转夹取、`clampRect` 截断+`scrollRows` 翻页、标签省略、高亮行 |
| `tooltip_layout_test.cpp` | 空文本不画、右下摆位、贴边翻转、`screen clip` 夹取、超长单行省略、极小画布不溢出 |
| `compose_geometry_test.cpp` | `bottomPad` 偏移、整数倍判定、部分出画布裁剪、NEAREST 整数倍色块、非预乘源预乘化、脏矩形 over 合成（含透明跳过）、矩形交集 |
| `frame_composer_test.cpp` | 真 D2D/WIC 软件目标：画布尺寸/像素、气泡填充像素、菜单命中、覆盖层缓存（同内容不重画 / `forceRedraw` 重画 / 文本变化重画）、输出缓冲复用、`petRect` 出画布不崩（D2D 不可用时 SKIP，不伪装通过） |

## 10. 与旧版的一处刻意差异

旧版把气泡/菜单/tooltip 都放在 DOM 里，命中靠 `pointer-events`；原生版把它们画进画布后，
可点区域必须由 `OverlayWindowEvents::OnHitTest` 接管（平台的逐像素判定只认宠物 alpha）。
本模块提供 `FrameComposer::HitTestMenu(画布坐标) → actionId` 与 `Menu()`/`Bubble()` 布局，
app 侧在 `OnHitTest` 里对菜单/气泡矩形返回 `HTCLIENT` 即可；透明区域继续 `HTTRANSPARENT`
（截图里的 `hit_test transparent_corner=-1` 就是这条）。
