# M5 宠物行为与物理移植（旧 TS → C++）

本文件记录 `cpp/src/pet/behavior/` 与旧版纯逻辑的逐项对照：每条旧用例要么有对应 C++ 用例，
要么写明不适用原因。所有旧用例名保持原文（中文），C++ 用例名一律 ASCII（`catch_discover_tests`
在 CP936 argv 下会把中文测试名变成乱码，ctest 会报 “No test cases matched”）。

## 1. 文件对照

| 旧文件（只读参考） | C++ 文件 | 说明 |
| --- | --- | --- |
| `src/shared/displays.ts`（105 行） | `include/dsh/pet/behavior/displays.hpp` + `src/displays.cpp` | 工作区并集几何：外接矩形、命中、最近屏、夹取、平移 |
| `src/shared/geometry`（内联在 `types.ts`） | `include/dsh/pet/behavior/geometry.hpp` | `Point` / `Vec2` / `Rect` / `BodyBox` + 半开区间判定 |
| `src/shared/constants.ts` | `include/dsh/pet/behavior/constants.hpp` | 640×360 画布、`HIT_BOX`、462 基准宽、默认睡眠 30s |
| `src/shared/physics.ts`（501 行） | `include/dsh/pet/behavior/physics.hpp` + `src/physics.cpp` | 弹簧、初速估算、重力/反弹/摩擦积分、逐屏边界、碰撞、Q 弹挤压 |
| `src/shared/motion.ts` | `include/dsh/pet/behavior/motion.hpp` + `src/motion.cpp` | `planMove` / `anchorPixel` + 漫游位置公式 |
| `src/shared/drive-loops.ts` | 同上 + `include/dsh/pet/behavior/drive.hpp` + `src/drive.cpp` | 拖拽弹簧、漫游帧、抛掷驱动（固定步长）、`DriveKind` 状态机 |
| `src/shared/drive.ts` | `include/dsh/pet/behavior/drive.hpp` | `canStartDrive` / `driveOwnsPosition` 转移表 |
| `src/desktop/sprite.js` + `src/desktop/events.js`（睡眠分支） | `include/dsh/pet/behavior/sleep.hpp` + `src/sleep.cpp` | 超时睡觉 / 被吵醒状态机 |
| 桌面 host 的 petCollision broker（IPC 版） | `include/dsh/pet/behavior/collision.hpp` + `src/collision.cpp` | 进程内直调的多宠碰撞站场 |

命名与最小改动原则：所有函数按旧实现逐字转写（同样的夹取顺序、`<` 与 `>=` 的分界、同样的中间量），
只把 JS 的 `number` 换成 `double`、对象换成结构体、`null` 换成 `std::optional`。

## 2. 移植的物理参数语义（逐条）

