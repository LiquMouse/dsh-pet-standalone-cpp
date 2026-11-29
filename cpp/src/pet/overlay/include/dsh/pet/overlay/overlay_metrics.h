// SPDX-License-Identifier: MIT
// 宠物层合成用的尺寸/字号口径（纯逻辑，无 Win32，可单测）。
//
// 系数来源（逐条对齐旧版，改一个数必须同步这里与 docs/spikes/overlay-compose.md）：
//   src/shared/fonts.ts  resolveFontPx / BUBBLE_METRICS / bubbleMaxHeightPx / bubbleTopMarginPx
//   src/desktop/index.html  .pet-bubble / .pet-bub-sub / ::after
//   src/shared/tooltip.ts   TOOLTIP_CSS + TOOLTIP_GAP_RATIO
//   src/shared/menu.ts      MENU_CSS
//
// 口径统一：**物理像素**。字号先按旧版 CSS 口径算出（DIP），再乘 DPI 缩放：
//   followPet=true 时宠物宽度已经是物理像素，宠物宽度 ÷ 462 里天然含了 DPI 缩放；
//   followPet=false 时按「固定在 462 宽的字号」算，必须显式乘 dpiScale 才是物理像素。
#pragma once

#include <string>

namespace dsh::pet::overlay {

/// 字号换算锚点（旧版 fonts.ts 的 FONT_REF_SIZE）= 内置 config.jsonc 的默认宠物宽度。
inline constexpr double kFontRefSize = 462.0;
/// 默认字号（旧版 DEFAULT_FONT.size；用户层字号相对它的倍率生效）。
inline constexpr double kDefaultFontSize = 21.0;
/// 基准宽度下的气泡正文字号 = 0.0455 × 462 ≈ 21.02。
inline constexpr double kBubbleFontBasePx = 0.0455 * kFontRefSize;
/// 基准宽度下的悬浮提示字号 = 0.026 × 462 ≈ 12.01。
inline constexpr double kTipFontBasePx = 0.026 * kFontRefSize;
/// 气泡底边探到宠物盒顶边下方的比例（旧版 .pet-bubble 的 bottom:calc(100% - size*0.108)）。
inline constexpr double kBubbleOverlapRatio = 0.108;

/// config.jsonc 的 font 段（拍平后的每只宠物一份）。
struct FontConfig {
    std::string family = "candy";
    double size = kDefaultFontSize;
    bool followPet = true;
};

struct FontPixels {
    double bubble = kBubbleFontBasePx;
    double tip = kTipFontBasePx;
};

/// 旧版 resolveFontPx：字号 = 基准px × (font.size ÷ 21) × (followPet ? 宠物宽 ÷ 462 : 1)。
/// 配置非法（字号非正 / 宽度非法）时按默认口径处理，绝不产出 0 或 NaN 字号。
FontPixels ResolveFontPixels(const FontConfig& font, double petWidthPx, double dpiScale = 1.0);

/// 气泡布局度量（em 语义，基准 = 气泡正文最终字号；全部为物理像素）。
struct BubbleMetrics {
    double fontPx = 0;
    double lineHeight = 0;       // 1.6 f
    double padX = 0;             // 0.6593 f
    double padY = 0;             // 0.4835 f
    double radius = 0;           // 0.7692 f
    double subFontPx = 0;        // 0.7692 f
    double subLineHeight = 0;    // 1.6 × subFontPx
    double minContentWidth = 0;  // 5.7143 f
    double maxContentWidth = 0;  // min(10.989 f, 0.5 × 宠物宽)
    double shadowDy = 0;         // 0.1978 f
    double shadowBlur = 0;       // 0.7692 f
    double tailHeight = 0;       // 0.3736 f（气泡尾巴，挂在面板下方）
    double memeWidth = 0;        // 7.4725 f
    double memeMargin = 0;       // 0.3736 f
    double anchorInset = 0;      // 0.108 × 宠物宽（气泡面板底边相对宠物盒顶边的下探量）
};

BubbleMetrics MeasureBubble(const FontConfig& font, double petWidthPx, double dpiScale = 1.0);

/// 旧版 bubbleMaxHeightPx：文本两行（主行 + 次要行）加一张配图的最大高度。
double BubbleMaxHeightPx(const FontConfig& font, double petWidthPx, double dpiScale = 1.0);

/// 旧版 bubbleTopMarginPx：窗口上边距至少要容得下整只气泡（= 最大高度 − 0.108×宠物宽）。
/// app 侧算 ComputeStageMetrics 的第二个参数就用它；返回向上取整的像素。
double BubbleTopMarginPx(const FontConfig& font, double petWidthPx, double dpiScale = 1.0);

/// 悬浮提示度量（旧版按宠物宽度取比例，不跟字号）。
struct TipMetrics {
    double fontPx = 0;      // resolveFontPx 的 tip
    double lineHeight = 0;  // 1.4 × fontPx
    double padX = 0;        // 0.021 × 宠物宽
    double padY = 0;        // 0.010 × 宠物宽
    double radius = 0;      // 0.016 × 宠物宽
    double gap = 0;         // 0.022 × 宠物宽（光标与提示框的间隙）
    double maxWidth = 0;    // 0.8 × 宠物宽（含内边距）
    double borderPx = 1.0;
};

TipMetrics MeasureTooltip(const FontConfig& font, double petWidthPx, double dpiScale = 1.0);

/// 浮动菜单度量（旧版 MENU_CSS 是固定 DIP：13px 字号 / 150~240 宽 / 4 内边距 / 行内边距 5×12）。
/// 全部乘 dpiScale 变成物理像素。
struct MenuMetrics {
    double fontPx = 0;
    double lineHeight = 0;   // 1.5 × fontPx
    double panelPad = 0;     // 4
    double itemPadX = 0;     // 12
    double itemPadY = 0;     // 5
    double rowHeight = 0;    // ceil(itemPadY*2 + lineHeight)
    double minWidth = 0;     // 150
    double maxWidth = 0;     // 240
    double panelRadius = 0;  // 8
    double itemRadius = 0;   // 6
    double borderPx = 1.0;
    double clampInset = 0;  // 4（面板离可用区域边缘的最小距离）
    double maxHeight = 0;   // min(460, 可用高度)
};

MenuMetrics MeasureMenu(double dpiScale = 1.0);

/// font.family 预设 id → 首选字体族名（DirectWrite 用；找不到时由调用方回落 Microsoft YaHei）。
/// 旧版 fonts.ts 的栈是 CSS 回退链，原生侧只取第一段可用的系统字体（candy 走内嵌字体文件）。
const char* FontFamilyForPreset(const std::string& presetId);

/// 旧版字体栈的兜底族（candy 的内嵌字体缺失 / 系统没有首选族时用）。
inline constexpr const char* kFallbackFontFamily = "Microsoft YaHei";

}  // namespace dsh::pet::overlay
