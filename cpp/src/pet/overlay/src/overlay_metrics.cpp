// SPDX-License-Identifier: MIT
#include "dsh/pet/overlay/overlay_metrics.h"

#include <algorithm>
#include <cmath>

namespace dsh::pet::overlay {
namespace {

double Positive(double value, double fallback) {
    return std::isfinite(value) && value > 0.0 ? value : fallback;
}

}  // namespace

FontPixels ResolveFontPixels(const FontConfig& font, double petWidthPx, double dpiScale) {
    const double ratio = std::isfinite(font.size) && font.size > 0.0 ? font.size / kDefaultFontSize : 1.0;
    const double dpi = Positive(dpiScale, 1.0);
    const double width = Positive(petWidthPx, kFontRefSize);
    // followPet=true：宠物宽度已是物理像素，width/462 里天然含 DPI 缩放；
    // followPet=false：字号固定在 462 宽的口径，必须显式乘 DPI 才是物理像素。
    const double scale = font.followPet ? width / kFontRefSize : dpi;
    FontPixels out;
    out.bubble = kBubbleFontBasePx * ratio * scale;
    out.tip = kTipFontBasePx * ratio * scale;
    return out;
}

BubbleMetrics MeasureBubble(const FontConfig& font, double petWidthPx, double dpiScale) {
    BubbleMetrics m;
    const double f = ResolveFontPixels(font, petWidthPx, dpiScale).bubble;
    const double width = Positive(petWidthPx, kFontRefSize);
    m.fontPx = f;
    m.lineHeight = 1.6 * f;
    m.padX = 0.6593 * f;
    m.padY = 0.4835 * f;
    m.radius = 0.7692 * f;
    m.subFontPx = 0.7692 * f;
    m.subLineHeight = 1.6 * m.subFontPx;
    m.minContentWidth = 5.7143 * f;
    // 旧版 max-width:min(calc(var(--f)*10.989), 100%)：10.989×0.0455 ≈ 0.5 → 半个宠物宽。
    m.maxContentWidth = std::min(10.989 * f, 0.5 * width);
    m.shadowDy = 0.1978 * f;
    m.shadowBlur = 0.7692 * f;
    m.tailHeight = 0.3736 * f;
    m.memeWidth = 7.4725 * f;
    m.memeMargin = 0.3736 * f;
    m.anchorInset = kBubbleOverlapRatio * width;
    return m;
}

double BubbleMaxHeightPx(const FontConfig& font, double petWidthPx, double dpiScale) {
    const BubbleMetrics m = MeasureBubble(font, petWidthPx, dpiScale);
    // 旧版 bubbleMaxHeightPx：内边距 + 主行 + 次要行 + 配图（宽 × 比例上限 1）+ 配图下边距。
    return m.padY * 2.0 + m.lineHeight + m.subLineHeight + m.memeWidth * 1.0 + m.memeMargin;
}

double BubbleTopMarginPx(const FontConfig& font, double petWidthPx, double dpiScale) {
    const BubbleMetrics m = MeasureBubble(font, petWidthPx, dpiScale);
    return std::max(0.0, std::ceil(BubbleMaxHeightPx(font, petWidthPx, dpiScale) - m.anchorInset));
}

TipMetrics MeasureTooltip(const FontConfig& font, double petWidthPx, double dpiScale) {
    TipMetrics m;
    const double width = Positive(petWidthPx, kFontRefSize);
    const double dpi = Positive(dpiScale, 1.0);
    m.fontPx = ResolveFontPixels(font, width, dpi).tip;
    m.lineHeight = 1.4 * m.fontPx;
    m.padX = 0.021 * width;
    m.padY = 0.010 * width;
    m.radius = 0.016 * width;
    m.gap = 0.022 * width;
    m.maxWidth = 0.8 * width;
    m.borderPx = std::max(1.0, std::round(dpi));
    return m;
}

MenuMetrics MeasureMenu(double dpiScale) {
    const double dpi = Positive(dpiScale, 1.0);
    MenuMetrics m;
    m.fontPx = 13.0 * dpi;
    m.lineHeight = 1.5 * m.fontPx;
    m.panelPad = 4.0 * dpi;
    m.itemPadX = 12.0 * dpi;
    m.itemPadY = 5.0 * dpi;
    m.rowHeight = std::ceil(m.itemPadY * 2.0 + m.lineHeight);
    m.minWidth = 150.0 * dpi;
    m.maxWidth = 240.0 * dpi;
    m.panelRadius = 8.0 * dpi;
    m.itemRadius = 6.0 * dpi;
    m.borderPx = std::max(1.0, std::round(dpi));
    m.clampInset = 4.0 * dpi;
    m.maxHeight = 460.0 * dpi;
    return m;
}

const char* FontFamilyForPreset(const std::string& presetId) {
    // 旧版 fonts.ts 的顺序：candy（内嵌）/ yahei / youyuan / kaiti / simsun / comic / system。
    // candy 返回空串：由合成器先试内嵌字体文件，失败再回落 kFallbackFontFamily。
    if (presetId == "candy")
        return "";
    if (presetId == "yahei")
        return "Microsoft YaHei";
    if (presetId == "youyuan")
        return "YouYuan";
    if (presetId == "kaiti")
        return "KaiTi";
    if (presetId == "simsun")
        return "SimSun";
    if (presetId == "comic")
        return "Comic Sans MS";
    if (presetId == "system")
        return "Segoe UI";
    // 未知 id：旧版 fontStackOf 也是「回退清单首项」，即 candy；这里同样返回空串让上层走内嵌/兜底。
    return "";
}

}  // namespace dsh::pet::overlay
