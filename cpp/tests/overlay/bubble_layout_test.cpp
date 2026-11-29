// SPDX-License-Identifier: MIT
#include "dsh/pet/overlay/bubble_layout.h"

#include <cmath>
#include <string>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace dsh::pet::overlay;
using Catch::Approx;

namespace {

BubbleLayoutInput DefaultInput() {
    BubbleLayoutInput input;
    input.canvas = dsh::platform::Rect{0, 0, 900, 700};
    input.petRect = dsh::platform::Rect{100, 200, 462, 259};
    input.text = "hi";
    return input;
}

bool EndsWithEllipsis(const std::string& text) {
    const std::string ellipsis(kEllipsis);
    return text.size() >= ellipsis.size() &&
           text.compare(text.size() - ellipsis.size(), ellipsis.size(), ellipsis) == 0;
}

}  // namespace

TEST_CASE("empty_bubble_is_not_visible") {
    BubbleLayoutInput input = DefaultInput();
    input.text.clear();
    input.subtext = "   ";
    const BubbleLayout layout = LayoutBubble(input, FixedWidthMeasurer());
    REQUIRE_FALSE(layout.visible);
    REQUIRE(layout.panel.w == 0);
}

TEST_CASE("bubble_tail_is_drawn_even_with_text_only") {
    const BubbleLayout layout = LayoutBubble(DefaultInput(), FixedWidthMeasurer());
    REQUIRE(layout.visible);
    REQUIRE(layout.lines.size() == 1);
    REQUIRE(layout.panel.w > 0);
    REQUIRE(layout.panel.h > 0);
    // 尾巴挂在面板正下方，尖端朝下：宽度 = 2×高度。
    REQUIRE(layout.tail.y == layout.panel.y + layout.panel.h);
    REQUIRE(layout.tail.w == layout.tail.h * 2);
    REQUIRE(layout.tail.h > 0);
}

TEST_CASE("bubble_panel_is_centred_on_pet_and_anchored_below_top") {
    BubbleLayoutInput input = DefaultInput();
    const BubbleLayout layout = LayoutBubble(input, FixedWidthMeasurer());
    const double petCenter = input.petRect.x + input.petRect.w / 2.0;
    const double panelCenter = layout.panel.x + layout.panel.w / 2.0;
    REQUIRE(panelCenter == Approx(petCenter).margin(1.5));
    // 旧版 .pet-bubble 的 bottom:calc(100% - size*0.108)：面板底边探到宠物盒顶边下方 0.108×宠物宽。
    const double expectedBottom = input.petRect.y + 0.108 * input.petRect.w;
    REQUIRE(static_cast<double>(layout.panel.y + layout.panel.h) == Approx(expectedBottom).margin(2.0));
}

TEST_CASE("bubble_content_width_is_capped_at_half_pet_width") {
    BubbleLayoutInput input = DefaultInput();
    input.text = "a very long sentence that certainly cannot fit into half of the pet width at all";
    const BubbleLayout layout = LayoutBubble(input, FixedWidthMeasurer());
    REQUIRE(layout.visible);
    REQUIRE(layout.lines.size() == 2);
    REQUIRE(layout.truncated);
    REQUIRE(EndsWithEllipsis(layout.lines.back().text));
    const double maxPanel = std::ceil(0.5 * input.petRect.w + layout.metrics.padX * 2.0);
    REQUIRE(static_cast<double>(layout.panel.w) <= maxPanel + 1.0);
    REQUIRE(layout.content.w <= static_cast<int>(std::ceil(layout.metrics.maxContentWidth)) + 1);
}

TEST_CASE("subtext_limits_main_text_to_one_line") {
    BubbleLayoutInput input = DefaultInput();
    input.text = "a very long sentence that certainly cannot fit into half of the pet width at all";
    input.subtext = "detail";
    const BubbleLayout layout = LayoutBubble(input, FixedWidthMeasurer());
    REQUIRE(layout.visible);
    REQUIRE(layout.lines.size() == 1);
    REQUIRE(layout.truncated);
    REQUIRE(layout.subLine == "detail");
    REQUIRE(layout.subRect.h > 0);
    // 次要行在正文下方。
    REQUIRE(layout.subRect.y >= layout.content.y);
}

TEST_CASE("meme_image_box_keeps_aspect_and_sits_above_text") {
    BubbleLayoutInput input = DefaultInput();
    input.memeAspect = 2.0;  // 宽:高 = 2:1
    const BubbleLayout layout = LayoutBubble(input, FixedWidthMeasurer());
    REQUIRE(layout.visible);
    REQUIRE(layout.hasMeme);
    REQUIRE(layout.meme.w > 0);
    REQUIRE(layout.meme.h == Approx(static_cast<double>(layout.meme.w) / 2.0).margin(1.5));
    REQUIRE(layout.meme.y == layout.content.y);
    // 正文文本块在配图下方（旧版 renderBubbleInto 先 appendChild(meme) 再 appendChild(row)）。
    REQUIRE(layout.textRect.y >= layout.meme.y + layout.meme.h);
    REQUIRE(layout.textRect.h >= static_cast<int>(layout.metrics.lineHeight) - 1);
    // 配图宽度不超过正文最大宽度。
    REQUIRE(static_cast<double>(layout.meme.w) <= layout.metrics.maxContentWidth + 1.0);
}

TEST_CASE("pet_rect_outside_canvas_is_clamped_not_crashing") {
    BubbleLayoutInput input = DefaultInput();
    input.canvas = dsh::platform::Rect{0, 0, 300, 200};
    input.petRect = dsh::platform::Rect{250, 150, 462, 259};  // 大半在画布外
    const BubbleLayout layout = LayoutBubble(input, FixedWidthMeasurer());
    REQUIRE(layout.visible);
    REQUIRE(layout.panel.x >= input.canvas.x);
    REQUIRE(layout.panel.y >= input.canvas.y);
    REQUIRE(layout.panel.x + layout.panel.w <= input.canvas.x + input.canvas.w);
    REQUIRE(layout.panel.y + layout.panel.h <= input.canvas.y + input.canvas.h);
    REQUIRE(layout.panel.w > 0);
    REQUIRE(layout.panel.h > 0);
}

TEST_CASE("bottom_pad_shifts_frame_not_bubble_anchor") {
    BubbleLayoutInput withPad = DefaultInput();
    withPad.bottomPad = 22;
    const BubbleLayout a = LayoutBubble(withPad, FixedWidthMeasurer());
    const BubbleLayout b = LayoutBubble(DefaultInput(), FixedWidthMeasurer());
    // bottomPad 只影响宠物图（合成器贴图时加），不影响气泡锚点。
    REQUIRE(a.panel == b.panel);
}
