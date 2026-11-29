// dsh-ui-demo.exe：DSH_BUILD_TOOLS=ON 时才构建的验收用入口（产品构建不会多出这个 exe）。
#include <windows.h>

#include <string_view>

#include "dsh/ui/demo.h"

namespace {

void EnablePerMonitorV2() {
    using SetContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    const HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (user32 == nullptr) {
        return;
    }
    const auto setContext = reinterpret_cast<SetContextFn>(
        reinterpret_cast<void*>(::GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
    if (setContext != nullptr) {
        setContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE /*previous*/, PWSTR commandLine, int /*show*/) {
    EnablePerMonitorV2();
    dsh::ui::UiDemoOptions options;
    const std::wstring_view args =
        commandLine != nullptr ? std::wstring_view(commandLine) : std::wstring_view();
    if (args.find(L"--chat") != std::wstring_view::npos) {
        options.showChat = true;
        options.showSettings = false;
    }
    if (args.find(L"--both") != std::wstring_view::npos) {
        options.showChat = true;
        options.showSettings = true;
    }
    if (args.find(L"--tray-menu") != std::wstring_view::npos) {
        options.autoOpenTrayMenu = true;
    }
    const std::size_t tab = args.find(L"--tab=");
    if (tab != std::wstring_view::npos && tab + 6 < args.size()) {
        options.initialTab = args[tab + 6] - L'0';
        if (options.initialTab < 0 || options.initialTab > 5) {
            options.initialTab = 0;
        }
    }
    return dsh::ui::RunUiDemo(instance, options);
}
