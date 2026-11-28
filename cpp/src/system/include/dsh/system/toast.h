#pragma once

#include <windows.h>

#include <string>

namespace dsh::system {

// Toast 能力 spike 结论（详见 docs/system-integration.md）：
//   - C++ 无 WinRT/Composition 依赖时，Windows 10 1809+ 用 Shell_NotifyIcon(NIM_MODIFY + NIF_INFO)
//     的托盘气泡最稳；系统会把它呈现为通知中心 Toast。
//   - 代价：必须已经有一个 NIM_ADD 过的托盘图标，气泡复用同一 (hWnd, uID)；
//     焦点助手/通知设置可能把它吞掉；点击回调归 shell，应用拿不到。
//   - 不引入 Windows.UI.Notifications / AppUserModelID 快捷方式：那要求打包与 COM 初始化，
//     对“只提示一句”的收益不成比例。
struct ToastCapability {
    bool available = false;
    std::string mechanism;   // "tray-balloon" 或 "none"
    std::string limitation;  // 人可读限制说明
};

// 纯逻辑：Windows 10 1809（build 17763）起托盘气泡由通知中心接管。
bool IsToastBuildSupported(unsigned major, unsigned minor, unsigned build);

// 读取真实 OS build（RtlGetVersion，不受应用 manifest 的 supportedOS 影响）。
unsigned WindowsBuildNumber();

ToastCapability DetectToastCapability();

// 在已存在的托盘图标上弹一次气泡（一次 NIM_MODIFY，不创建/删除图标）。
// title/text 按 NOTIFYICONDATA 限制截断（title 63、text 255 个 UTF-16 单元）。
bool ShowTrayBubble(HWND owner, unsigned icon_id, HICON icon, const wchar_t* title, const wchar_t* text,
                    unsigned info_flags, std::string* error);

}  // namespace dsh::system
