// 位置驱动循环的移植测试：旧版 src/shared/drive-loops.test.ts 与 drive.test.ts 的 C++ 版本。
// 旧版用假时钟 + rAF 调度器把整条轨迹跑完；C++ 版把「喂 dt -> 取新状态」直接暴露，效果等价。
#include "dsh/pet/behavior/drive.hpp"

#include <cmath>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace dsh::pet::behavior;

namespace {

constexpr double kFrame = 1.0 / 60.0;

// 800x600 的屏，宠物 100 宽（身体高 100*9/16 = 56.25），无左右透明边
const ThrowSpace& throw_space_800() {
    static const ThrowSpace sp = make_throw_space({Rect{0.0, 0.0, 800.0, 600.0}}, 100.0, 0.0);
    return sp;
}

// 左右两块 800x600 的屏（屏缝在 x=800）
const ThrowSpace& throw_space_two() {
    static const ThrowSpace sp =
        make_throw_space({Rect{0.0, 0.0, 800.0, 600.0}, Rect{800.0, 0.0, 800.0, 600.0}}, 100.0, 0.0);
    return sp;
}

}  // namespace

// ===================== 位置驱动源状态机（旧版 drive.test.ts）=====================

// 漫游绝不能抢占用户操作；抓取/抛掷从任何状态都允许；current == next 一律合法
TEST_CASE("behavior/drive/state_machine_transitions", "[behavior][drive] [port:drive-table]") {
    CHECK(can_start_drive(DriveKind::None, DriveKind::Move));
    CHECK(!can_start_drive(DriveKind::Drag, DriveKind::Move));
    CHECK(!can_start_drive(DriveKind::Throw, DriveKind::Move));
    const DriveKind all[] = {DriveKind::None, DriveKind::Move, DriveKind::Drag, DriveKind::Throw};
    for (const DriveKind from : all) {
        CHECK(can_start_drive(from, DriveKind::Drag));
        CHECK(can_start_drive(from, DriveKind::Throw));
        CHECK(can_start_drive(from, DriveKind::None));
        CHECK(can_start_drive(from, from));
    }
}

// 只有静止态不算占用位置
TEST_CASE("behavior/drive/drive_owns_position", "[behavior][drive] [port:drive-table]") {
    CHECK(!drive_owns_position(DriveKind::None));
    CHECK(drive_owns_position(DriveKind::Move));
    CHECK(drive_owns_position(DriveKind::Drag));
    CHECK(drive_owns_position(DriveKind::Throw));
}

// ===================== 拖拽弹簧（旧版 startDragLoop 的三条）=====================

// 第一帧只走一部分（绝不一步到位）
TEST_CASE("behavior/drive/drag_spring_first_frame_partial", "[behavior][drive] [port:drag]") {
    DragSpring spring(0.0, 0.0);
    const DragSpring::Frame f = spring.step(100.0, 100.0, 0.016);
    INFO("x=" << f.x << " y=" << f.y);
    CHECK(f.x > 0.0);
    CHECK(f.x < 100.0);
    CHECK(f.y > 0.0);
    CHECK(f.y < 100.0);
}

// 收敛到指针且不过冲（过阻尼 zeta ≈ 1.06）
TEST_CASE("behavior/drive/drag_spring_converges_no_overshoot", "[behavior][drive] [port:drag]") {
    DragSpring spring(0.0, 0.0);
    double max_x = 0.0;
    for (int i = 0; i < 120; ++i) {
        const DragSpring::Frame f = spring.step(100.0, 100.0, 0.016);
        max_x = std::max(max_x, f.x);
    }
    INFO("x=" << spring.x() << " max=" << max_x);
    CHECK(std::abs(spring.x() - 100.0) < 1.0);
    CHECK(std::abs(spring.y() - 100.0) < 1.0);
    CHECK(max_x <= 100.5);
}

// dt 被夹到 1/30：卡顿后不会一步炸开
TEST_CASE("behavior/drive/drag_spring_dt_clamp_no_blast", "[behavior][drive] [port:drag]") {
    DragSpring spring(0.0, 0.0);
    double max_x = 0.0;
    for (int i = 0; i < 3; ++i) {
        const DragSpring::Frame f = spring.step(100.0, 0.0, 1.0);  // 三帧各 1 秒
        max_x = std::max(max_x, f.x);
    }
    INFO("x=" << spring.x() << " max=" << max_x);
    CHECK(max_x <= 100.5);
}