| 参数 / 边界 | 旧值（`physics.ts`、`constants.ts`、`config.jsonc`） | C++ 常量 | 语义要点 |
| --- | --- | --- | --- |
| 拖拽弹簧刚度 | `SPRING_K = 200` | `kSpringK` | 与 `SPRING_C` 同乘 `throwPower`：系统形态不变，收敛速度 ×p |
| 拖拽弹簧阻尼 | `SPRING_C = 30` | `kSpringC` | ζ = c/(2√k) ≈ 1.06，过阻尼，不过冲 |
| 拖拽 dt 上限 | `1/30` s（drive-loops `startDragLoop`） | `kMaxDragStepDt` | 卡顿后第一帧的巨 dt 不让弹簧一步过冲 |
| 轨迹保留窗口 | `TRAIL_KEEP_MS = 200` | `kTrailKeepMs` | `trim_trail` 只留最近这段 |
| 初速估算窗口 | `RELEASE_WINDOW_MS = 150` | `kReleaseWindowMs` | 松手前 150ms 的采样参与估算 |
| 松手前停顿 | `RELEASE_STALE_MS = 150` | `kReleaseStaleMs` | 超过它 = 温柔放下（即使之前甩过） |
| 最短窗口 | `MIN_SPAN_MS = 20` | `kMinSpanMs` | 窗口太短视为不可估算 |
| 分段最小 dt | `SEG_MIN_DT_MS = 8` | `kSegMinDtMs` | 高回报率鼠标的抖动不被放大成虚假峰值（短段向前合并） |
| 死区速度 | `DEAD_ZONE_SPEED = 500` px/s | `kDeadZoneSpeed` | **在乘 throwPower 之后**比较（相对力度） |
| 软上限 | `MAX_THROW_SPEED = 3600` px/s | `kMaxThrowSpeed` | `cap·(1-e^(-s/cap))`：单调、渐近、任意力度仍可区分 |
| 峰值权重 | `PEAK_WEIGHT = 0.5` | `kPeakWeight` | 初速大小 = 端点均值·(1−w) + 窗口峰值·w |
| 加速度参考 | `ACCEL_REF = 8000`, `ACCEL_GAIN_MAX = 0.6` | `kAccelRef` / `kAccelGainMax` | 末段仍在加速的甩动最多放大 60% |
| 重力 | `GRAVITY = 1400` px/s²（`0` 合法 = 无重力） | `kGravity` | `vy += g·dt` 每步先加 |
| 恢复系数 | `RESTITUTION = 0.78`，合法区间 0~1 | `kRestitution` | 墙/地共用；`1` = 完全弹性、`0` = 撞上即停 |
| 地面摩擦 | `GROUND_FRICTION = 2.5` /s（`0` = 冰面） | `kGroundFriction` | 贴地每步 `vx *= max(0, 1 − f·dt)` |
| 顶部反弹 | `ceilingBounce = true` | `ceiling_bounce` | `false` = 顶部无边界（不夹不弹，重力拉回） |
| 总力度 | `throwPower = 1`（必须 > 0） | `throw_power` | 弹簧 K/C、软上限、死区判定一体线性缩放 |
| 多宠碰撞 | `petCollision = false` | `pet_collision` | 开关由调用方判断（关掉时根本不调 broker） |
| 竖直静止阈值 | `REST_VY = 40` | `kRestVy` | 落地 `|vy| < 40` 直接停竖直（不抖动） |
| 水平静止阈值 | `REST_VX = 15` | `kRestVx` | 贴地 `|vx| < 15` 且 `|vy| < 1` 判落定 |
| 单步 dt 上限 | `MAX_STEP_DT = 0.05` s | `kMaxStepDt` | 巨帧不穿越整个屏幕 |
| 碰撞恢复系数 | `PET_BOUNCE_E = 0.995` | `kPetBounceE` | 质量 ∝ `size²`，法向按一维动量公式重分配，切向各自保留 |
| 落地 Q 弹 | `SQ_*`：轻落 0.8 → 重砸 0.55，时长 220ms | `kSq*` | `landing_squash` 映射冲击速度，`squash_scale` 走 easeOutBack |
| 命中框 | `HIT_BOX = {200,50,440,335}`（640×360） | `kHitBox` | `body_pixel_box` 换算到视口像素做碰撞几何 |
| 移动距离缩放 | `PET_REF_WIDTH = 462` | `kPetRefWidth` | `minDist/maxDist × size/462`；`margin`/`leadSec`/`tailSec` 不缩放 |
| 默认睡眠 | `DEFAULT_IDLE_SLEEP_SEC = 30` / `IDLE_SLEEP_MS` | `kDefaultIdleSleepSec` / `kIdleSleepMs` | `sleepAfterSec<=0` 不自动睡；非有限值退回 30s |

## 3. 旧用例 → C++ 用例对照（displays.test.ts，28 条全量）

旧文件：`src/shared/displays.test.ts`（413 行 / 28 个 `test`）。C++ 用例全部在
`cpp/tests/behavior/displays_test.cpp`，夹具布局与旧文件完全一致（右倒 T 型双屏：
主屏 `0,0 2560×1392`、副屏 `2560,-532 1235×2147`，缝隙 0，外接矩形 23.7% 是空洞）。

