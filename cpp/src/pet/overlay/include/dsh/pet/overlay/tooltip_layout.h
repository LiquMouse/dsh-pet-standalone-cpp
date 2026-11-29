// SPDX-License-Identifier: MIT
// 悬浮提示（纯逻辑）：单行短句 + 半透明底，位置夹在窗口内且不越出屏幕。
// 摆位公式逐条移植旧版 src/shared/tooltip.ts 的 tooltipPlacement。
#pragma once

#include <string>

#include <dsh/platform/dpi_geometry.h>

#include "dsh/pet/overlay/overlay_metrics.h"
#include "dsh/pet/overlay/text_layout.h"

namespace dsh::pet::overlay {

struct TooltipLayoutInput {
    std::string text;          // 单行；超宽按省略号截断
    platform::Point cursor;    // 光标（画布坐标）
    platform::Rect canvas;     // 画布（窗口局部坐标）
    platform::Rect clampRect;  // 窗口 ∩ 屏幕（画布坐标）；空 = 用 canvas
    FontConfig font;
    double petWidthPx = 0;
    double dpiScale = 1.0;
};

struct TooltipLayout {
    bool visible = false;
    platform::Rect panel;
    std::string line;
    bool truncated = false;
    double fontPx = 0;
};

TooltipLayout LayoutTooltip(const TooltipLayoutInput& input, const MeasureFn& measure);

/// 旧版 tooltipPlacement：优先光标右下，右边装不下翻左，下边装不下翻上，最后夹回 bounds。
/// bounds 由调用方给「窗口 ∩ 光标所在屏的工作区」，保证不越出屏幕也不会画到窗口外。
platform::Point PlaceTooltip(platform::Point cursor, int tipW, int tipH, const platform::Rect& bounds,
                             int gap);

}  // namespace dsh::pet::overlay
