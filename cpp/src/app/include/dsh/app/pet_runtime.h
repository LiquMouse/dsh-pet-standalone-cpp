// SPDX-License-Identifier: MIT
// 宠物运行时：把配置里的每只宠物落成一个透明覆盖层窗口。
//
// 职责边界：
//   - 读配置（host::ConfigStore 的合并成品）→ 每只 desktop/both 的宠物一个 OverlayWindow；
//   - 用 pet_layout 的几何把窗口放到目标显示器工作区的指定角落；
//   - 帧的来源由外部注入（FrameProducer）：M4b 起接 animator 的解码器 + overlay 的合成器，
//     现在用一个占位测试图，先把“窗口/穿透/置顶/DPI”这条链路跑通；
//   - 不画气泡/菜单（overlay 模块），不碰 HTTP（host 模块）。
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <dsh/platform/overlay_window.h>

namespace dsh::app {

/// 帧生产者：把“窗口等大的预乘 BGRA 画布”交给运行时，由它 Present。
/// 返回 false 表示这一拍没有新帧（画面保持不变）。
using FrameProducer = std::function<bool(std::vector<std::uint8_t>* bgra, int* width, int* height)>;

/// 一只已建窗口的静态信息（供动画/覆盖层集成使用）。
struct PetWindowInfo {
    std::string id;
    std::string name;
    std::string entry;       // 条目 key = 素材根
    platform::Rect bounds;   // 窗口矩形（屏幕坐标，物理像素）
    platform::Rect petRect;  // 宠物 stage 盒（屏幕坐标，不含 bottomPad）
    int bottomPad = 0;
    int configSize = 0;
};

/// 指针事件回调（屏幕坐标，物理像素）。由 app 层转成 DIP 后喂给运动逻辑。
struct PetPointerCallbacks {
    std::function<void(int button, bool down, platform::Point screen)> button;
    std::function<void(platform::Point screen)> move;
    /// 返回 true = 该点在自绘气泡/菜单上，应算命中（HTCLIENT）。
    std::function<bool(platform::Point screen)> hit_test;
};

struct PetRuntimeOptions {
    std::filesystem::path packageRoot;
    std::filesystem::path dshHome;
    bool clickThrough = true;
};

class PetRuntime {
public:
    PetRuntime();
    ~PetRuntime();
    PetRuntime(const PetRuntime&) = delete;
    PetRuntime& operator=(const PetRuntime&) = delete;

    /// 读配置并重建全部窗口。失败时返回 false 并写 error（已有窗口保持不动）。
    bool Reload(const PetRuntimeOptions& options, std::string* error);

    /// 每只已建窗口的宠物 id（顺序 = 配置顺序）。
    std::vector<std::string> PetIds() const;

    /// 窗口数（= 可见宠物数）。
    std::size_t WindowCount() const;

    /// 全部窗口的静态信息（顺序 = 配置顺序）。

    std::vector<PetWindowInfo> Windows() const;

    /// 某条目（main / pet pack 前缀）的合并后配置 JSON；找不到返回空串。
    std::string EntryConfigJson(const std::string& entry) const;

    /// 注入指针回调（拖拽/点击/右键菜单用）。
    void SetPointerCallbacks(const std::string& petId, PetPointerCallbacks callbacks);

    /// 按窗口矩形移动窗口（物理像素）；窗口内的宠物盒位置保持相对不变。
    bool MoveWindow(const std::string& petId, platform::Rect bounds);

    /// 性能：尝试用「已缓存的这一帧」直接呈现（跳过解码/合成/命中扫描）。
    /// frameKey 是调用方给的帧标识（同一段动画里同一帧 = 同一个 key）；返回 true 表示已呈现。
    bool PresentCachedFrame(const std::string& petId, int frameKey);

    /// 性能：把刚合成好的画布按「宠物区域」缓存进 slot（frameKey）。
    bool CacheComposedFrame(const std::string& petId, int frameKey);

    /// 自检：读回某只宠物最近一次 Present 的画布（BGRA，stride = width*4）。
    bool CaptureFrame(const std::string& petId, std::vector<std::uint8_t>* pixels, int* width, int* height);

    /// 窗口所在显示器的 DPI（GetDpiForWindow）。
    unsigned WindowDpiOf(const std::string& petId) const;

    /// 当前枚举到的显示器列表（物理像素）。
    const std::vector<platform::MonitorDesc>& Monitors() const;

    /// 给某只宠物注入帧生产者；未注入时窗口保持全透明（调试用）。
    void SetFrameProducer(const std::string& petId, FrameProducer producer);

    /// 这一拍跳过某只宠物的 Present（走帧缓存路径时用；下一拍自动恢复）。
    void SkipNextPresent(const std::string& petId);

    /// 主循环每拍调用：向所有窗口 Present 新帧。返回本次实际 Present 的窗口数。
    /// 内部每秒检查一次配置文件 mtime（configVersion）；变了就按最新配置重建窗口——
    /// 这样手改 main-config.jsonc 或调过 POST /pet-display 之后，无需重启就能生效。
    int Tick();

    /// 立即全部刷新一次（重建后、DPI 变化后）。
    int PresentAll();

    /// 屏幕坐标命中哪只宠物（nullptr = 没有）。
    const std::string* HitPet(platform::Point screenPoint) const;

    /// 当前窗口矩形（验收/自检用）。
    bool BoundsOf(const std::string& petId, platform::Rect* bounds) const;

    /// 性能探针用：取出（并清零）上一阶段累计的“解码+合成”与“Present”微秒数。
    void TakeFrameTimings(double* produce_us, double* present_us);

    /// 第一个窗口使用的 D3D11 适配器名（排障/验收；无窗口返回空）。
    std::wstring FirstAdapterName() const;

    /// 每只宠物的服务器端口无关的短诊断串（写日志用）。
    std::string DescribeWindows() const;

    void Stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// 调试用帧生产者：一张软边圆盘（证明逐像素 alpha、穿透与置顶链路正常）。
/// 只给 --test-pattern 用；M4b 接上解码器后由动画帧取代。
FrameProducer MakeTestPatternProducer();

}  // namespace dsh::app