| # | 旧用例（原文） | C++ 用例 | 断言要点 |
| --- | --- | --- | --- |
| 1 | 外接矩形与实测一致，且含 23.7% 空洞 | `behavior/displays/union_hull_and_hole_ratio` | hull = `0,-532,3795,2147`；`|holeRatio−0.237| < 0.001` |
| 2 | 主屏上方/下方的空洞不属于任何显示器 | `behavior/displays/holes_not_covered` | `(1000,-100)`/`(1000,1500)` 无屏；`(3000,-100)`→副屏；`(1000,700)`→主屏 |
| 3 | 缝隙为 0：主屏右缘的下一像素就是副屏 | `behavior/displays/seam_next_pixel` | `indexAtPoint(2559)=0`、`(2560)=1` |
| 4 | 空洞里的点被拉回最近的屏 | `behavior/displays/clamp_hole_to_nearest_screen` | `nearestIndex=0`；夹取结果逐位 `{1000,0}`；并集内点原样返回 |
| 5 | translateRects 把屏幕坐标搬到视口相对坐标 | `behavior/displays/translate_rects_to_viewport` | 平移后两矩形逐位等于 `{0,532,2560,1392}` / `{2560,0,1235,2147}` |
| 6 | 单块屏时与 throwStep 逐位一致 | `behavior/throw/single_screen_matches_throw_step` | 600 步 × 6 个量（x/y/vx/vy/bounced/atRest）逐位相等 |
| 7 | 主屏内向上甩：撞主屏天花板反弹，不飞进上方空洞 | `behavior/throw/ceiling_bounce_in_main_screen` | 240 步 `screen` 恒 0；`minY ≥ 0` |
| 8 | 主屏内向右甩：跨过屏缝进副屏，不被挡住 | `behavior/throw/cross_screen_seam_allowed` | 能到 `screen=1`；落定后身体完整可见 |
| 9 | 骑缝时不在两屏 AABB 的重叠盲区里逐帧对跳 | `behavior/throw/seam_blind_zone_no_jitter` | 盲区存在（`hi>lo`）；40 步不反弹、`vx` 不变、穿过盲区 |
| 10 | 副屏「超出主屏的上半段」向左甩：撞空洞的墙弹回 | `behavior/throw/void_wall_on_side_upper_half` | 每步身体可见；`minX ≥ bounds[1].minX` |
| 11 | 任意方向乱甩 200 次，落点恒可见 | `behavior/throw/random_200_landings_visible` | 旧 LCG（`1103515245/12345 & 0x7fffffff`，逐位复刻 JS 语义）200 次全部可见 |
| 12 | ceilingBounce=false 时顶部仍可飞出，但只在有屏的一侧 | `behavior/throw/ceiling_bounce_disabled_still_visible` | 落点回到可见区 |
| 13 | 向下甩能穿过任务栏条带落到下屏 | `behavior/throw/taskbar_strip_passes_downward` | 到达 `screen=1`；落定在下屏工作区底 |
| 14 | 向上甩能穿过任务栏条带飞进上屏 | `behavior/throw/taskbar_strip_passes_upward` | 到达 `screen=0` |
| 15 | 同一布局但不传 panels（退化）：任务栏条带仍是墙 | `behavior/throw/no_panels_taskbar_is_wall` | 400 步未到 `screen=1`；停在上屏工作区底上方 |
| 16 | 单屏 + 底部任务栏：不造成无限下坠 | `behavior/throw/single_screen_taskbar_no_infinite_fall` | `screen=0`；`y ≤ 工作区底 − 宠物高 + 1` |
| 17 | T 形布局（有 panels 但仍与工作区同形）：空洞仍是墙 | `behavior/throw/t_shape_panels_equal_areas_hole_is_wall` | `minX ≥ bounds[1].minX` |
| 18 | 角落按外接矩形算会掉进空洞，按主屏算则落在主屏内 | `behavior/motion/anchor_hull_corner_falls_in_hole` | 旧角落 `{24,24}` 落在空洞；传主屏后身体可见 |
| 19 | 四个角落传主屏后都落在主屏内 | `behavior/motion/anchor_four_corners_visible_on_main` | 四角落全部 `bodyVisible` |
| 20 | 漫游落点落在空洞里时返回 null | `behavior/motion/plan_move_into_hole_is_null` | 向左 600 越出副屏 → `nullopt`；向右可达 |
| 21 | 同高度跨屏漫游允许（骑缝走过去） | `behavior/motion/plan_move_same_height_cross_screen` | `targetRatio×3795 ≈ 2800`（±1） |
| 22 | 不传 areas 时退化为旧的单矩形判定 | `behavior/motion/plan_move_without_areas_legacy_bounds` | 向右可达；`cx=100` 向左 → `nullopt` |
| 23 | 未锁定：缝外有屏 ⇒ 原样放行 | `behavior/throw/confine_unlocked_passes_seam` | 越过屏缝且速度方向不变（两侧各测） |
| 24 | 锁定主屏：被主屏右缘弹回，屏幕归属不变 | `behavior/throw/confine_locked_main_bounces` | `x==bounds[0].maxX`、`vx<0`、`screen=0`、`bounced` |
| 25 | 锁定副屏：副屏左缘同样当墙 | `behavior/throw/confine_locked_side_bounces` | `x==bounds[1].minX`、`vx>0`、`screen=1` |
| 26 | 锁定索引越界（拔显示器）→ 退回不锁定 | `behavior/throw/confine_locked_index_out_of_range` | `x>maxX`、`vx>0` |
| 27 | 单块屏：锁定与不锁定逐位一致 | `behavior/throw/confine_single_screen_identical` | 600 步逐位相等（到 atRest 即止） |
| 28 | 锁定主屏：全力向右甩全程不越过屏缝且落点可见 | `behavior/throw/confine_full_throw_stays_on_screen` | `x ≤ maxX`、`screen=0`、落点可见 |

