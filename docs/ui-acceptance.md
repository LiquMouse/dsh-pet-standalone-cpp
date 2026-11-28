# M6 原生控件 UI 验收记录（设置 / 聊天 / 托盘）

交付范围：`cpp/src/ui/`（含 `include/dsh/ui/` 与自己的 `CMakeLists.txt`）、`cpp/tests/ui/`、本文件与
`docs/ui-acceptance-assets/`。分支 `refactor/rewrite-to-cpp`；不涉及 host / platform / pet / system / app 的源码。

- 测试机：Windows 10 22H2 x64（主屏 1920x1080 / 96 dpi）、MSVC 14.44.35207、CMake 4.5.1、中文输入法（微软拼音）。
- 构建通道：`scripts/win-build.bat`（WSL → cmd → vcvars64）；本模块产出的演示入口需要缓存变量 `DSH_BUILD_TOOLS=ON`。
- 截图全部为本机真实窗口（`CopyFromScreen`），不是绘制稿；单张均 < 300 KB。

## 1. 交付面

| 文件 | 作用 |
| --- | --- |
| `include/dsh/ui/backend.h` | `SettingsBackend` / `ChatBackend` / `TrayBackend` 抽象；ui 与宿主唯一的接口面（JSON 字符串进出） |
| `include/dsh/ui/model.h` + `src/model.cpp` | 纯逻辑：设置文档 <-> JSON、字段校验、聊天历史截断、托盘菜单生成 |
| `include/dsh/ui/theme.h` + `src/theme.cpp` | 纯逻辑：DPI / 系统文本大小 / 高对比度 / 深色模式 -> 颜色与度量 |
| `src/settings_window.cpp` | 设置窗：Tab 六个分区（宠物 / 外观与字体 / 手感 / 对话与配图 / AI 模型与密钥 / 存储与关于） |
| `src/chat_window.cpp` | 聊天窗：RichEdit 历史 + 多行输入 + 发送；IME 组合串定位；Ctrl+Enter 发送、Esc 关闭 |
| `src/tray_icon.cpp` | 托盘：`Shell_NotifyIcon` + `TrackPopupMenu`，动作子菜单来自 animations 池并去重 |
| `include/dsh/ui/null_backend.h` + `src/null_backend.cpp` | NullBackend（全静态假数据，无网络无落盘） |
| `include/dsh/ui/demo.h` + `src/demo.cpp` / `src/demo_main.cpp` | `RunUiDemo(HINSTANCE)` 与 `dsh-ui-demo.exe`（`DSH_BUILD_TOOLS=ON` 才构建，默认 OFF） |
| `cpp/tests/ui/` | 4 个测试文件 / 22 个 `TEST_CASE`（Catch2，`catch_discover_tests` 注册） |

## 2. 与宿主的接口契约（backend.h）

ui **不 include** `cpp/src/host/*`。全部数据以 UTF-8 JSON 或简单值进出：

- `GetConfigJson()`：设置视图。接受两种形态——扁平视图（顶层 `pets` + 白名单字段）或 `GET /config` 的条目聚合（取 `main`；无 `main` 时取第一个带 `pets` 的条目）。纯函数 `SettingsEntryNameFromJson()` 负责选条目，单测覆盖。
- `SaveConfigJson(json, force, error)`：`json` 是 `PUT /config` 的请求体；字段集按旧实现白名单：`pets[]` + `physics` + `font` + `whisperImageEnabled` + `chatImageEnabled` + `confineToScreen` + `sleepAfterSec` + `chatMemoryRounds` + `chatImageLimit` + `whisperModel` + `chatModel`。
  用户层配置不可解析（宿主 409）时返回 `false` 且 `*error` 以 `NEED_CONFIRM: <配置绝对路径>` 开头，设置窗弹确认框后带 `force=true` 重试。
