// SPDX-License-Identifier: MIT
// 字号与度量口径必须与旧版 src/shared/fonts.ts 逐条对齐（数值断言写死，防止系数漂移）。
#include "dsh/pet/overlay/overlay_metrics.h"

#include <string>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace dsh::pet::overlay;
using Catch::Approx;

TEST_CASE("resolve_font_pixels_matches_legacy_anchor_462") {
    FontConfig font;
    const FontPixels px = ResolveFontPixels(font, 462.0);
    REQUIRE(px.bubble == Approx(0.0455 * 462.0).margin(0.0001));  // 21.021
    REQUIRE(px.tip == Approx(0.026 * 462.0).margin(0.0001));      // 12.012
}

TEST_CASE("font_size_ratio_and_follow_pet_scale_pixels") {
    FontConfig font;
    font.size = 42.0;  // 用户层字号 = 默认值 × 2
    const FontPixels doubled = ResolveFontPixels(font, 462.0);
    REQUIRE(doubled.bubble == Approx(42.042).margin(0.001));

    FontConfig pinned;
    pinned.followPet = false;
    // 关闭 followPet：字号固定在 462 宽的口径，与宠物大小无关。
    REQUIRE(ResolveFontPixels(pinned, 462.0).bubble == Approx(21.021).margin(0.001));
    REQUIRE(ResolveFontPixels(pinned, 1200.0).bubble == Approx(21.021).margin(0.001));
    // 但物理像素要乘 DPI：96 DPI = 1.0，144 DPI = 1.5。
    REQUIRE(ResolveFontPixels(pinned, 462.0, 1.5).bubble == Approx(21.021 * 1.5).margin(0.01));
}

TEST_CASE("invalid_font_config_never_yields_zero_or_nan") {
    FontConfig broken;
    broken.size = -5.0;
    const FontPixels negative = ResolveFontPixels(broken, 462.0);
    REQUIRE(negative.bubble == Approx(21.021).margin(0.001));
    broken.size = 0.0;
    REQUIRE(ResolveFontPixels(broken, 462.0).bubble == Approx(21.021).margin(0.001));
    FontConfig wide;
    REQUIRE(ResolveFontPixels(wide, 0.0).bubble > 0.0);
    REQUIRE(ResolveFontPixels(wide, 462.0, 0.0).bubble > 0.0);
}

TEST_CASE("bubble_max_height_matches_legacy_formula") {
    FontConfig font;
    const double f = 0.0455 * 462.0;
    const double expected = 0.4835 * 2.0 * f + 1.6 * f + 1.6 * 0.7692 * f + 7.4725 * f + 0.3736 * f;
    REQUIRE(BubbleMaxHeightPx(font, 462.0) == Approx(expected).margin(0.01));
    // 默认配置下旧版注释给出的实测值：约 245px。
    REQUIRE(BubbleMaxHeightPx(font, 462.0) == Approx(244.7).margin(1.0));
}

TEST_CASE("bubble_top_margin_is_195_for_default_pet") {
    FontConfig font;
    // 旧版注释：默认配置（462px 宠物 / 21px 字号）算出 195px。
    REQUIRE(BubbleTopMarginPx(font, 462.0) == Approx(195.0).margin(0.51));
    REQUIRE(BubbleTopMarginPx(font, 0.0) >= 0.0);
}

TEST_CASE("bubble_metrics_follow_legacy_css_coefficients") {
    FontConfig font;
    const BubbleMetrics m = MeasureBubble(font, 462.0);
    const double f = m.fontPx;
    REQUIRE(m.padX == Approx(0.6593 * f));
    REQUIRE(m.padY == Approx(0.4835 * f));
    REQUIRE(m.lineHeight == Approx(1.6 * f));
    REQUIRE(m.radius == Approx(0.7692 * f));
    REQUIRE(m.subFontPx == Approx(0.7692 * f));
    REQUIRE(m.tailHeight == Approx(0.3736 * f));
    REQUIRE(m.anchorInset == Approx(0.108 * 462.0));
    // 旧版 max-width:min(10.989×f, 100%)：10.989×0.0455 ≈ 0.5，即半个宠物宽。
    REQUIRE(m.maxContentWidth == Approx(0.5 * 462.0).margin(0.5));
    REQUIRE(m.maxContentWidth == Approx(10.989 * f).margin(0.01));
}

TEST_CASE("bubble_content_width_caps_at_half_pet_even_with_pinned_font") {
    FontConfig pinned;
    pinned.followPet = false;
    // 宠物只有 200 宽但字号固定：max-width 必须被 0.5×宠物宽 收口，否则气泡会顶出窗口。
    const BubbleMetrics m = MeasureBubble(pinned, 200.0);
    REQUIRE(m.maxContentWidth == Approx(100.0).margin(0.01));
}

TEST_CASE("menu_metrics_scale_with_dpi") {
    const MenuMetrics at96 = MeasureMenu(1.0);
    REQUIRE(at96.fontPx == Approx(13.0));
    REQUIRE(at96.lineHeight == Approx(19.5));
    REQUIRE(at96.rowHeight == Approx(30.0));  // ceil(5×2 + 19.5)
    REQUIRE(at96.minWidth == Approx(150.0));
    REQUIRE(at96.maxWidth == Approx(240.0));
    const MenuMetrics at144 = MeasureMenu(1.5);
    REQUIRE(at144.fontPx == Approx(19.5));
    REQUIRE(at144.rowHeight == Approx(45.0));  // ceil(7.5×2 + 29.25)
    REQUIRE(at144.minWidth == Approx(225.0));
}

TEST_CASE("tooltip_metrics_follow_pet_width_ratios") {
    FontConfig font;
    const TipMetrics m = MeasureTooltip(font, 462.0);
    REQUIRE(m.fontPx == Approx(12.012).margin(0.01));
    REQUIRE(m.padX == Approx(0.021 * 462.0));
    REQUIRE(m.padY == Approx(0.010 * 462.0));
    REQUIRE(m.gap == Approx(0.022 * 462.0));
    REQUIRE(m.maxWidth == Approx(0.8 * 462.0));
}

TEST_CASE("font_preset_mapping_covers_legacy_ids") {
    REQUIRE(std::string(FontFamilyForPreset("candy")).empty());
    REQUIRE(std::string(FontFamilyForPreset("yahei")) == "Microsoft YaHei");
    REQUIRE(std::string(FontFamilyForPreset("kaiti")) == "KaiTi");
    REQUIRE(std::string(FontFamilyForPreset("no-such-id")).empty());
}