## 4. 旧用例 → C++ 用例对照（drive-loops.test.ts / drive.test.ts / sleep-timeout.test.ts）

| 旧用例（原文） | C++ 用例 | 断言要点 / 不适用原因 |
| --- | --- | --- |
| 每帧回调，cancel 之后立刻停（已排队的那帧也不执行） | `behavior/drive/throw_driver_cancel_freezes` | 覆盖「cancel 后立刻定格」；「已排队的 rAF 帧不执行」属宿主排帧，C++ 版不再持有 rAF → 该半边不适用 |
| 帧回调返回 false 即收工（不必外部 cancel） | `behavior/drive/move_lead_tail_and_linear_middle` + `behavior/drive/throw_driver_lands_and_rests_once` | 用 `MoveFrame::going` / `ThrowDriver::at_rest` + `running()` 表达「收工」 |
| cancel 幂等（重复调用不抛、不再排帧） | — | 不适用：没有 rAF id 需要摘除，`ThrowDriver::cancel()` 只置位一个 bool（幂等由实现天然满足） |
| extendHost 派生宿主必须保住取值器 | — | 不适用：JS 原型链细节，C++ 用结构体/引用传参，不存在快照陷阱 |
| 拖拽：朝指针收敛且不过冲 | `behavior/drive/drag_spring_converges_no_overshoot` | 2 秒内收敛到 ±1；全程不超目标 0.5px |
| 拖拽：目标消失 → onDone 一次并自行收工 | — | 不适用：C++ 版宿主每帧传入 target，「目标消失」由宿主结束循环（不回调生命周期） |
| 拖拽：dt 被夹到 1/30 秒 | `behavior/drive/drag_spring_dt_clamp_no_blast` | 三帧各 1 秒仍不过冲 |
| 漫游：起步段原地不动，中段线性推进，收尾段停在终点 | `behavior/drive/move_lead_tail_and_linear_middle` | t=0.5→x=0；t=5→x=250；t=9.5→x=500 且 `going=false` |
| 漫游：播完即收工，落点比例交给宿主 | `behavior/drive/move_finishes_and_settles` | t=10 → x=500、`going=false` |
| 漫游：动画时长 NaN 时按 10.09 秒兜底 | `behavior/drive/move_nan_duration_fallback` | t=5.045 → 400<x<600；t=11 收工 |
| 抛掷：从空中落到底边并停下（onRest 只一次） | `behavior/drive/throw_driver_lands_and_rests_once` | `at_rest` 帧恰好 1 次；停在地面 `600−56.25` |
| 抛掷：落地 Q 弹只在空中→地面那帧触发 | `behavior/drive/throw_driver_land_event_once_per_landing` | 相邻两次 `landed` 相隔 >1 帧；下压幅度落在 (0.5, 0.85] |
| 抛掷：飞行状态上报被节流（30ms） | — | 不适用：旧版跨窗口靠 IPC 上报再广播；C++ 版同进程共享 `CollisionBroker`，无需上报（节流本身没有对应物） |
| 抛掷：横向撞墙反弹（不会飞出屏幕） | `behavior/drive/throw_driver_horizontal_bounce` | 每帧 x 都在工作区内 |
| 抛掷：撞到别的宠物 → 把动量转发给目标窗（一帧只处理一次） | `behavior/collision/broker_applies_momentum_to_target` + `behavior/collision/broker_only_one_hit_per_frame` | 被撞方速度被写回、回调触发一次；同帧第二个重叠目标不处理 |
| 抛掷：cancel() 之后立刻定格（空中被抓走） | `behavior/drive/throw_driver_cancel_freezes` | 位置不变、不再产生 `landed`/`at_rest` |
| 漫游绝不能抢占用户操作（`none→move` 可，`drag/throw→move` 不可） | `behavior/drive/state_machine_transitions` | 转移表逐项断言 |
| 抓取/抛掷从任何状态都允许（含空中抓取） | `behavior/drive/state_machine_transitions` | 4×2 组合全部允许 |
| 收回静止从任何状态都允许 | `behavior/drive/state_machine_transitions` | 4 个来源全部允许 `→none` |
| current === next 一律合法（重启同一驱动） | `behavior/drive/state_machine_transitions` | 4 个自反转移全部允许 |
| 表外的值不会被误判为合法 | — | 不适用：`DriveKind` 是 `enum class`，「表外值」在类型系统层面不存在；`can_start_drive` 的 `switch` 仍有兜底 `return false` |
| DRIVE_KINDS 与转移表的键一一对应 | — | 不适用：枚举 + `switch` 由编译器强制穷尽（MSVC `/W4` 会报未处理分支） |
| driveOwnsPosition：只有静止态不算占用位置 | `behavior/drive/drive_owns_position` | 4 种驱动源逐一断言 |
| 源码守卫：`this.drive` 只在 3 处被写 / 三个启动函数都经 setDrive / 三处 `S.driveOwnsPosition` … | — | 不适用：旧版是 sprite.js 的源码正则守卫。C++ 侧没有 `this.drive`；驱动源由宿主持有 `ThrowDriver`/`DragSpring` 对象，同一时刻只有一个运行 |
| 内置默认 30 秒，并吹进每只宠物实例 | `behavior/sleep/default_30s_and_scaled_ms`（前半） | 覆盖 `sleepAfterSec → ms` 的换算与 0/负数/NaN 边界；「吹进每只宠物」属配置合并（host 的 `flattenConfigPets`），不在 behavior 范围 |
| 桌面精灵读取 sleepAfterSec，0 时禁用睡眠定时器 | `behavior/sleep/zero_disables_timer` | `arm()` 只发 `CancelTimer`、`tick` 永不进睡 |
| 图形化设置界面提供超时睡觉输入并提交它 | — | 不适用：设置页属 `cpp/src/ui`（原生控件），不在 behavior 范围 |
| 视频双缓冲 3 条（无 opacity 过渡 / is-live+is-front / 首帧+双 rAF 后 promote） | — | 不适用：CSS + `<video>` + rVFC 的 DOM 源码守卫，属动画渲染侧（M4b）。behavior 只保留与睡眠相关的那半边状态机 → `behavior/sleep/*` |

