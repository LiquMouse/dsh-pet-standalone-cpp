// SPDX-License-Identifier: MIT
// dsh-pet-ng platform: 置顶看门狗（纯判定，逐行对齐 legacy src/desktop/topmost-watchdog.js）。
//
// 【为什么需要】WS_EX_TOPMOST 只是样式位，不等于窗口真在「置顶带」；外部任何一次 z 序扰动
// （另一个置顶浮层、输入法候选、别的桌宠）都能让宠物永久沉底，而样式位依然是真 —— 用户侧表现
// 就是「宠物不见了，进程还活着」。旧版为此每秒判定一次、至多每 5 秒重钉一次。
//
// 【为什么重钉用 SetWindowPos】setAlwaysOnTop / SetAlwaysOnTop 最终就是
// SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)：
// 不移动、不缩放、不重绘、不抢焦点。moveTop()（HWND_TOP）对已沉底的窗口无效，不能当兜底。
#pragma once

namespace dsh::platform {

/// 看门狗节拍（ms）：多久判定一次。判定本身不碰窗口。
inline constexpr int kTopmostWatchdogTickMs = 1000;

/// 重新置顶的最小间隔（ms）：真正的 SetWindowPos 至多这么频繁。
inline constexpr int kTopmostReassertMs = 5000;

struct TopmostWatchdogState {
    long long nowMs = 0;
    long long lastAssertMs = 0;
    bool destroyed = false;
    bool visible = true;
    bool paused = false;
};

/// 这一拍要不要重新置顶。
/// 隐藏/销毁/暂停期间不钉（没意义或会干扰断言），时钟被回拨（elapsed < 0）按到点处理。
bool ShouldReassertTopmost(const TopmostWatchdogState& state);

}  // namespace dsh::platform