// reset 归零速度并设定位置（抓取开始 / 温柔放下）
TEST_CASE("behavior/drive/drag_spring_reset", "[behavior][drive] [port:drag]") {
    DragSpring spring(0.0, 0.0);
    spring.step(100.0, 100.0, 0.016);
    REQUIRE(spring.velocity().x != 0.0);
    spring.reset(50.0, 60.0);
    CHECK(spring.x() == 50.0);
    CHECK(spring.y() == 60.0);
    CHECK(spring.velocity().x == 0.0);
    CHECK(spring.velocity().y == 0.0);
}

// ===================== 漫游（旧版 startMoveLoop 的三条）=====================

namespace {

// 10 秒动画、首尾各 1 秒原地不动、从视口 0 走到 50%（1000px 宽的视口 -> 500px）
MovePlanInput move_fixture_plan() {
    MovePlanInput plan;
    plan.start_ratio = 0.0;
    plan.start_y_ratio = 0.2;
    plan.target_ratio = 0.5;
    plan.dir = 1;
    plan.total_ratio = 0.5;
    plan.lead_sec = 1.0;
    plan.tail_sec = 1.0;
    return plan;
}

}  // namespace

// 起步段原地不动，中段线性推进，收尾段停在终点；纵向整段不变
TEST_CASE("behavior/drive/move_lead_tail_and_linear_middle", "[behavior][drive] [port:move]") {
    const MovePlanInput plan = move_fixture_plan();
    const MoveFrame head = compute_move_position(plan, 0.5, 10.0, 1000.0, 500.0, 0.0, 0.0);
    CHECK(head.x == 0.0);          // 起步段（leadSec 内）原地不动
    CHECK(head.y == 0.2 * 500.0);  // 纵向由 startYRatio 决定
    CHECK(head.going);

    const MoveFrame mid = compute_move_position(plan, 5.0, 10.0, 1000.0, 500.0, 0.0, 0.0);
    CHECK(mid.x == 250.0);  // 0 + 0.5*(5-1)/(10-1-1)
    CHECK(mid.going);

    const MoveFrame tail = compute_move_position(plan, 9.5, 10.0, 1000.0, 500.0, 0.0, 0.0);
    CHECK(tail.x == 500.0);  // 收尾段停在目标比例上
    CHECK(!tail.going);      // 已到 tail，宿主该记落点并收工
}

// 播完即收工（going=false），落点是 target 比例
TEST_CASE("behavior/drive/move_finishes_and_settles", "[behavior][drive] [port:move]") {
    const MovePlanInput plan = move_fixture_plan();
    const MoveFrame end = compute_move_position(plan, 10.0, 10.0, 1000.0, 500.0, 0.0, 0.0);
    CHECK(end.x == 500.0);
    CHECK(!end.going);
}

// 动画时长未就绪（NaN）时按 10.09 秒兜底，不会除零/瞬移
TEST_CASE("behavior/drive/move_nan_duration_fallback", "[behavior][drive] [port:move]") {
    MovePlanInput plan;
    plan.start_ratio = 0.0;
    plan.start_y_ratio = 0.0;
    plan.target_ratio = 1.0;
    plan.dir = 1;
    plan.total_ratio = 1.0;
    const MoveFrame at_zero = compute_move_position(plan, 0.0, std::nan(""), 1000.0, 500.0, 0.0, 0.0);
    CHECK(at_zero.x == 0.0);
    const MoveFrame half = compute_move_position(plan, 5.045, std::nan(""), 1000.0, 500.0, 0.0, 0.0);
    INFO("x=" << half.x);
    CHECK(half.x > 400.0);
    CHECK(half.x < 600.0);
    CHECK(half.going);
    const MoveFrame past = compute_move_position(plan, 11.0, std::nan(""), 1000.0, 500.0, 0.0, 0.0);
    CHECK(!past.going);
}

