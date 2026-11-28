// 超时睡觉 / 被吵醒状态机实现（纯逻辑，时钟由调用方喂）。
#include "dsh/pet/behavior/sleep.hpp"

#include <cmath>

namespace dsh::pet::behavior {

SleepController::SleepController(Config cfg) : cfg_(std::move(cfg)) {
    // 旧版：Number.isFinite(sec) ? max(0, sec) * 1000 : IDLE_SLEEP_MS
    const double sec = cfg_.sleep_after_sec;
    sleep_after_ms_ = std::isfinite(sec) ? std::max(0.0, sec) * 1000.0 : kIdleSleepMs;
}

void SleepController::cancel_timer() {
    armed_ = false;
    due_ms_ = 0.0;
}

SleepController::Outcome SleepController::arm(double now_ms) {
    cancel_timer();
    Outcome out;
    out.action = Action::CancelTimer;
    // 不自动睡 / 有工作状态 / 已在睡 / 正在被吵醒：只取消，不重装
    if (sleep_after_ms_ <= 0.0 || conditions_.work_state || sleeping_ || waking_)
        return out;
    armed_ = true;
    due_ms_ = now_ms + sleep_after_ms_;
    out.action = Action::ArmTimer;
    out.due_ms = due_ms_;
    return out;
}

SleepController::Outcome SleepController::tick(double now_ms) {
    if (!armed_ || now_ms < due_ms_)
        return Outcome{};
    cancel_timer();
    return enter_sleep();
}

SleepController::Outcome SleepController::enter_sleep() {
    // 护栏：有工作状态 / 被吵醒中 / 拖拽中 / 菜单或聊天窗开着 -> 不睡
    if (conditions_.work_state || waking_ || conditions_.dragging || conditions_.menu_open ||
        conditions_.chat_open) {
        return Outcome{};
    }
    // events.sleep 未配置 = 永不进睡（旧版 slot === undefined 直接 return）
    if (!cfg_.pick_sleep_anim)
        return Outcome{};
    cancel_timer();
    sleeping_ = true;
    pending_.reset();
    Outcome out;
    out.action = Action::Sleep;
    out.anim = cfg_.pick_sleep_anim();
    return out;
}

SleepController::Outcome SleepController::on_work_status(double now_ms, const std::string& anim,
                                                         bool terminal, bool rotating) {
    (void)now_ms;  // 旧版此分支不重装 timer（工作状态本身就让 arm 的护栏生效）
    const bool was_sleeping = sleeping_;
    const bool already_waking = waking_;
    if (!was_sleeping && !already_waking)
        return Outcome{};
    // 任务开始打断睡眠：先播「被吵醒」，wake 播完再接回这里缓存的工作动画
    sleeping_ = false;
    waking_ = true;
    pending_ = WorkAnim{anim, terminal, rotating};
    if (was_sleeping) {
        if (cfg_.pick_wake_anim) {
            Outcome out;
            out.action = Action::Wake;
            out.anim = cfg_.pick_wake_anim();
            return out;
        }
        // 没配 wake 动画：跳过被吵醒，直接播工作动画
        waking_ = false;
        const std::optional<WorkAnim> pending = pending_;
        pending_.reset();
        Outcome out;
        out.action = Action::PlayWork;
        out.anim = anim;
        out.pending = pending;
        return out;
    }
    // 已经在被吵醒期间：只更新待播动画，不重播 wake
    return Outcome{};
}

SleepController::Outcome SleepController::on_anim_ended(bool is_wake_anim, bool is_interaction_anim) {
    if (waking_ && is_wake_anim) {
        waking_ = false;
        const std::optional<WorkAnim> pending = pending_;
        pending_.reset();
        if (pending) {
            Outcome out;
            out.action = Action::PlayWork;
            out.anim = pending->name;
            out.pending = pending;
            return out;
        }
        // 没有待播工作动画：交给调用方回 idle / 随机链
        return Outcome{};
    }
    if (is_interaction_anim && sleeping_) {
        // 睡眠中的点击/拖拽互动播完：回到睡眠（不切随机任务动作）
        return enter_sleep();
    }
    return Outcome{};
}

SleepController::Outcome SleepController::on_interaction(double now_ms) {
    // 睡眠中互动不重计时（旧版 if (!this.sleeping) armSleepTimer）
    if (sleeping_)
        return Outcome{};
    return arm(now_ms);
}

}  // namespace dsh::pet::behavior
