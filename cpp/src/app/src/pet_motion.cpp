#include "dsh/app/pet_motion.h"

#include <algorithm>
#include <cmath>

#include "dsh/pet/behavior/drive.hpp"
#include "dsh/pet/behavior/physics.hpp"

namespace dsh::app {
namespace {

using dsh::pet::behavior::Rect;

dsh::pet::behavior::ThrowSpace MakeSpace(const MotionConfig& config) {
    return dsh::pet::behavior::make_throw_space(config.work_areas_dip, config.panels_dip, config.size_dip,
                                                config.side_allow_dip);
}

}  // namespace

PetMotion::PetMotion(const MotionConfig& config, double x_dip, double y_dip) {
    Reset(config, x_dip, y_dip);
}

void PetMotion::Reset(const MotionConfig& config, double x_dip, double y_dip) {
    config_ = config;
    x_ = x_dip;
    y_ = y_dip;
    target_x_ = x_dip;
    target_y_ = y_dip;
    spring_.reset(x_dip, y_dip);
    trail_.clear();
    dragging_ = false;
    ClampIntoWorkArea();
}

void PetMotion::Relayout(const MotionConfig& config) {
    config_ = config;
    ClampIntoWorkArea();
}

void PetMotion::BeginDrag(double pointer_x_dip, double pointer_y_dip, double now_ms) {
    dragging_ = true;
    grab_offset_x_ = x_ - pointer_x_dip;
    grab_offset_y_ = y_ - pointer_y_dip;
    drag_start_x_ = x_;
    drag_start_y_ = y_;
    drag_start_ms_ = now_ms;
    target_x_ = x_;
    target_y_ = y_;
    trail_.clear();
    trail_.push_back({now_ms, pointer_x_dip, pointer_y_dip});
    spring_.reset(x_, y_);
    throw_driver_.cancel();
}

void PetMotion::DragTo(double pointer_x_dip, double pointer_y_dip, double now_ms) {
    if (!dragging_)
        return;
    target_x_ = pointer_x_dip + grab_offset_x_;
    target_y_ = pointer_y_dip + grab_offset_y_;
    trail_.push_back({now_ms, pointer_x_dip, pointer_y_dip});
    trail_ = dsh::pet::behavior::trim_trail(trail_, now_ms);
}

PetMotion::ReleaseResult PetMotion::EndDrag(double now_ms) {
    ReleaseResult result;
    if (!dragging_)
        return result;
    dragging_ = false;

    const double moved = std::hypot(x_ - drag_start_x_, y_ - drag_start_y_);
    const double duration = now_ms - drag_start_ms_;
    result.click = moved < 6.0 && duration < 350.0;

    const auto velocity = dsh::pet::behavior::estimate_release_velocity(trail_, now_ms, config_.physics);
    trail_.clear();
    if (velocity.has_value()) {
        dsh::pet::behavior::ThrowState state;
        state.x = x_;
        state.y = y_;
        state.vx = velocity->x;
        state.vy = velocity->y;
        throw_driver_.start(state, MakeSpace(config_), config_.physics, config_.confine_to_screen);
        result.thrown = true;
    }
    return result;
}

PetMotion::StepResult PetMotion::Tick(double dt_seconds) {
    StepResult result;
    const double previous_x = x_;
    const double previous_y = y_;

    if (dragging_) {
        const auto frame = spring_.step(target_x_, target_y_, dt_seconds, config_.physics.throw_power);
        x_ = frame.x;
        y_ = frame.y;
        ClampIntoWorkArea();
    } else if (throw_driver_.running()) {
        const auto frame = throw_driver_.advance(dt_seconds);
        x_ = frame.x;
        y_ = frame.y;
        result.landed = frame.landed;
        if (frame.at_rest)
            throw_driver_.cancel();
    }

    result.x = x_;
    result.y = y_;
    result.moved = std::abs(x_ - previous_x) > 0.01 || std::abs(y_ - previous_y) > 0.01;
    return result;
}

void PetMotion::ClampIntoWorkArea() {
    if (config_.work_areas_dip.empty())
        return;
    // 夹到「宠物中心所属屏」的工作区；多屏时中心落在空洞里就取最近屏（behavior 里已有判定）。
    const auto space = MakeSpace(config_);
    const int screen = dsh::pet::behavior::screen_of_box(space, x_, y_);
    if (screen < 0 || screen >= static_cast<int>(config_.work_areas_dip.size()))
        return;
    const Rect& work = config_.work_areas_dip[static_cast<std::size_t>(screen)];
    const double max_x = work.x + work.width - config_.size_dip;
    const double max_y = work.y + work.height - config_.size_dip * 9.0 / 16.0;
    x_ = std::clamp(x_, work.x, std::max(work.x, max_x));
    y_ = std::clamp(y_, work.y, std::max(work.y, max_y));
}

}  // namespace dsh::app