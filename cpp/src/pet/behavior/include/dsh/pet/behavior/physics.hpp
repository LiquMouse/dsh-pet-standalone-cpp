// 拖拽抛掷物理（弹簧跟手 + 甩抛 + 重力反弹 + 多宠互撞）：纯计算，无 DOM / rAF / Win32。
//
// 坐标语义：全部是「宠物包围盒左上角」的像素坐标（桌面 = 工作区 px）。
// 参数来自配置顶层 physics 段（宿主合并成品后传入），本文件的常量只是**默认值来源**
// （= assets/config.jsonc 的 physics 段），运行时一律以调用方传入的 PhysicsParams 为准。
//
// 逐字移植自 src/shared/physics.ts：同名函数的语义、常数与边界判断（< 与 >=、夹取顺序、
// 软钳速、死区判定相对力度）全部保持原样，便于与旧实现的数值逐位比对（见 docs/behavior-port.md）。
#pragma once

#include <optional>
#include <vector>

#include "dsh/pet/behavior/geometry.hpp"

namespace dsh::pet::behavior {

// ===================== 拖拽弹簧 =====================

/** 拖拽弹簧刚度：越大跟手越紧 */
inline constexpr double kSpringK = 200.0;
/** 拖拽弹簧阻尼：zeta = c/(2*sqrt(k)) ≈ 1.06，过阻尼，不 overshoot */
inline constexpr double kSpringC = 30.0;

// ===================== 松手初速估算 =====================

/** 拖拽轨迹保留窗口（ms）：只留最近这一段做初速估算 */
inline constexpr double kTrailKeepMs = 200.0;
/** 初速估算窗口（ms） */
inline constexpr double kReleaseWindowMs = 150.0;
/** 松手前停顿超过它 = 温柔放下（不带残余速度），即使之前甩过 */
inline constexpr double kReleaseStaleMs = 150.0;
/** 窗口太短视为不可估算（ms） */
inline constexpr double kMinSpanMs = 20.0;
/** 分段速度的最小 dt（ms）：高回报率鼠标事件可低至 1ms，过小 dt 会把抖动放大成虚假峰值 */
inline constexpr double kSegMinDtMs = 8.0;
/** 低于此速度 = 不抛（原地放下），px/s */
inline constexpr double kDeadZoneSpeed = 500.0;
/** 甩出速度软上限（px/s）：cap*(1-e^(-s/cap))，任意力度下仍单调可区分，渐近不超过 cap */
inline constexpr double kMaxThrowSpeed = 3600.0;
/** 初速大小 = 端点均值*(1-w) + 窗口峰值*w */
inline constexpr double kPeakWeight = 0.5;
/** 参考加速度（px/s^2）：末段加速达到它即吃满增益 */
inline constexpr double kAccelRef = 8000.0;
/** 加速度增益上限：仍在加速的甩动最多放大 60% */
inline constexpr double kAccelGainMax = 0.6;

// ===================== 抛掷物理默认值 =====================

/** 抛掷重力（px/s^2） */
inline constexpr double kGravity = 1400.0;
/** 碰边恢复系数：每次反弹保留约 78% 速度 */
inline constexpr double kRestitution = 0.78;
/** 地面水平摩擦（/s） */
inline constexpr double kGroundFriction = 2.5;
/** 总力度默认量（throwPower=1 即现状） */
inline constexpr double kDefaultThrowPower = 1.0;
/** 落地时 |vy| 小于它直接停竖直 */
inline constexpr double kRestVy = 40.0;
/** 地面上 |vx| 小于它认为已静止 */
inline constexpr double kRestVx = 15.0;
/** 单步最大 dt（s）：防后台标签页/卡顿后恢复的巨帧跳变 */
inline constexpr double kMaxStepDt = 0.05;

/** 配置 physics 段（旧版 types.ts 的 PhysicsParams，字段名换成 C++ 风格） */
struct PhysicsParams {
    /** 重力加速度（px/s^2）：0 = 无重力（合法，永不下落/均匀直线飞行） */
    double gravity = kGravity;
    /** 碰壁反弹恢复系数 0~1（1 = 完全弹性，0 = 撞上即停；墙/地共用） */
    double restitution = kRestitution;
    /** 地面水平摩擦（/s）：0 = 无摩擦 */
    double ground_friction = kGroundFriction;
    /** 顶部是否反弹：false = 顶部无边界，抛掷可飞出屏幕顶部（重力仍会拉回） */
    bool ceiling_bounce = true;
    /** 总力度（弹簧跟手 K/C、甩抛初速与软上限整体 x p；必须 > 0） */
    double throw_power = kDefaultThrowPower;
    /** 多宠物互相碰撞开关 */
    bool pet_collision = false;

