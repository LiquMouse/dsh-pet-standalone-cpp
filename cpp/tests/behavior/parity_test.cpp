// 与旧版实现的**数值金标**比对：期望值全部由旧版真实实现（src/shared/*.ts）生成，不是手写估算。
// 生成命令（WSL，node 26 直接跑 legacy TS，extensionless import 由 .scratch/ts-resolve.mjs 补全）：
//   node --import .scratch/ts-loader.mjs .scratch/oracle-parity.mjs
// 见 docs/behavior-port.md 的「数值金标」一节。容差 1e-9 相对误差（只吸收 hypot 末位差）。
#include <cmath>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "dsh/pet/behavior/collision.hpp"
#include "dsh/pet/behavior/physics.hpp"

#include "behavior_fixtures.hpp"

using namespace dsh::pet::behavior;
using dsh_behavior_test::areas;
using dsh_behavior_test::kPetH;
using dsh_behavior_test::kSideAllow;
using dsh_behavior_test::kSize;
using dsh_behavior_test::settle;
using dsh_behavior_test::space;

namespace {

bool close_to(double a, double b, double rel = 1e-9) {
    return std::abs(a - b) <= rel * std::max(std::abs(a), std::abs(b));
}

PhysicsParams no_gravity() {
    PhysicsParams p;
    p.gravity = 0.0;
    return p;
}

// 上下叠放双屏 + 任务栏条带（与 displays_test 同一夹具）
const ThrowSpace& space_taskbar() {
    static const ThrowSpace sp = make_throw_space(
        {Rect{0.0, 0.0, 2560.0, 1392.0}, Rect{0.0, 1440.0, 2560.0, 1392.0}},
        {Rect{0.0, 0.0, 2560.0, 1440.0}, Rect{0.0, 1440.0, 2560.0, 1440.0}}, kSize, kSideAllow);
    return sp;
}

void check_settle(const dsh_behavior_test::Settled& got, double x, double y, double vx, double vy, int screen,
                  int steps) {
    INFO("got " << got.x << "," << got.y << " v=" << got.vx << "," << got.vy << " screen=" << got.screen
                << " steps=" << got.steps);
    CHECK(close_to(got.x, x));
    CHECK(close_to(got.y, y));
    CHECK(close_to(got.vx, vx));
    CHECK(close_to(got.vy, vy));
    CHECK(got.screen == screen);
    CHECK(got.steps == steps);
}

}  // namespace

// 七条抛掷轨迹的终态（位置/速度/归属屏/步数）必须与旧版逐值一致
TEST_CASE("behavior/parity/settle_golden_values", "[behavior][parity]") {
    // case1：主屏向右上甩，跨屏进副屏后落回主屏（金标：第 497 步落定）
    check_settle(settle(ThrowState{1800.0, 600.0, 4200.0, -900.0}), 373.7001920284831, 1132.125,
                 -38.598145831222745, 0.0, 0, 497);
    // case2：原地垂直上抛
    check_settle(settle(ThrowState{1000.0, 200.0, 0.0, -2500.0}), 1000.0, 1132.125, 0.0, 0.0, 0, 654);
    // case3：副屏上半段（主屏外）无重力向左甩，4000 步内未落定（只验数值）
    check_settle(settle(ThrowState{2700.0, -400.0, -2600.0, 0.0}, no_gravity()), 2924.558407617329, -400.0,
                 62.57377962508156, 0.0, 1, 4000);
    // case4：穿过任务栏条带落到下屏
    check_settle(settle(ThrowState{1000.0, 800.0, 0.0, 1300.0}, kDefaultPhysics, 2400, space_taskbar()),
                 1000.0, 2572.125, 0.0, 0.0, 1, 785);
    // case5：锁定主屏（confineToScreen）全力右甩
    check_settle(settle(ThrowState{2000.0, 300.0, 3000.0, 0.0}, kDefaultPhysics, 4000, space(), 0),
                 1507.761200677474, 1132.125, -38.75302892634196, 0.0, 0, 529);
    // case6：ceilingBounce=false 顶部无边界，飞出后落回副屏
    check_settle(settle(ThrowState{1000.0, 100.0, 0.0, -3000.0},
                        [] {
                            PhysicsParams p;
                            p.ceiling_bounce = false;
                            return p;
                        }()),
                 2415.625, 1355.125, 0.0, 0.0, 1, 1290);
    // case7：单屏 1920x1080
    const ThrowSpace only = make_throw_space({Rect{0.0, 0.0, 1920.0, 1080.0}}, kSize, kSideAllow);
    check_settle(settle(ThrowState{300.0, 200.0, 1700.0, -900.0}, kDefaultPhysics, 4000, only),
                 666.9547978255939, 820.125, 39.57363665925263, 0.0, 0, 530);
}

