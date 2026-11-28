// 主题与度量：把“系统状态 + DPI + 系统文本大小”折算成颜色与像素尺寸。
//
// 纯函数（不碰 HWND / HDC），窗口层只负责把结果应用上去。三条硬规则的落点：
//   1) 高对比度优先：SystemParametersInfo(SPI_GETHIGHCONTRAST) 查询后走系统色，不自造配色；
//   2) 深色模式：DwmSetWindowAttribute(DWMWA_USE_IMMERSIVE_DARK_MODE) 可用则用，配色来自这里；
//   3) DPI / 系统文本大小：字号取系统 NONCLIENTMETRICS 的 lfMessageFont（已随“文本大小”变化），
//      其余边距与行高按 GetDpiForWindow 的 dpi 缩放，绝不用 GetSystemMetrics 的假值。
#pragma once

#include <cstdint>

namespace dsh::ui {

struct Rgb {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
};

bool operator==(const Rgb& lhs, const Rgb& rhs);
bool operator!=(const Rgb& lhs, const Rgb& rhs);

// COLORREF（0x00BBGGRR）——只在这个边界上转换成 Win32 类型。
std::uint32_t ToColorRef(const Rgb& color);

// 系统色（高对比度时全部采用；其余情况只作参考）。
struct SystemColors {
    Rgb window{255, 255, 255};
    Rgb windowText{0, 0, 0};
    Rgb buttonFace{240, 240, 240};
    Rgb grayText{109, 109, 109};
    Rgb highlight{0, 120, 215};
    Rgb highlightText{255, 255, 255};
    Rgb windowFrame{0, 0, 0};
};

struct UiMetrics {
    int bodyFontPx = 12;
    int titleFontPx = 16;
    int smallFontPx = 10;
    int pad = 12;
    int gap = 8;
    int controlH = 24;
    int buttonH = 28;
    int rowH = 32;
    int listItemH = 22;
    int border = 1;
    int radius = 4;
};

struct ThemeInputs {
    bool highContrast = false;
    bool darkMode = false;
    SystemColors system;
    int dpi = 96;
    // 正文字号（px）：由窗口层从 SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS) 的
    // lfMessageFont.lfHeight 取绝对值得到，因此天然跟随系统“文本大小”。
    int bodyFontPx = 12;
};

struct Theme {
    bool highContrast = false;
    bool dark = false;
    bool useSystemColors = false;
    Rgb window{255, 255, 255};
    Rgb panel{255, 255, 255};
    Rgb text{0, 0, 0};
    Rgb muted{109, 109, 109};
    Rgb accent{0, 120, 215};
    Rgb accentText{255, 255, 255};
    Rgb editBackground{255, 255, 255};
    Rgb editText{0, 0, 0};
    Rgb border{208, 215, 222};
    Rgb error{209, 36, 47};
    Rgb ok{26, 127, 55};
    UiMetrics metrics;
};

// dpi 缩放（96 = 100%），带上下限，避免极端 dpi 把界面撑爆。
int ScaleForDpi(int value, int dpi);
int ClampInt(int value, int lo, int hi);

// 纯函数：度量只依赖 dpi 与正文字号。
UiMetrics ComputeMetrics(int dpi, int bodyFontPx);

// 纯函数：颜色只依赖高对比度 / 深色 / 系统色 / 度量。
Theme ComputeTheme(const ThemeInputs& inputs);

}  // namespace dsh::ui
