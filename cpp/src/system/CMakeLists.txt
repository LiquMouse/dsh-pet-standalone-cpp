# system 模块（M7）：开机自启、Toast 能力、更新检查、崩溃 dump、退出 hook、唤醒路由。
# 只依赖 dsh_project + 系统库；不碰窗口层（窗口由 ui/platform 提供，通过参数/接口注入）。
dsh_add_module(system
    SOURCES
        src/autostart.cpp
        src/toast.cpp
        src/update_check.cpp
        src/crash_dump.cpp
        src/shutdown_hooks.cpp
    DEPENDS
        dsh_common
        nlohmann_json::nlohmann_json
        advapi32   # 注册表 Run 项
        shell32    # Shell_NotifyIcon 托盘气泡
        winhttp    # 更新检查（HTTPS 走 WinHTTP/Schannel，不依赖 OpenSSL）
        dbghelp)   # MiniDumpWriteDump
