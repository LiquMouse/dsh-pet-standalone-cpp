#include "dsh/app/pet_layout.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using dsh::app::ComputeStageMetrics;
using dsh::app::Corner;
using dsh::app::PlacementInput;
using dsh::app::PlacePet;
using dsh::platform::MonitorDesc;

namespace {

MonitorDesc Monitor(int x, int y, int w, int h, int workH, unsigned dpi, bool primary) {
    MonitorDesc monitor;
    monitor.bounds = {x, y, w, h};
    monitor.work = {x, y, w, workH};
    monitor.dpi = dpi;
    monitor.primary = primary;
    return monitor;
}

}  // namespace

TEST_CASE("stage_metrics_match_legacy_default_pet") {
    const auto metrics = ComputeStageMetrics(462.0, 195.0);
    REQUIRE(metrics.size == Catch::Approx(462.0));
    REQUIRE(metrics.height == Catch::Approx(259.875));
    REQUIRE(metrics.bottomPad == Catch::Approx(21.65625));
    REQUIRE(metrics.winH == Catch::Approx(281.53125));
    REQUIRE(metrics.marginL == Catch::Approx(231.0));
    REQUIRE(metrics.marginT == Catch::Approx(231.0));
    REQUIRE(metrics.windowW == Catch::Approx(924.0));
    REQUIRE(metrics.windowH == Catch::Approx(743.53125));
}

TEST_CASE("bubble_margin_wins_when_larger_than_half_pet") {
    // 关掉 followPet 时字号固定，气泡可能比半只宠物还高：上边距取气泡高度（旧版 bubbleTopMarginPx 语义）。
    const auto metrics = ComputeStageMetrics(200.0, 260.0);
    REQUIRE(metrics.marginT == Catch::Approx(260.0));
    REQUIRE(metrics.marginL == Catch::Approx(100.0));
    REQUIRE(metrics.windowH == Catch::Approx(200.0 * 9.0 / 16.0 * 13.0 / 12.0 + 260.0 + 100.0));
}

TEST_CASE("placement_scales_to_150_percent_monitor") {
    const auto metrics = ComputeStageMetrics(462.0, 0.0);
    PlacementInput input;
    input.stage = metrics;
    input.corner = Corner::kTopRight;
    input.marginX = 24.0;
    input.marginY = 100.0;
    input.dpiScale = 1.5;
    const auto result = PlacePet(input, Monitor(0, 0, 2560, 1600, 1528, 144, true));
    // 窗口宽 924 × 1.5 = 1386；高 ceil(743.53125 × 1.5) = 1116（比 spike 的 1115 多 1 个透明像素，
    // 取整策略写死在 pet_layout.h：尺寸向上取整，宁可多留透明边也不裁掉宠物）。
    REQUIRE(result.window.w == 1386);
    REQUIRE(result.window.h == 1116);
    REQUIRE(result.window.x == 2560 - 1386 - 36);
    REQUIRE(result.window.y == 150);
    REQUIRE(result.pet.w == 693);
    REQUIRE(result.pet.h == 390);
    REQUIRE(result.pet.x - result.window.x == 347);
    REQUIRE(result.pet.y - result.window.y == 347);
}

TEST_CASE("placement_honours_all_four_corners") {
    const auto metrics = ComputeStageMetrics(462.0, 0.0);
    const auto monitor = Monitor(0, 0, 1920, 1080, 1040, 96, true);
    PlacementInput input;
    input.stage = metrics;
    input.dpiScale = 1.0;

    input.corner = Corner::kTopLeft;
    auto topLeft = PlacePet(input, monitor);
    REQUIRE(topLeft.window.x == 0);
    REQUIRE(topLeft.window.y == 0);

    input.corner = Corner::kTopRight;
    auto topRight = PlacePet(input, monitor);
    REQUIRE(topRight.window.x == 1920 - 924);
    REQUIRE(topRight.window.y == 0);

    input.corner = Corner::kBottomLeft;
    auto bottomLeft = PlacePet(input, monitor);
    REQUIRE(bottomLeft.window.x == 0);
    REQUIRE(bottomLeft.window.y == 1040 - 744);

    input.corner = Corner::kBottomRight;
    auto bottomRight = PlacePet(input, monitor);
    REQUIRE(bottomRight.window.x == 1920 - 924);
    REQUIRE(bottomRight.window.y == 1040 - 744);
}

TEST_CASE("placement_clamps_oversized_pet_into_work_area") {
    const auto metrics = ComputeStageMetrics(4000.0, 0.0);
    PlacementInput input;
    input.stage = metrics;
    input.corner = Corner::kBottomRight;
    input.dpiScale = 1.0;
    const auto result = PlacePet(input, Monitor(0, 0, 1920, 1080, 1040, 96, true));
    REQUIRE(result.window.w == 1920);
    REQUIRE(result.window.h == 1040);
    REQUIRE(result.window.x == 0);
    REQUIRE(result.window.y == 0);
}

TEST_CASE("corner_parsing_accepts_only_legacy_values") {
    REQUIRE(dsh::app::ParseCorner("top-left") == Corner::kTopLeft);
    REQUIRE(dsh::app::ParseCorner("top-right") == Corner::kTopRight);
    REQUIRE(dsh::app::ParseCorner("bottom-left") == Corner::kBottomLeft);
    REQUIRE(dsh::app::ParseCorner("bottom-right") == Corner::kBottomRight);
    REQUIRE_FALSE(dsh::app::ParseCorner("center").has_value());
    REQUIRE_FALSE(dsh::app::ParseCorner("").has_value());
}