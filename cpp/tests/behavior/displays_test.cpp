// 多显示器几何与逐屏抛掷的移植测试：逐条移植 src/shared/displays.test.ts 的 28 个用例
// （对照组见 docs/behavior-port.md）。用例名 ASCII，说明用注释。
//
// 布局：右倒 T 型双屏（副屏竖置在右，上下都超出主屏），两屏 DIP 空间严丝合缝（缝隙 0）。
// 关键性质：外接矩形里有 23.7% 的面积不属于任何显示器；旧实现以外接矩形为边界会把宠物
// 放进空洞（用户看不见），所以边界判定一律走工作区并集。
#include "dsh/pet/behavior/displays.hpp"

#include <cmath>
#include <limits>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "dsh/pet/behavior/motion.hpp"
#include "dsh/pet/behavior/physics.hpp"

#include "behavior_fixtures.hpp"

using namespace dsh::pet::behavior;
using dsh_behavior_test::areas;
using dsh_behavior_test::body_visible;
using dsh_behavior_test::JsLcg;
using dsh_behavior_test::kPetH;
using dsh_behavior_test::kSideAllow;
using dsh_behavior_test::kSize;
using dsh_behavior_test::main_screen;
using dsh_behavior_test::same_rect;
using dsh_behavior_test::settle;
using dsh_behavior_test::side_screen;
using dsh_behavior_test::space;

namespace {

PhysicsParams no_gravity() {
    PhysicsParams p;
    p.gravity = 0.0;
    return p;
}

constexpr double kDt = 1.0 / 60.0;

}  // namespace

// ===================== 并集几何（旧 displays.test.ts 第一组，5 条）=====================

// 外接矩形与实测一致，且含 23.7% 空洞
TEST_CASE("behavior/displays/union_hull_and_hole_ratio", "[behavior][displays] [port:union-geometry]") {
    const Rect hull = bounding_rect(areas());
    CHECK(hull.x == 0.0);
    CHECK(hull.y == -532.0);
    CHECK(hull.width == 3795.0);
    CHECK(hull.height == 2147.0);
    const double ratio = region_hole_ratio(areas());
    CHECK(std::abs(ratio - 0.237) < 0.001);
}

// 主屏上方/下方的空洞不属于任何显示器
TEST_CASE("behavior/displays/holes_not_covered", "[behavior][displays] [port:union-geometry]") {
    CHECK(rect_at_point(areas(), 1000.0, -100.0) == nullptr);      // 主屏正上方
    CHECK(rect_at_point(areas(), 1000.0, 1500.0) == nullptr);      // 主屏正下方
    const Rect* on_side = rect_at_point(areas(), 3000.0, -100.0);  // 同高度但在副屏 x 范围内：有屏
    REQUIRE(on_side != nullptr);
    CHECK(same_rect(*on_side, side_screen()));
    const Rect* on_main = rect_at_point(areas(), 1000.0, 700.0);
    REQUIRE(on_main != nullptr);
    CHECK(same_rect(*on_main, main_screen()));
}

// 缝隙为 0：主屏右缘的下一像素就是副屏
TEST_CASE("behavior/displays/seam_next_pixel", "[behavior][displays] [port:union-geometry]") {
    CHECK(index_at_point(areas(), 2559.0, 700.0) == 0);
    CHECK(index_at_point(areas(), 2560.0, 700.0) == 1);
}

// 空洞里的点被拉回最近的屏
TEST_CASE("behavior/displays/clamp_hole_to_nearest_screen", "[behavior][displays] [port:union-geometry]") {
    CHECK(nearest_index(areas(), 1000.0, -100.0) == 0);
    const Point p = clamp_point_to_region(areas(), 1000.0, -100.0);
    CHECK(rect_at_point(areas(), p.x, p.y) != nullptr);
    CHECK(p.x == 1000.0);
    CHECK(p.y == 0.0);
    // 已在并集内的点原样返回
    const Point q = clamp_point_to_region(areas(), 3000.0, -400.0);
    CHECK(q.x == 3000.0);
    CHECK(q.y == -400.0);
}