## 5. physics.ts 的新增用例（旧版没有独立测试文件）

旧版 `physics.ts` 只被 `displays.test.ts` 与 `drive-loops.test.ts` 间接覆盖，本模块补齐边界语义：

| C++ 用例 | 断言要点 |
| --- | --- |
| `behavior/physics/throw_bounds_matches_legacy` | `throw_bounds(W,H,size,sideAllow)` 与 `throw_bounds_in(area,…)` 在单屏/副屏（负原点）下逐位一致 |
| `behavior/physics/gravity_zero_flies_straight` | `gravity=0` 合法：1 秒后位移 = v×1、速度不变、不反弹不落定 |
| `behavior/physics/gravity_drops_to_ground_and_stops` | 0.5s 后 `vy = g×0.5`；最终贴地、`vy=0` |
| `behavior/physics/ground_friction_decays_vx` | 贴地每步 `vx ×= (1−f·dt)`；`f=0` 时水平速度不衰减 |
| `behavior/physics/restitution_bounces_off_walls` | 左右墙速度反向 ×e；`e=1` 速度大小不变；`e=0` 撞上即停 |
| `behavior/physics/ceiling_bounce_toggle` | `true` 夹回顶边并反弹；`false` 不夹不弹（y 保持越界） |
| `behavior/physics/rest_thresholds` | 贴地 `|vx|<15` 判落定；`|vy|<40` 落地即停；重砸按 e 反弹 |
| `behavior/physics/max_step_dt_clamped` | `dt=1s` 与 `dt=0.05s` 结果一致；负 dt 夹到 0 |
| `behavior/physics/trim_trail_window` | 200ms 保留窗口；窗口整体后移时老样本照样丢 |
| `behavior/physics/release_velocity_empty_and_stale` | 空轨迹 / 停顿 >150ms → `nullopt` |
| `behavior/physics/release_velocity_short_span` | 采样不足 2 个 / 窗口 <20ms → `nullopt` |
| `behavior/physics/release_velocity_dead_zone` | 400px/s → `nullopt`；600px/s → 有值且方向为正 |
| `behavior/physics/release_velocity_soft_cap_3600` | `s<=0→0`；`cap*(1-e^-1)` 精确值；1e5 严格小于 cap 且单调；1e9 正好等于 cap（exp 下溢仍不越界） |
| `behavior/physics/release_velocity_throw_power` | `p=2` 时速率恰好 ×2、方向不变 |
| `behavior/physics/release_velocity_peak_weight_and_accel_gain` | 端点平均相同但末段加速的甩动更快 |
| `behavior/physics/screen_of_box_nearest_fallback` | 身体中心所属屏；空洞取最近屏；空列表返回 −1 且不落定 |
| `behavior/physics/landing_squash_mapping` | 轻落 0.8、重砸 0.55、中间线性、取绝对值 |
| `behavior/physics/squash_scale_curve` | 起点 1、`u=0.45` 压到 squash、终点 1、过冲 ≤1.12 |
| `behavior/physics/params_sanitize` | 只防病态输入（e 夹到 [0,1]、负摩擦/负重力归零、`throwPower<=0` 退回 1），合法小力度保留 |
| `behavior/physics/body_pixel_box_hit_area` | `size=640` 时命中框正好是 `HIT_BOX`；`bottomPad` 整体下移；共边不算相交 |

