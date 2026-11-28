// 抛掷物理的移植测试（旧版 src/shared/physics.ts 没有独立测试文件，用例集中在 displays.test.ts 与
// drive-loops.test.ts；这里把 physics.ts 的边界语义逐条钉住）。
// 用例名 ASCII；断言里的容差说明写在注释里。
#include "dsh/pet/behavior/physics.hpp"

#include <cmath>
#include <limits>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "dsh/pet/behavior/constants.hpp"

using namespace dsh::pet::behavior;

namespace {

constexpr double kSize = 462.0;
constexpr double kSideAllow = (kHitBox.x0 / kCanvasW) * kSize;  // 144.375
constexpr double kDt = 1.0 / 60.0;

bool close_to(double a, double b, double rel = 1e-9) {
    return std::abs(a - b) <= rel * std::max(std::abs(a), std::abs(b));
}

PhysicsParams with_gravity(double g) {
    PhysicsParams p;
    p.gravity = g;
    return p;
}

}  // namespace

// 由 W/H/size 与由任意工作区算出的边界必须逐位一致（单屏等价性）
TEST_CASE("behavior/physics/throw_bounds_matches_legacy", "[behavior][physics] [port:bounds]") {
    const ThrowBounds b = throw_bounds(1920.0, 1080.0, kSize, kSideAllow);
    CHECK(b.min_x == -144.375);
    CHECK(b.min_y == 0.0);
    CHECK(b.max_x == 1920.0 - 462.0 + 144.375);  // 1602.375
    CHECK(b.max_y == 1080.0 - 259.875);          // 820.125
    const ThrowBounds in = throw_bounds_in(Rect{0.0, 0.0, 1920.0, 1080.0}, kSize, kSideAllow);
    CHECK(in.min_x == b.min_x);
    CHECK(in.min_y == b.min_y);
    CHECK(in.max_x == b.max_x);
    CHECK(in.max_y == b.max_y);
    // 原点不在 0 的工作区（副屏）同样成立
    const ThrowBounds side = throw_bounds_in(Rect{2560.0, -532.0, 1235.0, 2147.0}, kSize, kSideAllow);
    CHECK(side.min_x == 2560.0 - 144.375);
    CHECK(side.min_y == -532.0);
    CHECK(side.max_x == 2560.0 + 1235.0 - 462.0 + 144.375);
    CHECK(side.max_y == -532.0 + 2147.0 - 259.875);
}

// 无重力（gravity=0 合法）：匀速直线飞行，速度不变
TEST_CASE("behavior/physics/gravity_zero_flies_straight", "[behavior][physics] [port:gravity]") {
    const ThrowBounds b = throw_bounds(4000.0, 4000.0, kSize, kSideAllow);
    ThrowState s{100.0, 1000.0, 600.0, -300.0};
    for (int i = 0; i < 60; ++i) {
        const StepResult r = throw_step(s, kDt, b, with_gravity(0.0));
        s = ThrowState{r.x, r.y, r.vx, r.vy};
        REQUIRE(r.bounced == false);
        REQUIRE(r.at_rest == false);
    }
    CHECK(close_to(s.vx, 600.0));
    CHECK(close_to(s.vy, -300.0));
    CHECK(close_to(s.x, 100.0 + 600.0));  // 1 秒
    CHECK(close_to(s.y, 1000.0 - 300.0));
}

// 默认重力：1 秒后 vy 增加 g*1，落到底边后停住
TEST_CASE("behavior/physics/gravity_drops_to_ground_and_stops", "[behavior][physics] [port:gravity]") {
    const ThrowBounds b = throw_bounds(1920.0, 1080.0, kSize, kSideAllow);
    ThrowState s{300.0, 0.0, 0.0, 0.0};
    for (int i = 0; i < 30; ++i) {
        const StepResult r = throw_step(s, kDt, b, kDefaultPhysics);
        s = ThrowState{r.x, r.y, r.vx, r.vy};
    }
    CHECK(close_to(s.vy, kGravity * 0.5));  // 30 帧 = 0.5 秒
    bool rested = false;
    for (int i = 0; i < 4000 && !rested; ++i) {
        const StepResult r = throw_step(s, kDt, b, kDefaultPhysics);
        s = ThrowState{r.x, r.y, r.vx, r.vy};
        rested = r.at_rest;
    }
    REQUIRE(rested);
    CHECK(s.y == b.max_y);
    CHECK(s.vy == 0.0);  // |vy| < kRestVy 直接停竖直
}

