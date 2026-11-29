// SPDX-License-Identifier: MIT
// 浮动菜单的几何与命中（纯逻辑）：面板摆位（贴边翻转 + 夹取）、行矩形、命中测试。
// 菜单项由调用方传入（本模块不读配置、不拼动作树）。
#pragma once

#include <span>
#include <string>
#include <vector>

#include <dsh/platform/dpi_geometry.h>

#include "dsh/pet/overlay/overlay_metrics.h"
#include "dsh/pet/overlay/text_layout.h"

namespace dsh::pet::overlay {

/// 一行可点项。actionId 由调用方定义（回调时原样返回），本模块只负责几何与命中。
struct MenuItem {
    std::string label;
    int actionId = 0;
    bool enabled = true;
};

struct MenuLayoutInput {
    platform::Point anchor;    // 弹出点（画布坐标，通常是右键光标）
    platform::Rect canvas;     // 画布（窗口局部坐标）
    platform::Rect clampRect;  // 允许占用区域（窗口 ∩ 屏幕，画布坐标）；空 = 用 canvas
    double dpiScale = 1.0;
    int highlight = -1;      // 高亮行下标（-1 = 无；鼠标悬停/键盘选中由调用方给）
    int scrollRows = 0;      // 首行偏移（行数超出一屏时由调用方翻页/滚动）
    int maxPanelHeight = 0;  // 0 = 由 clampRect 推导
};

struct MenuLayoutRow {
    platform::Rect rect;
    std::string label;  // 可能已按面板宽省略
    int actionId = 0;
    bool enabled = true;
    bool highlighted = false;
};

struct MenuLayout {
    bool visible = false;
    platform::Rect panel;
    std::vector<MenuLayoutRow> rows;
    double fontPx = 0;
    double rowHeight = 0;
    bool clipped = false;  // 行放不下一屏（调用方应滚动）
    int firstRow = 0;
    int hiddenRows = 0;
};

/// items 为空 → visible=false（菜单关闭）。
MenuLayout LayoutMenu(std::span<const MenuItem> items, const MenuLayoutInput& input,
                      const MeasureFn& measure);

/// 命中测试：返回被点中的行下标（-1 = 没命中任何行）。
struct MenuHit {
    int rowIndex = -1;
    int actionId = -1;
    bool inPanel = false;
    bool enabled = false;
};

MenuHit HitTestMenuDetail(const MenuLayout& layout, platform::Point canvasPoint);

/// 任务约定的简写：命中且可用 → 该行 actionId；否则 -1。
int HitTestMenu(const MenuLayout& layout, platform::Point canvasPoint);

}  // namespace dsh::pet::overlay