其余 C++ 用例（`behavior/collision/*`、`behavior/sleep/*`、`behavior/drive/*` 的补充项、
`behavior/parity/*`）在对应小节已列或属新增边界，见第 7 节的用例清单。

## 6. 有意差异（不是遗漏，是移植时定的口径）

1. **抛掷积分改成固定子步**：旧版 `startThrowLoop` 用「本帧真实 dt」（夹到 50ms）积分，帧率抖动会改变轨迹。
   C++ 的 `ThrowDriver` 用累加器 + 固定子步（默认 1/120s，单帧最多 64 子步），同一串输入与总时长得到同一轨迹，
   与排帧节奏无关（`behavior/drive/throw_driver_fixed_step_deterministic` 钉住）。单个子步仍调用 `throw_step_region`，
   与旧版**逐位一致**（第 3 节 28 条里的第 6/27 条就是逐位相等断言），所以纯逻辑的手感没有漂移。
2. **`cancel()` 不再产生 `at_rest`**：旧版靠 `onRest` 回调计数区分「落地收工」与「空中被抓走」；
   C++ 版 `advance()` 在已收工时返回原状态且 `at_rest=false`，宿主改看 `running()`，避免抓走时误播落地 Q 弹。
3. **没有 rAF 与 IPC**：帧调度、时钟、动画时长全部由宿主注入（旧版做成可注入外壳正是为了单测）；
   多宠碰撞不再经主进程中转，`CollisionBroker` 直接读写同进程的 `PetBody`。
4. **睡眠/吵醒状态机化**：旧版逻辑散在 `sprite.js`（`armSleepTimer`/`enterSleep`/`handleEnded`）与
   `events.js`（`onWork` 的睡眠分支），只能靠源码正则守卫；C++ 版收成一个 `SleepController`，
   操作变成「喂 now → 取 Action」（`CancelTimer`/`ArmTimer`/`Sleep`/`Wake`/`PlayWork`），动画名由宿主注入的选段函数给出。
5. **`throwPower` 的死区判定**：保持旧版「软钳速**之后**再乘 throwPower，然后再比死区」的顺序（注释里写明这是相对力度语义）。

## 7. 数值金标（与旧实现逐值比对）