// translateRects 把屏幕坐标搬到视口相对坐标
TEST_CASE("behavior/displays/translate_rects_to_viewport", "[behavior][displays] [port:union-geometry]") {
    const Rect hull = bounding_rect(areas());
    const std::vector<Rect> local = translate_rects(areas(), -hull.x, -hull.y);
    REQUIRE(local.size() == 2);
    CHECK(same_rect(local[0], Rect{0.0, 532.0, 2560.0, 1392.0}));
    CHECK(same_rect(local[1], Rect{2560.0, 0.0, 1235.0, 2147.0}));
}

// ===================== 空洞是墙，屏缝不是（旧第二组，7 条）=====================

// 单块屏时 throw_step_region 与 throw_step 逐位一致
TEST_CASE("behavior/throw/single_screen_matches_throw_step", "[behavior][throw] [port:holes-are-walls]") {
    const std::vector<Rect> only{Rect{0.0, 0.0, 1920.0, 1080.0}};
    const ThrowSpace sp = make_throw_space(only, kSize, kSideAllow);
    const ThrowBounds bounds = throw_bounds(1920.0, 1080.0, kSize, kSideAllow);
    ThrowState a{300.0, 200.0, 1700.0, -900.0};
    ThrowState b = a;
    for (int i = 0; i < 600; ++i) {
        const StepResult ra = throw_step(a, kDt, bounds, kDefaultPhysics);
        const RegionStepResult rb = throw_step_region(b, kDt, sp, kDefaultPhysics);
        INFO("step " << i);
        REQUIRE(rb.x == ra.x);
        REQUIRE(rb.y == ra.y);
        REQUIRE(rb.vx == ra.vx);
        REQUIRE(rb.vy == ra.vy);
        REQUIRE(rb.bounced == ra.bounced);
        REQUIRE(rb.at_rest == ra.at_rest);
        a = ThrowState{ra.x, ra.y, ra.vx, ra.vy};
        b = ThrowState{rb.x, rb.y, rb.vx, rb.vy};
    }
}

// 主屏内向上甩：撞主屏天花板反弹，不飞进上方空洞
TEST_CASE("behavior/throw/ceiling_bounce_in_main_screen", "[behavior][throw] [port:holes-are-walls]") {
    ThrowState cur{1000.0, 200.0, 0.0, -2500.0};
    double min_y = std::numeric_limits<double>::infinity();
    for (int i = 0; i < 240; ++i) {
        const RegionStepResult r = throw_step_region(cur, kDt, space(), kDefaultPhysics);
        cur = ThrowState{r.x, r.y, r.vx, r.vy};
        min_y = std::min(min_y, r.y);
        INFO("step " << i);
        REQUIRE(r.screen == 0);  // 不该离开主屏
    }
    CHECK(min_y >= main_screen().y);
}

// 主屏内向右甩（高度在副屏范围内）：跨过屏缝进副屏，不被挡住
TEST_CASE("behavior/throw/cross_screen_seam_allowed", "[behavior][throw] [port:holes-are-walls]") {
    ThrowState cur{1800.0, 600.0, 4200.0, -900.0};
    bool reached_side = false;
    for (int i = 0; i < 600 && !reached_side; ++i) {
        const RegionStepResult r = throw_step_region(cur, kDt, space(), kDefaultPhysics);
        cur = ThrowState{r.x, r.y, r.vx, r.vy};
        if (r.screen == 1)
            reached_side = true;
    }
    CHECK(reached_side);
    // 之后随便怎么弹，最终落点仍须可见
    const auto end = settle(ThrowState{1800.0, 600.0, 4200.0, -900.0});
    INFO("landed at " << end.x << "," << end.y);
    CHECK(body_visible(end.x, end.y));
}

// 骑缝时不在两屏 AABB 的重叠盲区里逐帧对跳
TEST_CASE("behavior/throw/seam_blind_zone_no_jitter", "[behavior][throw] [port:holes-are-walls]") {
    const double lo = space().bounds[0].max_x;
    const double hi = space().bounds[1].min_x;
    INFO("lo=" << lo << " hi=" << hi);
    REQUIRE(hi > lo);  // 盲区应存在
    ThrowState cur{lo - 20.0, 600.0, 600.0, 0.0};
    for (int i = 0; i < 40; ++i) {
        const RegionStepResult r = throw_step_region(cur, kDt, space(), no_gravity());
        INFO("step " << i << " x=" << r.x);
        CHECK(r.bounced == false);
        CHECK(r.vx == 600.0);
        cur = ThrowState{r.x, r.y, r.vx, r.vy};
    }
    INFO("x after 40 frames = " << cur.x);
    CHECK(cur.x > hi);
}

