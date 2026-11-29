// SPDX-License-Identifier: MIT
// dsh-pet-ng platform: DirectComposition 宠物覆盖层窗口。
//
// 形态（EXECPLAN M3）：WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE 的
// WS_POPUP 窗口，DComp target 绑定 HWND，交换链为 B8G8R8A8_UNORM + PREMULTIPLIED，
// 逐像素 alpha，WM_NCHITTEST 默认 HTTRANSPARENT、命中身体 HTCLIENT，置顶由看门狗重钉。
//
// 只放宠物层自绘内容；原生控件（设置/聊天/托盘）不得放进这个透明层（AGENTS.md 硬约束）。
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <dsh/platform/dpi_geometry.h>
#include <dsh/platform/hit_tester.h>
#include <dsh/platform/topmost_watchdog.h>

namespace dsh::platform {

/// 一帧 BGRA（预乘 alpha）像素。bgra 指针归调用方所有，Present 期间有效。
/// 刻意只吃「像素 + 尺寸 + stride」这一层最小信息：platform 不依赖 anim 模块（避免循环依赖），
/// 解码器怎么产出这一帧是 pet/anim 的事。
struct FrameView {
    const void* bgra = nullptr;
    int width = 0;
    int height = 0;
    int stride = 0;        // 字节
    bool hasAlpha = true;  // false = 整帧不透明（命中判定省掉逐点扫描）

    bool valid() const {
        return bgra != nullptr && width > 0 && height > 0 && stride >= width * 4;
    }
};

/// 窗口事件回调（拖拽/DPI 变化由上层宠物逻辑接管，窗口层不自作主张）。
class OverlayWindowEvents {
public:
    virtual ~OverlayWindowEvents() = default;
    /// button: 0 = 左键，1 = 右键。screen 为物理像素屏幕坐标。
    virtual void OnMouseButton(int /*button*/, bool /*down*/, Point /*screen*/) {}
    virtual void OnMouseMove(Point /*screen*/) {}
    /// WM_NCHITTEST 覆盖点：defaultResult 是 alpha 掩码的默认判定
    /// （kHitClient / kHitTransparent）。上层若要给自绘气泡/菜单开可点区域，
    /// 在这里返回其他 NC 命中码即可；返回 defaultResult 表示沿用逐像素判定。
    virtual int OnHitTest(Point /*screen*/, int defaultResult) {
        return defaultResult;
    }
    virtual void OnDpiChanged(unsigned /*dpi*/) {}
};

class OverlayWindow {
public:
    struct Options {
        Rect bounds;  // 物理像素（屏幕坐标）
        std::wstring title = L"dsh-pet-ng overlay";
        std::wstring windowClass = L"dsh.pet.overlay";
        bool topmost = true;
        /// 逐像素穿透阈值（alpha >= 该值视为命中身体）。
        int hitThreshold = 128;
        /// 调试开关：false = 整窗 HTCLIENT（不穿透），用于对照实验。
        bool enableClickThrough = true;
    };

    enum class Status {
        ok = 0,
        win32Error,
        d3dError,
        dcompError,
    };

    /// 创建（失败时不留下半成品窗口）。error 为可选诊断串。
    static std::unique_ptr<OverlayWindow> Create(const Options& options, Status* status, std::wstring* error);

    ~OverlayWindow();
    OverlayWindow(const OverlayWindow&) = delete;
    OverlayWindow& operator=(const OverlayWindow&) = delete;

    /// 呈现一帧。稳态不分配（纹理/位图在尺寸不变时复用，尺寸变化才重建）。
    /// 帧会同时刷新命中掩码（Present 是命中判定的唯一数据来源）。
    bool Present(const FrameView& frame);

    /// 移动/改尺寸（物理像素）。不抢焦点、不改变 z 序。
    void SetBounds(const Rect& bounds);
    Rect Bounds() const;

    /// 置顶开/关（SetWindowPos(HWND_TOPMOST/HWND_NOTOPMOST) + SWP_NOACTIVATE）。
    void SetTopmost(bool topmost);

    void Destroy();

    bool IsValid() const;
    void* Hwnd() const;

    /// 窗口所在显示器的实际 DPI（GetDpiForWindow）。
    unsigned WindowDpi() const;

    /// 供 WM_NCHITTEST 复用的命中判定（屏幕坐标）。
    int HitTest(Point screenPoint) const;

    /// 看门狗累计重钉次数（自检/验收用）。
    int TopmostReassertCount() const;

    /// 合成路径：0 = D2D 画布合成（正常），1 = 直接拷贝（D2D 不可用时的回退）。
    int CanvasMode() const;

    void SetEvents(OverlayWindowEvents* events);

    /// 自检用：请求在下一次 Present 之后把刚画好的后台缓冲复制到 staging 并读回。
    /// 只在验收/自检里调用 —— 每次读回都会同步 GPU，不属于稳态路径。
    void RequestCapture();

    /// 取出上一次 RequestCapture() 的结果（BGRA，stride = width * 4，自上而下）。
    /// 没有可用结果时返回 false。
    bool TakeCapture(std::vector<std::uint8_t>* bgra, int* width, int* height);

    /// ---- 帧缓存（性能）----
    /// 把已经合成好的画布子区域（region，帧坐标）缓存成 GPU 纹理。slot 由调用方分配
    /// （同一次播放里同一帧复用同一个 slot）。缓存命中后，重播这一帧只需要 PresentCached，
    /// 跳过解码、合成与全幅命中扫描——这是空闲 CPU 达标的关键路径。
    bool CacheFrame(int slot, const FrameView& frame, Rect region);
    /// 把缓存过的 slot 贴到画布 (dest，画布坐标) 并呈现。命中掩码保持上一次 SetFrame 的结果
    /// （同一段动画的身体轮廓不变；旧版也是固定命中盒）。
    bool PresentCached(int slot, Rect dest);
    void ClearFrameCache();
    int CachedFrameCount() const;

    /// 自检用：窗口客户区左上角的屏幕坐标（物理像素）。
    Point ClientOrigin() const;

    /// 样式串（验收记录用），如 "0x00080108(NOREDIRECTIONBITMAP|TOOLWINDOW|NOACTIVATE|TOPMOST)"。
    std::string ExStyleString() const;

    /// 实际使用的 D3D11 适配器描述（验收/排障：确认没有落到虚拟显示或 WARP 上）。
    std::wstring AdapterName() const;

private:
    OverlayWindow();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace dsh::platform