// 骑缝盲区：40 帧后正好穿过盲区（无重力、速度不变）
TEST_CASE("behavior/parity/seam_blind_zone_golden", "[behavior][parity]") {
    ThrowState cur{space().bounds[0].max_x - 20.0, 600.0, 600.0, 0.0};
    for (int i = 0; i < 40; ++i) {
        const RegionStepResult r = throw_step_region(cur, 1.0 / 60.0, space(), no_gravity());
        cur = ThrowState{r.x, r.y, r.vx, r.vy};
    }
    CHECK(close_to(cur.x, 2622.375));
    CHECK(close_to(cur.y, 600.0));
    CHECK(close_to(cur.vx, 600.0));
    CHECK(close_to(cur.vy, 0.0));
}

// 松手初速金标（旧版 estimateReleaseVelocity）
TEST_CASE("behavior/parity/release_velocity_golden", "[behavior][parity]") {
    // 匀速斜向甩：每 10ms 走 (30,30)
    std::vector<DragSample> uniform;
    for (int i = 0; i <= 10; ++i)
        uniform.push_back(DragSample{1000.0 + i * 10.0, i * 30.0, i * 30.0});
    const auto u = estimate_release_velocity(uniform, 1100.0);
    REQUIRE(u.has_value());
    CHECK(close_to(u->x, 1762.21511236793));
    CHECK(close_to(u->y, 1762.21511236793));
    // 后段才加速的甩动（峰值 + 末段加速度增益）
    const double xs[] = {0.0, 5.0, 10.0, 15.0, 20.0, 70.0, 120.0, 170.0, 220.0, 270.0, 300.0};
    std::vector<DragSample> accel;
    for (int i = 0; i <= 10; ++i)
        accel.push_back(DragSample{1000.0 + i * 10.0, xs[i], 0.0});
    const auto a = estimate_release_velocity(accel, 1100.0);
    REQUIRE(a.has_value());
    CHECK(close_to(a->x, 2991.552064538162));
    CHECK(close_to(a->y, 0.0));
    // 慢速斜向拖：仍在死区之上（523 px/s），不会被误判成温柔放下
    std::vector<DragSample> slow;
    for (int i = 0; i <= 10; ++i)
        slow.push_back(DragSample{1000.0 + i * 10.0, i * 4.0, i * 4.0});
    const auto s = estimate_release_velocity(slow, 1100.0);
    REQUIRE(s.has_value());
    CHECK(close_to(s->x, 370.15643809926826));
    CHECK(close_to(s->y, 370.15643809926826));
    // 直线慢拖（400px/s）在死区之下：nullopt
    std::vector<DragSample> straight_slow;
    for (int i = 0; i <= 10; ++i)
        straight_slow.push_back(DragSample{1000.0 + i * 10.0, i * 4.0, 0.0});
    CHECK(!estimate_release_velocity(straight_slow, 1100.0).has_value());
}

// 碰撞金标（等质量与 1:4 质量比）
TEST_CASE("behavior/parity/collision_golden", "[behavior][parity]") {
    const auto equal =
        collide_pet(PetCollider{0.0, 0.0, 100.0, 0.0, 100.0}, PetCollider{100.0, 0.0, 0.0, 0.0, 100.0});
    REQUIRE(equal.has_value());
    CHECK(equal->fvx == 0.25);
    CHECK(equal->hvx == 99.75);
    CHECK(equal->fvy == 0.0);
    CHECK(equal->hvy == 0.0);
    const auto mass =
        collide_pet(PetCollider{0.0, 0.0, 100.0, 0.0, 462.0}, PetCollider{500.0, -129.9375, 0.0, 0.0, 924.0});
    REQUIRE(mass.has_value());
    CHECK(mass->fvx == -59.6);
    CHECK(mass->hvx == 39.9);
}

// 几何金标：外接矩形空洞占比与逐屏 AABB
TEST_CASE("behavior/parity/geometry_golden", "[behavior][parity]") {
    CHECK(close_to(region_hole_ratio(areas()), 0.23721551596645252));
    CHECK(space().bounds[0].min_x == -144.375);
    CHECK(space().bounds[0].max_x == 2242.375);
    CHECK(space().bounds[0].max_y == 1132.125);
    CHECK(space().bounds[1].min_x == 2415.625);
    CHECK(space().bounds[1].min_y == -532.0);
    CHECK(space().bounds[1].max_x == 3477.375);
    CHECK(space().bounds[1].max_y == 1355.125);
    CHECK(close_to(kPetH, 259.875));
}
