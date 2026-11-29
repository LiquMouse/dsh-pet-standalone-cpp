// 托盘图标 + 原生菜单（Shell_NotifyIcon + TrackPopupMenu）。
//
// ui 自己不做生命周期决策：设置/对话/动作/重载/退出都通过回调交给 app；
// 菜单里的「动作」子菜单来自该宠物所属条目的 animations 池（去重，见 model.h）。
#pragma once

#include <windows.h>

#include <functional>
#include <shellapi.h>
#include <string>
#include <vector>

#include "dsh/ui/backend.h"
#include "dsh/ui/model.h"

namespace dsh::ui {

struct TrayCallbacks {
    std::function<void()> onSettings;
    std::function<void()> onChat;
    std::function<void(std::string petId, std::string animation)> onAnimation;
    std::function<void()> onReload;
    std::function<void()> onQuit;
};

class TrayIcon {
public:
    static constexpr UINT kCallbackMessage = WM_APP + 0x510;

    TrayIcon(TrayBackend* backend, TrayCallbacks callbacks);
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    // owner 必须有窗口过程把消息转给 HandleMessage。
    bool Install(HWND owner, HINSTANCE instance);
    void Uninstall();
    void ShowMenu();
    void Refresh();
    bool HandleMessage(UINT message, WPARAM wparam, LPARAM lparam, LRESULT* result);
    const TrayState& state() const {
        return state_;
    }

private:
    HMENU BuildMenu() const;
    void DispatchCommand(UINT command);

    TrayBackend* backend_ = nullptr;
    TrayCallbacks callbacks_;
    HWND owner_ = nullptr;
    HICON icon_ = nullptr;
    NOTIFYICONDATAW data_{};
    bool installed_ = false;
    UINT taskbarCreated_ = 0;
    TrayState state_;
};

}  // namespace dsh::ui
