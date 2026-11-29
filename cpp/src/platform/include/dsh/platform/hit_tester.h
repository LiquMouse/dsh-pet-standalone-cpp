// SPDX-License-Identifier: MIT
// dsh-pet-ng platform: 逐像素点击穿透判定的纯逻辑（不依赖 Win32，可单测）。
//
// 旧版靠 Electron 的 setIgnoreMouseEvents(true, {forward:true}) 整窗翻转 + 渲染端命中盒
// （legacy src/desktop/pointer-target.js 的 HIT_BOX），透明像素仍然挡住下层应用，只能靠 60ms
// 轮询兜底。原生实现改成窗口级 WM_NCHITTEST：默认 HTTRANSPARENT，命中宠物身体才 HTCLIENT，
// 于是「逐像素」由系统命中测试完成，不需要轮询、也不存在钩子失效。
//
// 命中依据 = 最近一帧的 alpha（阈值可配）+ 不透明包围盒快速剔除。
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include <dsh/platform/dpi_geometry.h>

namespace dsh::platform {

/// WM_NCHITTEST 的返回码（这里用字面量，避免纯逻辑层依赖 windows.h）。
inline constexpr int kHitTransparent = -1;  // HTTRANSPARENT
inline constexpr int kHitClient = 1;        // HTCLIENT

/// 命中盒（画布坐标，与 legacy pointer-target.js 的 HIT_BOX 一致）。
struct HitBox {
    int x0 = 200;
    int y0 = 50;
    int x1 = 440;
    int y1 = 335;
};

/// 画布尺寸常量（legacy pointer-target.js / shared/constants.ts 同名常量）。
inline constexpr int kStageW = 640;
inline constexpr int kCanvasH = 360;
/// 宠物脚底所在的画布行（legacy FEET_Y）：窗口底部留出的 padding 由它算。
inline constexpr int kFeetY = 330;

class HitTester {
public:
    /// 用一帧 BGRA（预乘 alpha）刷新掩码。stride 以字节计。
    /// 阈值：alpha >= threshold 视为命中。threshold 取 1..255。
    void SetFrame(const std::uint8_t* bgra, int width, int height, int stride, int threshold = 128);

    /// 整帧不透明（无 alpha 通道的帧）：整窗都命中，不做逐点扫描。
    void SetOpaque(int width, int height);

    /// 清空（窗口隐藏/销毁时用），之后任何点都不命中。
    void Clear();

    /// 屏幕坐标（物理像素）→ 是否命中宠物身体。windowOrigin 为窗口客户区左上角的屏幕坐标。
    bool HitTestScreen(Point screenPoint, Point windowOrigin) const;

    /// 客户区坐标 → 是否命中。
    bool HitTestClient(Point clientPoint) const;

    /// 供 WM_NCHITTEST 直接返回的命中码。
    int NcHitTest(Point screenPoint, Point windowOrigin) const;

    bool HasFrame() const {
        return hasFrame_;
    }
    int Width() const {
        return width_;
    }
    int Height() const {
        return height_;
    }
    int Threshold() const {
        return threshold_;
    }
    /// 不透明包围盒（客户区坐标）；无命中像素时为 {0,0,0,0}。
    /// 惰性掩码下需要先 EnsureMask，否则首帧读到的是空矩形。
    const Rect& OpaqueBounds() const {
        EnsureMask();
        return opaqueBounds_;
    }
    /// 命中掩码只读视图（宽×高，1 = 命中）。惰性：第一次调用前会顺手把掩码算出来。
    std::span<const std::uint8_t> Mask();

    /// 掩码是否已经算过（验收/性能诊断用）。
    bool MaskReady() const {
        return !maskDirty_;
    }

private:
    /// 惰性掩码：SetFrame 只把 alpha 存下来（一次 memcpy），真正扫描推迟到第一次命中查询。
    /// WM_NCHITTEST 只在鼠标移动/点击时发生，稳态下每帧省掉一次全幅扫描（实测 ~1.1ms/帧）。
    void EnsureMask() const;

    mutable std::vector<std::uint8_t> mask_;
    mutable std::vector<std::uint8_t> alpha_;
    mutable bool maskDirty_ = false;
    int width_ = 0;
    int height_ = 0;
    int threshold_ = 128;
    bool hasFrame_ = false;
    mutable Rect opaqueBounds_{};
};

/// 画布坐标 → 客户区像素的命中盒换算（legacy pointer-target.js spriteHitRect 的等价物）。
///
/// 用量说明：命中判定的**主路径是逐像素 alpha**（HitTester），本函数只是旧版命中盒口径的
/// 等价实现，供「没有 alpha 信息」的场景（例如首帧到达前）或需要与旧版逐像素对照时使用。
///
/// 取整策略：旧实现全程浮点；C++ 版用同样的浮点口径算，再把四条边各自四舍五入到整数像素
/// （每条边误差 ≤ 0.5px，宽/高因此可能与浮点差值差 1px）。单测用「浮点参考值 ± 1px」断言这个策略，
/// 而不是把实现改回浮点（命中矩形是整数像素区域，浮点边界没有意义）。
Rect HitBoxToClient(const Rect& clientRect, int marginLeft, int marginTop, HitBox box = {});

}  // namespace dsh::platform
