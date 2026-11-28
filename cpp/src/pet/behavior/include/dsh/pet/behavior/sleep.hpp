// 超时睡觉与「被吵醒」状态机：纯逻辑（无 timer / 无 DOM）。
//
// 旧版实现散在 src/desktop/sprite.js（armSleepTimer / enterSleep / handleEnded）与 src/desktop/events.js
// （工作状态到达时打断睡眠），本轮把它收成一个可单测的状态机：宿主每次需要时喂当前时刻，
// 拿回「该做什么动作」，timer 与动画选择都由宿主落地。
//
// 语义（逐条对齐旧版）：
//   1. sleepAfterSec 为 0 或负数 = 不自动睡；非有限值退回默认 30s；
//   2. 有工作状态 / 正在被吵醒 / 已在睡 → 不重新计时；
//   3. 到点进睡也要过护栏：有工作状态、被吵醒中、拖拽中、菜单或聊天窗开着 → 不睡；
//   4. events.sleep 未配置（选段函数为空）= 永不进睡（旧版 slot === undefined 直接 return）；
//   5. 睡着时来工作状态：先播「被吵醒」，播完接回最新那条工作动画（终态/轮换标记一并保留）；
//      已经在被吵醒期间又来一条 → 只更新待播动画，不重播 wake；
//   6. events.wake 未配置：跳过 wake，直接播工作动画；
//   7. 睡眠中的点击/拖拽互动动画播完 → 回到睡眠（不切随机任务动作）；
//   8. 互动也算「还有活动」：醒着时任何互动都重新计时。
#pragma once

#include <functional>
#include <optional>
#include <string>

#include "dsh/pet/behavior/constants.hpp"

namespace dsh::pet::behavior {

/** 一条待播的工作状态动画（睡眠期间收到的最新那条） */
struct WorkAnim {
    std::string name;
    /** 终态（success / error）：播一遍即结束 */
    bool terminal = false;
    /** 多候选档位：播完自动轮换下一候选 */
    bool rotating = false;
};

/** 超时睡觉 / 被吵醒状态机 */
class SleepController {
public:
    struct Config {
        /** 超时睡觉秒数（config 的 sleepAfterSec，缺省 30；<=0 = 不自动睡） */
        double sleep_after_sec = kDefaultIdleSleepSec;
        /** events.sleep[0] 的选段函数（宿主负责随机/避重）；空 = 未配置睡眠动画 */
        std::function<std::string()> pick_sleep_anim;
        /** events.wake[0] 的选段函数；空 = 未配置被吵醒动画 */
        std::function<std::string()> pick_wake_anim;
    };

    /** 宿主侧的外部条件（拖拽/菜单/聊天窗/工作状态都是宿主知道的） */
    struct Conditions {
        bool work_state = false;
        bool dragging = false;
        bool menu_open = false;
        bool chat_open = false;
    };

    /** 状态机给出的动作 */
    enum class Action {
        /** 什么都不用做 */
        None,
        /** 定时器已取消 */
        CancelTimer,
        /** 定时器已（重新）装好，due_ms 是到期时刻 */
        ArmTimer,
        /** 进睡：播 anim（睡眠动画） */
        Sleep,
        /** 被吵醒：播 anim（wake 动画），播完调 on_anim_ended */
        Wake,
        /** 播工作动画：anim + pending（终态/轮换标记在这里） */
        PlayWork,
    };

    struct Outcome {
        Action action = Action::None;
        /** Sleep / Wake / PlayWork 要播的动画名 */
        std::string anim;
        /** PlayWork 的完整描述（含 terminal / rotating） */
        std::optional<WorkAnim> pending;
        /** ArmTimer 的到期时刻（ms，与调用方同一时钟） */
        double due_ms = 0.0;
    };

    explicit SleepController(Config cfg);

    const Config& config() const {
        return cfg_;
    }
    /** 换算后的等待毫秒数（0 = 不自动睡） */
    double sleep_after_ms() const {
        return sleep_after_ms_;
    }

    bool sleeping() const {
        return sleeping_;
    }
    bool waking() const {
        return waking_;
    }
    const std::optional<WorkAnim>& pending_work_anim() const {
        return pending_;
    }

    void set_conditions(const Conditions& conditions) {
        conditions_ = conditions;
    }
    const Conditions& conditions() const {
        return conditions_;
    }

    bool timer_armed() const {
        return armed_;
    }
    double timer_due_ms() const {
        return due_ms_;
    }

    /** 重新计时（旧版 armSleepTimer）：先取消旧 timer，满足条件才装新的 */
    Outcome arm(double now_ms);

    /** 宿主轮询/到点回调：到期则进睡。未装 timer 或没到期返回 None */
    Outcome tick(double now_ms);

    /** 取消 timer（旧版 cancelSleepTimer） */
    void cancel_timer();

    /** 工作状态到达（旧版 events.js onWork 的睡眠分支）。
     *  返回 None = 调用方按自己原逻辑播工作动画（本来就没睡）。 */
    Outcome on_work_status(double now_ms, const std::string& anim, bool terminal, bool rotating);

    /** 动画播完（旧版 sprite.handleEnded 的睡眠相关分支）。
     *  is_wake_anim = 刚播完的是 wake 池里的动画；is_interaction_anim = drag/clicks 池里的。 */
    Outcome on_anim_ended(bool is_wake_anim, bool is_interaction_anim);

    /** 用户互动（点击/拖拽/菜单）：醒着时重新计时（睡眠中不动） */
    Outcome on_interaction(double now_ms);

private:
    Outcome enter_sleep();

    Config cfg_;
    double sleep_after_ms_ = kIdleSleepMs;
    bool sleeping_ = false;
    bool waking_ = false;
    bool armed_ = false;
    double due_ms_ = 0.0;
    std::optional<WorkAnim> pending_;
    Conditions conditions_;
};

}  // namespace dsh::pet::behavior
