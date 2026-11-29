// SPDX-License-Identifier: MIT
#include "dsh/pet/overlay/tooltip_layout.h"

#include <algorithm>
#include <cmath>

#include "dsh/pet/overlay/compose_geometry.h"

namespace dsh::pet::overlay {
namespace {

int RoundToInt(double value) {
    return static_cast<int>(std::lround(value));
}

bool NonEmpty(const platform::Rect& r) {
    return r.w > 0 && r.h > 0;
}

float MeasureOrApprox(const MeasureFn& measure, const std::string& text, double fontPx) {
    if (text.empty())
        return 0.0f;
    if (!measure)
        return ApproximateWidth(text, fontPx);
    const float measured = measure(text, fontPx);
    return measured >= 0.0f ? measured : ApproximateWidth(text, fontPx);
}

std::string Trim(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end &&
           (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\n' || text[begin] == '\r')) {
        ++begin;
    }
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\n' ||
                           text[end - 1] == '\r')) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

}  // namespace

platform::Point PlaceTooltip(platform::Point cursor, int tipW, int tipH, const platform::Rect& bounds,
                             int gap) {
    // 逐条移植旧版 tooltipPlacement：右下优先 → 翻左 → 翻上 → 夹回 bounds。
    const int width = std::max(0, tipW);
    const int height = std::max(0, tipH);
    const int rightMax = bounds.x + bounds.w;
    const int bottomMax = bounds.y + bounds.h;
    const auto clampValue = [](int value, int lo, int hi) {
        return hi < lo ? lo : std::min(std::max(value, lo), hi);
    };
    int x = cursor.x + gap;
    if (x + width > rightMax)
        x = cursor.x - gap - width;
    x = clampValue(x, bounds.x, rightMax - width);
    int y = cursor.y + gap;
    if (y + height > bottomMax)
        y = cursor.y - gap - height;
    y = clampValue(y, bounds.y, bottomMax - height);
    return platform::Point{x, y};
}

TooltipLayout LayoutTooltip(const TooltipLayoutInput& input, const MeasureFn& measure) {
    TooltipLayout layout;
    const std::string text = Trim(input.text);
    if (text.empty())
        return layout;
    if (!NonEmpty(input.canvas))
        return layout;

    const double petWidth = input.petWidthPx > 0.0 ? input.petWidthPx : static_cast<double>(input.canvas.w);
    const TipMetrics m = MeasureTooltip(input.font, petWidth, input.dpiScale);
    layout.fontPx = m.fontPx;

    const int border = std::max(1, RoundToInt(m.borderPx));
    const int padX = RoundToInt(m.padX);
    const int padY = RoundToInt(m.padY);
    const double maxContent =
        std::max(1.0, m.maxWidth - static_cast<double>(padX) * 2.0 - static_cast<double>(border) * 2.0);
    layout.line = EllipsizeLine(text, m.fontPx, maxContent, measure);
    layout.truncated = layout.line != text;

    const double lineWidth = static_cast<double>(MeasureOrApprox(measure, layout.line, m.fontPx));
    const int panelW = std::max(1, RoundToInt(lineWidth) + padX * 2 + border * 2);
    const int panelH = std::max(1, RoundToInt(m.lineHeight) + padY * 2 + border * 2);

    // 可用范围 = 旧版「窗口 ∩ 光标所在屏的工作区」；调用方没给 clampRect 时退回画布。
    platform::Rect bounds =
        NonEmpty(input.clampRect) ? IntersectRect(input.clampRect, input.canvas) : input.canvas;
    if (!NonEmpty(bounds))
        bounds = input.canvas;
    const platform::Point origin =
        PlaceTooltip(input.cursor, panelW, panelH, bounds, std::max(0, RoundToInt(m.gap)));
    layout.panel = platform::Rect{origin.x, origin.y, panelW, panelH};
    layout.visible = true;
    return layout;
}

}  // namespace dsh::pet::overlay