// 距离按 size/462 缩放；margin 与 leadSec/tailSec 不缩放
TEST_CASE("behavior/drive/move_distance_scales_with_size", "[behavior][drive] [port:move]") {
    MoveSpec spec;  // 默认 60/240/20/2/2
    const MoveSpec base = scale_move_spec(spec, 462.0);
    CHECK(base.min_dist == 60.0);
    CHECK(base.max_dist == 240.0);
    const MoveSpec big = scale_move_spec(spec, 924.0);
    CHECK(big.min_dist == 120.0);
    CHECK(big.max_dist == 480.0);
    CHECK(big.margin == 20.0);
    CHECK(big.lead_sec == 2.0);
    CHECK(big.tail_sec == 2.0);
    // 动作条目覆盖 default 的字段（旧版 Object.assign）
    MoveSpecOverride over;
    over.max_dist = 220.0;
    over.lead_sec = 0.8;
    const MoveSpec merged = merge_move_spec(spec, over);
    CHECK(merged.max_dist == 220.0);
    CHECK(merged.lead_sec == 0.8);
    CHECK(merged.min_dist == 60.0);
    CHECK(merged.tail_sec == 2.0);
    // randomBetween 语义：floor(min + roll*(max-min))
    CHECK(roll_move_distance(60.0, 240.0, 0.0) == 60.0);
    CHECK(roll_move_distance(60.0, 240.0, 0.999) == 239.0);
    CHECK(roll_move_distance(600.0, 600.0, 0.5) == 600.0);
}

// 朝向与位移方向、转向动画播完翻转朝向
TEST_CASE("behavior/drive/move_direction_and_facing_flip", "[behavior][drive] [port:move]") {
    const std::vector<std::string> turn{"look-around"};
    // (facing == right) XOR (正在播转向动画) -> +1 / -1
    CHECK(move_direction(true, "idle", turn) == 1);
    CHECK(move_direction(true, "look-around", turn) == -1);
    CHECK(move_direction(false, "idle", turn) == -1);
    CHECK(move_direction(false, "look-around", turn) == 1);
    CHECK(facing_after_anim_ended(true, "idle", turn));  // 非 turn 动画：朝向不变
    CHECK(!facing_after_anim_ended(true, "look-around", turn));
    CHECK(facing_after_anim_ended(false, "look-around", turn));
}

// ===================== 抛掷驱动（旧版 startThrowLoop 的六条，改吃固定步长）=====================

// 从空中落到底边并停下（atRest 只收尾一次）
TEST_CASE("behavior/drive/throw_driver_lands_and_rests_once", "[behavior][drive] [port:throw]") {
    ThrowDriver driver;
    driver.start(ThrowState{100.0, 0.0, 0.0, 0.0}, throw_space_800(), kDefaultPhysics, false);
    int rest_frames = 0;
    double last_y = 0.0;
    for (int i = 0; i < 600 && driver.running(); ++i) {
        const ThrowDriver::Frame f = driver.advance(kFrame);
        last_y = f.y;
        if (f.at_rest)
            ++rest_frames;
    }
    CHECK(!driver.running());
    CHECK(rest_frames == 1);
    INFO("y=" << last_y);
    CHECK(std::abs(last_y - (600.0 - 56.25)) < 1.0);
}

// 落地 Q 弹只在「空中 -> 地面」那一帧触发（绝不连帧重复弹）
TEST_CASE("behavior/drive/throw_driver_land_event_once_per_landing", "[behavior][drive] [port:throw]") {
    ThrowDriver driver;
    driver.start(ThrowState{100.0, 0.0, 0.0, 0.0}, throw_space_800(), kDefaultPhysics, false);
    std::vector<std::pair<int, double>> lands;
    for (int i = 0; i < 600 && driver.running(); ++i) {
        const ThrowDriver::Frame f = driver.advance(kFrame);
        if (f.landed)
            lands.push_back({i, landing_squash(f.impact_speed)});
    }
    REQUIRE(!lands.empty());
    for (std::size_t i = 1; i < lands.size(); ++i) {
        const int gap = lands[i].first - lands[i - 1].first;
        INFO("landing " << i << " only " << gap << " frames after the previous one");
        REQUIRE(gap > 1);
    }
    for (const auto& land : lands) {
        INFO("depth=" << land.second);
        CHECK(land.second > 0.5);
        CHECK(land.second <= 0.85);
    }
}