// 地面水平摩擦：贴地滑行时每帧 vx *= (1 - f*dt)
TEST_CASE("behavior/physics/ground_friction_decays_vx", "[behavior][physics] [port:friction]") {
    const ThrowBounds b = throw_bounds(1920.0, 1080.0, kSize, kSideAllow);
    const double y_ground = b.max_y;
    ThrowState s{300.0, y_ground, 600.0, 0.0};
    const StepResult r = throw_step(s, kDt, b, kDefaultPhysics);
    const double expected = 600.0 * (1.0 - kGroundFriction * kDt);
    CHECK(close_to(r.vx, expected));
    // 摩擦为 0 = 冰面：水平速度不衰减
    PhysicsParams ice = kDefaultPhysics;
    ice.ground_friction = 0.0;
    const StepResult r2 = throw_step(s, kDt, b, ice);
    CHECK(close_to(r2.vx, 600.0));
}

// 碰壁反弹：速度方向取反并乘恢复系数（水平/竖直同一套）
TEST_CASE("behavior/physics/restitution_bounces_off_walls", "[behavior][physics] [port:restitution]") {
    const ThrowBounds b = throw_bounds(1920.0, 1080.0, kSize, kSideAllow);
    const StepResult right =
        throw_step(ThrowState{b.max_x - 1.0, 400.0, 3000.0, 0.0}, kDt, b, kDefaultPhysics);
    CHECK(right.x == b.max_x);
    CHECK(close_to(right.vx, -3000.0 * kRestitution));
    CHECK(right.bounced);
    const StepResult left =
        throw_step(ThrowState{b.min_x + 1.0, 400.0, -3000.0, 0.0}, kDt, b, kDefaultPhysics);
    CHECK(left.x == b.min_x);
    CHECK(close_to(left.vx, 3000.0 * kRestitution));
    // 完全弹性（e=1）时速度大小不变
    PhysicsParams elastic = kDefaultPhysics;
    elastic.restitution = 1.0;
    const StepResult e1 = throw_step(ThrowState{b.max_x - 1.0, 400.0, 3000.0, 0.0}, kDt, b, elastic);
    CHECK(close_to(std::abs(e1.vx), 3000.0));
    // 撞上即停（e=0）
    PhysicsParams dead = kDefaultPhysics;
    dead.restitution = 0.0;
    const StepResult e0 = throw_step(ThrowState{b.max_x - 1.0, 400.0, 3000.0, 0.0}, kDt, b, dead);
    CHECK(e0.vx == 0.0);
}

// ceilingBounce=true 夹回顶部并反弹；false 时顶部无边界（越界状态保留，靠重力拉回）
TEST_CASE("behavior/physics/ceiling_bounce_toggle", "[behavior][physics] [port:ceiling]") {
    const ThrowBounds b = throw_bounds(1920.0, 1080.0, kSize, kSideAllow);
    const StepResult on = throw_step(ThrowState{300.0, 1.0, 0.0, -2000.0}, kDt, b, kDefaultPhysics);
    CHECK(on.y == b.min_y);
    CHECK(close_to(on.vy, (2000.0 - kGravity * kDt) * kRestitution));
    CHECK(on.bounced);
    PhysicsParams no_ceil = kDefaultPhysics;
    no_ceil.ceiling_bounce = false;
    const StepResult off = throw_step(ThrowState{300.0, 1.0, 0.0, -2000.0}, kDt, b, no_ceil);
    CHECK(off.y < b.min_y);  // 不夹、不弹
    CHECK(off.vy < 0.0);
    CHECK(!off.bounced);
}

// 静止判定阈值：贴地且 |vx| < REST_VX 才算落定；竖直 |vy| < REST_VY 落地即停
TEST_CASE("behavior/physics/rest_thresholds", "[behavior][physics] [port:rest]") {
    const ThrowBounds b = throw_bounds(1920.0, 1080.0, kSize, kSideAllow);
    const StepResult slow = throw_step(ThrowState{300.0, b.max_y, 10.0, 0.0}, kDt, b, kDefaultPhysics);
    CHECK(slow.y == b.max_y);
    CHECK(slow.at_rest);
    const StepResult fast = throw_step(ThrowState{300.0, b.max_y, 100.0, 0.0}, kDt, b, kDefaultPhysics);
    CHECK(!fast.at_rest);
    // 落地竖直速度低于 kRestVy 时直接归零，不会抖动
    const StepResult soft = throw_step(ThrowState{300.0, b.max_y - 0.5, 1.0, 10.0}, kDt, b, kDefaultPhysics);
    CHECK(soft.vy == 0.0);
    const StepResult hard = throw_step(ThrowState{300.0, b.max_y - 0.5, 1.0, 900.0}, kDt, b, kDefaultPhysics);
    CHECK(close_to(hard.vy, -std::abs(900.0 + kGravity * kDt) * kRestitution));
}

