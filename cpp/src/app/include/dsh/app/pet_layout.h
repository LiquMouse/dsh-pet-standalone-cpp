// SPDX-License-Identifier: MIT
// 宠物窗口几何（纯逻辑，无 Win32，可单测）。
//
// 口径与旧版逐条对齐（src/desktop/sprite.js + src/shared/constants.ts + src/shared/fonts.ts）：
//   舞台高 height      = size * 9/16
//   脚底垫高 bottomPad = height * (CANVAS_H - FEET_Y) / CANVAS_H   （CANVAS_H=360, FEET_Y=330）
//   winH               = height + bottomPad
//   四边余量 m         = size * WINDOW_MARGIN_RATIO（0.5）；上边距 takes max(m, bubbleTopMarginPx)
//   窗口               = size + 2m 宽，winH + t + b 高；宠物盒在窗口内 (m, t)
//
// 旧版用 CSS 像素（DIP）算窗口，再由 Chromium 按屏缩放；原生版按 Per-Monitor V2 直接算物理像素：
// 配置尺寸 × 屏缩放 = 物理尺寸（与 legacy petScale 的可观察结果一致）。
#pragma once

#include <optional>
#include <string_view>

#include <dsh/platform/dpi_geometry.h>

namespace dsh::app {

inline constexpr double kWindowMarginRatio = 0.5;
inline constexpr double kStageAspect = 9.0 / 16.0;
inline constexpr double kCanvasH = 360.0;
inline constexpr double kFeetY = 330.0;

/// 输出矩形的取整策略：位置四舍五入到最近像素，尺寸向上取整（宁可多一个透明像素，
/// 也不要因为取整把宠物右/下边缘裁掉）。
struct StageMetrics {
    double size = 0;
    double height = 0;
    double bottomPad = 0;
    double winH = 0;
    double marginL = 0;
    double marginT = 0;
    double marginR = 0;
    double marginB = 0;
    double windowW = 0;
    double windowH = 0;
};

/// configSize：配置里的 size（旧版 CSS 像素）；bubbleTopDips：该宠物字号算出的气泡最小上边距
/// （旧版 src/shared/fonts.ts 的 bubbleTopMarginPx，传 0 表示不预留气泡空间）。
StageMetrics ComputeStageMetrics(double configSize, double bubbleTopDips);

enum class Corner { kTopLeft, kTopRight, kBottomLeft, kBottomRight };

/// 解析 position.corner（只接受旧版四种值；其余返回 nullopt，由调用方告警并回落 top-right）。
std::optional<Corner> ParseCorner(std::string_view corner);
const char* CornerName(Corner corner);

struct PlacementInput {
    StageMetrics stage;
    Corner corner = Corner::kTopRight;
    double marginX = 0;  // 配置像素（DIP）
    double marginY = 0;
    double dpiScale = 1.0;  // 目标显示器缩放（96 DPI = 1.0）
};

struct PlacementResult {
    platform::Rect window;  // 物理像素
    platform::Rect pet;     // 物理像素（窗口内宠物盒的屏幕坐标）
};

/// 把一只宠物放到目标显示器工作区的指定角落，并夹回工作区（尺寸超出时取工作区尺寸）。
PlacementResult PlacePet(const PlacementInput& input, const platform::MonitorDesc& monitor);

}  // namespace dsh::app