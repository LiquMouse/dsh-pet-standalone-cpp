// SPDX-License-Identifier: MIT
#include "dsh/pet/overlay/tooltip_layout.h"

#include <string>

#include <catch2/catch_test_macros.hpp>

using namespace dsh::pet::overlay;

namespace {

TooltipLayoutInput DefaultInput() {
    TooltipLayoutInput input;
    input.text = "pixel whale";
    input.cursor = dsh::platform::Point{100, 100};
    input.canvas = dsh::platform::Rect{0, 0, 400, 300};
    input.petWidthPx = 462.0;
    return input;
}

bool EndsWithEllipsis(const std::string& text) {
    const std::string ellipsis(kEllipsis);
    return text.size() >= ellipsis.size() &&
           text.compare(text.size() - ellipsis.size(), ellipsis.size(), ellipsis) == 0;
}

}  // namespace

TEST_CASE("empty_tooltip_is_not_visible") {
    TooltipLayoutInput input = DefaultInput();
    input.text = "   ";
    const TooltipLayout layout = LayoutTooltip(input, FixedWidthMeasurer());
    REQUIRE_FALSE(layout.visible);
}

TEST_CASE("tooltip_sits_below_right_of_cursor") {
    const TooltipLayoutInput input = DefaultInput();
    const TooltipLayout layout = LayoutTooltip(input, FixedWidthMeasurer());
    REQUIRE(layout.visible);
    REQUIRE(layout.panel.x > input.cursor.x);
    REQUIRE(layout.panel.y > input.cursor.y);
    REQUIRE(layout.panel.w > 0);
    REQUIRE(layout.panel.h > 0);
}

TEST_CASE("tooltip_flips_and_clamps_into_bounds") {
    const dsh::platform::Rect bounds{0, 0, 400, 300};
    const dsh::platform::Point placed = PlaceTooltip(dsh::platform::Point{395, 295}, 86, 29, bounds, 10);
    REQUIRE(placed.x == 299);  // 翻到光标左侧
    REQUIRE(placed.y == 256);  // 翻到光标上方
    REQUIRE(placed.x >= bounds.x);
    REQUIRE(placed.y >= bounds.y);
    REQUIRE(placed.x + 86 <= bounds.x + bounds.w);
    REQUIRE(placed.y + 29 <= bounds.y + bounds.h);
}

TEST_CASE("tooltip_is_clamped_by_screen_clip") {
    TooltipLayoutInput input = DefaultInput();
    input.cursor = dsh::platform::Point{180, 180};
    input.clampRect = dsh::platform::Rect{0, 0, 200, 200};  // 窗口 ∩ 屏幕
    const TooltipLayout layout = LayoutTooltip(input, FixedWidthMeasurer());
    REQUIRE(layout.visible);
    REQUIRE(layout.panel.x >= 0);
    REQUIRE(layout.panel.y >= 0);
    REQUIRE(layout.panel.x + layout.panel.w <= 200);
    REQUIRE(layout.panel.y + layout.panel.h <= 200);
}

TEST_CASE("long_tooltip_text_is_ellipsized_to_one_line") {
    TooltipLayoutInput input = DefaultInput();
    input.text = std::string(300, 'a');
    const TooltipLayout layout = LayoutTooltip(input, FixedWidthMeasurer());
    REQUIRE(layout.visible);
    REQUIRE(layout.truncated);
    REQUIRE(EndsWithEllipsis(layout.line));
    REQUIRE(layout.panel.w <= static_cast<int>(0.8 * 462.0) + 2);
}

TEST_CASE("tooltip_with_tiny_canvas_does_not_overflow") {
    TooltipLayoutInput input = DefaultInput();
    input.canvas = dsh::platform::Rect{0, 0, 40, 20};
    input.cursor = dsh::platform::Point{30, 15};
    const TooltipLayout layout = LayoutTooltip(input, FixedWidthMeasurer());
    REQUIRE(layout.visible);
    REQUIRE(layout.panel.w > 0);
    REQUIRE(layout.panel.h > 0);
}