// 单步 dt 夹取：卡顿后的巨 dt 不会让一步积分穿越整个屏幕
TEST_CASE("behavior/physics/max_step_dt_clamped", "[behavior][physics] [port:dt]") {
    const ThrowBounds b = throw_bounds(100000.0, 100000.0, kSize, kSideAllow);
    const ThrowState s{0.0, 0.0, 1000.0, 0.0};
    const StepResult huge = throw_step(s, 1.0, b, kDefaultPhysics);
    const StepResult clamped = throw_step(s, kMaxStepDt, b, kDefaultPhysics);
    CHECK(close_to(huge.x, clamped.x));
    CHECK(close_to(huge.x, 1000.0 * kMaxStepDt));
    const StepResult negative = throw_step(s, -1.0, b, kDefaultPhysics);
    CHECK(negative.x == 0.0);  // 负 dt 夹到 0
}

// 轨迹保留窗口：只留最近 200ms
TEST_CASE("behavior/physics/trim_trail_window", "[behavior][physics] [port:trail]") {
    const std::vector<DragSample> trail{
        {0.0, 0.0, 0.0}, {100.0, 10.0, 0.0}, {200.0, 20.0, 0.0}, {300.0, 30.0, 0.0}};
    const std::vector<DragSample> kept = trim_trail(trail, 300.0);
    REQUIRE(kept.size() == 3);
    CHECK(kept.front().t == 100.0);
    CHECK(kept.back().t == 300.0);
    // 窗口整体后移：cutoff 也后移，老样本照样被丢
    CHECK(trim_trail(trail, 400.0).size() == 2);
    // 全部都在窗口内时原样返回
    CHECK(trim_trail(trail, 100.0).size() == 4);
}

// 松手初速：空轨迹 / 停留过久（>150ms）都是温柔放下
TEST_CASE("behavior/physics/release_velocity_empty_and_stale", "[behavior][physics] [port:release]") {
    CHECK(!estimate_release_velocity({}, 1000.0).has_value());
    const std::vector<DragSample> trail{{1000.0, 0.0, 0.0}, {1050.0, 300.0, 0.0}};
    CHECK(estimate_release_velocity(trail, 1050.0).has_value());
    CHECK(!estimate_release_velocity(trail, 1050.0 + kReleaseStaleMs + 1.0).has_value());
}

// 窗口太短（<20ms）或采样不足 2 个：不可估算
TEST_CASE("behavior/physics/release_velocity_short_span", "[behavior][physics] [port:release]") {
    const std::vector<DragSample> single{{1000.0, 0.0, 0.0}};
    CHECK(!estimate_release_velocity(single, 1000.0).has_value());
    const std::vector<DragSample> short_span{{1000.0, 0.0, 0.0}, {1010.0, 100.0, 0.0}};
    CHECK(!estimate_release_velocity(short_span, 1010.0).has_value());
}

// 死区：低于 500px/s 不抛（原地放下）
TEST_CASE("behavior/physics/release_velocity_dead_zone", "[behavior][physics] [port:release]") {
    // 4px / 10ms = 400px/s
    std::vector<DragSample> slow;
    for (int i = 0; i <= 10; ++i)
        slow.push_back(DragSample{1000.0 + i * 10.0, i * 4.0, 0.0});
    CHECK(!estimate_release_velocity(slow, 1100.0).has_value());
    // 6px / 10ms = 600px/s
    std::vector<DragSample> fast;
    for (int i = 0; i <= 10; ++i)
        fast.push_back(DragSample{1000.0 + i * 10.0, i * 6.0, 0.0});
    const auto v = estimate_release_velocity(fast, 1100.0);
    REQUIRE(v.has_value());
    CHECK(v->x > 0.0);
    CHECK(v->y == 0.0);
}

