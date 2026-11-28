// 多宠互撞的移植测试：旧版 physics.ts 的 collidePet（动量守恒 + 恢复系数 0.995）与
// 桌面 host 的 broker（跨窗碰撞的进程内版本）。
#include "dsh/pet/behavior/collision.hpp"

#include <cmath>
#include <string>

#include <catch2/catch_test_macros.hpp>

using namespace dsh::pet::behavior;

namespace {

bool close_to(double a, double b, double rel = 1e-9) {
    return std::abs(a - b) <= rel * std::max(std::abs(a), std::abs(b));
}

}  // namespace

// 等质量正撞：e=0.995 -> 飞行方几乎停下、被撞方几乎接过全部速度，动量守恒
TEST_CASE("behavior/collision/momentum_conserved_with_restitution_0995",
          "[behavior][collision] [port:collide]") {
    const PetCollider fly{0.0, 0.0, 100.0, 0.0, 100.0};
    const PetCollider hit{100.0, 0.0, 0.0, 0.0, 100.0};
    const auto res = collide_pet(fly, hit);
    REQUIRE(res.has_value());
    const double m = 100.0 * 100.0;
    INFO("fly=" << res->fvx << " hit=" << res->hvx);
    CHECK(close_to(res->fvx, 0.25));   // (1-e)/2 * v
    CHECK(close_to(res->hvx, 99.75));  // (1+e)/2 * v
    CHECK(close_to(m * fly.vx + m * hit.vx, m * res->fvx + m * res->hvx));
    // 等质量正撞的动能比 = (1 + e^2)/2（e^2 = 0.990025 -> 0.9950125，损失约 0.5%）
    const double before = m * fly.vx * fly.vx;
    const double after = m * res->fvx * res->fvx + m * res->hvx * res->hvx;
    CHECK(close_to(after / before, (1.0 + kPetBounceE * kPetBounceE) / 2.0, 1e-6));
}

// 质量 ∝ size^2：462 撞 924（质量 1:4）时被撞方只拿到 39.9，飞行方被弹回 -59.6
TEST_CASE("behavior/collision/mass_scales_with_size_squared", "[behavior][collision] [port:collide]") {
    // 体型不同 => 身体中心高度不同：把被撞方下移，让碰撞法向正好是 (1,0)
    const PetCollider fly{0.0, 0.0, 100.0, 0.0, 462.0};
    const PetCollider hit{500.0, -129.9375, 0.0, 0.0, 924.0};
    const auto res = collide_pet(fly, hit);
    REQUIRE(res.has_value());
    const double m1 = 462.0 * 462.0;
    const double m2 = 924.0 * 924.0;
    INFO("fly=" << res->fvx << " hit=" << res->hvx);
    CHECK(close_to(res->fvx, (m1 - kPetBounceE * m2) * 100.0 / (m1 + m2), 1e-9));
    CHECK(close_to(res->hvx, (1.0 + kPetBounceE) * m1 * 100.0 / (m1 + m2), 1e-9));
    CHECK(res->fvx < 0.0);  // 轻的一侧被弹回
    CHECK(close_to(m1 * fly.vx + m2 * hit.vx, m1 * res->fvx + m2 * res->hvx));
}

// 切向分量各自保留（无切向摩擦，切向能量无损）
TEST_CASE("behavior/collision/tangential_preserved", "[behavior][collision] [port:collide]") {
    // 法向 = (0,1)（只有纵向错位），切向 = x 分量
    const PetCollider fly{0.0, 0.0, 100.0, 200.0, 100.0};
    const PetCollider hit{0.0, 56.25, 0.0, 0.0, 100.0};
    const auto res = collide_pet(fly, hit);
    REQUIRE(res.has_value());
    CHECK(res->fvx == 100.0);  // 切向不变（逐位）
    CHECK(res->hvx == 0.0);
    CHECK(res->fvy < 200.0);  // 法向被重分配
    CHECK(res->hvy > 0.0);
}

// 正在分离（vrel <= 0）不再弹：避免重叠帧反复触发抖动
TEST_CASE("behavior/collision/separating_pair_ignored", "[behavior][collision] [port:collide]") {
    const PetCollider away{-100.0, 0.0, -100.0, 0.0, 100.0};
    const PetCollider still{0.0, 0.0, 0.0, 0.0, 100.0};
    CHECK(!collide_pet(away, still).has_value());
}

