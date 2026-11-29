// SPDX-License-Identifier: MIT
// 文本折行/截断：测量用定宽桩（ASCII 0.5em、CJK 1em、空格 0.3em），断言可写成精确像素。
#include "dsh/pet/overlay/text_layout.h"

#include <string>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace dsh::pet::overlay;
using Catch::Approx;

namespace {

std::size_t CountLines(const WrapResult& result) {
    return result.lines.size();
}

bool EndsWithEllipsis(const std::string& text) {
    const std::string ellipsis(kEllipsis);
    return text.size() >= ellipsis.size() &&
           text.compare(text.size() - ellipsis.size(), ellipsis.size(), ellipsis) == 0;
}

}  // namespace

TEST_CASE("ascii_wraps_at_word_boundaries") {
    const MeasureFn measure = FixedWidthMeasurer();
    const WrapResult result = WrapText("hello world", 10.0, 40.0, 2, measure);
    REQUIRE(CountLines(result) == 2);
    REQUIRE_FALSE(result.truncated);
    REQUIRE(result.lines[0].text == "hello");
    REQUIRE(result.lines[1].text == "world");
    REQUIRE(result.widest == Approx(25.0f));
}

TEST_CASE("two_lines_are_capped_with_ellipsis") {
    const MeasureFn measure = FixedWidthMeasurer();
    const WrapResult result = WrapText("aa bb cc dd ee ff gg", 10.0, 40.0, 2, measure);
    REQUIRE(CountLines(result) == 2);
    REQUIRE(result.truncated);
    REQUIRE(result.lines.back().truncated);
    REQUIRE(EndsWithEllipsis(result.lines.back().text));
    // 任何一行都不许超出最大宽度（省略号也算在内）。
    for (const WrappedLine& line : result.lines)
        REQUIRE(line.width <= 40.0f);
}

TEST_CASE("long_single_word_is_hard_broken") {
    const MeasureFn measure = FixedWidthMeasurer();
    const WrapResult result = WrapText("abcdefghijkl", 10.0, 25.0, 1, measure);
    REQUIRE(CountLines(result) == 1);
    REQUIRE(result.truncated);
    REQUIRE(result.lines[0].text == "abcd" + std::string(kEllipsis));
    REQUIRE(result.lines[0].width <= 25.0f);
    // 两行预算时先硬断成两整行，再对尾巴加省略号。
    REQUIRE(CountLines(WrapText("abcdefghijkl", 10.0, 25.0, 2, measure)) == 2);
}

TEST_CASE("cjk_breaks_between_characters") {
    const MeasureFn measure = FixedWidthMeasurer();
    const WrapResult result = WrapText("\xE9\xB2\xB8\xE5\xA8\x98\xE6\xB5\x8B\xE8\xAF\x95", 10.0, 25.0, 2,
                                       measure);  // 鲸娘测试
    REQUIRE(CountLines(result) == 2);
    REQUIRE_FALSE(result.truncated);
    REQUIRE(result.lines[0].text == "\xE9\xB2\xB8\xE5\xA8\x98");  // 鲸娘
    REQUIRE(result.lines[1].text == "\xE6\xB5\x8B\xE8\xAF\x95");  // 测试
}

TEST_CASE("leading_and_trailing_spaces_are_trimmed") {
    const MeasureFn measure = FixedWidthMeasurer();
    REQUIRE(WrapText("  abc  ", 10.0, 100.0, 2, measure).lines[0].text == "abc");
    REQUIRE(WrapText("ab ", 10.0, 100.0, 2, measure).lines[0].text == "ab");
}

TEST_CASE("empty_text_produces_no_lines") {
    const MeasureFn measure = FixedWidthMeasurer();
    REQUIRE(WrapText("", 10.0, 100.0, 2, measure).lines.empty());
    REQUIRE(WrapText("   ", 10.0, 100.0, 2, measure).lines.empty());
    REQUIRE(WrapText("abc", 10.0, 0.0, 2, measure).lines.empty());
    REQUIRE(WrapText("abc", 10.0, 100.0, 0, measure).lines.empty());
}

TEST_CASE("single_line_ellipsize") {
    const MeasureFn measure = FixedWidthMeasurer();
    REQUIRE(EllipsizeLine("abcdef", 10.0, 25.0, measure) == "abcd" + std::string(kEllipsis));
    REQUIRE(EllipsizeLine("abc", 10.0, 100.0, measure) == "abc");
    // 连一个字都放不下时至少给出省略号，绝不返回空串。
    REQUIRE(EllipsizeLine("abc", 10.0, 1.0, measure) == std::string(kEllipsis));
}

TEST_CASE("approximate_width_handles_wide_and_narrow_text") {
    REQUIRE(ApproximateWidth("ab", 10.0) == Approx(10.0f));
    REQUIRE(ApproximateWidth("\xE9\xB2\xB8", 10.0) == Approx(10.0f));  // 鲸 = 1em
    REQUIRE(ApproximateWidth(" ", 10.0) == Approx(3.0f));              // 空格 = 0.3em
}