- `GetMetaJson()` / `GetModelsJson()`：直通 `GET /config/meta`、`GET /models` 的响应体。
- `SetAutostart(bool, error)`：立即写系统，不随「保存」走；失败时设置窗把勾选拨回去并提示原因。
- `TestProvider(message)`：用当前已保存的「本地服务」设置试生成一句。
- **可选**（有默认实现，适配器不实现也能编译）：`GetAiSettingsJson()` / `SaveAiSettingsJson(json, error)`（服务商 / 模型 / 接口地址 / 密钥；`apiKey` 空串 = 不修改已存密钥，明文只在这一次调用里交给宿主落 DPAPI，ui 不落盘、不回读、不写日志）、`ResetToDefaults(error)`。
- `ChatBackend::GetMemoryJson(petId)`：`GET /chat?pet=` 响应体；`SendChat(petId, text, error)`：只回是否受理；`SetReplySink(cb)`：宿主把 say 叶子里的新回复推给聊天窗（可在任意线程调用，ui 内部 `PostMessage` 回 UI 线程）。
- `TrayBackend::GetTrayStateJson()`：`{ activePet, pets:[{id,name}], animations:{...} }`；托盘「动作」子菜单由 `animations` 去重生成。

## 3. 单测

```
> build\windows-x64\tests\ui\Debug\dsh_ui_tests.exe
Randomness seeded to: 3584571054
===============================================================================
All tests passed (261 assertions in 22 test cases)
```

覆盖点：

- 配置视图两种形态（扁平 / 条目聚合，`main` 优先、无 `main` 取第一个带 pets 的条目）与逐字段映射；
- 保存请求体字段集合（不得回传只读的 `autostart` / `version`）与「序列化 → 再解析」往返；
- 字段校验与中文错误提示：空 `pets`、id 为空/含 `< > : " / \ | ? *`/控制字符/Windows 保留名 `CON`、重复 id、`size<=0`、`physics` 六项范围、`font.size` 4~200、字体 id 白名单（含 `unifont`）、`chatMemoryRounds`/`chatImageLimit` 非负、`sleepAfterSec` 0~86400、模型段「同时为空或同时非空」；
- 宠物 id 生成（`pet-2`、`pet-3`…）与「以第一只宠物为模板」；
- 聊天记忆解析（丢弃非 user/assistant、空正文、非字符串正文）与历史截断（取尾部 N 行、按 UTF-8 码点截断加 `…`、emoji 不被截半）；
- 托盘菜单：animations 各池展平、**按首次出现顺序去重**、空池省略「动作」分支、命令 id 与 `kAnimationBase+index` 的映射；
- 主题：DPI 缩放（96 → 192 边距/行高翻倍）、系统文本大小只改字号与控件高、极端 dpi/字号的钳制、高对比度只用系统色（`useSystemColors=true`、圆角归零）、深色/浅色配色差异、`COLORREF` 字节序。

## 4. 手工验收（在 Windows 桌面上实际点过）

### 4.1 中文输入法（关键项）

操作：启动 `dsh-ui-demo.exe --both` → 聊天窗点进输入框 → 用微软拼音键入 `nihao`（未上屏）→ 截图 → 空格上屏。

观察：

1. 组合串（带下划线的 `n i h a o`）出现在输入框**光标处**，不是屏幕左上角；
2. 候选窗紧贴输入框光标下方展开，鼠标移开/继续输入时跟随光标；
3. 空格上屏得到中文（本次为 `秜奥`），UI 通过 `WM_GETTEXT` 读到的正文与上屏一致；
4. 随后 Ctrl+Enter 发送成功，输入框清空，回复经 `SetReplySink` 追加到历史区。

实现点：`WM_IME_STARTCOMPOSITION` 时用 `EM_GETSEL` + `EM_POSFROMCHAR` 求光标位置，再
`ImmSetCompositionWindow(CFS_POINT)` + `ImmSetCompositionFontW`；输入框用子类化窗口过程拦截按键，
不改变 IME 默认行为。

![IME 组合串与候选窗](ui-acceptance-assets/ime-composition.png)

![中文上屏](ui-acceptance-assets/ime-committed.png)

### 4.2 Tab 键盘导航

操作：点宠物列表 → 连续按 Tab 16 次并每次读取 UI Automation 的焦点元素 → 再按 Shift+Tab。

