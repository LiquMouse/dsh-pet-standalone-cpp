// SPDX-License-Identifier: MIT
#include "dsh/pet/overlay/compose_geometry.h"

#include <algorithm>
#include <cstddef>

namespace dsh::pet::overlay {
namespace {

bool NonEmpty(const platform::Rect& r) {
    return r.w > 0 && r.h > 0;
}

}  // namespace

platform::Rect IntersectRect(const platform::Rect& a, const platform::Rect& b) {
    if (!NonEmpty(a) || !NonEmpty(b))
        return platform::Rect{};
    const int left = std::max(a.x, b.x);
    const int top = std::max(a.y, b.y);
    const int right = std::min(a.x + a.w, b.x + b.w);
    const int bottom = std::min(a.y + a.h, b.y + b.h);
    if (right <= left || bottom <= top)
        return platform::Rect{};
    return platform::Rect{left, top, right - left, bottom - top};
}

PetPlacement ComputePetPlacement(const platform::Rect& canvas, const platform::Rect& petRect, int bottomPad,
                                 int srcW, int srcH) {
    PetPlacement placement;
    if (srcW <= 0 || srcH <= 0 || canvas.w <= 0 || canvas.h <= 0)
        return placement;
    if (petRect.w <= 0 || petRect.h <= 0)
        return placement;
    placement.dest = platform::Rect{petRect.x, petRect.y + bottomPad, petRect.w, petRect.h};
    placement.clip = IntersectRect(placement.dest, canvas);
    if (!NonEmpty(placement.clip))
        return placement;
    placement.visible = true;
    // 整数倍判定：像素画整倍放大最锐利（NEAREST 下每个源像素变成完整方块）。
    if (placement.dest.w % srcW == 0 && placement.dest.h % srcH == 0) {
        placement.integerScale = (placement.dest.w / srcW) == (placement.dest.h / srcH);
    }
    return placement;
}

void BlitPetNearest(const std::uint8_t* src, int srcW, int srcH, int srcStride, bool srcPremultiplied,
                    const PetPlacement& placement, std::uint8_t* dst, int dstW, int dstH) {
    if (src == nullptr || dst == nullptr || !placement.visible)
        return;
    if (srcW <= 0 || srcH <= 0 || placement.dest.w <= 0 || placement.dest.h <= 0)
        return;
    if (placement.clip.w <= 0 || placement.clip.h <= 0)
        return;
    const int clipLeft = std::max(placement.clip.x, 0);
    const int clipTop = std::max(placement.clip.y, 0);
    const int clipRight = std::min(placement.clip.x + placement.clip.w, dstW);
    const int clipBottom = std::min(placement.clip.y + placement.clip.h, dstH);
    if (clipRight <= clipLeft || clipBottom <= clipTop)
        return;

    for (int y = clipTop; y < clipBottom; ++y) {
        // NEAREST：目标像素中心映射回源像素（与 D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR 同取向）。
        int sy = static_cast<int>((static_cast<long long>(y - placement.dest.y) * srcH) / placement.dest.h);
        sy = std::clamp(sy, 0, srcH - 1);
        const std::uint8_t* srcRow = src + static_cast<std::size_t>(sy) * static_cast<std::size_t>(srcStride);
        std::uint8_t* dstRow = dst + static_cast<std::size_t>(y) * static_cast<std::size_t>(dstW) * 4u;
        for (int x = clipLeft; x < clipRight; ++x) {
            int sx =
                static_cast<int>((static_cast<long long>(x - placement.dest.x) * srcW) / placement.dest.w);
            sx = std::clamp(sx, 0, srcW - 1);
            const std::uint8_t* p = srcRow + static_cast<std::size_t>(sx) * 4u;
            std::uint8_t* q = dstRow + static_cast<std::size_t>(x) * 4u;
            if (srcPremultiplied) {
                q[0] = p[0];
                q[1] = p[1];
                q[2] = p[2];
                q[3] = p[3];
            } else {
                const unsigned alpha = p[3];
                q[0] = static_cast<std::uint8_t>((p[0] * alpha + 127u) / 255u);
                q[1] = static_cast<std::uint8_t>((p[1] * alpha + 127u) / 255u);
                q[2] = static_cast<std::uint8_t>((p[2] * alpha + 127u) / 255u);
                q[3] = p[3];
            }
        }
    }
}

void BlendOverlay(const std::uint8_t* overlay, int overlayW, int overlayH, const platform::Rect& dirty,
                  std::uint8_t* dst, int dstW, int dstH) {
    if (overlay == nullptr || dst == nullptr)
        return;
    if (overlayW <= 0 || overlayH <= 0 || dstW <= 0 || dstH <= 0)
        return;
    const platform::Rect area = IntersectRect(dirty, platform::Rect{0, 0, dstW, dstH});
    if (!NonEmpty(area))
        return;
    for (int y = area.y; y < area.y + area.h; ++y) {
        const std::uint8_t* srcRow =
            overlay + static_cast<std::size_t>(y) * static_cast<std::size_t>(overlayW) * 4u;
        std::uint8_t* dstRow = dst + static_cast<std::size_t>(y) * static_cast<std::size_t>(dstW) * 4u;
        for (int x = area.x; x < area.x + area.w; ++x) {
            const std::uint8_t* s = srcRow + static_cast<std::size_t>(x) * 4u;
            if (s[3] == 0)
                continue;
            std::uint8_t* d = dstRow + static_cast<std::size_t>(x) * 4u;
            const unsigned inv = 255u - s[3];
            // 预乘 alpha 的 over 合成：dst = src + dst × (1 − srcA)。
            const unsigned ab =
                static_cast<unsigned>(s[0]) + (static_cast<unsigned>(d[0]) * inv + 127u) / 255u;
            const unsigned ag =
                static_cast<unsigned>(s[1]) + (static_cast<unsigned>(d[1]) * inv + 127u) / 255u;
            const unsigned ar =
                static_cast<unsigned>(s[2]) + (static_cast<unsigned>(d[2]) * inv + 127u) / 255u;
            const unsigned aa =
                static_cast<unsigned>(s[3]) + (static_cast<unsigned>(d[3]) * inv + 127u) / 255u;
            d[0] = static_cast<std::uint8_t>(std::min(ab, 255u));
            d[1] = static_cast<std::uint8_t>(std::min(ag, 255u));
            d[2] = static_cast<std::uint8_t>(std::min(ar, 255u));
            d[3] = static_cast<std::uint8_t>(std::min(aa, 255u));
        }
    }
}

}  // namespace dsh::pet::overlay
