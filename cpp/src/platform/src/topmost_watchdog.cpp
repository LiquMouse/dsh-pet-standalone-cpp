// SPDX-License-Identifier: MIT
#include <dsh/platform/topmost_watchdog.h>

namespace dsh::platform {

bool ShouldReassertTopmost(const TopmostWatchdogState& state) {
    if (state.destroyed || !state.visible || state.paused)
        return false;
    const long long elapsed = state.nowMs - state.lastAssertMs;
    return !(elapsed >= 0 && elapsed < kTopmostReassertMs);
}

}  // namespace dsh::platform
