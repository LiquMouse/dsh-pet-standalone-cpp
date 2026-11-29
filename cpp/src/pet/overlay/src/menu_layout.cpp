// SPDX-License-Identifier: MIT
#include "dsh/pet/overlay/menu_layout.h"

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

platform::Rect UsableRect(const MenuLayoutInput& input) {
    const platform::Rect clamp = NonEmpty(input.clampRect) ? input.clampRect : input.canvas;
    if (!NonEmpty(input.canvas))
        return clamp;
    const platform::Rect both = IntersectRect(clamp, input.canvas);
    return NonEmpty(both) ? both : input.canvas;
}

}  // namespace

MenuLayout LayoutMenu(std::span<const MenuItem> items, const MenuLayoutInput& input,
                      const MeasureFn& measure) {
    MenuLayout layout;
    if (items.empty())
        return layout;  // 空列表 = 菜单关闭
    if (!NonEmpty(input.canvas))
        return layout;

    const MenuMetrics m = MeasureMenu(input.dpiScale);
    layout.fontPx = m.fontPx;
    layout.rowHeight = m.rowHeight;

    double widest = 0.0;
    for (const MenuItem& item : items) {
        widest = std::max(widest, static_cast<double>(MeasureOrApprox(measure, item.label, m.fontPx)));
    }
    double panelW = std::max(m.minWidth, widest + m.itemPadX * 2.0);
    panelW = std::min(panelW, m.maxWidth);

    const platform::Rect usable = UsableRect(input);
    const double inset = m.clampInset;
    const double maxPanelW = std::max(1.0, static_cast<double>(usable.w) - inset * 2.0);
    panelW = std::min(panelW, maxPanelW);

    const int rowHeight = std::max(1, RoundToInt(m.rowHeight));
    const int panelPad = std::max(0, RoundToInt(m.panelPad));
    double availableH = static_cast<double>(std::max(0, usable.h)) - inset * 2.0 - m.panelPad * 2.0;
    if (input.maxPanelHeight > 0) {
        availableH = std::min(availableH, static_cast<double>(input.maxPanelHeight) - m.panelPad * 2.0);
    }
    availableH = std::min(availableH, m.maxHeight - m.panelPad * 2.0);

    int rowsFit = static_cast<int>(std::floor(std::max(0.0, availableH) / static_cast<double>(rowHeight)));
    rowsFit = std::max(1, rowsFit);

    const int total = static_cast<int>(items.size());
    const int first = std::clamp(input.scrollRows, 0, std::max(0, total - 1));
    const int visibleCount = std::min(total - first, rowsFit);
    layout.firstRow = first;
    layout.hiddenRows = total - first - visibleCount;
    layout.clipped = layout.hiddenRows > 0 || first > 0;

    const double panelH = m.panelPad * 2.0 + static_cast<double>(visibleCount) * rowHeight;

    // 摆位：先试弹出点右下，右边装不下翻到左侧，下边装不下翻到上方，最后夹回可用区域。
    const double usableRight = static_cast<double>(usable.x + usable.w);
    const double usableBottom = static_cast<double>(usable.y + usable.h);
    double x = static_cast<double>(input.anchor.x);
    if (x + panelW + inset > usableRight)
        x = static_cast<double>(input.anchor.x) - panelW;
    x = std::clamp(x, static_cast<double>(usable.x) + inset,
                   std::max(static_cast<double>(usable.x) + inset, usableRight - panelW - inset));
    double y = static_cast<double>(input.anchor.y);
    if (y + panelH + inset > usableBottom)
        y = static_cast<double>(input.anchor.y) - panelH;
    y = std::clamp(y, static_cast<double>(usable.y) + inset,
                   std::max(static_cast<double>(usable.y) + inset, usableBottom - panelH - inset));

    layout.panel = platform::Rect{RoundToInt(x), RoundToInt(y), RoundToInt(panelW), RoundToInt(panelH)};
    if (layout.panel.w <= 0 || layout.panel.h <= 0)
        return MenuLayout{};

    const int rowLeft = layout.panel.x + panelPad;
    const int rowWidth = std::max(0, layout.panel.w - panelPad * 2);
    const int labelMaxWidth = std::max(0, rowWidth - RoundToInt(m.itemPadX) * 2);
    layout.rows.reserve(static_cast<std::size_t>(visibleCount));
    for (int i = 0; i < visibleCount; ++i) {
        const MenuItem& item = items[static_cast<std::size_t>(first + i)];
        MenuLayoutRow row;
        row.rect = platform::Rect{rowLeft, layout.panel.y + panelPad + i * rowHeight, rowWidth, rowHeight};
        row.label = EllipsizeLine(item.label, m.fontPx, static_cast<double>(labelMaxWidth), measure);
        row.actionId = item.actionId;
        row.enabled = item.enabled;
        row.highlighted = (first + i) == input.highlight;
        layout.rows.push_back(std::move(row));
    }
    layout.visible = true;
    return layout;
}

MenuHit HitTestMenuDetail(const MenuLayout& layout, platform::Point canvasPoint) {
    MenuHit hit;
    if (!layout.visible)
        return hit;
    const bool inPanel = canvasPoint.x >= layout.panel.x && canvasPoint.x < layout.panel.x + layout.panel.w &&
                         canvasPoint.y >= layout.panel.y && canvasPoint.y < layout.panel.y + layout.panel.h;
    if (!inPanel)
        return hit;
    hit.inPanel = true;
    // 行内上下留白（panelPad）与行下标的换算交给行矩形本身：直接遍历更稳（行高取整后个别行会差 1px）。
    for (std::size_t i = 0; i < layout.rows.size(); ++i) {
        const MenuLayoutRow& row = layout.rows[i];
        if (canvasPoint.x >= row.rect.x && canvasPoint.x < row.rect.x + row.rect.w &&
            canvasPoint.y >= row.rect.y && canvasPoint.y < row.rect.y + row.rect.h) {
            hit.rowIndex = static_cast<int>(i);
            hit.actionId = row.enabled ? row.actionId : -1;
            hit.enabled = row.enabled;
            return hit;
        }
    }
    return hit;
}

int HitTestMenu(const MenuLayout& layout, platform::Point canvasPoint) {
    return HitTestMenuDetail(layout, canvasPoint).actionId;
}

}  // namespace dsh::pet::overlay
