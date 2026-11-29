#include "dsh/ui/tray_icon.h"

#include <string>
#include <windowsx.h>

namespace dsh::ui {
namespace {

void AppendMenuItems(HMENU menu, const std::vector<TrayMenuItem>& items) {
    for (const TrayMenuItem& item : items) {
        if (!item.children.empty()) {
            const HMENU submenu = ::CreatePopupMenu();
            if (submenu == nullptr) {
                continue;
            }
            AppendMenuItems(submenu, item.children);
            ::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(submenu), item.label.c_str());
            continue;
        }
        const UINT flags = MF_STRING | (item.command == TrayCommand::kNone ? MF_GRAYED : MF_ENABLED);
        ::AppendMenuW(menu, flags, static_cast<UINT_PTR>(item.command), item.label.c_str());
    }
}

}  // namespace

TrayIcon::TrayIcon(TrayBackend* backend, TrayCallbacks callbacks)
    : backend_(backend), callbacks_(std::move(callbacks)) {}

TrayIcon::~TrayIcon() {
    Uninstall();
}

bool TrayIcon::Install(HWND owner, HINSTANCE instance) {
    owner_ = owner;
    taskbarCreated_ = ::RegisterWindowMessageW(L"TaskbarCreated");
    icon_ = ::LoadIconW(instance, MAKEINTRESOURCEW(32512));  // IDI_APPLICATION
    if (icon_ == nullptr) {
        icon_ = ::LoadIconW(nullptr, IDI_APPLICATION);
    }

    data_ = NOTIFYICONDATAW{};
    data_.cbSize = sizeof(data_);
    data_.hWnd = owner;
    data_.uID = 1;
    data_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data_.uCallbackMessage = kCallbackMessage;
    data_.hIcon = icon_;
    wcscpy_s(data_.szTip, L"dsh-pet-ng 桌宠");
    if (!::Shell_NotifyIconW(NIM_ADD, &data_)) {
        return false;
    }
    data_.uVersion = NOTIFYICON_VERSION_4;
    ::Shell_NotifyIconW(NIM_SETVERSION, &data_);
    installed_ = true;
    Refresh();
    return true;
}

void TrayIcon::Uninstall() {
    if (installed_) {
        ::Shell_NotifyIconW(NIM_DELETE, &data_);
        installed_ = false;
    }
}

void TrayIcon::Refresh() {
    if (backend_ == nullptr) {
        state_ = TrayState{};
        return;
    }
    TrayState state;
    std::string error;
    if (ParseTrayStateJson(backend_->GetTrayStateJson(), state, &error)) {
        state_ = std::move(state);
        return;
    }
    state_ = TrayState{};
}

HMENU TrayIcon::BuildMenu() const {
    const HMENU menu = ::CreatePopupMenu();
    if (menu == nullptr) {
        return nullptr;
    }
    AppendMenuItems(menu, BuildTrayMenu(state_));
    return menu;
}

void TrayIcon::ShowMenu() {
    Refresh();
    HMENU menu = BuildMenu();
    if (menu == nullptr) {
        return;
    }
    POINT cursor{};
    ::GetCursorPos(&cursor);
    if (owner_ != nullptr) {
        ::SetForegroundWindow(owner_);
    }
    const UINT command = ::TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, cursor.x,
                                          cursor.y, 0, owner_, nullptr);
    ::DestroyMenu(menu);
    if (owner_ != nullptr) {
        ::PostMessageW(owner_, WM_NULL, 0, 0);
    }
    if (command != 0) {
        DispatchCommand(command);
    }
}

void TrayIcon::DispatchCommand(UINT command) {
    const auto value = static_cast<int>(command);
    if (value == static_cast<int>(TrayCommand::kSettings)) {
        if (callbacks_.onSettings) {
            callbacks_.onSettings();
        }
        return;
    }
    if (value == static_cast<int>(TrayCommand::kChat)) {
        if (callbacks_.onChat) {
            callbacks_.onChat();
        }
        return;
    }
    if (value == static_cast<int>(TrayCommand::kReload)) {
        if (callbacks_.onReload) {
            callbacks_.onReload();
        }
        return;
    }
    if (value == static_cast<int>(TrayCommand::kQuit)) {
        if (callbacks_.onQuit) {
            callbacks_.onQuit();
        }
        return;
    }
    if (value >= static_cast<int>(TrayCommand::kAnimationBase)) {
        const std::size_t index =
            static_cast<std::size_t>(value - static_cast<int>(TrayCommand::kAnimationBase));
        if (index < state_.animations.size() && callbacks_.onAnimation) {
            callbacks_.onAnimation(state_.activePet, state_.animations[index]);
        }
    }
}

bool TrayIcon::HandleMessage(UINT message, WPARAM wparam, LPARAM lparam, LRESULT* result) {
    if (message == taskbarCreated_ && taskbarCreated_ != 0) {
        // 资源管理器重启后图标会消失：重新添加一次。
        installed_ = false;
        if (owner_ != nullptr) {
            ::Shell_NotifyIconW(NIM_ADD, &data_);
            data_.uVersion = NOTIFYICON_VERSION_4;
            ::Shell_NotifyIconW(NIM_SETVERSION, &data_);
            installed_ = true;
        }
        if (result != nullptr) {
            *result = 0;
        }
        return true;
    }
    if (message != kCallbackMessage) {
        return false;
    }
    if (result != nullptr) {
        *result = 0;
    }
    const UINT event = LOWORD(lparam);  // NOTIFYICON_VERSION_4：事件在 lparam 低字
    switch (event) {
        case WM_CONTEXTMENU:
        case WM_RBUTTONUP:
            ShowMenu();
            break;
        case WM_LBUTTONDBLCLK:
            if (callbacks_.onSettings) {
                callbacks_.onSettings();
            }
            break;
        default:
            break;
    }
    (void)wparam;
    return true;
}

}  // namespace dsh::ui