    /** 防御性规范化：配置校验归 host（越界值在那边报错/告警），这里只保证除零与负摩擦
     *  不会让积分器进入病态状态。合法值原样返回。 */
    PhysicsParams sanitized() const;
};

/** 默认抛掷物理参数（与 assets/config.jsonc 的 physics 段一致） */
inline constexpr PhysicsParams kDefaultPhysics{};

// ===================== Q 弹挤压（squash & stretch） =====================

/** 下压幅度：高度压到 55% */
inline constexpr double kSqSquash = 0.55;
/** 挤压时长（ms） */
inline constexpr double kSqDurationMs = 220.0;
/** 落地冲击速度基准：低于此 = 轻落（按下限幅度） */
inline constexpr double kSqSoftSpeed = 300.0;
/** 落地冲击速度上限：达到/超过此 = 重砸（吃满最大下压） */
inline constexpr double kSqHardSpeed = 1500.0;
/** 落地最大下压幅度（与点击一致）；轻落下限 0.8 */
inline constexpr double kSqMaxSquash = 0.55;

/** 落地冲击速度 -> 下压幅度 scaleY 值（速度越大压得越狠） */
double landing_squash(double impact_speed);

/** Q 弹挤压曲线：u∈[0,1] 进度 -> scaleY 值（下压段 ease-in，回弹段 easeOutBack 过冲） */
double squash_scale(double u, double squash = kSqSquash);

// ===================== 抛掷边界与空间 =====================

/** 抛掷边界：包围盒左上角的允许活动范围 */
struct ThrowBounds {
    double min_x = 0.0;
    double min_y = 0.0;
    double max_x = 0.0;
    double max_y = 0.0;
};

/** 抛体当前状态（包围盒左上角 px + 速度 px/s） */
struct ThrowState {
    double x = 0.0;
    double y = 0.0;
    double vx = 0.0;
    double vy = 0.0;
};

/** 由 W/H/size 计算抛掷碰撞边界：身体（盒内缩 sideAllow）贴屏幕边缘才反弹 */
ThrowBounds throw_bounds(double view_w, double view_h, double size, double side_allow);

/** 同 throw_bounds，但基于任意一块工作区矩形（原点不必是 0） */
ThrowBounds throw_bounds_in(const Rect& area, double size, double side_allow);

/** 抛掷空间：**每块屏一套 AABB**，而不是整个桌面一个大 AABB。 */
struct ThrowSpace {
    /** 逐屏的包围盒左上角允许范围（与 areas 同序） */
    std::vector<ThrowBounds> bounds;
    /** 逐屏工作区（反弹/归属判定；任务栏挖掉的条带不在此列） */
    std::vector<Rect> areas;
    /** 逐屏**完整面板**（含任务栏区，与 areas 同序）：越界侧「有没有邻屏」的探测用面板而非
     *  工作区——任务栏在屏与屏接缝处时，工作区之间会有一段条带不属于任何 workArea，把它当墙
     *  会让宠物永远穿不过上下叠放的屏。缺省 = areas（退化为旧行为） */
    std::vector<Rect> panels;
    /** 宠物包围盒宽 */
    double size = 0.0;
    /** 身体相对包围盒左右各内缩的量 */
    double side_allow = 0.0;
};

/** 由工作区列表构造抛掷空间（单块屏时等价于 throw_bounds） */
ThrowSpace make_throw_space(const std::vector<Rect>& areas, const std::vector<Rect>& panels, double size,
                            double side_allow);

/** 同上但不传面板：panels 取 areas（老主进程/单屏退化为原行为） */
ThrowSpace make_throw_space(const std::vector<Rect>& areas, double size, double side_allow);

/** 宠物当前该归属哪块屏：身体中心所在屏，落在空洞里时取最近的一块 */
int screen_of_box(const ThrowSpace& space, double x, double y);

// ===================== 拖拽轨迹与初速 =====================

/** 一次轨迹采样（t = 毫秒时间戳；x/y = 指针绝对坐标 px） */
struct DragSample {
    double t = 0.0;
    double x = 0.0;
    double y = 0.0;
};

/** 剔除超过保留窗口的旧采样（调用前采样按时间追加即可） */
std::vector<DragSample> trim_trail(const std::vector<DragSample>& trail, double now);

/** 过阻尼弹簧单轴速度步进：调用方随后 x += v*dt。power 让 K/C 同乘（系统形态不变）。 */
double spring_step(double v, double x, double target, double dt, double power = kDefaultThrowPower);

/** 甩出速度软钳：cap*(1-e^(-s/cap))，s<=0 返回 0 */
double soft_clamp_speed(double speed);

/** 由拖拽轨迹估算松手初速 (vx, vy)，px/s。
 *  返回 nullopt = 温柔放下（轨迹为空 / 停留过久 / 窗口太短 / 峰值低于死区），调用方不抛。 */
std::optional<Vec2> estimate_release_velocity(const std::vector<DragSample>& trail, double now,
                                              const PhysicsParams& physics = kDefaultPhysics);

// ===================== 积分步进 =====================

/** 抛体单步积分 + 边界反弹的结果 */
struct StepResult {
    double x = 0.0;
    double y = 0.0;
    double vx = 0.0;
    double vy = 0.0;
    /** 本步是否碰边/落地 */
    bool bounced = false;
    /** 贴地且低速（或碰边后整体低速），调用方应停止循环 */
    bool at_rest = false;
};

/** 抛体单步积分 + 边界反弹（单一 AABB；单屏 / 旧行为） */
StepResult throw_step(const ThrowState& s, double dt_raw, const ThrowBounds& b,
                      const PhysicsParams& physics = kDefaultPhysics);

/** 多屏抛掷步进的结果（多一个 screen 归属） */
struct RegionStepResult {
    double x = 0.0;
    double y = 0.0;
    double vx = 0.0;
    double vy = 0.0;
    /** 身体中心所属屏下标（-1 = 没有任何屏） */
    int screen = -1;
    bool bounced = false;
    bool at_rest = false;
};

/** 多屏抛掷步进：与 throw_step 同一套物理，区别是边界取自「身体中心所在屏」，
 *  且越界后多问一句「越出去的那一侧到底有没有屏」（空洞是墙，屏缝不是）。
 *  lock_screen >= 0 = 锁定在该屏（confineToScreen：屏缝与空洞一样当墙）。 */
RegionStepResult throw_step_region(const ThrowState& s, double dt_raw, const ThrowSpace& space,
                                   const PhysicsParams& physics = kDefaultPhysics, int lock_screen = -1);

// ===================== 多宠互撞 =====================

/** 多宠物碰撞恢复系数：能量损失约 0.5%（接近完全弹性） */
inline constexpr double kPetBounceE = 0.995;

/** 一只参与碰撞的宠物：包围盒左上角 + 速度 + 宽（质量 ∝ size^2） */
struct PetCollider {
    double x = 0.0;
    double y = 0.0;
    double vx = 0.0;
    double vy = 0.0;
    double size = 0.0;
};

/** 碰撞后的两方速度（fly = 飞行方，hit = 被撞方） */
struct CollideResult {
    double fvx = 0.0;
    double fvy = 0.0;
    double hvx = 0.0;
    double hvy = 0.0;
};

/** 身体包围盒（HIT_BOX 命中框比例换算到视口像素）：碰撞相交检测的几何 */
BodyBox body_pixel_box(double x, double y, double size, double bottom_pad);

/** 两只宠物碰撞（动量守恒 + 恢复系数 kPetBounceE）。
 *  返回 nullopt = 中心重合无法定法向 / 正在分离（vrel <= 0，避免重复弹跳抖动）。 */
std::optional<CollideResult> collide_pet(const PetCollider& fly, const PetCollider& hit);

}  // namespace dsh::pet::behavior