// 中心重合：无法定碰撞法向，跳过本帧（不产生 NaN 速度）
TEST_CASE("behavior/collision/coincident_centers_ignored", "[behavior][collision] [port:collide]") {
    const PetCollider a{0.0, 0.0, 100.0, 0.0, 100.0};
    const PetCollider b{0.0, 0.0, 0.0, 0.0, 100.0};
    CHECK(!collide_pet(a, b).has_value());
}

// broker：命中后写回被撞方速度并触发回调（旧版由主进程转发给目标窗口）
TEST_CASE("behavior/collision/broker_applies_momentum_to_target", "[behavior][collision] [port:broker]") {
    PetBody flyer{"a", 100.0, 0.0, 0.0, 0.0, 100.0, 0.0};
    PetBody target{"b", 100.0, 0.0, 20.0, 0.0, 0.0, 0.0};
    CollisionBroker broker;
    broker.add(&flyer);
    broker.add(&target);
    double cb_vx = 0.0;
    double cb_vy = 0.0;
    int hits = 0;
    broker.set_on_hit("b", [&](double vx, double vy) {
        cb_vx = vx;
        cb_vy = vy;
        ++hits;
    });
    const auto ev = broker.resolve(flyer);
    REQUIRE(ev.has_value());
    CHECK(ev->target_id == "b");
    CHECK(close_to(ev->hvx, target.vx));  // 直接写回同一份状态
    CHECK(close_to(ev->hvx, 99.75));
    CHECK(close_to(ev->fvx, 0.25));
    CHECK(hits == 1);
    CHECK(close_to(cb_vx, 99.75));
    CHECK(cb_vy == 0.0);
}

// 一帧只处理一次碰撞（避免连锁触发抖动）
TEST_CASE("behavior/collision/broker_only_one_hit_per_frame", "[behavior][collision] [port:broker]") {
    PetBody flyer{"a", 100.0, 0.0, 0.0, 0.0, 100.0, 0.0};
    PetBody first{"b", 100.0, 0.0, 20.0, 0.0, 0.0, 0.0};
    PetBody second{"c", 100.0, 0.0, 25.0, 0.0, 0.0, 0.0};
    CollisionBroker broker;
    broker.add(&flyer);
    broker.add(&first);
    broker.add(&second);
    const auto ev = broker.resolve(flyer);
    REQUIRE(ev.has_value());
    CHECK(ev->target_id == "b");  // 插入顺序第一个
    CHECK(second.vx == 0.0);      // 同帧不再处理第二个
}

// 自己、未挂载（size=0）与不重叠的宠物都跳过
TEST_CASE("behavior/collision/broker_skips_self_zero_size_and_far", "[behavior][collision] [port:broker]") {
    PetBody flyer{"a", 100.0, 0.0, 0.0, 0.0, 100.0, 0.0};
    PetBody unmounted{"b", 0.0, 0.0, 20.0, 0.0, 0.0, 0.0};
    PetBody far{"c", 100.0, 0.0, 5000.0, 0.0, 0.0, 0.0};
    CollisionBroker broker;
    broker.add(&flyer);
    broker.add(&unmounted);
    broker.add(&far);
    CHECK(!broker.resolve(flyer).has_value());
    // 注销后站场里只剩自己
    broker.remove("b");
    broker.remove("c");
    CHECK(broker.size() == 1);
    CHECK(!broker.resolve(flyer).has_value());
    broker.clear();
    CHECK(broker.size() == 0);
}

// 站场注册同 id 幂等（宠物重挂载时换指针、保留回调）
TEST_CASE("behavior/collision/broker_reregister_same_id", "[behavior][collision] [port:broker]") {
    PetBody flyer{"a", 100.0, 0.0, 0.0, 0.0, 100.0, 0.0};
    PetBody target{"b", 100.0, 0.0, 20.0, 0.0, 0.0, 0.0};
    CollisionBroker broker;
    broker.add(&flyer);
    broker.add(&target);
    broker.add(&target);
    CHECK(broker.size() == 2);
    int hits = 0;
    broker.set_on_hit("b", [&](double, double) { ++hits; });
    broker.add(&target);  // 重新挂载：回调不该丢
    CHECK(broker.resolve(flyer).has_value());
    CHECK(hits == 1);
}