// 横向撞墙反弹（不会飞出屏幕）
TEST_CASE("behavior/drive/throw_driver_horizontal_bounce", "[behavior][drive] [port:throw]") {
    ThrowDriver driver;
    driver.start(ThrowState{100.0, 0.0, 3000.0, 0.0}, throw_space_800(), kDefaultPhysics, false);
    for (int i = 0; i < 600 && driver.running(); ++i) {
        const ThrowDriver::Frame f = driver.advance(kFrame);
        INFO("frame " << i << " x=" << f.x);
        REQUIRE(f.x >= -1.0);
        REQUIRE(f.x <= 800.0 - 100.0 + 1.0);
    }
}

// cancel() 之后立刻定格（空中被抓走），且不会被判成落地
TEST_CASE("behavior/drive/throw_driver_cancel_freezes", "[behavior][drive] [port:throw]") {
    ThrowDriver driver;
    driver.start(ThrowState{100.0, 0.0, 500.0, -800.0}, throw_space_800(), kDefaultPhysics, false);
    for (int i = 0; i < 3; ++i)
        driver.advance(kFrame);
    const double frozen_x = driver.state().x;
    const double frozen_y = driver.state().y;
    driver.cancel();
    CHECK(!driver.running());
    for (int i = 0; i < 20; ++i) {
        const ThrowDriver::Frame f = driver.advance(kFrame);
        CHECK(!f.at_rest);
        CHECK(!f.landed);
    }
    CHECK(driver.state().x == frozen_x);
    CHECK(driver.state().y == frozen_y);
}

// 锁定屏（confineToScreen）：屏缝当墙，全程不越过松手时那块屏
TEST_CASE("behavior/drive/throw_driver_confine_locks_screen", "[behavior][drive] [port:throw]") {
    ThrowDriver driver;
    driver.start(ThrowState{650.0, 0.0, 3000.0, 0.0}, throw_space_two(), kDefaultPhysics, true);
    CHECK(driver.lock_screen() == 0);
    for (int i = 0; i < 300 && driver.running(); ++i) {
        const ThrowDriver::Frame f = driver.advance(kFrame);
        INFO("frame " << i << " x=" << f.x);
        REQUIRE(f.x <= 700.0 + 1e-9);
    }
    // 不锁定时同一初速会飞到隔壁屏
    ThrowDriver free_driver;
    free_driver.start(ThrowState{650.0, 0.0, 3000.0, 0.0}, throw_space_two(), kDefaultPhysics, false);
    CHECK(free_driver.lock_screen() == -1);
    bool crossed = false;
    for (int i = 0; i < 300 && free_driver.running() && !crossed; ++i) {
        const ThrowDriver::Frame f = free_driver.advance(kFrame);
        if (f.screen == 1)
            crossed = true;
    }
    CHECK(crossed);
}

// 固定步长：轨迹与排帧节奏无关（1/60 两帧 == 1/120 四帧），确定性可重放
TEST_CASE("behavior/drive/throw_driver_fixed_step_deterministic", "[behavior][drive] [port:throw]") {
    const ThrowState start{100.0, 0.0, 500.0, -800.0};
    ThrowDriver a;
    ThrowDriver b;
    a.start(start, throw_space_800(), kDefaultPhysics, false);
    b.start(start, throw_space_800(), kDefaultPhysics, false);
    for (int i = 0; i < 120; ++i)
        a.advance(1.0 / 60.0);
    for (int i = 0; i < 240; ++i)
        b.advance(1.0 / 120.0);
    INFO("a=" << a.state().x << "," << a.state().y << " b=" << b.state().x << "," << b.state().y);
    CHECK(a.state().x == b.state().x);
    CHECK(a.state().y == b.state().y);
    CHECK(a.state().vx == b.state().vx);
    CHECK(a.state().vy == b.state().vy);
}

// dt=0：不跑子步、位置不变（帧率为 0 或时钟未推进时不产生漂移）
TEST_CASE("behavior/drive/throw_driver_zero_dt_no_movement", "[behavior][drive] [port:throw]") {
    ThrowDriver driver;
    driver.start(ThrowState{100.0, 0.0, 500.0, -800.0}, throw_space_800(), kDefaultPhysics, false);
    const ThrowDriver::Frame f = driver.advance(0.0);
    CHECK(f.substeps == 0);
    CHECK(f.x == 100.0);
    CHECK(f.y == 0.0);
    CHECK(driver.running());
}
