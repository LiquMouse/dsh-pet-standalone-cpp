// 位置驱动源（漫游 / 拖拽 / 抛掷）与拖拽弹簧、固定步长抛掷积分器。
//
// 移植来源：
//   - src/shared/drive.ts            位置驱动源的状态机（同一时刻只有一个在写坐标）
//   - src/shared/drive-loops.ts      startDragLoop / startThrowLoop 的逐帧语义
//   - src/shared/physics.ts          springStep / throwStepRegion
//
// 旧版把帧调度（rAF）与时钟做成可注入的外壳；C++ 版直接暴露「喂 dt / 喂动画时刻 -> 取出新状态」
// 的纯函数式接口，由宿主（渲染层）负责排帧。这样既没有窗口依赖，也能逐帧重放做单测。
#pragma once

#include "dsh/pet/behavior/geometry.hpp"
#include "dsh/pet/behavior/motion.hpp"
#include "dsh/pet/behavior/physics.hpp"

namespace dsh::pet::behavior {

// ===================== 位置驱动源状态机 =====================

/** 谁在写宠物的位置（同一时刻只有一个） */
enum class DriveKind { None, Move, Drag, Throw };

/** 从 current 切到 next 是否合法（current == next 恒合法 = 重启同一驱动） */
bool can_start_drive(DriveKind current, DriveKind next);

/** 该驱动源是否「正在写位置」（不是静止态） */
bool drive_owns_position(DriveKind kind);

// ===================== 拖拽弹簧 =====================

/** 拖拽弹簧单帧最大 dt（s）：卡顿/挂起后第一帧的巨 dt 会让弹簧一步过冲 */
inline constexpr double kMaxDragStepDt = 1.0 / 30.0;

/** 过阻尼弹簧跟随：朝向指针追赶而不是硬贴（抹平高频指针抖动，保留方向感）。
 *  速度状态跨帧累积由本类持有（旧版由宿主持有）。 */
class DragSpring {
public:
    struct Frame {
        double x = 0.0;
        double y = 0.0;
        double vx = 0.0;
        double vy = 0.0;
    };

    DragSpring() = default;
    DragSpring(double x, double y);

    /** 推进一步：dt 被夹到 kMaxDragStepDt；power = 配置的 throwPower（K/C 同乘） */
    Frame step(double target_x, double target_y, double frame_dt, double power = kDefaultThrowPower);

    /** 抓取开始 / 温柔放下时归零速度并设定位置 */
    void reset(double x, double y);

    double x() const {
        return x_;
    }
    double y() const {
        return y_;
    }
    Vec2 velocity() const {
        return Vec2{vx_, vy_};
    }

private:
    double x_ = 0.0;
    double y_ = 0.0;
    double vx_ = 0.0;
    double vy_ = 0.0;
};

// ===================== 抛掷飞行（固定步长） =====================

/** 抛掷飞行的确定性固定步长积分器。
 *
 *  旧版 startThrowLoop 直接用「本帧真实 dt」（夹到 kMaxStepDt）积分，帧率抖动会改变轨迹。
 *  这里改成定长子步（默认 1/120 s）：同一串输入与总时长得到同一轨迹，与排帧节奏无关；
 *  单步物理仍是 throw_step_region（与旧版逐位一致，见 tests/behavior/displays_*）。 */
class ThrowDriver {
public:
    /** 一帧的输出（宿主据此写位置、播 Q 弹、上报飞行状态） */
    struct Frame {
        double x = 0.0;
        double y = 0.0;
        double vx = 0.0;
        double vy = 0.0;
        /** 身体中心所属屏（-1 = 没有任何屏） */
        int screen = -1;
        /** 本帧是否有任何子步碰边/落地 */
        bool bounced = false;
        /** 本帧是否发生「空中 -> 地面」转换（Q 弹只在这帧触发一次） */
        bool landed = false;
        /** 已落定：调用方停止循环并把位置交给静止态 */
        bool at_rest = false;
        /** 落地那一子步积分前的竖直速度（正 = 下落）：Q 弹力度按它算 */
        double impact_speed = 0.0;
        /** 本帧实际跑了几个固定子步（0 = 还不够一步） */
        int substeps = 0;
    };

    explicit ThrowDriver(double fixed_step_dt = 1.0 / 120.0);

    /** 开始飞行：confine_to_screen = 配置根字段（松手那一刻定下所在屏，飞行途中不重取） */
    void start(const ThrowState& start, const ThrowSpace& space, const PhysicsParams& physics,
               bool confine_to_screen);

    /** 显示器变化（relayout）时更新空间；锁定屏索引越界会自动退回不锁定 */
    void set_space(const ThrowSpace& space);

    /** 推进一步（frame_dt 秒，内部夹到 kMaxStepDt 后按固定子步积分） */
    Frame advance(double frame_dt);

    /** 空中被抓走：立即定格（不再产生任何帧） */
    void cancel();

    bool running() const {
        return running_;
    }
    int lock_screen() const {
        return lock_screen_;
    }
    const ThrowState& state() const {
        return state_;
    }

private:
    double fixed_step_dt_;
    ThrowState state_{};
    ThrowSpace space_{};
    PhysicsParams physics_{};
    double accumulator_ = 0.0;
    int lock_screen_ = -1;
    bool running_ = false;
    bool prev_grounded_ = false;
};

}  // namespace dsh::pet::behavior
