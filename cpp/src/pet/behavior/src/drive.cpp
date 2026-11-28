// 位置驱动源状态机 + 拖拽弹簧 + 固定步长抛掷积分器实现。
#include "dsh/pet/behavior/drive.hpp"

#include <algorithm>
#include <cmath>

namespace dsh::pet::behavior {
namespace {

/** 一帧最多跑多少个固定子步（防御：异常大的 dt 不会让单帧卡死） */
constexpr int kMaxSubstepsPerFrame = 64;

/** 每个目标驱动源允许从哪些状态切过来（与旧版 ALLOWED_FROM 逐条一致） */
bool allowed_from(DriveKind current, DriveKind next) {
    switch (next) {
        case DriveKind::None:
            return true;  // 收回静止从任何状态都允许
        case DriveKind::Move:
            // 漫游是背景行为，绝不能抢占用户正在进行的抓取/抛掷；允许 move -> move 只是「重启」
            return current == DriveKind::None || current == DriveKind::Move;
        case DriveKind::Drag:
            return true;  // 用户的手永远优先
        case DriveKind::Throw:
            return true;  // 同上（含空中再抛一次）
    }
    return false;
}

/** 该屏的「地面」是否就是当前位置（用于 Q 弹的空中->地面判定） */
bool grounded_on(const ThrowSpace& space, int screen, double y) {
    if (screen < 0 || static_cast<std::size_t>(screen) >= space.bounds.size())
        return false;
    return y >= space.bounds[static_cast<std::size_t>(screen)].max_y - 1.0;
}

}  // namespace

bool can_start_drive(DriveKind current, DriveKind next) {
    if (current == next)
        return true;  // 语义是「重启同一驱动」
    return allowed_from(current, next);
}

bool drive_owns_position(DriveKind kind) {
    return kind != DriveKind::None;
}

DragSpring::DragSpring(double x, double y) : x_(x), y_(y) {}

DragSpring::Frame DragSpring::step(double target_x, double target_y, double frame_dt, double power) {
    const double dt = std::min(std::max(frame_dt, 0.0), kMaxDragStepDt);
    vx_ = spring_step(vx_, x_, target_x, dt, power);
    vy_ = spring_step(vy_, y_, target_y, dt, power);
    x_ += vx_ * dt;
    y_ += vy_ * dt;
    return Frame{x_, y_, vx_, vy_};
}

void DragSpring::reset(double x, double y) {
    x_ = x;
    y_ = y;
    vx_ = 0.0;
    vy_ = 0.0;
}

ThrowDriver::ThrowDriver(double fixed_step_dt)
    : fixed_step_dt_(fixed_step_dt > 0.0 ? fixed_step_dt : 1.0 / 120.0) {}

void ThrowDriver::start(const ThrowState& start, const ThrowSpace& space, const PhysicsParams& physics,
                        bool confine_to_screen) {
    state_ = start;
    space_ = space;
    physics_ = physics;
    accumulator_ = 0.0;
    prev_grounded_ = grounded_on(space_, screen_of_box(space_, start.x, start.y), start.y);
    // 松手那一刻定下所在屏；不动点之外（没有屏）就不锁定
    const int screen = screen_of_box(space_, start.x, start.y);
    lock_screen_ = (confine_to_screen && screen >= 0) ? screen : -1;
    running_ = true;
}

void ThrowDriver::set_space(const ThrowSpace& space) {
    space_ = space;
    // 索引越界（飞行途中拔掉显示器）即退回不锁定：throw_step_region 也会兜这一层
    if (lock_screen_ >= 0 && static_cast<std::size_t>(lock_screen_) >= space_.areas.size())
        lock_screen_ = -1;
}

void ThrowDriver::cancel() {
    running_ = false;
}

ThrowDriver::Frame ThrowDriver::advance(double frame_dt) {
    Frame out;
    out.x = state_.x;
    out.y = state_.y;
    out.vx = state_.vx;
    out.vy = state_.vy;
    out.screen = screen_of_box(space_, state_.x, state_.y);
    if (!running_) {
        // 已收工（自然落定或被 cancel）：不再产生帧。at_rest 只在真正落定的那一帧为 true，
        // 这样「空中被抓走」不会被宿主误判成落地（旧版 onRest 也不会被调用）。
        return out;
    }
    const double dt = std::min(std::max(frame_dt, 0.0), kMaxStepDt);
    accumulator_ += dt;
    int substeps = 0;
    while (accumulator_ >= fixed_step_dt_ && substeps < kMaxSubstepsPerFrame) {
        accumulator_ -= fixed_step_dt_;
        const double falling_vy = state_.vy;  // 本子步积分前的竖直速度 = 落地冲击速度
        const RegionStepResult r = throw_step_region(state_, fixed_step_dt_, space_, physics_, lock_screen_);
        state_ = ThrowState{r.x, r.y, r.vx, r.vy};
        ++substeps;
        out.bounced = out.bounced || r.bounced;
        const bool grounded = grounded_on(space_, r.screen, r.y);
        if (r.bounced && grounded && !prev_grounded_) {
            out.landed = true;
            out.impact_speed = falling_vy;
        }
        prev_grounded_ = grounded;
        out.screen = r.screen;
        if (r.at_rest) {
            out.at_rest = true;
            running_ = false;
            break;
        }
    }
    out.x = state_.x;
    out.y = state_.y;
    out.vx = state_.vx;
    out.vy = state_.vy;
    out.substeps = substeps;
    return out;
}

}  // namespace dsh::pet::behavior
