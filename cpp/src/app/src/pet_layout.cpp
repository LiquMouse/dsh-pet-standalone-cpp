#include "dsh/app/pet_layout.h"

#include <algorithm>
#include <cmath>

namespace dsh::app {
namespace {

int RoundToInt(double value) {
    return static_cast<int>(std::lround(value));
}
int CeilToInt(double value) {
    return static_cast<int>(std::ceil(value));
}

}  // namespace

StageMetrics ComputeStageMetrics(double configSize, double bubbleTopDips) {
    StageMetrics metrics;
    metrics.size = configSize;
    metrics.height = configSize * kStageAspect;
    metrics.bottomPad = metrics.height * (kCanvasH - kFeetY) / kCanvasH;
    metrics.winH = metrics.height + metrics.bottomPad;
    const double m = configSize * kWindowMarginRatio;
    metrics.marginL = m;
    metrics.marginR = m;
    metrics.marginB = m;
    metrics.marginT = std::max(m, bubbleTopDips > 0 ? bubbleTopDips : 0.0);
    metrics.windowW = configSize + metrics.marginL + metrics.marginR;
    metrics.windowH = metrics.winH + metrics.marginT + metrics.marginB;
    return metrics;
}

std::optional<Corner> ParseCorner(std::string_view corner) {
    if (corner == "top-left")
        return Corner::kTopLeft;
    if (corner == "top-right")
        return Corner::kTopRight;
    if (corner == "bottom-left")
        return Corner::kBottomLeft;
    if (corner == "bottom-right")
        return Corner::kBottomRight;
    return std::nullopt;
}

const char* CornerName(Corner corner) {
    switch (corner) {
        case Corner::kTopLeft:
            return "top-left";
        case Corner::kTopRight:
            return "top-right";
        case Corner::kBottomLeft:
            return "bottom-left";
        case Corner::kBottomRight:
            return "bottom-right";
    }
    return "top-right";
}

PlacementResult PlacePet(const PlacementInput& input, const platform::MonitorDesc& monitor) {
    const double scale = input.dpiScale > 0 ? input.dpiScale : 1.0;
    const int width = CeilToInt(input.stage.windowW * scale);
    const int height = CeilToInt(input.stage.windowH * scale);
    const int offsetX = RoundToInt(input.marginX * scale);
    const int offsetY = RoundToInt(input.marginY * scale);

    const platform::Rect work = monitor.work;
    int x = work.x + offsetX;
    int y = work.y + offsetY;
    switch (input.corner) {
        case Corner::kTopLeft:
            break;
        case Corner::kTopRight:
            x = work.x + work.w - width - offsetX;
            break;
        case Corner::kBottomLeft:
            y = work.y + work.h - height - offsetY;
            break;
        case Corner::kBottomRight:
            x = work.x + work.w - width - offsetX;
            y = work.y + work.h - height - offsetY;
            break;
    }

    platform::Rect window{x, y, width, height};
    // DPI 取整后可能比工作区还大（超大宠物 / 极小屏）：夹回工作区，避免整只跑出屏外。
    const int clampedWidth = std::min(window.w, work.w);
    const int clampedHeight = std::min(window.h, work.h);
    window.w = clampedWidth;
    window.h = clampedHeight;
    window.x = std::clamp(window.x, work.x, work.x + work.w - clampedWidth);
    window.y = std::clamp(window.y, work.y, work.y + work.h - clampedHeight);

    platform::Rect pet{window.x + RoundToInt(input.stage.marginL * scale),
                       window.y + RoundToInt(input.stage.marginT * scale),
                       RoundToInt(input.stage.size * scale), RoundToInt(input.stage.height * scale)};
    return PlacementResult{window, pet};
}

}  // namespace dsh::app