// 副屏「超出主屏的上半段」向左甩：撞空洞的墙弹回，不飞进虚空
TEST_CASE("behavior/throw/void_wall_on_side_upper_half", "[behavior][throw] [port:holes-are-walls]") {
    ThrowState cur{2700.0, -400.0, -2600.0, 0.0};
    double min_x = std::numeric_limits<double>::infinity();
    for (int i = 0; i < 60; ++i) {
        const RegionStepResult r = throw_step_region(cur, kDt, space(), no_gravity());
        cur = ThrowState{r.x, r.y, r.vx, r.vy};
        min_x = std::min(min_x, r.x);
        INFO("step " << i << " at " << r.x << "," << r.y);
        REQUIRE(body_visible(r.x, r.y));
    }
    CHECK(min_x >= space().bounds[1].min_x);
}

// 任意方向乱甩 200 次，落点恒可见（旧实现会落进空洞）
TEST_CASE("behavior/throw/random_200_landings_visible", "[behavior][throw] [port:holes-are-walls]") {
    JsLcg rng(20260910.0);
    for (int i = 0; i < 200; ++i) {
        const bool from_side = rng.next() < 0.5;
        const Rect a = from_side ? side_screen() : main_screen();
        const double x = a.x + rng.next() * (a.width - kSize);
        const double y = a.y + rng.next() * (a.height - kPetH);
        const double vx = (rng.next() - 0.5) * 7000.0;
        const double vy = (rng.next() - 0.5) * 7000.0;
        const auto end = settle(ThrowState{x, y, vx, vy});
        INFO("attempt " << i << ": start " << x << "," << y << " -> " << end.x << "," << end.y);
        REQUIRE(body_visible(end.x, end.y));
    }
}

// ceilingBounce=false 时顶部仍可飞出，但只在有屏的一侧
TEST_CASE("behavior/throw/ceiling_bounce_disabled_still_visible",
          "[behavior][throw] [port:holes-are-walls]") {
    PhysicsParams no_ceil = kDefaultPhysics;
    no_ceil.ceiling_bounce = false;
    const auto end = settle(ThrowState{1000.0, 100.0, 0.0, -3000.0}, no_ceil);
    INFO("landed at " << end.x << "," << end.y);
    CHECK(body_visible(end.x, end.y));
}

// ===================== 任务栏条带不是墙，空洞仍是墙（旧第三组，5 条）=====================

namespace {

// 上下叠放双屏，任务栏在上屏底边（高 48）：上屏 workArea 底 1392 != 下屏顶 1440，
// 两块工作区之间隔一条 48px 条带——它属于上屏**面板**、不属于任何工作区。
const Rect kTopArea{0.0, 0.0, 2560.0, 1392.0};
const Rect kBottomArea{0.0, 1440.0, 2560.0, 1392.0};
const Rect kTopPanel{0.0, 0.0, 2560.0, 1440.0};
const Rect kBottomPanel{0.0, 1440.0, 2560.0, 1440.0};

const ThrowSpace& space_taskbar() {
    static const ThrowSpace s =
        make_throw_space({kTopArea, kBottomArea}, {kTopPanel, kBottomPanel}, kSize, kSideAllow);
    return s;
}

const ThrowSpace& space_taskbar_no_panels() {
    static const ThrowSpace s = make_throw_space({kTopArea, kBottomArea}, kSize, kSideAllow);
    return s;
}

}  // namespace

