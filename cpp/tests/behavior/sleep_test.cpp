// 超时睡觉 / 被吵醒状态机的移植测试（旧版 sprite.js + events.js 的睡眠分支）。
// 旧版只能靠源码正则守卫这类行为；C++ 版把它抽成状态机，可以直接逐条断言。
#include "dsh/pet/behavior/sleep.hpp"

#include <limits>
#include <string>

#include <catch2/catch_test_macros.hpp>

using namespace dsh::pet::behavior;

namespace {

std::string pick_sleep() {
    return "sleep-anim";
}
std::string pick_wake() {
    return "wake-anim";
}

SleepController::Config full_config(double sleep_after_sec = 30.0) {
    SleepController::Config cfg;
    cfg.sleep_after_sec = sleep_after_sec;
    cfg.pick_sleep_anim = pick_sleep;
    cfg.pick_wake_anim = pick_wake;
    return cfg;
}

}  // namespace

// 内置默认 30 秒；0 / 负数 = 不自动睡；非有限值退回默认（旧版 Number.isFinite 的兜底）
TEST_CASE("behavior/sleep/default_30s_and_scaled_ms", "[behavior][sleep] [port:sleep-timeout]") {
    CHECK(SleepController(full_config()).sleep_after_ms() == 30000.0);
    CHECK(SleepController(full_config(45.0)).sleep_after_ms() == 45000.0);
    CHECK(SleepController(full_config(0.0)).sleep_after_ms() == 0.0);
    CHECK(SleepController(full_config(-5.0)).sleep_after_ms() == 0.0);
    SleepController::Config nan_cfg = full_config();
    nan_cfg.sleep_after_sec = std::numeric_limits<double>::quiet_NaN();
    CHECK(SleepController(nan_cfg).sleep_after_ms() == 30000.0);
}

// 0 = 禁用睡眠定时器（旧版 sleepAfterMs <= 0 时不装 timer）
TEST_CASE("behavior/sleep/zero_disables_timer", "[behavior][sleep] [port:sleep-timeout]") {
    SleepController sleep(full_config(0.0));
    const SleepController::Outcome out = sleep.arm(1000.0);
    CHECK(out.action == SleepController::Action::CancelTimer);
    CHECK(!sleep.timer_armed());
    CHECK(sleep.tick(1.0e9).action == SleepController::Action::None);
    CHECK(!sleep.sleeping());
}

// 到点进睡：早一毫秒不动，到点播睡眠动画
TEST_CASE("behavior/sleep/timer_fires_after_due", "[behavior][sleep] [port:sleep-timeout]") {
    SleepController sleep(full_config());
    const SleepController::Outcome armed = sleep.arm(1000.0);
    REQUIRE(armed.action == SleepController::Action::ArmTimer);
    CHECK(armed.due_ms == 31000.0);
    CHECK(sleep.timer_armed());
    CHECK(sleep.tick(30999.0).action == SleepController::Action::None);
    const SleepController::Outcome fired = sleep.tick(31000.0);
    CHECK(fired.action == SleepController::Action::Sleep);
    CHECK(fired.anim == "sleep-anim");
    CHECK(sleep.sleeping());
    CHECK(!sleep.timer_armed());
}

// 有工作状态时不装 timer；timer 到点时也要过护栏
TEST_CASE("behavior/sleep/work_state_blocks_arm", "[behavior][sleep] [port:sleep-timeout]") {
    SleepController sleep(full_config());
    SleepController::Conditions busy;
    busy.work_state = true;
    sleep.set_conditions(busy);
    CHECK(sleep.arm(0.0).action == SleepController::Action::CancelTimer);
    CHECK(!sleep.timer_armed());
    // 先装 timer，工作状态在中途到达：到点不睡
    sleep.set_conditions(SleepController::Conditions{});
    REQUIRE(sleep.arm(0.0).action == SleepController::Action::ArmTimer);
    sleep.set_conditions(busy);
    CHECK(sleep.tick(30000.0).action == SleepController::Action::None);
    CHECK(!sleep.sleeping());
}

// 进睡护栏：拖拽中 / 菜单开着 / 聊天窗开着都不进睡
TEST_CASE("behavior/sleep/enter_sleep_guard_drag_menu_chat", "[behavior][sleep] [port:sleep-guards]") {
    SleepController::Conditions guards[3];
    guards[0].dragging = true;
    guards[1].menu_open = true;
    guards[2].chat_open = true;
    for (const SleepController::Conditions& g : guards) {
        SleepController sleep(full_config());
        REQUIRE(sleep.arm(0.0).action == SleepController::Action::ArmTimer);
        sleep.set_conditions(g);
        CHECK(sleep.tick(30000.0).action == SleepController::Action::None);
        CHECK(!sleep.sleeping());
    }
}

// events.sleep 未配置 = 永不进睡（旧版 slot === undefined 直接 return）
TEST_CASE("behavior/sleep/no_sleep_pool_never_sleeps", "[behavior][sleep] [port:sleep-guards]") {
    SleepController::Config cfg = full_config();
    cfg.pick_sleep_anim = nullptr;
    SleepController sleep(cfg);
    REQUIRE(sleep.arm(0.0).action == SleepController::Action::ArmTimer);
    CHECK(sleep.tick(30000.0).action == SleepController::Action::None);
    CHECK(!sleep.sleeping());
}

