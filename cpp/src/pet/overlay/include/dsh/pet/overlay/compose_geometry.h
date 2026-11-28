// SPDX-License-Identifier: MIT
// 画布合成的纯逻辑：宠物帧的缩放落位 + NEAREST 拷贝 + 覆盖层预乘叠加。
// 不含任何 Win32/D2D 调用，可以直接单测（像素级断言）。
#pragma once

#include <cstdint>

#include <dsh/platform/dpi_geometry.h>

namespace dsh::pet::overlay {

/// 宠物帧在画布内的落位（已含 bottomPad 偏移与画布裁剪）。
struct PetPlacement {
  bool visible = false;
  platform::Rect dest;   // 目标矩形（画布坐标，含 bottomPad）
  platform::Rect clip;   // 与画布相交后的可写区域（dest 的子集）
  bool integerScale = false;  // 目标尺寸是源尺寸的整数倍（像素画最锐利的情况）
};

/// bottomPad：旧版 `.pet-stage { transform: translateY(bottomPad) }` 的等价偏移。
PetPlacement ComputePetPlacement(const platform::Rect& canvas, const platform::Rect& petRect,
                                 int bottomPad, int srcW, int srcH);

/// NEAREST 缩放贴图（像素画不糊的关键）。非预乘源会先乘 alpha 再写入。
/// dst 是画布（画布坐标 = dst 像素坐标，stride = dstW*4，预乘 BGRA，自上而下）。
void BlitPetNearest(const std::uint8_t* src, int srcW, int srcH, int srcStride,
                    bool srcPremultiplied, const PetPlacement& placement,
                    std::uint8_t* dst, int dstW, int dstH);

/// 覆盖层（气泡/菜单/提示，预乘 BGRA）按 dirty 区域叠加到画布上：dst = src + dst×(1−srcA)。
void BlendOverlay(const std::uint8_t* overlay, int overlayW, int overlayH,
                  const platform::Rect& dirty, std::uint8_t* dst, int dstW, int dstH);

/// 矩形交集（任一为空返回 {0,0,0,0}）。
platform::Rect IntersectRect(const platform::Rect& a, const platform::Rect& b);

}  // namespace dsh::pet::overlay