// 软上限 3600：任意力度下都单调可区分、渐近不超过 cap
TEST_CASE("behavior/physics/release_velocity_soft_cap_3600", "[behavior][physics] [port:release]") {
    CHECK(soft_clamp_speed(0.0) == 0.0);
    CHECK(soft_clamp_speed(-100.0) == 0.0);
    CHECK(soft_clamp_speed(3600.0) < 3600.0);
    CHECK(soft_clamp_speed(3600.0) > 2270.0);  // 3600*(1-e^-1) ≈ 2275
    CHECK(close_to(soft_clamp_speed(3600.0), 3600.0 * (1.0 - std::exp(-1.0))));
    // 极其夸张的初速只会渐近到 cap：1e5 仍严格小于 cap 且比 1e4 更快（单调）；
    // 再大（> 2.6e6）时 exp 下溢，结果正好等于 cap——仍不越界，这就是软上限的意义。
    CHECK(soft_clamp_speed(1e5) < kMaxThrowSpeed);
    CHECK(soft_clamp_speed(1e5) > soft_clamp_speed(1e4));
    CHECK(soft_clamp_speed(1e9) == kMaxThrowSpeed);

    // 30px / 10ms = 3000px/s 的一甩：落在死区之上、cap 之下
    std::vector<DragSample> trail;
    for (int i = 0; i <= 10; ++i)
        trail.push_back(DragSample{1000.0 + i * 10.0, i * 30.0, 0.0});
    const auto v = estimate_release_velocity(trail, 1100.0);
    REQUIRE(v.has_value());
    CHECK(std::hypot(v->x, v->y) < kMaxThrowSpeed);
    CHECK(std::hypot(v->x, v->y) > kDeadZoneSpeed);
}

// throwPower：软钳速之后整体乘 p（初速、软上限、死区判定一体线性缩放）
TEST_CASE("behavior/physics/release_velocity_throw_power", "[behavior][physics] [port:release]") {
    std::vector<DragSample> trail;
    for (int i = 0; i <= 10; ++i)
        trail.push_back(DragSample{1000.0 + i * 10.0, i * 30.0, 0.0});
    PhysicsParams p1 = kDefaultPhysics;
    const auto v1 = estimate_release_velocity(trail, 1100.0, p1);
    PhysicsParams p2 = kDefaultPhysics;
    p2.throw_power = 2.0;
    const auto v2 = estimate_release_velocity(trail, 1100.0, p2);
    REQUIRE(v1.has_value());
    REQUIRE(v2.has_value());
    CHECK(close_to(std::hypot(v2->x, v2->y), std::hypot(v1->x, v1->y) * 2.0));
    // 方向不变（只放大力度）
    CHECK(close_to(v2->x / std::hypot(v2->x, v2->y), v1->x / std::hypot(v1->x, v1->y)));
}

// 峰值权重与加速度增益：仍在加速的甩动比匀速甩动更快（同一端点平均速度）
TEST_CASE("behavior/physics/release_velocity_peak_weight_and_accel_gain",
          "[behavior][physics] [port:release]") {
    std::vector<DragSample> steady;
    for (int i = 0; i <= 10; ++i)
        steady.push_back(DragSample{1000.0 + i * 10.0, i * 30.0, 0.0});
    // 同一端点平均速度，但后半段才加速（峰值更高 + 末段加速度 > 0）
    const double xs[] = {0.0, 5.0, 10.0, 15.0, 20.0, 70.0, 120.0, 170.0, 220.0, 270.0, 300.0};
    std::vector<DragSample> accel;
    for (int i = 0; i <= 10; ++i)
        accel.push_back(DragSample{1000.0 + i * 10.0, xs[i], 0.0});
    const auto v_steady = estimate_release_velocity(steady, 1100.0);
    const auto v_accel = estimate_release_velocity(accel, 1100.0);
    REQUIRE(v_steady.has_value());
    REQUIRE(v_accel.has_value());
    INFO("steady=" << v_steady->x << " accel=" << v_accel->x);
    CHECK(v_accel->x > v_steady->x);
}

// 归属屏：身体中心所在屏，落在空洞里时取最近的一块
TEST_CASE("behavior/physics/screen_of_box_nearest_fallback", "[behavior][physics] [port:screen]") {
    const ThrowSpace sp = make_throw_space(
        {Rect{0.0, 0.0, 2560.0, 1392.0}, Rect{2560.0, -532.0, 1235.0, 2147.0}}, kSize, kSideAllow);
    CHECK(screen_of_box(sp, 1000.0, 700.0) == 0);
    CHECK(screen_of_box(sp, 2700.0, -400.0) == 1);
    // 主屏上方的空洞：中心更靠近主屏 => 归主屏
    CHECK(screen_of_box(sp, 1000.0, -100.0) == 0);
    // 空列表：没有任何屏
    const ThrowSpace empty = make_throw_space({}, kSize, kSideAllow);
    CHECK(screen_of_box(empty, 0.0, 0.0) == -1);
    CHECK(!throw_step_region(ThrowState{0.0, 0.0, 10.0, 10.0}, kDt, empty).at_rest);
}

