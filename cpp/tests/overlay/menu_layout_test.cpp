// SPDX-License-Identifier: MIT
#include "dsh/pet/overlay/menu_layout.h"

#include <string>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace dsh::pet::overlay;
using Catch::Approx;

namespace {

std::vector<MenuItem> SampleItems() {
    return std::vector<MenuItem>{
        MenuItem{"Open settings", 1, true},
        MenuItem{"Reload", 2, true},
        MenuItem{"Quit", 3, false},
    };
}

MenuLayoutInput DefaultInput() {
    MenuLayoutInput input;
    input.anchor = dsh::platform::Point{10, 10};
    input.canvas = dsh::platform::Rect{0, 0, 800, 600};
    return input;
}

}  // namespace

TEST_CASE("empty_menu_list_is_not_visible") {
    const std::vector<MenuItem> items;
    const MenuLayout layout = LayoutMenu(items, DefaultInput(), FixedWidthMeasurer());
    REQUIRE_FALSE(layout.visible);
    REQUIRE(layout.rows.empty());
}

TEST_CASE("menu_panel_has_min_width_and_one_row_per_item") {
    const std::vector<MenuItem> items = SampleItems();
    const MenuLayoutInput input = DefaultInput();
    const MenuLayout layout = LayoutMenu(items, input, FixedWidthMeasurer());
    REQUIRE(layout.visible);
    REQUIRE(layout.rows.size() == 3);
    REQUIRE(layout.panel.w == 150);  // min-width（最短标签 + 内边距也不到 150）
    REQUIRE(layout.rowHeight == 30);
    REQUIRE(layout.panel.h == 8 + 3 * 30);
    REQUIRE(layout.panel.x == 10);
    REQUIRE(layout.panel.y == 10);
    REQUIRE(layout.firstRow == 0);
    REQUIRE(layout.hiddenRows == 0);
}

TEST_CASE("menu_rows_stack_in_order_inside_panel") {
    const std::vector<MenuItem> items = SampleItems();
    const MenuLayout layout = LayoutMenu(items, DefaultInput(), FixedWidthMeasurer());
    REQUIRE(layout.rows[0].rect.y == layout.panel.y + 4);
    REQUIRE(layout.rows[1].rect.y == layout.rows[0].rect.y + 30);
    REQUIRE(layout.rows[2].rect.y == layout.rows[1].rect.y + 30);
    REQUIRE(layout.rows[0].rect.x == layout.panel.x + 4);
    REQUIRE(layout.rows[0].actionId == 1);
    REQUIRE(layout.rows[2].enabled == false);
}

TEST_CASE("menu_hit_test_returns_action_id") {
    const std::vector<MenuItem> items = SampleItems();
    const MenuLayout layout = LayoutMenu(items, DefaultInput(), FixedWidthMeasurer());
    // 第一行中心
    REQUIRE(HitTestMenu(layout,
                        dsh::platform::Point{layout.rows[0].rect.x + 10, layout.rows[0].rect.y + 10}) == 1);
    REQUIRE(HitTestMenu(layout,
                        dsh::platform::Point{layout.rows[1].rect.x + 10, layout.rows[1].rect.y + 10}) == 2);
    // 面板外
    REQUIRE(HitTestMenu(layout, dsh::platform::Point{2, 2}) == -1);
    // 面板内的留白（panelPad）不算命中
    REQUIRE(HitTestMenu(layout, dsh::platform::Point{layout.panel.x + 1, layout.panel.y + 1}) == -1);
}

TEST_CASE("disabled_menu_row_is_not_clickable_but_reports_panel_hit") {
    const std::vector<MenuItem> items = SampleItems();
    const MenuLayout layout = LayoutMenu(items, DefaultInput(), FixedWidthMeasurer());
    const MenuHit hit = HitTestMenuDetail(
        layout, dsh::platform::Point{layout.rows[2].rect.x + 10, layout.rows[2].rect.y + 10});
    REQUIRE(hit.inPanel);
    REQUIRE(hit.rowIndex == 2);
    REQUIRE_FALSE(hit.enabled);
    REQUIRE(hit.actionId == -1);
}

TEST_CASE("menu_flips_left_and_up_near_canvas_edges") {
    const std::vector<MenuItem> items = SampleItems();
    MenuLayoutInput input = DefaultInput();
    input.anchor = dsh::platform::Point{795, 595};
    const MenuLayout layout = LayoutMenu(items, input, FixedWidthMeasurer());
    REQUIRE(layout.visible);
    REQUIRE(layout.panel.x + layout.panel.w <= 800 - 4);
    REQUIRE(layout.panel.y + layout.panel.h <= 600 - 4);
    REQUIRE(layout.panel.x >= 4);
    REQUIRE(layout.panel.y >= 4);
}

TEST_CASE("menu_is_clipped_to_clamp_rect_and_pages_by_scroll_rows") {
    std::vector<MenuItem> items;
    for (int i = 0; i < 20; ++i) {
        items.push_back(MenuItem{"item " + std::to_string(i), 100 + i, true});
    }
    MenuLayoutInput input;
    input.anchor = dsh::platform::Point{20, 20};
    input.canvas = dsh::platform::Rect{0, 0, 800, 600};
    input.clampRect = dsh::platform::Rect{0, 0, 800, 200};  // 只允许 200 高
    const MenuLayout page0 = LayoutMenu(items, input, FixedWidthMeasurer());
    REQUIRE(page0.visible);
    REQUIRE(page0.rowHeight == 30);
    REQUIRE(page0.rows.size() == 6);  // (200 - 8 - 8) / 30 = 6
    REQUIRE(page0.clipped);
    REQUIRE(page0.hiddenRows == 14);
    REQUIRE(page0.panel.y + page0.panel.h <= 200);

    input.scrollRows = 5;
    const MenuLayout page1 = LayoutMenu(items, input, FixedWidthMeasurer());
    REQUIRE(page1.firstRow == 5);
    REQUIRE(page1.rows[0].actionId == 105);
}

TEST_CASE("menu_labels_are_ellipsized_to_panel_width") {
    std::vector<MenuItem> items;
    items.push_back(MenuItem{"a very long menu label that cannot possibly fit in 240 px", 7, true});
    const MenuLayout layout = LayoutMenu(items, DefaultInput(), FixedWidthMeasurer());
    REQUIRE(layout.panel.w == 240);  // max-width
    const std::string ellipsis(kEllipsis);
    const std::string& label = layout.rows[0].label;
    REQUIRE(label.size() >= ellipsis.size());
    REQUIRE(label.compare(label.size() - ellipsis.size(), ellipsis.size(), ellipsis) == 0);
}

TEST_CASE("menu_highlight_marks_the_requested_row") {
    const std::vector<MenuItem> items = SampleItems();
    MenuLayoutInput input = DefaultInput();
    input.highlight = 1;
    const MenuLayout layout = LayoutMenu(items, input, FixedWidthMeasurer());
    REQUIRE_FALSE(layout.rows[0].highlighted);
    REQUIRE(layout.rows[1].highlighted);
    REQUIRE_FALSE(layout.rows[2].highlighted);
}