实测焦点序列（`controlType|类|名称|id`）：

```
start: List|ListBox|宠物列表|101
tab1..3: Button(新增宠物) -> Button(删除宠物) -> Edit(名字)
tab4..8: Spinner(大小) -> ComboBox(显示位置) -> ComboBox(停靠角) -> Spinner(水平边距) -> Spinner(垂直边距)
tab9..12: CheckBox(启用余额功能) -> CheckBox(周期碎碎念) -> CheckBox(工作状态联动) -> CheckBox(宠物固定)
tab13..14: Button(保存) -> Button(关闭)
tab15: Tab(SysTabControl32)
tab16: List(宠物列表)  // 回到起点，闭环
shift+tab: Tab(SysTabControl32)
```

补充：数字输入框的上下箭头控件（`msctls_updown32`）**不作为独立 Tab 停靠点**（它是编辑框的附属控件，
否则一个数字字段要按两次 Tab）；Esc 关闭窗口、Enter 触发默认按钮「保存」均为对话框标准行为，已实测。

### 4.3 高对比度

操作：`SystemParametersInfo(SPI_SETHIGHCONTRAST)` 打开 `High Contrast Black`（系统级），等待 1 秒，截图；
随后恢复原标志位（`dwFlags=126`）并把系统个性化设置恢复为深色。

观察：

1. 窗口背景/文字/编辑框边框/列表选中色**全部来自 `GetSysColor`**，没有任何自定义色调（`Theme.useSystemColors=true`；圆角归零、错误色也用系统文字色）；
2. 视觉样式被关闭（`SetWindowTheme(hwnd, nullptr, nullptr)`），勾选框回到系统经典绘制，仍可 Tab/空格操作；
3. 恢复高对比度后窗口自动回到深色主题，无需重启（`WM_SETTINGCHANGE` 重新计算主题）。

![高对比度（手感页）](ui-acceptance-assets/high-contrast-physics.png)

### 4.4 深色模式

系统为深色模式时，`DwmSetWindowAttribute(DWMWA_USE_IMMERSIVE_DARK_MODE)` 生效（深色标题栏），内容配色来自
`theme.cpp` 的深色盘；`WM_SETTINGCHANGE` / `WM_THEMECHANGED` 会重算主题、重建字体并重排。
（测试过程中切换系统深浅色，窗口均实时跟随。）

### 4.5 托盘

`Shell_NotifyIcon(NIM_ADD)` + `NOTIFYICON_VERSION_4` + `TrackPopupMenu(TPM_RETURNCMD)`。菜单：设置… / 对话… /
动作 ▸ / 重载配置 / 退出；「动作」子菜单来自该宠物所属条目的 `animations`（`idle/turn/drag/clicks`、
`moves.actions[].name`、`categories[].actions[]`、`events.*` 展平后**去重**）。本次演示池去重后 13 项：

```
鲸娘-待机眨眼 / 鲸娘-东张西望 / 鲸娘-被拎起来 / 鲸娘-被挠痒痒 / 鲸娘-戳右边 / 鲸娘-游来游去 /
鲸娘-戴耳机听歌 / 鲸娘-开心喷水 / 鲸娘-看着微笑冒爱心 / 鲸娘-思考中 / 鲸娘-敲代码 /
鲸娘-抱书搬运 / 鲸娘-看着举大拇指
```

![托盘菜单与动作子菜单](ui-acceptance-assets/tray-actions.png)

### 4.6 保存与字段校验

- `size=0` 时按 Enter（默认按钮）：状态栏显示「大小必须是大于 0 的数字（像素）」，不写盘、不重建窗口；
- `size=4620`：显示「大小超过 4000 像素，无法显示」；
- 改回 `462` 后保存成功：演示后端在内存里重建配置并回读，设置窗刷新（状态栏「已保存，桌面宠物已按新配置重建」）。
- 「AI 模型与密钥」页签的「测试生成」调用 `TestProvider`，演示后端返回「演示后端：未联网，跳过真实生成」。

![校验错误提示](ui-acceptance-assets/validation-error.png)

## 5. 截图清单