// 睡着时来工作状态：先播被吵醒，播完接回缓存的工作动画
TEST_CASE("behavior/sleep/wake_then_pending_work_anim", "[behavior][sleep] [port:wake]") {
    SleepController sleep(full_config());
    sleep.arm(0.0);
    REQUIRE(sleep.tick(30000.0).action == SleepController::Action::Sleep);
    const SleepController::Outcome woke = sleep.on_work_status(31000.0, "work-anim", false, false);
    CHECK(woke.action == SleepController::Action::Wake);
    CHECK(woke.anim == "wake-anim");
    CHECK(!sleep.sleeping());
    CHECK(sleep.waking());
    REQUIRE(sleep.pending_work_anim().has_value());
    CHECK(sleep.pending_work_anim()->name == "work-anim");
    const SleepController::Outcome resumed = sleep.on_anim_ended(true, false);
    CHECK(resumed.action == SleepController::Action::PlayWork);
    CHECK(resumed.anim == "work-anim");
    CHECK(!sleep.waking());
    CHECK(!sleep.pending_work_anim().has_value());
}

// 被吵醒期间又来一条工作状态：只更新待播动画，不重播 wake
TEST_CASE("behavior/sleep/work_while_waking_keeps_pending_no_second_wake", "[behavior][sleep] [port:wake]") {
    SleepController sleep(full_config());
    sleep.arm(0.0);
    REQUIRE(sleep.tick(30000.0).action == SleepController::Action::Sleep);
    REQUIRE(sleep.on_work_status(31000.0, "work-1", false, true).action == SleepController::Action::Wake);
    const SleepController::Outcome second = sleep.on_work_status(31100.0, "work-2", true, false);
    CHECK(second.action == SleepController::Action::None);
    CHECK(sleep.waking());
    REQUIRE(sleep.pending_work_anim().has_value());
    CHECK(sleep.pending_work_anim()->name == "work-2");
    CHECK(sleep.pending_work_anim()->terminal);
    const SleepController::Outcome resumed = sleep.on_anim_ended(true, false);
    CHECK(resumed.action == SleepController::Action::PlayWork);
    CHECK(resumed.anim == "work-2");
    REQUIRE(resumed.pending.has_value());
    CHECK(resumed.pending->terminal);
}

// events.wake 未配置：跳过被吵醒，直接播工作动画（旧版 wakeSlot === undefined 分支）
TEST_CASE("behavior/sleep/no_wake_pool_plays_work_immediately", "[behavior][sleep] [port:wake]") {
    SleepController::Config cfg = full_config();
    cfg.pick_wake_anim = nullptr;
    SleepController sleep(cfg);
    sleep.arm(0.0);
    REQUIRE(sleep.tick(30000.0).action == SleepController::Action::Sleep);
    const SleepController::Outcome out = sleep.on_work_status(31000.0, "work-anim", true, false);
    CHECK(out.action == SleepController::Action::PlayWork);
    CHECK(out.anim == "work-anim");
    CHECK(!sleep.sleeping());
    CHECK(!sleep.waking());
    CHECK(!sleep.pending_work_anim().has_value());
}

// 醒着时来工作状态：状态机不接管（调用方按自己原逻辑播动画）
TEST_CASE("behavior/sleep/work_while_awake_is_not_handled", "[behavior][sleep] [port:wake]") {
    SleepController sleep(full_config());
    const SleepController::Outcome out = sleep.on_work_status(1000.0, "work-anim", false, false);
    CHECK(out.action == SleepController::Action::None);
    CHECK(!sleep.sleeping());
    CHECK(!sleep.waking());
}

// 睡眠中的点击/拖拽互动动画播完：回到睡眠（不切随机任务动作）
TEST_CASE("behavior/sleep/interaction_while_sleeping_reenters_sleep", "[behavior][sleep] [port:wake]") {
    SleepController sleep(full_config());
    sleep.arm(0.0);
    REQUIRE(sleep.tick(30000.0).action == SleepController::Action::Sleep);
    const SleepController::Outcome out = sleep.on_anim_ended(false, true);
    CHECK(out.action == SleepController::Action::Sleep);
    CHECK(out.anim == "sleep-anim");
    CHECK(sleep.sleeping());
}

// 醒着时的互动重新计时（互动也算「还有活动」）
TEST_CASE("behavior/sleep/interaction_resets_timer_when_awake", "[behavior][sleep] [port:wake]") {
    SleepController sleep(full_config());
    REQUIRE(sleep.arm(0.0).due_ms == 30000.0);
    const SleepController::Outcome out = sleep.on_interaction(5000.0);
    CHECK(out.action == SleepController::Action::ArmTimer);
    CHECK(out.due_ms == 35000.0);
    // 睡眠中互动不重计时
    sleep.tick(35000.0);
    REQUIRE(sleep.sleeping());
    CHECK(sleep.on_interaction(40000.0).action == SleepController::Action::None);
    CHECK(!sleep.timer_armed());
}

// 已在睡时 arm 不会把 timer 装回来（旧版有 sleeping 判据）
TEST_CASE("behavior/sleep/arm_ignored_while_sleeping", "[behavior][sleep] [port:wake]") {
    SleepController sleep(full_config());
    sleep.arm(0.0);
    REQUIRE(sleep.tick(30000.0).action == SleepController::Action::Sleep);
    CHECK(sleep.arm(31000.0).action == SleepController::Action::CancelTimer);
    CHECK(!sleep.timer_armed());
    CHECK(sleep.sleeping());
}

// 非 wake 动画播完不触发接回；没有待播动画时 wake 播完交回调用方回 idle
TEST_CASE("behavior/sleep/anim_ended_without_wake_returns_none", "[behavior][sleep] [port:wake]") {
    SleepController sleep(full_config());
    CHECK(sleep.on_anim_ended(true, false).action == SleepController::Action::None);
    sleep.arm(0.0);
    REQUIRE(sleep.tick(30000.0).action == SleepController::Action::Sleep);
    CHECK(sleep.on_anim_ended(false, false).action == SleepController::Action::None);
}
