#include "dsh/system/toast.h"

#include <cstring>
#include <shellapi.h>
#include <string>

namespace dsh::system {
namespace {

std::wstring Truncate(const wchar_t* text, std::size_t max_units) {
    if (text == nullptr) {
        return {};
    }
    std::wstring value(text);
    if (value.size() > max_units) {
        value.resize(max_units);
    }
    return value;
}

}  // namespace

bool IsToastBuildSupported(unsigned major, unsigned minor, unsigned build) {
    (void)minor;
    return major > 10 || (major == 10 && build >= 17763);
}

unsigned WindowsBuildNumber() {
    OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    const HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    if (ntdll == nullptr) {
        return 0;
    }
    const auto rtl_get_version = reinterpret_cast<RtlGetVersionFn>(::GetProcAddress(ntdll, "RtlGetVersion"));
    if (rtl_get_version == nullptr || rtl_get_version(&info) != 0) {
        return 0;
    }
    return info.dwBuildNumber;
}

ToastCapability DetectToastCapability() {
    ToastCapability capability;
    const unsigned build = WindowsBuildNumber();
    if (build != 0 && IsToastBuildSupported(10, 0, build)) {
        capability.available = true;
        capability.mechanism = "tray-balloon";
        capability.limitation =
            "Requires an existing NIM_ADD tray icon; Focus Assist or notification settings may "
            "suppress the balloon, and the click callback belongs to the shell.";
    } else {
        capability.mechanism = "none";
        capability.limitation = "Windows 10 1809 (build 17763) or newer is required for tray toast.";
    }
    return capability;
}

bool ShowTrayBubble(HWND owner, unsigned icon_id, HICON icon, const wchar_t* title, const wchar_t* text,
                    unsigned info_flags, std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    if (owner == nullptr) {
        if (error != nullptr) {
            *error = "tray owner window is null";
        }
        return false;
    }
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = owner;
    data.uID = icon_id;
    data.uFlags = NIF_INFO;
    if (icon != nullptr) {
        data.uFlags |= NIF_ICON;
        data.hIcon = icon;
    }
    const std::wstring title_text = Truncate(title, 63);
    const std::wstring body_text = Truncate(text, 255);
    wcsncpy_s(data.szInfoTitle, title_text.c_str(), _TRUNCATE);
    wcsncpy_s(data.szInfo, body_text.c_str(), _TRUNCATE);
    data.dwInfoFlags = info_flags;
    if (::Shell_NotifyIconW(NIM_MODIFY, &data) == FALSE) {
        if (error != nullptr) {
            *error = "Shell_NotifyIcon(NIM_MODIFY) failed: " + std::to_string(::GetLastError());
        }
        return false;
    }
    return true;
}

}  // namespace dsh::system
