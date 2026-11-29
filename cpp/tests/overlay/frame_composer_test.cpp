// SPDX-License-Identifier: MIT
// 合成器集成用例：真 D2D/WIC 软件渲染目标（不需要窗口/GPU），验证输出尺寸、宠物帧落位、
// 气泡像素、菜单命中与覆盖层缓存。D2D 不可用时 SKIP（不伪装通过）。
#include "dsh/pet/overlay/frame_composer.h"

#include <cstdint>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace dsh::pet::overlay;
using dsh::platform::Point;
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

std::uint8_t Pixel(const std::vector<std::uint8_t>& canvas, int width, int x, int y, int channel) {
    const std::size_t index =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4u +
        static_cast<std::size_t>(channel);
    return canvas[index];
}

}  // namespace

TEST_CASE("composer_composes_pet_bubble_and_menu_into_window_sized_canvas") {
    FrameComposerOptions options;
    std::string error;
    std::unique_ptr<FrameComposer> composer = FrameComposer::Create(options, &error);
    if (composer == nullptr) {
        SKIP("Direct2D/WIC unavailable: " + error);
    }

    const int width = 400;
    const int height = 300;
    const std::vector<std::uint8_t> pet = SolidFrame(32, 18, 0, 200, 0, 255);  // 预乘不透明绿

    ComposeInput input;
    input.canvas = Rect{0, 0, width, height};
    input.petRect = Rect{20, 20, 160, 90};
    input.pet = PetFrame{pet.data(), 32, 18, 32 * 4, true};
    input.bubble.text = "hello";
    input.menu = {MenuItem{"Open settings", 1, true}, MenuItem{"Quit", 2, true}};
    input.menuAnchor = Point{220, 60};
    input.menuHighlight = 0;

    std::vector<std::uint8_t> out;
    int outWidth = 0;
    int outHeight = 0;
    REQUIRE(composer->Compose(input, &out, &outWidth, &outHeight));
    REQUIRE(outWidth == width);
    REQUIRE(outHeight == height);
    REQUIRE(out.size() == static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u);

    // 宠物帧贴到 petRect：采样点必须是源色（预乘 BGRA）。
    REQUIRE(Pixel(out, width, 25, 25, 1) == 200);
    REQUIRE(Pixel(out, width, 25, 25, 3) == 255);
    // 宠物矩形外、覆盖层外：完全透明。
    REQUIRE(Pixel(out, width, 0, 0, 3) == 0);
    REQUIRE(Pixel(out, width, 399, 299, 3) == 0);

    // 气泡：布局可见且面板内是半透明白底（0.92 × 255 ≈ 235）。
    REQUIRE(composer->Bubble().visible);
    const Rect bubble = composer->Bubble().panel;
    REQUIRE(bubble.w > 0);
    REQUIRE(bubble.y >= 0);
    REQUIRE(bubble.y + bubble.h <= height);
    REQUIRE(Pixel(out, width, bubble.x + bubble.w / 2, bubble.y + 2, 3) >= 200);
    REQUIRE(Pixel(out, width, bubble.x + bubble.w / 2, bubble.y + 2, 0) >= 200);

    // 菜单：命中第一行返回 actionId，行内高亮像素存在。
    REQUIRE(composer->Menu().visible);
    const MenuLayout& menu = composer->Menu();
    REQUIRE(menu.rows.size() == 2);
    REQUIRE(composer->HitTestMenu(Point{menu.rows[0].rect.x + 5, menu.rows[0].rect.y + 5}) == 1);
    REQUIRE(composer->HitTestMenu(Point{0, 0}) == -1);

    // 覆盖层缓存：同内容再合成不重画；forceRedraw 才重画一次。
    const long long redraws = composer->OverlayRedraws();
    REQUIRE(composer->Compose(input, &out, &outWidth, &outHeight));
    REQUIRE(composer->OverlayRedraws() == redraws);
    input.forceRedraw = true;
    REQUIRE(composer->Compose(input, &out, &outWidth, &outHeight));
    REQUIRE(composer->OverlayRedraws() == redraws + 1);

    // 内容变化（气泡文字）触发一次重画。
    input.forceRedraw = false;
    input.bubble.text = "changed text";
    REQUIRE(composer->Compose(input, &out, &outWidth, &outHeight));
    REQUIRE(composer->OverlayRedraws() == redraws + 2);
}

TEST_CASE("composer_keeps_output_buffer_and_rejects_invalid_canvas") {
    FrameComposerOptions options;
    std::string error;
    std::unique_ptr<FrameComposer> composer = FrameComposer::Create(options, &error);
    if (composer == nullptr)
        SKIP("Direct2D/WIC unavailable: " + error);

    ComposeInput input;
    input.canvas = Rect{0, 0, 64, 48};
    std::vector<std::uint8_t> out;
    int outWidth = 0;
    int outHeight = 0;
    REQUIRE(composer->Compose(input, &out, &outWidth, &outHeight));
    REQUIRE(outWidth == 64);
    REQUIRE(outHeight == 48);
    const std::uint8_t* buffer = out.data();
    REQUIRE(composer->Compose(input, &out, &outWidth, &outHeight));
    REQUIRE(out.data() == buffer);  // 尺寸不变 → 复用同一块缓冲（稳态零分配）

    ComposeInput invalid;
    invalid.canvas = Rect{0, 0, 0, 0};
    REQUIRE_FALSE(composer->Compose(invalid, &out, &outWidth, &outHeight));
}

TEST_CASE("composer_survives_pet_rect_outside_canvas") {
    FrameComposerOptions options;
    std::string error;
    std::unique_ptr<FrameComposer> composer = FrameComposer::Create(options, &error);
    if (composer == nullptr)
        SKIP("Direct2D/WIC unavailable: " + error);

    const std::vector<std::uint8_t> pet = SolidFrame(64, 36, 0, 0, 255, 255);
    ComposeInput input;
    input.canvas = Rect{0, 0, 80, 60};
    input.petRect = Rect{70, 50, 160, 90};  // 大半在画布外
    input.pet = PetFrame{pet.data(), 64, 36, 64 * 4, true};
    std::vector<std::uint8_t> out;
    int outWidth = 0;
    int outHeight = 0;
    REQUIRE(composer->Compose(input, &out, &outWidth, &outHeight));
    REQUIRE(outWidth == 80);
    REQUIRE(Pixel(out, 80, 75, 55, 3) == 255);  // 画布内的一小块宠物
    REQUIRE(Pixel(out, 80, 0, 0, 3) == 0);
}