// 落地 Q 弹力度：轻落 0.8（下限）、重砸 0.55（上限）、中间线性
TEST_CASE("behavior/physics/landing_squash_mapping", "[behavior][physics] [port:squash]") {
    CHECK(landing_squash(0.0) == 0.8);
    CHECK(landing_squash(kSqSoftSpeed) == 0.8);
    CHECK(close_to(landing_squash(kSqHardSpeed), kSqMaxSquash));
    CHECK(close_to(landing_squash(100000.0), kSqMaxSquash));
    const double mid = landing_squash((kSqSoftSpeed + kSqHardSpeed) / 2.0);
    CHECK(mid > kSqMaxSquash);
    CHECK(mid < 0.8);
    // 冲击速度取绝对值（向上飞出撞顶也算）
    CHECK(close_to(landing_squash(-900.0), landing_squash(900.0)));
}

// Q 弹曲线：起点 1，下压段压到 squash，回弹段过冲但不超 1.12，终点回到 1
TEST_CASE("behavior/physics/squash_scale_curve", "[behavior][physics] [port:squash]") {
    CHECK(close_to(squash_scale(0.0), 1.0));
    CHECK(close_to(squash_scale(0.45), kSqSquash));
    CHECK(close_to(squash_scale(1.0), 1.0));
    double peak = 0.0;
    for (int i = 0; i <= 100; ++i)
        peak = std::max(peak, squash_scale(i / 100.0));
    CHECK(peak > 1.0);  // easeOutBack 过冲
    CHECK(peak <= 1.12);
    // 自定义下压幅度（点击回应与落地共用同一曲线）
    CHECK(close_to(squash_scale(0.45, 0.8), 0.8));
}

// 参数规范化：只防病态输入（配置校验归 host），合法值原样返回
TEST_CASE("behavior/physics/params_sanitize", "[behavior][physics] [port:params]") {
    CHECK(kDefaultPhysics.sanitized().gravity == kGravity);
    PhysicsParams bad;
    bad.restitution = 1.5;
    bad.ground_friction = -1.0;
    bad.gravity = -100.0;
    bad.throw_power = 0.0;
    const PhysicsParams fixed = bad.sanitized();
    CHECK(fixed.restitution == 1.0);
    CHECK(fixed.ground_friction == 0.0);
    CHECK(fixed.gravity == 0.0);
    CHECK(fixed.throw_power == kDefaultThrowPower);
    PhysicsParams nan_params;
    nan_params.gravity = std::numeric_limits<double>::quiet_NaN();
    CHECK(nan_params.sanitized().gravity == 0.0);
    // 合法的小力度保留（p 必须 > 0，不能把 0.5 也改掉）
    PhysicsParams soft;
    soft.throw_power = 0.5;
    CHECK(soft.sanitized().throw_power == 0.5);
}

// 身体命中框：640 宽宠物在 size=640 时正好等于 HIT_BOX（200..440 / 50..335）
TEST_CASE("behavior/physics/body_pixel_box_hit_area", "[behavior][physics] [port:body-box]") {
    const BodyBox box = body_pixel_box(100.0, 50.0, 640.0, 0.0);
    CHECK(close_to(box.left, 300.0));    // 100 + 200
    CHECK(close_to(box.top, 100.0));     // 50 + 50
    CHECK(close_to(box.right, 540.0));   // 100 + 440
    CHECK(close_to(box.bottom, 385.0));  // 50 + 335
    // 脚底垫高整体下移
    const BodyBox padded = body_pixel_box(100.0, 50.0, 640.0, 12.0);
    CHECK(close_to(padded.top, 112.0));
    CHECK(close_to(padded.bottom, 397.0));
    // 相交判定（半开区间：共边不算相交）
    CHECK(rects_overlap(BodyBox{0.0, 0.0, 10.0, 10.0}, BodyBox{5.0, 5.0, 15.0, 15.0}));
    CHECK(!rects_overlap(BodyBox{0.0, 0.0, 10.0, 10.0}, BodyBox{10.0, 0.0, 20.0, 10.0}));
}