期望值由**旧版真实实现**生成，不是手写估算。生成方式（WSL，node 26 直接跑 legacy TS；
legacy 的 extensionless import 由 `.scratch/ts-resolve.mjs` 补 `.ts`）：

```
cd /mnt/d/dsh-pet-standalone-cpp/.scratch
node --import ./ts-loader.mjs ./oracle-parity.mjs    # 打印 settle/初速/碰撞 的 JSON
```

`cpp/tests/behavior/parity_test.cpp` 把结果写成断言（相对误差 1e-9，只吸收 `hypot` 末位差）：

| 金标项 | 旧实现输出（节选） | C++ 用例 |
| --- | --- | --- |
| 主屏右上方甩、跨屏后落回主屏 | `x=373.7001920284831 y=1132.125 vx=-38.598145831222745 steps=497 screen=0` | `behavior/parity/settle_golden_values` |
| 原地垂直上抛 | `y=1132.125 steps=654` | 同上 |
| 副屏上半段无重力向左甩（4000 步未落定） | `x=2924.558407617329 vx=62.57377962508156` | 同上 |
| 穿过任务栏条带落到下屏 | `y=2572.125 steps=785 screen=1` | 同上 |
| 锁定主屏全力右甩 | `x=1507.761200677474 steps=529` | 同上 |
| `ceilingBounce=false` 顶部飞出后落回副屏 | `x=2415.625 y=1355.125 steps=1290 screen=1` | 同上 |
| 单屏 1920×1080 | `x=666.9547978255939 y=820.125 steps=530` | 同上 |
| 骑缝盲区 40 帧 | `x=2622.375 vx=600` | `behavior/parity/seam_blind_zone_golden` |
| 匀速斜向甩初速 | `vx=vy=1762.21511236793` | `behavior/parity/release_velocity_golden` |
| 末段加速甩初速 | `vx=2991.552064538162` | 同上 |
| 慢速斜向拖初速（死区之上） | `vx=vy=370.15643809926826` | 同上 |
| 等质量正撞 | `fvx=0.25 hvx=99.75` | `behavior/parity/collision_golden` |
| 462 撞 924（质量 1:4） | `fvx=-59.6 hvx=39.9`（动量逐位守恒） | 同上 |
| 外接矩形空洞占比 | `0.23721551596645252` | `behavior/parity/geometry_golden` |

## 8. 验收记录（真实输出）

构建与测试通道（WSL 调 Windows 工具链）：

```
/mnt/c/Windows/System32/cmd.exe /c "D:/dsh-pet-standalone-cpp/scripts/win-build.bat"
/mnt/c/Windows/System32/cmd.exe /c "D:/dsh-pet-standalone-cpp/scripts/win-test.bat"
```

本模块自身的用例（`ctest -R ^behavior/`）：

```
100% tests passed out of 94
Total Test time (real) =   5.02 sec
```

直接跑测试可执行文件（等价证据，8123 条断言）：

```
All tests passed (8123 assertions in 94 test cases)
```

用例构成：`behavior/displays/*` 5、`behavior/throw/*` 18、`behavior/motion/*` 5、`behavior/physics/*` 20、
`behavior/drive/*` 18、`behavior/collision/*` 9、`behavior/sleep/*` 14、`behavior/parity/*` 5，合计 94 条
（其中 28 条是 `displays.test.ts` 的逐条移植：throw 18 = 空洞 7 + 任务栏面板 5 + 锁屏 6）。

## 9. 未验证 / 留给集成

- **窗口与多屏实测**：所有几何都是纯函数，真实 `workArea`（含混合 DPI、竖屏旋转、任务栏位置）由
  `M3` 的窗口层喂进来。本模块未在真实双屏上验证落点观感（只验证了旧版实测布局的数值）。
- **帧率与性能**：`ThrowDriver` 每帧最多 64 个子步，单步是常数级计算；未做耗时基准（M6 性能验收再做）。
- **WebP 播放与睡眠/吵醒的实际观感**：behavior 只输出「播哪个动画名」的动作，真正的解码与切帧在 M4b。
- **`throwPower` 的配置校验**：本模块只做防御性 `sanitized()`；越界值的告警/拒绝属 host 的配置校验。
- **多宠碰撞的对称性**：旧版只处理「飞行方撞被撞方」；同时两只互撞时按各自飞行帧顺序处理（与旧版一致，未扩展）。

