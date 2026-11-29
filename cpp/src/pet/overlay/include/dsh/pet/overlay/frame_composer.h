// SPDX-License-Identifier: MIT
// 宠物层画布合成器：把动画帧（640×360）缩放进窗口内的宠物矩形，再叠加气泡/菜单/悬浮提示，
// 输出**与窗口等大的预乘 BGRA 画布**，交给 platform::OverlayWindow::Present。
//
// 分工边界：
//   animator 只负责「按时间戳解出一帧 640×360 的宠物图」（本文件只吃像素指针）；
//   compositor（platform）只负责「窗口 + DComp + Present 一张与窗口等大的 BGRA 画布」；
//   本合成器负责两者之间的一切：缩放、叠加、文本排版、命中辅助。
//
// 稳态零分配：画布与覆盖层都复用；只有画布尺寸变化、或覆盖层内容（文本/菜单/高亮/字号…）
// 变化时才重建覆盖层。宠物帧每帧重贴（动画本来就在变）。
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <dsh/platform/dpi_geometry.h>

#include "dsh/pet/overlay/bubble_layout.h"
#include "dsh/pet/overlay/menu_layout.h"
#include "dsh/pet/overlay/overlay_metrics.h"
#include "dsh/pet/overlay/tooltip_layout.h"

namespace dsh::pet::overlay {

/// 一帧宠物图。**约定：预乘 alpha**（anim 解码器输出即预乘；非预乘源把 premultiplied 置 false，
/// 贴图时会逐像素乘 alpha）。stride 单位为字节，自上而下，BGRA 顺序。
struct PetFrame {
    const std::uint8_t* bgra = nullptr;
    int width = 0;
    int height = 0;
    int stride = 0;
    bool premultiplied = true;
    bool valid() const {
        return bgra != nullptr && width > 0 && height > 0 && stride >= width * 4;
    }
};

/// 气泡内容。text 为主行（最多两行；有 subtext 时只占一行），subtext 为次要行（单行）。
struct BubbleState {
    std::string text;
    std::string subtext;
    std::string memeName;  // memes/<名>.png；文件不存在则不画配图（不报错、不占位）
};

struct TooltipState {
    std::string text;
    platform::Point cursor;  // 画布坐标（调用方已把屏幕坐标换算成窗口局部坐标）
};

struct ComposeInput {
    PetFrame pet;
    platform::Rect canvas;   // 通常是 {0,0,窗口宽,窗口高}
    platform::Rect petRect;  // 宠物 stage 盒（画布坐标；见 app::PlacePet）
    int bottomPad = 0;       // 旧版 stage 的 translateY(bottomPad)
    BubbleState bubble;

    std::vector<MenuItem> menu;  // 空 = 菜单关闭
    platform::Point menuAnchor;  // 弹出点（画布坐标）
    int menuHighlight = -1;
    int menuScrollRows = 0;

    TooltipState tooltip;
    bool tooltipVisible = false;

    /// 窗口 ∩ 屏幕（画布坐标）：菜单与提示只允许落在这里（宠物贴边时窗口外扩的部分不能进菜单）。
    /// 空（w/h <= 0）= 用 canvas。
    platform::Rect screenClip;

    FontConfig font;
    double dpiScale = 1.0;

    /// 忽略覆盖层缓存强制重画（验收截图 / 排查用；正常运行不要开）。
    bool forceRedraw = false;
};

struct FrameComposerOptions {
    std::string fontFileUtf8;  // assets/fonts/上首软糖体.ttf；空或不存在 → 回落系统字体
    std::string memesDirUtf8;  // assets/memes；空 → 不画配图
};

/// 合成器。Create 失败时 error 带原因（COM/D2D/DWrite/WIC 任一不可用都会失败）。
/// 线程约定：与 OverlayWindow 同一线程（D2D SINGLE_THREADED，单线程调用）。
class FrameComposer {
public:
    static std::unique_ptr<FrameComposer> Create(const FrameComposerOptions& options, std::string* error);
    ~FrameComposer();
    FrameComposer(const FrameComposer&) = delete;
    FrameComposer& operator=(const FrameComposer&) = delete;

    /// 合成一帧：outBgra 为预乘 BGRA（尺寸 = canvas.w × canvas.h，stride = w*4，自上而下）。
    /// 返回 false 只在画布非法（宽高 <= 0）或内部资源不可用时。
    bool Compose(const ComposeInput& input, std::vector<std::uint8_t>* outBgra, int* outW, int* outH);

    /// 最近一次 Compose 的气泡/菜单/提示布局（命中测试与排障用）。
    const BubbleLayout& Bubble() const;
    const MenuLayout& Menu() const;
    const TooltipLayout& Tooltip() const;

    /// 菜单命中：返回 actionId（-1 = 没点到可用项）。
    int HitTestMenu(platform::Point canvasPoint) const;

    /// 排障：实际生效的字体族、覆盖层重画次数、配图是否画出。
    const std::string& FontFamily() const;
    bool UsingBundledFont() const;
    long long OverlayRedraws() const;

private:
    FrameComposer();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace dsh::pet::overlay
