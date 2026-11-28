// 窗口层内部共用的小工具：系统状态查询、字体、主题应用。
// （模块内部头，不进 include/dsh/ui/，避免把 Win32 细节泄给调用方。）
#pragma once

#include <windows.h>

#include <string>
#include <string_view>

#include "dsh/ui/theme.h"

namespace dsh::ui::detail {

// SPI_GETHIGHCONTRAST：高对比度开着时，配色必须全部走系统色。
bool IsHighContrastActive();

// 注册表 AppsUseLightTheme（0 = 深色）。读不到按浅色处理。
bool IsDarkModePreferred();

// GetSysColor 的常用项（高对比度时就是用户选的那套配色）。
SystemColors ReadSystemColors();

// GetDpiForWindow（Per-Monitor V2 下是窗口所在屏的 dpi）；老系统回落 96。
int QueryDpi(HWND window);

// 系统“文本大小”折算出的正文字号 px：SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS)
// 的 lfMessageFont 已经同时包含 dpi 与文本缩放，所以直接取 lfHeight 的绝对值。
int QueryBodyFontPx(int dpi);
LOGFONTW QueryMessageLogFont(int dpi);

HFONT CreateUiFont(const LOGFONTW& base, int heightPx, LONG weight);
void ApplyWindowFont(HWND control, HFONT font);

std::wstring GetWindowTextString(HWND window);
void SetWindowTextString(HWND window, std::wstring_view text);

// DwmSetWindowAttribute(DWMWA_USE_IMMERSIVE_DARK_MODE)：可用则用，失败无副作用。
void ApplyDarkFrame(HWND window, bool dark);

// 深色模式下给控件换“深色”视觉样式（Windows 10 1809+ 的 DarkMode_Explorer）；
// 高对比度时一律恢复默认样式，避免自造配色。
void ApplyControlTheme(HWND window, bool dark, bool highContrast);

// 勾选框单独处理：深色模式下 v6 视觉样式会画系统浅色底，形成一条白条；
// 关掉它的视觉样式，改由父窗口的 WM_CTLCOLORBTN 刷子提供背景。
// 文本类 STATIC：不要给它们套 DarkMode 视觉样式（uxtheme 会把底刷成浅色）。
bool IsStaticControl(HWND control);

bool IsCheckBoxControl(HWND control);
void ApplyCheckBoxTheme(HWND control, bool dark, bool highContrast);

// Tab 控件内容区（已换算成父窗口客户坐标）。
RECT TabPageRect(HWND tab);

void FillRectWithColor(HDC dc, const RECT& rect, Rgb color);

}  // namespace dsh::ui::detail
