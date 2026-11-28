#include "dsh/ui/theme.h"

#include <algorithm>
#include <cmath>

namespace dsh::ui {

bool operator==(const Rgb& lhs, const Rgb& rhs) {
    return lhs.r == rhs.r && lhs.g == rhs.g && lhs.b == rhs.b;
}

bool operator!=(const Rgb& lhs, const Rgb& rhs) {
    return !(lhs == rhs);
}

std::uint32_t ToColorRef(const Rgb& color) {
    return static_cast<std::uint32_t>(color.r) | (static_cast<std::uint32_t>(color.g) << 8u) |
           (static_cast<std::uint32_t>(color.b) << 16u);
}

int ClampInt(int value, int lo, int hi) {
    return std::max(lo, std::min(value, hi));
}

int ScaleForDpi(int value, int dpi) {
    const int clampedDpi = ClampInt(dpi, 72, 480);
    const double scaled = static_cast<double>(value) * static_cast<double>(clampedDpi) / 96.0;
    return static_cast<int>(std::lround(scaled));
}

UiMetrics ComputeMetrics(int dpi, int bodyFontPx) {
    UiMetrics metrics;
    metrics.bodyFontPx = ClampInt(bodyFontPx, 11, 48);
    metrics.titleFontPx = ClampInt(static_cast<int>(std::lround(metrics.bodyFontPx * 1.3)),
                                   metrics.bodyFontPx + 2, 64);
    metrics.smallFontPx = std::max(10, static_cast<int>(std::lround(metrics.bodyFontPx * 0.85)));
    metrics.pad = std::max(6, ScaleForDpi(12, dpi));
    metrics.gap = std::max(4, ScaleForDpi(8, dpi));
    metrics.border = std::max(1, ScaleForDpi(1, dpi));
    metrics.radius = std::max(0, ScaleForDpi(4, dpi));
    metrics.controlH = std::max(metrics.bodyFontPx + ScaleForDpi(10, dpi), ScaleForDpi(24, dpi));
    metrics.buttonH = std::max(metrics.controlH, ScaleForDpi(28, dpi));
    metrics.rowH = std::max(metrics.controlH + ScaleForDpi(6, dpi), ScaleForDpi(32, dpi));
    metrics.listItemH = std::max(metrics.bodyFontPx + ScaleForDpi(8, dpi), ScaleForDpi(22, dpi));
    return metrics;
}

Theme ComputeTheme(const ThemeInputs& inputs) {
    Theme theme;
    theme.highContrast = inputs.highContrast;
    theme.dark = inputs.darkMode && !inputs.highContrast;
    theme.metrics = ComputeMetrics(inputs.dpi, inputs.bodyFontPx);

    if (inputs.highContrast) {
        // 高对比度：一律用系统色，绝不叠加自定义色调（否则会破坏用户选的高对比配色）。
        const SystemColors& system = inputs.system;
        theme.window = system.window;
        theme.panel = system.window;
        theme.text = system.windowText;
        theme.muted = (system.grayText == system.window) ? system.windowText : system.grayText;
        theme.accent = system.highlight;
        theme.accentText = system.highlightText;
        theme.editBackground = system.window;
        theme.editText = system.windowText;
        theme.border = system.windowText;
        theme.error = system.windowText;
        theme.ok = system.windowText;
        theme.useSystemColors = true;
        theme.metrics.radius = 0;
        return theme;
    }

    if (theme.dark) {
        theme.window = Rgb{31, 31, 31};
        theme.panel = Rgb{41, 42, 45};
        theme.text = Rgb{232, 234, 237};
        theme.muted = Rgb{154, 160, 166};
        theme.accent = Rgb{138, 180, 248};
        theme.accentText = Rgb{31, 31, 31};
        theme.editBackground = Rgb{45, 46, 49};
        theme.editText = Rgb{232, 234, 237};
        theme.border = Rgb{60, 64, 67};
        theme.error = Rgb{242, 139, 130};
        theme.ok = Rgb{129, 201, 149};
        return theme;
    }

    theme.window = Rgb{246, 247, 249};
    theme.panel = Rgb{255, 255, 255};
    theme.text = Rgb{31, 35, 40};
    theme.muted = Rgb{110, 119, 129};
    theme.accent = Rgb{43, 99, 255};
    theme.accentText = Rgb{255, 255, 255};
    theme.editBackground = Rgb{255, 255, 255};
    theme.editText = Rgb{31, 35, 40};
    theme.border = Rgb{208, 215, 222};
    theme.error = Rgb{209, 36, 47};
    theme.ok = Rgb{26, 127, 55};
    return theme;
}

}  // namespace dsh::ui
