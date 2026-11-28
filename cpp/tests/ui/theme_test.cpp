// 主题与度量：DPI / 系统文本大小 / 高对比度 / 深色模式。
#include <dsh/ui/theme.h>

#include <catch2/catch_test_macros.hpp>

using dsh::ui::ClampInt;
using dsh::ui::ComputeMetrics;
using dsh::ui::ComputeTheme;
using dsh::ui::Rgb;
using dsh::ui::ScaleForDpi;
using dsh::ui::SystemColors;
using dsh::ui::Theme;
using dsh::ui::ThemeInputs;
using dsh::ui::ToColorRef;

TEST_CASE("metrics scale with dpi and system font size", "[theme]") {
    const auto at96 = ComputeMetrics(96, 12);
    REQUIRE(at96.bodyFontPx == 12);
    REQUIRE(at96.pad == 12);
    REQUIRE(at96.gap == 8);
    REQUIRE(at96.controlH == 24);
    REQUIRE(at96.titleFontPx == 16);

    const auto at192 = ComputeMetrics(192, 24);
    REQUIRE(at192.pad == 24);
    REQUIRE(at192.gap == 16);
    REQUIRE(at192.controlH == 48);
    REQUIRE(at192.titleFontPx == 31);

    // 文本大小变大（同 dpi）只影响字号与控件高度，不影响左右边距。
    const auto biggerText = ComputeMetrics(96, 20);
    REQUIRE(biggerText.pad == at96.pad);
    REQUIRE(biggerText.controlH > at96.controlH);
    REQUIRE(biggerText.titleFontPx > at96.titleFontPx);
}

TEST_CASE("metrics clamp extreme inputs", "[theme]") {
    const auto huge = ComputeMetrics(10000, 400);
    REQUIRE(huge.bodyFontPx == 48);
    REQUIRE(huge.titleFontPx == 62);
    REQUIRE(huge.pad == ScaleForDpi(12, 480));

    const auto tiny = ComputeMetrics(10, 1);
    REQUIRE(tiny.bodyFontPx == 11);
    REQUIRE(tiny.pad == ScaleForDpi(12, 72));
    REQUIRE(tiny.controlH >= tiny.bodyFontPx);
}

TEST_CASE("dpi scaling matches windows 100% baseline", "[theme]") {
    REQUIRE(ScaleForDpi(12, 96) == 12);
    REQUIRE(ScaleForDpi(12, 144) == 18);
    REQUIRE(ScaleForDpi(12, 192) == 24);
    REQUIRE(ClampInt(5, 0, 3) == 3);
    REQUIRE(ClampInt(-5, 0, 3) == 0);
}

TEST_CASE("high contrast uses system colors only", "[theme]") {
    ThemeInputs inputs;
    inputs.highContrast = true;
    inputs.darkMode = true;
    inputs.dpi = 96;
    inputs.bodyFontPx = 12;
    inputs.system.window = Rgb{0, 0, 0};
    inputs.system.windowText = Rgb{255, 255, 128};
    inputs.system.highlight = Rgb{0, 255, 0};
    inputs.system.highlightText = Rgb{0, 0, 0};
    inputs.system.grayText = Rgb{200, 200, 200};
    const Theme theme = ComputeTheme(inputs);
    REQUIRE(theme.highContrast);
    REQUIRE_FALSE(theme.dark);
    REQUIRE(theme.useSystemColors);
    REQUIRE(theme.window == inputs.system.window);
    REQUIRE(theme.text == inputs.system.windowText);
    REQUIRE(theme.accent == inputs.system.highlight);
    REQUIRE(theme.editBackground == inputs.system.window);
    REQUIRE(theme.metrics.radius == 0);
}

TEST_CASE("dark and light themes differ but stay readable", "[theme]") {
    ThemeInputs inputs;
    inputs.dpi = 96;
    inputs.bodyFontPx = 12;
    const Theme light = ComputeTheme(inputs);
    inputs.darkMode = true;
    const Theme dark = ComputeTheme(inputs);

    REQUIRE_FALSE(light.dark);
    REQUIRE(dark.dark);
    REQUIRE_FALSE(dark.useSystemColors);
    REQUIRE(light.window != dark.window);
    REQUIRE(dark.window.r < dark.text.r);
    REQUIRE(dark.editBackground != dark.window);
    REQUIRE(light.error != light.ok);
}

TEST_CASE("rgb converts to colorref byte order", "[theme]") {
    REQUIRE(ToColorRef(Rgb{1, 2, 3}) == 0x00030201u);
    REQUIRE(ToColorRef(Rgb{255, 255, 255}) == 0x00FFFFFFu);
}
