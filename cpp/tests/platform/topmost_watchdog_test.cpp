// SPDX-License-Identifier: MIT
// 置顶看门狗：节拍 1000ms、至多重钉间隔 5000ms、隐藏/销毁/暂停期间不钉。
// 常量与判定逐行对齐 legacy src/desktop/topmost-watchdog.js。
#include <catch2/catch_test_macros.hpp>
#include <dsh/platform/topmost_watchdog.h>

using dsh::platform::kTopmostReassertMs;
using dsh::platform::kTopmostWatchdogTickMs;
using dsh::platform::ShouldReassertTopmost;
using dsh::platform::TopmostWatchdogState;

namespace {

TopmostWatchdogState Visible(long long nowMs, long long lastAssertMs) {
    TopmostWatchdogState state;
    state.nowMs = nowMs;
    state.lastAssertMs = lastAssertMs;
    state.destroyed = false;
    state.visible = true;
    state.paused = false;
    return state;
}

}  // namespace

// 常量与旧版一致
TEST_CASE("topmost_constants_match_legacy", "[topmost]") {
    CHECK(kTopmostWatchdogTickMs == 1000);
    CHECK(kTopmostReassertMs == 5000);
}

// 到点重钉：恰好 5000ms 起钉
TEST_CASE("topmost_reassert_at_5000ms", "[topmost]") {
    CHECK(ShouldReassertTopmost(Visible(1000, 1000)) == false);  // 刚钉过
    CHECK(ShouldReassertTopmost(Visible(5999, 1000)) == false);  // 差 1ms
    CHECK(ShouldReassertTopmost(Visible(6000, 1000)) == true);   // 恰好 5000ms
    CHECK(ShouldReassertTopmost(Visible(6001, 1000)) == true);
    CHECK(ShouldReassertTopmost(Visible(60000, 1000)) == true);
}

// 时钟回拨按到点处理
TEST_CASE("topmost_negative_elapsed_reasserts", "[topmost]") {
    // elapsed < 0：旧实现同样返回 true（重钉无副作用，宁可多钉一次）
    CHECK(ShouldReassertTopmost(Visible(1000, 9000)) == true);
}

// 隐藏 / 销毁 / 暂停期间不钉
TEST_CASE("topmost_skips_hidden_destroyed_paused", "[topmost]") {
    TopmostWatchdogState hidden = Visible(60000, 1000);
    hidden.visible = false;
    CHECK(ShouldReassertTopmost(hidden) == false);

    TopmostWatchdogState destroyed = Visible(60000, 1000);
    destroyed.destroyed = true;
    CHECK(ShouldReassertTopmost(destroyed) == false);

    TopmostWatchdogState paused = Visible(60000, 1000);
    paused.paused = true;
    CHECK(ShouldReassertTopmost(paused) == false);
}

// 初始状态（lastAssert=0）会立刻钉一次
TEST_CASE("topmost_initial_state", "[topmost]") {
    CHECK(ShouldReassertTopmost(Visible(1, 0)) == false);  // 1ms 时还没到点
    CHECK(ShouldReassertTopmost(Visible(5000, 0)) == true);
}