// 向下甩能穿过任务栏条带落到下屏
TEST_CASE("behavior/throw/taskbar_strip_passes_downward", "[behavior][throw] [port:panels]") {
    ThrowState cur{1000.0, 800.0, 0.0, 1300.0};
    bool reached_bottom = false;
    for (int i = 0; i < 900 && !reached_bottom; ++i) {
        const RegionStepResult r = throw_step_region(cur, kDt, space_taskbar(), kDefaultPhysics);
        cur = ThrowState{r.x, r.y, r.vx, r.vy};
        if (r.screen == 1)
            reached_bottom = true;
    }
    CHECK(reached_bottom);
    const auto end = settle(ThrowState{1000.0, 800.0, 0.0, 1300.0}, kDefaultPhysics, 2400, space_taskbar());
    CHECK(end.screen == 1);
    CHECK(end.y <= kBottomArea.y + kBottomArea.height - kPetH + 0.001);
    CHECK(end.y >= kBottomArea.y);
}

// 向上甩能穿过任务栏条带飞进上屏
TEST_CASE("behavior/throw/taskbar_strip_passes_upward", "[behavior][throw] [port:panels]") {
    ThrowState cur{1000.0, 2100.0, 0.0, -2300.0};
    bool reached_top = false;
    for (int i = 0; i < 900 && !reached_top; ++i) {
        const RegionStepResult r = throw_step_region(cur, kDt, space_taskbar(), kDefaultPhysics);
        cur = ThrowState{r.x, r.y, r.vx, r.vy};
        if (r.screen == 0)
            reached_top = true;
    }
    CHECK(reached_top);
}

// 同一布局但不传 panels（退化）：任务栏条带仍是墙（旧行为）
TEST_CASE("behavior/throw/no_panels_taskbar_is_wall", "[behavior][throw] [port:panels]") {
    ThrowState cur{1000.0, 800.0, 0.0, 1300.0};
    bool reached_bottom = false;
    for (int i = 0; i < 400 && !reached_bottom; ++i) {
        const RegionStepResult r = throw_step_region(cur, kDt, space_taskbar_no_panels(), kDefaultPhysics);
        cur = ThrowState{r.x, r.y, r.vx, r.vy};
        if (r.screen == 1)
            reached_bottom = true;
    }
    CHECK(reached_bottom == false);
    CHECK(cur.y <= kTopArea.y + kTopArea.height - kPetH + 1.0);
}

// 单屏 + 底部任务栏：面板探测不造成无限下坠，仍在工作区底反弹
TEST_CASE("behavior/throw/single_screen_taskbar_no_infinite_fall", "[behavior][throw] [port:panels]") {
    const std::vector<Rect> only_area{Rect{0.0, 0.0, 2560.0, 1392.0}};
    const std::vector<Rect> only_panel{Rect{0.0, 0.0, 2560.0, 1440.0}};
    const ThrowSpace sp = make_throw_space(only_area, only_panel, kSize, kSideAllow);
    const auto end = settle(ThrowState{1000.0, 500.0, 0.0, 900.0}, kDefaultPhysics, 2400, sp);
    CHECK(end.screen == 0);
    INFO("y=" << end.y);
    CHECK(end.y <= only_area[0].height - kPetH + 1.0);
}

// T 形布局（有 panels 但仍与工作区同形）：空洞仍然是墙
TEST_CASE("behavior/throw/t_shape_panels_equal_areas_hole_is_wall", "[behavior][throw] [port:panels]") {
    const ThrowSpace sp = make_throw_space(areas(), areas(), kSize, kSideAllow);
    ThrowState cur{2700.0, -400.0, -2600.0, 0.0};
    double min_x = std::numeric_limits<double>::infinity();
    for (int i = 0; i < 60; ++i) {
        const RegionStepResult r = throw_step_region(cur, kDt, sp, no_gravity());
        cur = ThrowState{r.x, r.y, r.vx, r.vy};
        min_x = std::min(min_x, r.x);
    }
    CHECK(min_x >= sp.bounds[1].min_x);
}

// ===================== 角落与漫游不进空洞（旧第四组，5 条）=====================

