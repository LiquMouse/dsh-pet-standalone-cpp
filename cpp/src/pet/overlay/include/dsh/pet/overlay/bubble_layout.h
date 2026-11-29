// SPDX-License-Identifier: MIT
// 气泡几何（纯逻辑）：换行、两行截断、内边距、尾巴、配图框与画布夹取。
// 只算矩形与文本行，不碰任何绘制 API。
#pragma once

#include <string>
#include <vector>

#include <dsh/platform/dpi_geometry.h>

#include "dsh/pet/overlay/overlay_metrics.h"
#include "dsh/pet/overlay/text_layout.h"

namespace dsh::pet::overlay {

struct BubbleLayoutInput {
    std::string text;
    std::string subtext;     // 次要行（字号 0.7692f；余额/状态副标题）
    platform::Rect canvas;   // 画布（窗口局部坐标，通常是 screenClip = (0,0,w,h)）
    platform::Rect petRect;  // 宠物 stage 盒（窗口局部坐标，未含 bottomPad）
    int bottomPad = 0;       // 旧版 stage 的 translateY(bottomPad)，只把宠物图下移，不影响气泡锚点
    FontConfig font;
    double dpiScale = 1.0;
    double memeAspect = 0.0;  // 配图 宽/高；<= 0 = 不画配图（文件缺失时调用方传 0）
};

struct BubbleLayout {
    bool visible = false;
    bool hasMeme = false;
    bool truncated = false;  // 正文被截断（末尾有省略号）
    bool subTruncated = false;
    double fontPx = 0;
    double subFontPx = 0;
    BubbleMetrics metrics;
    platform::Rect panel;     // 圆角面板（含内边距）
    platform::Rect content;   // 内边距以内、配图与文本共用的内容块（左上角 = 内边距左上）
    platform::Rect textRect;  // 正文文本块（在配图下方；每行按 lineHeight 下移）
    platform::Rect meme;      // 配图框（hasMeme=false 时零尺寸）
    platform::Rect subRect;   // 次要行框（空串时零尺寸）
    platform::Rect tail;      // 尾巴三角的外接矩形（在面板下方，尖端朝下）
    std::vector<WrappedLine> lines;
    std::string subLine;
};

/// 空文本（正文与副行都空且无配图）→ visible=false（不画、不占位）。
BubbleLayout LayoutBubble(const BubbleLayoutInput& input, const MeasureFn& measure);

}  // namespace dsh::pet::overlay
