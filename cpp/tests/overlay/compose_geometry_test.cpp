// SPDX-License-Identifier: MIT
// 画布合成几何的像素级断言：落位（含 bottomPad）、NEAREST 缩放、裁剪、预乘 over。
#include "dsh/pet/overlay/compose_geometry.h"

#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace dsh::pet::overlay;
using dsh::platform::Rect;

namespace {

std::vector<std::uint8_t> SolidFrame(int width, int height, std::uint8_t b, std::uint8_t g, std::uint8_t r,
                                     std::uint8_t a) {
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u,
                                     0);
    for (std::size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i + 0] = b;
        pixels[i + 1] = g;
        pixels[i + 2] = r;
        pixels[i + 3] = a;
    }
    return pixels;
}

std::uint8_t PixelAt(const std::vector<std::uint8_t>& canvas, int canvasW, int x, int y, int channel) {
    const std::size_t index =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(canvasW) + static_cast<std::size_t>(x)) * 4u +
        static_cast<std::size_t>(channel);
    return canvas[index];
}

}  // namespace

TEST_CASE("pet_placement_applies_bottom_pad") {
    const PetPlacement placement =
        ComputePetPlacement(Rect{0, 0, 400, 300}, Rect{20, 20, 160, 90}, 7, 640, 360);
    REQUIRE(placement.visible);
    REQUIRE(placement.dest.x == 20);
    REQUIRE(placement.dest.y == 27);  // 20 + bottomPad
    REQUIRE(placement.dest.w == 160);
    REQUIRE(placement.dest.h == 90);
    REQUIRE(placement.clip == placement.dest);
}

TEST_CASE("pet_placement_integer_scale_detection") {
    // 640×360 → 320×180：非整倍（0.5×），integerScale=false；但 0.5 也是「整块复制」方向。
    const PetPlacement half = ComputePetPlacement(Rect{0, 0, 400, 300}, Rect{0, 0, 320, 180}, 0, 640, 360);
    REQUIRE_FALSE(half.integerScale);
    const PetPlacement doubled =
        ComputePetPlacement(Rect{0, 0, 4000, 3000}, Rect{0, 0, 1280, 720}, 0, 640, 360);
    REQUIRE(doubled.integerScale);
}

TEST_CASE("pet_placement_clips_when_partially_outside_canvas") {
    const PetPlacement placement =
        ComputePetPlacement(Rect{0, 0, 100, 100}, Rect{-10, 50, 40, 40}, 0, 20, 20);
    REQUIRE(placement.visible);
    REQUIRE(placement.clip == Rect{0, 50, 30, 40});
}

TEST_CASE("pet_placement_invisible_when_fully_outside_or_degenerate") {
    REQUIRE_FALSE(ComputePetPlacement(Rect{0, 0, 100, 100}, Rect{200, 200, 40, 40}, 0, 20, 20).visible);
    REQUIRE_FALSE(ComputePetPlacement(Rect{0, 0, 100, 100}, Rect{10, 10, 0, 40}, 0, 20, 20).visible);
    REQUIRE_FALSE(ComputePetPlacement(Rect{0, 0, 0, 0}, Rect{10, 10, 40, 40}, 0, 20, 20).visible);
}

TEST_CASE("nearest_blit_keeps_pixel_art_blocks_at_integer_scale") {
    // 2×2 源，放大 4 倍到 8×8：每个源像素必须变成 4×4 的同色块（NEAREST 的核心性质）。
    std::vector<std::uint8_t> source(2 * 2 * 4, 0);
    const std::uint8_t colors[4][4] = {
        {10, 20, 30, 255}, {40, 50, 60, 255}, {70, 80, 90, 255}, {100, 110, 120, 255}};
    for (int i = 0; i < 4; ++i) {
        for (int c = 0; c < 4; ++c)
            source[static_cast<std::size_t>(i) * 4u + static_cast<std::size_t>(c)] = colors[i][c];
    }
    std::vector<std::uint8_t> canvas(16 * 16 * 4, 0);
    const PetPlacement placement = ComputePetPlacement(Rect{0, 0, 16, 16}, Rect{0, 0, 8, 8}, 0, 2, 2);
    REQUIRE(placement.integerScale);
    BlitPetNearest(source.data(), 2, 2, 2 * 4, true, placement, canvas.data(), 16, 16);
    for (int by = 0; by < 2; ++by) {
        for (int bx = 0; bx < 2; ++bx) {
            const int srcIndex = by * 2 + bx;
            for (int dy = 0; dy < 4; ++dy) {
                for (int dx = 0; dx < 4; ++dx) {
                    const int x = bx * 4 + dx;
                    const int y = by * 4 + dy;
                    REQUIRE(PixelAt(canvas, 16, x, y, 0) == colors[srcIndex][0]);
                    REQUIRE(PixelAt(canvas, 16, x, y, 1) == colors[srcIndex][1]);
                    REQUIRE(PixelAt(canvas, 16, x, y, 2) == colors[srcIndex][2]);
                    REQUIRE(PixelAt(canvas, 16, x, y, 3) == 255);
                }
            }
        }
    }
}