| 截图 | 内容 |
| --- | --- |
| [settings-pets.png](ui-acceptance-assets/settings-pets.png) | 设置窗 · 宠物列表与四个开关（深色模式） |
| [settings-appearance.png](ui-acceptance-assets/settings-appearance.png) | 设置窗 · 外观与字体（字号预览随字号实时变化） |
| [settings-ai.png](ui-acceptance-assets/settings-ai.png) | 设置窗 · AI 模型与密钥（密钥留空 = 不修改） |
| [settings-storage.png](ui-acceptance-assets/settings-storage.png) | 设置窗 · 存储与关于（配置/素材路径、打开目录、恢复默认、开机自启） |
| [chat-history-reply.png](ui-acceptance-assets/chat-history-reply.png) | 聊天窗 · memory 历史窗口 + 发送后回推的回复 |
| [ime-composition.png](ui-acceptance-assets/ime-composition.png) | 中文输入法组合串与候选窗定位 |
| [ime-committed.png](ui-acceptance-assets/ime-committed.png) | 中文上屏 |
| [tray-actions.png](ui-acceptance-assets/tray-actions.png) | 托盘菜单 + 动作子菜单（去重后的动画名） |
| [high-contrast-physics.png](ui-acceptance-assets/high-contrast-physics.png) | 高对比度下的手感页（系统色） |
| [validation-error.png](ui-acceptance-assets/validation-error.png) | 字段校验错误提示（状态栏，红色） |

## 6. 已知限制 / 交给后续里程碑

1. **深色模式下的勾选框底色**：v6 视觉样式给 `BS_AUTOCHECKBOX` 画系统浅色底，在深色窗口上是一条浅色块。
   已把它收缩成「文字块」而不是整行白带；高对比度不受影响（走系统经典绘制）。彻底自绘会丢掉 CheckBox 的 UIA 角色，
   故本里程碑不这么做。
2. **接口适配器不在本模块**：`SettingsBackend` / `ChatBackend` / `TrayBackend` 的真实实现由 app 层接 host。
   `NEED_CONFIRM:` 字符串约定、`SaveAiSettingsJson` 的可选实现都需要适配器配合；`TestProvider` 使用当前已保存设置。
3. **同步调用**：设置窗/聊天窗在 UI 线程同步调用后端；适配器若走网络（保存、生成），应自行异步化，
   聊天回复通过 `SetReplySink` 回推，避免卡住消息循环。
4. **回复推送是单槽位**：`ChatBackend::SetReplySink` 每个实例一个 sink；多宠物聊天窗需要适配器自行按 petId 分发。
5. **演示 exe 默认不构建**：`DSH_BUILD_TOOLS=ON` 才产出 `dsh-ui-demo.exe`；产品构建不会多出这个 exe。
   主程序要接 `--ui-demo` 时调用 `dsh::ui::RunUiDemo(HINSTANCE, UiDemoOptions)`。
6. 截图里出现的 DSH 桌面指示、`dsh-pet-ng.exe - 系统错误`（测试机上另一个进程缺 DLL 的系统弹窗）与 ui 无关。

## 7. 复现命令

```
# 构建 ui 模块 + 单测（+ 演示 exe）
/mnt/c/Windows/System32/cmd.exe /c "D:/dsh-pet-standalone-cpp/scripts/win-build.bat"
# 若缓存里 DSH_BUILD_TOOLS=OFF，先打开：
cmake -S cpp -B build/windows-x64 -DDSH_BUILD_TOOLS=ON
cmake --build build/windows-x64 --config Debug --target dsh_ui dsh_ui_tests dsh-ui-demo

# 单测
build\windows-x64\tests\ui\Debug\dsh_ui_tests.exe

# 手工验收（无 host，NullBackend）
build\windows-x64\dsh-ui-demo.exe --both          # 设置窗 + 聊天窗
build\windows-x64\dsh-ui-demo.exe --chat          # 只开聊天窗
build\windows-x64\dsh-ui-demo.exe --tray-menu     # 启动后自动在鼠标处弹出托盘菜单（截图用）
```
