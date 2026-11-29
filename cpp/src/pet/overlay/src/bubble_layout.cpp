// SPDX-License-Identifier: MIT
#include "dsh/pet/overlay/bubble_layout.h"

#include <algorithm>
#include <cmath>

#include "dsh/pet/overlay/compose_geometry.h"

namespace dsh::pet::overlay {
namespace {

int RoundToInt(double value) {
    return static_cast<int>(std::lround(value));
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

float MeasureOrApprox(const MeasureFn& measure, const std::string& text, double fontPx) {
    if (text.empty())
        return 0.0f;
    if (!measure)
        return ApproximateWidth(text, fontPx);
    const float measured = measure(text, fontPx);
    return measured >= 0.0f ? measured : ApproximateWidth(text, fontPx);
}

}  // namespace

BubbleLayout LayoutBubble(const BubbleLayoutInput& input, const MeasureFn& measure) {
    BubbleLayout layout;
    const double petWidth =
        input.petRect.w > 0 ? static_cast<double>(input.petRect.w) : static_cast<double>(input.canvas.w);
    layout.metrics = MeasureBubble(input.font, petWidth, input.dpiScale);
    const BubbleMetrics& m = layout.metrics;
    layout.fontPx = m.fontPx;
    layout.subFontPx = m.subFontPx;

    const std::string text = Trim(input.text);
    const std::string subtext = Trim(input.subtext);
    const bool hasMeme = input.memeAspect > 0.0;
    if (text.empty() && subtext.empty() && !hasMeme)
        return layout;  // 空文本：不画、不占位
    if (input.canvas.w <= 0 || input.canvas.h <= 0)
        return layout;

    layout.hasMeme = hasMeme;
    const double maxContent = std::max(1.0, m.maxContentWidth);

    // 行预算：有次要行时正文只占一行（合计两行，与 bubbleMaxHeightPx 的两行口径一致）。
    const int mainLines = subtext.empty() ? 2 : 1;
    WrapResult wrap;
    if (!text.empty())
        wrap = WrapText(text, m.fontPx, maxContent, mainLines, measure);
    layout.lines = wrap.lines;
    layout.truncated = wrap.truncated;

    // 配图在正文上方（旧版 renderBubbleInto 先 appendChild(meme) 再 appendChild(row)）。
    double memeW = 0.0;
    double memeH = 0.0;
    if (hasMeme) {
        memeW = std::min(m.memeWidth, maxContent);
        // 旧版 imgMaxRatio = 1：高度不超过宽度（内置表情包都是 ≥1:1 的方图）。
        memeH = memeW / std::max(input.memeAspect, 1.0);
    }

    double subWidth = 0.0;
    if (!subtext.empty()) {
        layout.subLine = EllipsizeLine(subtext, m.subFontPx, maxContent, measure);
        layout.subTruncated = layout.subLine != subtext;
        subWidth = static_cast<double>(MeasureOrApprox(measure, layout.subLine, m.subFontPx));
    }

    // 内容宽度：行宽 / 次要行 / 配图 取最大；有配图时不套 min-width（旧版 .has-img{min-width:0}）。
    double contentW = hasMeme ? memeW : m.minContentWidth;
    for (const WrappedLine& line : layout.lines) {
        contentW = std::max(contentW, static_cast<double>(line.width));
    }
    contentW = std::max(contentW, subWidth);
    contentW = std::max(contentW, memeW);
    contentW = std::min(contentW, maxContent);

    const double linesHeight = static_cast<double>(layout.lines.size()) * m.lineHeight;
    const double contentHeight =
        (hasMeme ? memeH + m.memeMargin : 0.0) + linesHeight + (subtext.empty() ? 0.0 : m.subLineHeight);
    double panelW = contentW + m.padX * 2.0;
    double panelH = contentHeight + m.padY * 2.0;

    // 锚点：面板底边 = 宠物盒顶边 + 0.108×宠物宽（legacy bottom:calc(100% - size*0.108)）。
    // 注意**不加 bottomPad**：旧版 stage 的 translateY 不影响气泡的定位基准（DOM transform 不改包含块）。
    const double centerX = static_cast<double>(input.petRect.x) + static_cast<double>(input.petRect.w) / 2.0;
    const double panelBottom = static_cast<double>(input.petRect.y) + m.anchorInset;
    double panelX = centerX - panelW / 2.0;
    double panelY = panelBottom - panelH;

    // 夹进画布（窗口上边距本应预留够，这里是防御：绝不画到窗口外，也绝不产出负尺寸）。
    panelW = std::min(panelW, static_cast<double>(input.canvas.w));
    panelH = std::min(panelH, static_cast<double>(input.canvas.h));
    const double left = input.canvas.x;
    const double top = input.canvas.y;
    const double right = static_cast<double>(input.canvas.x + input.canvas.w);
    const double bottom = static_cast<double>(input.canvas.y + input.canvas.h);
    panelX = std::clamp(panelX, left, std::max(left, right - panelW));
    panelY = std::clamp(panelY, top, std::max(top, bottom - panelH - m.tailHeight));

    layout.panel =
        platform::Rect{RoundToInt(panelX), RoundToInt(panelY), static_cast<int>(std::lround(panelW)),
                       static_cast<int>(std::lround(panelH))};
    if (layout.panel.w <= 0 || layout.panel.h <= 0)
        return BubbleLayout{};

    const int padX = RoundToInt(m.padX);
    const int padY = RoundToInt(m.padY);
    layout.content =
        platform::Rect{layout.panel.x + padX, layout.panel.y + padY, std::max(0, layout.panel.w - padX * 2),
                       std::max(0, layout.panel.h - padY * 2)};
    const int contentLeft = layout.content.x;
    const int contentWidth = std::max(0, RoundToInt(contentW));
    int cursorY = layout.content.y;

    if (hasMeme) {
        const int imageW = std::max(1, RoundToInt(memeW));
        const int imageH = std::max(1, RoundToInt(memeH));
        // 旧版 margin:0 auto → 水平居中。
        layout.meme = platform::Rect{contentLeft + (contentWidth - imageW) / 2, cursorY, imageW, imageH};
        cursorY += imageH + RoundToInt(m.memeMargin);
    }

    // 正文文本块：配图（若有）下方；行矩形不单独存，绘制时按 textRect 左上角 + i×lineHeight 下移。
    layout.textRect =
        platform::Rect{contentLeft, cursorY, contentWidth, std::max(1, RoundToInt(linesHeight))};
    if (!subtext.empty()) {
        const int subTop =
            layout.content.y + (hasMeme ? RoundToInt(memeH + m.memeMargin) : 0) + RoundToInt(linesHeight);
        layout.subRect =
            platform::Rect{contentLeft, subTop, contentWidth, std::max(1, RoundToInt(m.subLineHeight))};
    }

    const int tailSize = std::max(1, RoundToInt(m.tailHeight));
    layout.tail = platform::Rect{layout.panel.x + layout.panel.w / 2 - tailSize,
                                 layout.panel.y + layout.panel.h, tailSize * 2, tailSize};
    layout.visible = true;
    return layout;
}

}  // namespace dsh::pet::overlay
