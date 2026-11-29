#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace dsh::app {

// 默认本地 HTTP 端口（M1 只记录，不起服务；M2 由 host 模块使用）。
inline constexpr std::uint16_t kDefaultPort = 7340;

struct AppOptions {
    std::uint16_t port = kDefaultPort;
    // --data-dir：覆盖 DSH_HOME 数据根；桌宠数据落在 <dataRoot>/dsh-pet-ng。
    std::optional<std::filesystem::path> dataRoot;
    bool showVersion = false;
    bool showHelp = false;
    // --no-host：只起进程不起本地 HTTP 服务（窗口层自检、单实例验收时用）。
    bool noHost = false;
    // --verify-clips <dir>：把目录里每个 .webp 打开并解一帧，统计可用性后退出（验收用）。
    std::optional<std::string> verifyClipsDir;
    // --capture-frame <dir>：启动后把第一帧合成画布写成 <dir>/<pet>.bgra（验收像素证据）。
    std::optional<std::string> captureFrameDir;
    // --demo-menu：启动后在宠物中心弹出「动作」菜单（验收截图/性能矩阵用）。
    bool demoMenu = false;
    // --perf-probe <seconds>：跑指定秒数后打印性能摘要并退出（M9 验收用）；0 = 关闭。
    double perfProbeSeconds = 0.0;
    // --open-settings / --open-chat：启动后直接打开对应窗口（验收截图用）。
    bool openSettings = false;
    bool openChat = false;
    // --test-pattern：宠物窗口里画一张软边圆盘，用于在动画管线接好前验证 alpha/穿透/置顶。
    bool testPattern = false;
    // 无法识别或非法但可忽略的参数（UTF-8），启动后写进日志。
    std::vector<std::string> warnings;
};

// arguments 不含 argv[0]。
AppOptions ParseCommandLine(const std::vector<std::wstring>& arguments);

// --version 的输出首行固定是 "dsh-pet-ng <version> ..."，CTest 依赖它。
std::string FormatVersionText();
std::string UsageText();

}  // namespace dsh::app
