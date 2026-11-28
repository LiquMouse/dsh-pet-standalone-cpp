#include "dsh/ui/demo.h"

#include <commctrl.h>

#include <string>

#include "dsh/ui/chat_window.h"
#include "dsh/ui/null_backend.h"
#include "dsh/ui/settings_window.h"
#include "dsh/ui/tray_icon.h"

namespace dsh::ui {
namespace {

constexpr wchar_t kOwnerClass[] = L"DshPetNgUiDemoOwner";

struct OwnerState {
    TrayIcon* tray = nullptr;
};

LRESULT CALLBACK OwnerProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    OwnerState* state = reinterpret_cast<OwnerState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        state = static_cast<OwnerState*>(create->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }
    if (state != nullptr && state->tray != nullptr) {
        if (message == WM_TIMER && wparam == 1) {
            ::KillTimer(hwnd, 1);
            state->tray->ShowMenu();
            return 0;
        }
        LRESULT result = 0;
        if (state->tray->HandleMessage(message, wparam, lparam, &result)) {
            return result;
        }
    }
    return ::DefWindowProcW(hwnd, message, wparam, lparam);
}

void ShowDemoNotice(const std::wstring& text) {
    ::MessageBoxW(nullptr, text.c_str(), L"dsh-pet-ng UI 演示", MB_OK | MB_ICONINFORMATION);
}

}  // namespace

int RunUiDemo(HINSTANCE instance, const UiDemoOptions& options) {
    INITCOMMONCONTROLSEX common{};
    common.dwSize = sizeof(common);
    common.dwICC = ICC_TAB_CLASSES | ICC_UPDOWN_CLASS | ICC_STANDARD_CLASSES;
    ::InitCommonControlsEx(&common);

    NullSettingsBackend settingsBackend;
    NullChatBackend chatBackend;
    NullTrayBackend trayBackend;

    SettingsWindow settings(&settingsBackend);
    if (!settings.Create(instance)) {
        return 1;
    }
    ChatWindow chat(&chatBackend, "main", "像素鲸娘");
    if (!chat.Create(instance)) {
        return 1;
    }

    WNDCLASSEXW ownerClass{};
    ownerClass.cbSize = sizeof(ownerClass);
    ownerClass.lpfnWndProc = &OwnerProc;
    ownerClass.hInstance = instance;
    ownerClass.lpszClassName = kOwnerClass;
    if (::RegisterClassExW(&ownerClass) == 0 && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return 1;
    }

    OwnerState ownerState;
    TrayCallbacks callbacks;
    callbacks.onSettings = [&settings]() { settings.Show(0); };
    callbacks.onChat = [&chat]() { chat.Show(); };
    callbacks.onAnimation = [](std::string petId, std::string animation) {
        ShowDemoNotice(L"（演示）宠物 " + WidenOrEmpty(petId) + L" 要播放动画：" + WidenOrEmpty(animation));
    };
    callbacks.onReload = []() { ShowDemoNotice(L"（演示）重载配置：真实 app 会重建全部宠物窗口。"); };
    callbacks.onQuit = []() { ::PostQuitMessage(0); };

    TrayIcon tray(&trayBackend, std::move(callbacks));
    ownerState.tray = &tray;
    HWND owner = ::CreateWindowExW(0, kOwnerClass, L"dsh-pet-ng ui demo", WS_OVERLAPPED, 0, 0, 0, 0, nullptr,
                                   nullptr, instance, &ownerState);
    if (owner == nullptr) {
        return 1;
    }
    if (options.showTray) {
        tray.Install(owner, instance);
    }
    if (options.autoOpenTrayMenu) {
        ::SetTimer(owner, 1, 900, nullptr);
    }

    if (options.showSettings) {
        settings.Show(options.initialTab);
    }
    if (options.showChat) {
        chat.Show();
    }

    MSG message{};
    while (::GetMessageW(&message, nullptr, 0, 0) > 0) {
        HWND settingsWindow = settings.hwnd();
        HWND chatWindow = chat.hwnd();
        if (settingsWindow != nullptr && ::IsDialogMessageW(settingsWindow, &message)) {
            continue;
        }
        if (chatWindow != nullptr && ::IsDialogMessageW(chatWindow, &message)) {
            continue;
        }
        ::TranslateMessage(&message);
        ::DispatchMessageW(&message);
    }

    tray.Uninstall();
    ::DestroyWindow(owner);
    return 0;
}

}  // namespace dsh::ui