// 角落按外接矩形算会掉进空洞（旧行为），按主屏算则落在主屏内
TEST_CASE("behavior/motion/anchor_hull_corner_falls_in_hole", "[behavior][motion] [port:anchor]") {
    const Rect hull = bounding_rect(areas());
    AnchorParams common;
    common.corner = Corner::TopLeft;
    common.margin_x = 24.0;
    common.margin_y = 24.0;
    common.size = kSize;
    common.w = hull.width;
    common.h = hull.height;
    const Point old = anchor_pixel(common);
    CHECK(old.x == 24.0);
    CHECK(old.y == 24.0);
    // 旧角落（换算回屏幕坐标）落在空洞里
    CHECK(rect_at_point(areas(), old.x + hull.x + kSideAllow, old.y + hull.y + kPetH / 2.0) == nullptr);
    // 新行为：传主屏工作区
    common.area = &main_screen();
    const Point fixed = anchor_pixel(common);
    CHECK(fixed.x == 24.0);
    CHECK(fixed.y == 24.0);
    CHECK(body_visible(fixed.x, fixed.y));
}

// 四个角落传主屏后都落在主屏内
TEST_CASE("behavior/motion/anchor_four_corners_visible_on_main", "[behavior][motion] [port:anchor]") {
    const Corner corners[] = {Corner::TopLeft, Corner::TopRight, Corner::BottomLeft, Corner::BottomRight};
    for (const Corner corner : corners) {
        AnchorParams p;
        p.corner = corner;
        p.margin_x = 24.0;
        p.margin_y = 24.0;
        p.size = kSize;
        p.w = 0.0;
        p.h = 0.0;
        p.area = &main_screen();
        const Point at = anchor_pixel(p);
        INFO("corner " << static_cast<int>(corner) << " -> " << at.x << "," << at.y);
        REQUIRE(body_visible(at.x, at.y));
    }
}

// 漫游落点落在空洞里时返回 nullopt
TEST_CASE("behavior/motion/plan_move_into_hole_is_null", "[behavior][motion] [port:anchor]") {
    MovePlanParams p;
    p.cx = 2900.0;
    p.cy = -300.0;  // 主屏上方的高度：只有副屏在这条线上有像素
    p.w = 3795.0;
    p.h = 2147.0;
    p.distance = 600.0;
    p.margin = 24.0;
    p.half_w = kSize / 2.0;
    p.side_allow = kSideAllow;
    p.areas = &areas();
    p.dir = -1;
    CHECK(!plan_move(p).has_value());  // 从副屏往左走 600：走出副屏左缘进入空洞
    p.dir = 1;
    CHECK(plan_move(p).has_value());  // 往右走 600 仍在副屏内
}

// 同高度跨屏漫游允许（屏缝两侧都有屏，可以骑缝走过去）
TEST_CASE("behavior/motion/plan_move_same_height_cross_screen", "[behavior][motion] [port:anchor]") {
    MovePlanParams p;
    p.cx = 2300.0;
    p.cy = 700.0;  // 主屏与副屏都覆盖这条线
    p.w = 3795.0;
    p.h = 2147.0;
    p.dir = 1;
    p.distance = 500.0;
    p.margin = 24.0;
    p.half_w = kSize / 2.0;
    p.side_allow = kSideAllow;
    p.areas = &areas();
    const std::optional<MovePlan> plan = plan_move(p);
    REQUIRE(plan.has_value());
    CHECK(std::abs(plan->target_ratio * 3795.0 - 2800.0) < 1.0);
}

// 不传 areas 时退化为旧的单矩形判定
TEST_CASE("behavior/motion/plan_move_without_areas_legacy_bounds", "[behavior][motion] [port:anchor]") {
    MovePlanParams p;
    p.cx = 500.0;
    p.cy = 500.0;
    p.w = 1920.0;
    p.h = 1080.0;
    p.distance = 300.0;
    p.margin = 24.0;
    p.half_w = kSize / 2.0;
    p.side_allow = kSideAllow;
    p.dir = 1;
    CHECK(plan_move(p).has_value());
    p.cx = 100.0;
    p.dir = -1;
    CHECK(!plan_move(p).has_value());
}

// ===================== confineToScreen：锁定屏后屏缝也当墙（旧第五组，6 条）=====================