TEST_CASE("nearest_blit_premultiplies_straight_alpha_source") {
    std::vector<std::uint8_t> source(4, 0);
    source[0] = 255;  // B
    source[1] = 128;  // G
    source[2] = 64;   // R
    source[3] = 128;  // A（约 50%）
    std::vector<std::uint8_t> canvas(4 * 4 * 4, 0);
    const PetPlacement placement = ComputePetPlacement(Rect{0, 0, 4, 4}, Rect{0, 0, 4, 4}, 0, 1, 1);
    BlitPetNearest(source.data(), 1, 1, 4, false, placement, canvas.data(), 4, 4);
    REQUIRE(PixelAt(canvas, 4, 0, 0, 0) == 128);
    REQUIRE(PixelAt(canvas, 4, 0, 0, 1) == 64);
    REQUIRE(PixelAt(canvas, 4, 0, 0, 2) == 32);
    REQUIRE(PixelAt(canvas, 4, 0, 0, 3) == 128);
}

TEST_CASE("nearest_blit_clips_partial_pet_without_crashing") {
    const std::vector<std::uint8_t> source = SolidFrame(20, 20, 10, 20, 30, 255);
    std::vector<std::uint8_t> canvas(100 * 100 * 4, 0);
    const PetPlacement placement =
        ComputePetPlacement(Rect{0, 0, 100, 100}, Rect{-10, 50, 40, 40}, 0, 20, 20);
    BlitPetNearest(source.data(), 20, 20, 20 * 4, true, placement, canvas.data(), 100, 100);
    REQUIRE(PixelAt(canvas, 100, 0, 50, 3) == 255);
    REQUIRE(PixelAt(canvas, 100, 29, 89, 3) == 255);
    REQUIRE(PixelAt(canvas, 100, 30, 89, 3) == 0);  // 裁剪边界外
    REQUIRE(PixelAt(canvas, 100, 0, 49, 3) == 0);
}

TEST_CASE("blend_overlay_uses_premultiplied_over") {
    std::vector<std::uint8_t> canvas(2 * 2 * 4, 0);
    // 画布底层：不透明蓝 (B=255)
    for (std::size_t i = 0; i < canvas.size(); i += 4) {
        canvas[i + 0] = 255;
        canvas[i + 3] = 255;
    }
    std::vector<std::uint8_t> overlay(2 * 2 * 4, 0);
    overlay[0] = 0;  // 预乘后的半透明红：B = 0, G = 0, R = 128, A = 128
    overlay[1] = 0;
    overlay[2] = 128;
    overlay[3] = 128;
    BlendOverlay(overlay.data(), 2, 2, Rect{0, 0, 2, 2}, canvas.data(), 2, 2);
    // dst = src + dst×(1−srcA)：B = 0 + 255×127/255 = 127，R = 128 + 0 = 128，A = 128 + 127 = 255。
    REQUIRE(canvas[0] == 127);
    REQUIRE(canvas[2] == 128);
    REQUIRE(canvas[3] == 255);
}

TEST_CASE("blend_overlay_skips_transparent_and_respects_dirty_rect") {
    std::vector<std::uint8_t> canvas(4 * 4 * 4, 0);
    std::vector<std::uint8_t> overlay(4 * 4 * 4, 0);
    for (std::size_t i = 0; i < overlay.size(); i += 4) {
        overlay[i + 0] = 0;
        overlay[i + 1] = 0;
        overlay[i + 2] = 255;  // 预乘不透明红
        overlay[i + 3] = 255;
    }
    BlendOverlay(overlay.data(), 4, 4, Rect{1, 1, 1, 1}, canvas.data(), 4, 4);
    REQUIRE(PixelAt(canvas, 4, 1, 1, 3) == 255);
    REQUIRE(PixelAt(canvas, 4, 0, 0, 3) == 0);
    REQUIRE(PixelAt(canvas, 4, 2, 1, 3) == 0);
}

TEST_CASE("intersect_rect_handles_empty_and_partial_overlap") {
    REQUIRE(IntersectRect(Rect{0, 0, 10, 10}, Rect{5, 5, 10, 10}) == Rect{5, 5, 5, 5});
    REQUIRE(IntersectRect(Rect{0, 0, 10, 10}, Rect{20, 20, 5, 5}).w == 0);
    REQUIRE(IntersectRect(Rect{0, 0, 0, 10}, Rect{0, 0, 10, 10}).w == 0);
}
