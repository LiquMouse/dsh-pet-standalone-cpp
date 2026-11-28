#include "win_util.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>

namespace dsh::ui::detail {
namespace {

Rgb FromColorRef(COLORREF value) {
    Rgb rgb;
    rgb.r = static_cast<std::uint8_t>(GetRValue(value));
    rgb.g = static_cast<std::uint8_t>(GetGValue(value));
    rgb.b = static_cast<std::uint8_t>(GetBValue(value));
    return rgb;
}

template <typename Fn>
Fn LoadProc(const wchar_t* module, const char* name) {
    HMODULE handle = ::GetModuleHandleW(module);
    if (handle == nullptr) {
        handle = ::LoadLibraryW(module);
    }
    if (handle == nullptr) {
        return nullptr;
    }
    return reinterpret_cast<Fn>(reinterpret_cast<void*>(::GetProcAddress(handle, name)));
}

}  // namespace

bool IsHighContrastActive() {
    HIGHCONTRASTW highContrast{};
    highContrast.cbSize = sizeof(highContrast);
    if (!::SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(highContrast), &highContrast, 0)) {
        return false;
    }
    return (highContrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

bool IsDarkModePreferred() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    const LSTATUS status = ::RegGetValueW(HKEY_CURRENT_USER,
                                          L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                                          L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return status == ERROR_SUCCESS && value == 0;
}

SystemColors ReadSystemColors() {
    SystemColors colors;
    colors.window = FromColorRef(::GetSysColor(COLOR_WINDOW));
    colors.windowText = FromColorRef(::GetSysColor(COLOR_WINDOWTEXT));
    colors.buttonFace = FromColorRef(::GetSysColor(COLOR_BTNFACE));
    colors.grayText = FromColorRef(::GetSysColor(COLOR_GRAYTEXT));
    colors.highlight = FromColorRef(::GetSysColor(COLOR_HIGHLIGHT));
    colors.highlightText = FromColorRef(::GetSysColor(COLOR_HIGHLIGHTTEXT));
    colors.windowFrame = FromColorRef(::GetSysColor(COLOR_WINDOWFRAME));
    return colors;
}

int QueryDpi(HWND window) {
    if (window != nullptr) {
        using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
        static const auto getDpiForWindow =
            LoadProc<GetDpiForWindowFn>(L"user32.dll", "GetDpiForWindow");
        if (getDpiForWindow != nullptr) {
            const UINT dpi = getDpiForWindow(window);
            if (dpi >= 72 && dpi <= 480) {
                return static_cast<int>(dpi);
            }
        }
    }
    using GetDpiForSystemFn = UINT(WINAPI*)();
    static const auto getDpiForSystem = LoadProc<GetDpiForSystemFn>(L"user32.dll", "GetDpiForSystem");
    if (getDpiForSystem != nullptr) {
        const UINT dpi = getDpiForSystem();
        if (dpi >= 72 && dpi <= 480) {
            return static_cast<int>(dpi);
        }
    }
    return 96;
}

LOGFONTW QueryMessageLogFont(int dpi) {
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    BOOL ok = FALSE;
    using SystemParametersInfoForDpiFn = BOOL(WINAPI*)(UINT, UINT, PVOID, UINT, UINT);
    static const auto systemParametersInfoForDpi =
        LoadProc<SystemParametersInfoForDpiFn>(L"user32.dll", "SystemParametersInfoForDpi");
    if (systemParametersInfoForDpi != nullptr) {
        ok = systemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0,
                                        static_cast<UINT>(dpi));
    }
    if (!ok) {
        metrics.cbSize = sizeof(metrics);
        ::SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
    }
    return metrics.lfMessageFont;
}

int QueryBodyFontPx(int dpi) {
    const LOGFONTW font = QueryMessageLogFont(dpi);
    int height = static_cast<int>(font.lfHeight);
    if (height < 0) {
        height = -height;
    }
    if (height <= 0) {
        height = static_cast<int>(std::lround(12.0 * static_cast<double>(dpi) / 96.0));
    }
    return std::max(11, std::min(height, 48));
}

HFONT CreateUiFont(const LOGFONTW& base, int heightPx, LONG weight) {
    LOGFONTW font = base;
    font.lfHeight = -heightPx;
    font.lfWeight = weight;
    font.lfItalic = FALSE;
    font.lfUnderline = FALSE;
    font.lfStrikeOut = FALSE;
    font.lfQuality = CLEARTYPE_QUALITY;
    return ::CreateFontIndirectW(&font);
}

void ApplyWindowFont(HWND control, HFONT font) {
    if (control != nullptr && font != nullptr) {
        ::SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
}

std::wstring GetWindowTextString(HWND window) {
    if (window == nullptr) {
        return {};
    }
    const int length = ::GetWindowTextLengthW(window);
    if (length <= 0) {
        return {};
    }
    std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
    const int copied = ::GetWindowTextW(window, text.data(), length + 1);
    text.resize(static_cast<std::size_t>(std::max(0, copied)));
    return text;
}

void SetWindowTextString(HWND window, std::wstring_view text) {
    if (window != nullptr) {
        ::SetWindowTextW(window, std::wstring(text).c_str());
    }
}

void ApplyDarkFrame(HWND window, bool dark) {
    const BOOL value = dark ? TRUE : FALSE;
    constexpr DWORD kUseImmersiveDarkMode = 20;
    constexpr DWORD kUseImmersiveDarkModeBefore2004 = 19;
    HRESULT result = ::DwmSetWindowAttribute(window, kUseImmersiveDarkMode, &value, sizeof(value));
    if (FAILED(result)) {
        (void)::DwmSetWindowAttribute(window, kUseImmersiveDarkModeBefore2004, &value, sizeof(value));
    }
}

bool IsStaticControl(HWND control) {
    if (control == nullptr) {
        return false;
    }
    wchar_t cls[32] = {};
    if (::GetClassNameW(control, cls, 32) <= 0) {
        return false;
    }
    return std::wstring_view(cls) == L"Static";
}

bool IsCheckBoxControl(HWND control) {
    if (control == nullptr) {
        return false;
    }
    wchar_t cls[32] = {};
    if (::GetClassNameW(control, cls, 32) <= 0) {
        return false;
    }
    if (std::wstring_view(cls) != L"Button") {
        return false;
    }
    const LONG_PTR style = ::GetWindowLongPtrW(control, GWL_STYLE);
    const LONG_PTR type = style & 0x0F;
    return type == BS_AUTOCHECKBOX || type == BS_CHECKBOX || type == BS_AUTO3STATE || type == BS_3STATE;
}

void ApplyCheckBoxTheme(HWND control, bool dark, bool highContrast) {
    if (control == nullptr) {
        return;
    }
    if (highContrast) {
        ::SetWindowTheme(control, nullptr, nullptr);
        return;
    }
    if (dark) {
        // 深色模式：禁用视觉样式，让父窗口的 WM_CTLCOLORBTN 刷子决定底色。
        ::SetWindowTheme(control, L"", L"");
    } else {
        ::SetWindowTheme(control, nullptr, nullptr);
    }
}

void ApplyControlTheme(HWND window, bool dark, bool highContrast) {
    if (window == nullptr) {
        return;
    }
    if (highContrast) {
        ::SetWindowTheme(window, nullptr, nullptr);
        return;
    }
    if (dark) {
        ::SetWindowTheme(window, L"DarkMode_Explorer", nullptr);
    }
}

RECT TabPageRect(HWND tab) {
    RECT rect{};
    if (tab == nullptr) {
        return rect;
    }
    ::GetClientRect(tab, &rect);
    ::SendMessageW(tab, TCM_ADJUSTRECT, FALSE, reinterpret_cast<LPARAM>(&rect));
    ::MapWindowPoints(tab, ::GetParent(tab), reinterpret_cast<POINT*>(&rect), 2);
    return rect;
}

void FillRectWithColor(HDC dc, const RECT& rect, Rgb color) {
    const COLORREF ref = static_cast<COLORREF>(ToColorRef(color));
    const HBRUSH brush = ::CreateSolidBrush(ref);
    if (brush != nullptr) {
        ::FillRect(dc, &rect, brush);
        ::DeleteObject(brush);
    }
}

}  // namespace dsh::ui::detail