namespace {

// 起点取「屏缘内 1px + 朝缝初速」：一步就会越界，最能看清放行 / 反弹的分叉
ThrowState over_main_edge() {
    return ThrowState{space().bounds[0].max_x - 1.0, 300.0, 900.0, 0.0};
}

ThrowState over_side_edge() {
    return ThrowState{space().bounds[1].min_x + 1.0, 300.0, -900.0, 0.0};
}

}  // namespace

// 未锁定：缝外有屏 => 原样放行（现状不变）
TEST_CASE("behavior/throw/confine_unlocked_passes_seam", "[behavior][throw] [port:confine]") {
    const RegionStepResult right = throw_step_region(over_main_edge(), kDt, space(), kDefaultPhysics);
    INFO("x=" << right.x << " vx=" << right.vx);
    CHECK(right.x > space().bounds[0].max_x);
    CHECK(right.vx > 0.0);
    const RegionStepResult left = throw_step_region(over_side_edge(), kDt, space(), kDefaultPhysics);
    INFO("x=" << left.x << " vx=" << left.vx);
    CHECK(left.x < space().bounds[1].min_x);
    CHECK(left.vx < 0.0);
}

// 锁定主屏：同一初速被主屏右缘弹回，屏幕归属不变
TEST_CASE("behavior/throw/confine_locked_main_bounces", "[behavior][throw] [port:confine]") {
    const RegionStepResult r = throw_step_region(over_main_edge(), kDt, space(), kDefaultPhysics, 0);
    CHECK(r.x == space().bounds[0].max_x);
    CHECK(r.vx < 0.0);
    CHECK(r.screen == 0);
    CHECK(r.bounced == true);
}

// 锁定副屏：副屏左缘同样当墙（飞不回主屏）
TEST_CASE("behavior/throw/confine_locked_side_bounces", "[behavior][throw] [port:confine]") {
    const RegionStepResult r = throw_step_region(over_side_edge(), kDt, space(), kDefaultPhysics, 1);
    CHECK(r.x == space().bounds[1].min_x);
    CHECK(r.vx > 0.0);
    CHECK(r.screen == 1);
}

// 锁定索引越界（飞行途中拔掉显示器）=> 退回不锁定
TEST_CASE("behavior/throw/confine_locked_index_out_of_range", "[behavior][throw] [port:confine]") {
    const RegionStepResult r = throw_step_region(over_main_edge(), kDt, space(), kDefaultPhysics, 2);
    CHECK(r.x > space().bounds[0].max_x);
    CHECK(r.vx > 0.0);
}

// 单块屏：锁定与不锁定逐位一致（锁定对单屏无副作用）
TEST_CASE("behavior/throw/confine_single_screen_identical", "[behavior][throw] [port:confine]") {
    const std::vector<Rect> only{Rect{0.0, 0.0, 1920.0, 1080.0}};
    const ThrowSpace sp = make_throw_space(only, kSize, kSideAllow);
    ThrowState a{300.0, 200.0, 1700.0, -900.0};
    ThrowState b = a;
    for (int i = 0; i < 600; ++i) {
        const RegionStepResult ra = throw_step_region(a, kDt, sp, kDefaultPhysics);
        const RegionStepResult rb = throw_step_region(b, kDt, sp, kDefaultPhysics, 0);
        INFO("step " << i);
        REQUIRE(rb.x == ra.x);
        REQUIRE(rb.y == ra.y);
        REQUIRE(rb.vx == ra.vx);
        REQUIRE(rb.vy == ra.vy);
        a = ThrowState{ra.x, ra.y, ra.vx, ra.vy};
        b = ThrowState{rb.x, rb.y, rb.vx, rb.vy};
        if (ra.at_rest)
            break;
    }
}

// 锁定主屏：全力向右甩，全程不越过屏缝且落点可见
TEST_CASE("behavior/throw/confine_full_throw_stays_on_screen", "[behavior][throw] [port:confine]") {
    const auto end = settle(ThrowState{2000.0, 300.0, 3000.0, 0.0}, kDefaultPhysics, 4000, space(), 0);
    INFO("x=" << end.x << " y=" << end.y);
    CHECK(end.x <= space().bounds[0].max_x + 1e-6);
    CHECK(end.screen == 0);
    CHECK(body_visible(end.x, end.y));
}
