// --ui-demo 入口：不需要 host，全部走 NullBackend。
//
// 真实 app 里由 lead 决定何时调用（例如解析到 --ui-demo 时）；
// 本模块同时产出一个 dsh-ui-demo.exe（DSH_BUILD_TOOLS=ON 时），方便手工验收与截图。
#pragma once

#include <windows.h>

namespace dsh::ui {

struct UiDemoOptions {
    bool showSettings = true;
    bool showChat = false;
    int initialTab = 0;
    bool showTray = true;
    // 截图/验收用：启动后自动在鼠标处弹出托盘菜单（等价于右键托盘图标）。
    bool autoOpenTrayMenu = false;
};

// 创建托盘 + 设置窗 + 聊天窗，并跑自己的消息循环；退出时返回 0。
int RunUiDemo(HINSTANCE instance, const UiDemoOptions& options = UiDemoOptions{});

}  // namespace dsh::ui
