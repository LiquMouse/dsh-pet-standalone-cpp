// SPDX-License-Identifier: MIT
// 逐像素命中判定：阈值、stride 填充、包围盒快速剔除、边界点、命中盒换算。
#include <cmath>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <dsh/platform/hit_tester.h>

using dsh::platform::HitBox;
using dsh::platform::HitBoxToClient;
using dsh::platform::HitTester;
using dsh::platform::kCanvasH;
using dsh::platform::kFeetY;
using dsh::platform::kHitClient;
using dsh::platform::kHitTransparent;
using dsh::platform::kStageW;
using dsh::platform::Point;
using dsh::platform::Rect;

namespace {

/// 造一帧 BGRA（预乘）测试图：alphas[y][x] 指定 alpha，RGB 保持 0。
struct TestFrame {
    int width = 0;
    int height = 0;
    int stride = 0;
    std::vector<std::uint8_t> pixels;

    TestFrame(int w, int h, int padding = 0) {
        width = w;
        height = h;
        stride = w * 4 + padding;
        pixels.assign(static_cast<std::size_t>(stride) * h, 0);
        // 行尾填充字节故意写成不透明值：若实现按 width*4 而不是 stride 步进，就会读到它们。
        for (int y = 0; y < h; ++y) {
            std::uint8_t* row = pixels.data() + static_cast<std::size_t>(y) * stride;
            for (int i = 0; i < padding; ++i)
                row[w * 4 + i] = 0xAA;
        }
    }

    void set(int x, int y, std::uint8_t alpha) {
        std::uint8_t* p = pixels.data() + static_cast<std::size_t>(y) * stride + x * 4;
        p[0] = static_cast<std::uint8_t>(alpha / 2);  // 预乘：颜色不得超过 alpha
        p[1] = static_cast<std::uint8_t>(alpha / 2);
        p[2] = 0;
        p[3] = alpha;
    }
};

}  // namespace

// 空帧不命中任何点
TEST_CASE("hit_empty_frame_misses_everything", "[hit]") {
    HitTester tester;
    CHECK(tester.HasFrame() == false);
    CHECK(tester.HitTestClient(Point{0, 0}) == false);
    CHECK(tester.NcHitTest(Point{10, 10}, Point{0, 0}) == kHitTransparent);
}

// 阈值边界：alpha >= threshold 命中
TEST_CASE("hit_alpha_threshold_boundary", "[hit]") {
    TestFrame frame(4, 2);
    frame.set(0, 0, 0);
    frame.set(1, 0, 127);
    frame.set(2, 0, 128);
    frame.set(3, 0, 255);
    HitTester tester;
    tester.SetFrame(frame.pixels.data(), frame.width, frame.height, frame.stride, 128);

    CHECK(tester.HitTestClient(Point{0, 0}) == false);  // 全透明
    CHECK(tester.HitTestClient(Point{1, 0}) == false);  // 127 < 128
    CHECK(tester.HitTestClient(Point{2, 0}) == true);   // 恰好等于阈值
    CHECK(tester.HitTestClient(Point{3, 0}) == true);
    CHECK(tester.Threshold() == 128);
}

// 半透明像素按阈值二分，且不读 stride 填充字节
TEST_CASE("hit_respects_stride_padding", "[hit]") {
    // 宽度 3、行尾 5 字节填充：若实现按 width*4 而不是 stride 步进就会读错行。
    TestFrame frame(3, 3, 5);
    frame.set(2, 1, 200);  // 只有这一处不透明
    HitTester tester;
    tester.SetFrame(frame.pixels.data(), frame.width, frame.height, frame.stride, 128);

    CHECK(tester.HitTestClient(Point{2, 1}) == true);
    CHECK(tester.HitTestClient(Point{0, 0}) == false);
    CHECK(tester.HitTestClient(Point{1, 1}) == false);
    CHECK(tester.HitTestClient(Point{0, 2}) == false);
}

// 不透明包围盒：无命中像素时为空
TEST_CASE("hit_opaque_bounds", "[hit]") {
    TestFrame frame(6, 5);
    HitTester tester;
    tester.SetFrame(frame.pixels.data(), frame.width, frame.height, frame.stride, 128);
    CHECK(tester.OpaqueBounds() == Rect{0, 0, 0, 0});
    CHECK(tester.HitTestClient(Point{2, 2}) == false);

    frame.set(1, 1, 255);
    frame.set(4, 3, 255);
    tester.SetFrame(frame.pixels.data(), frame.width, frame.height, frame.stride, 128);
    CHECK(tester.OpaqueBounds() == Rect{1, 1, 4, 3});  // x:1..4 y:1..3
}

// 屏幕坐标换算：窗口原点平移后再查掩码
TEST_CASE("hit_screen_to_client_origin", "[hit]") {
    TestFrame frame(10, 10);
    frame.set(2, 3, 255);
    HitTester tester;
    tester.SetFrame(frame.pixels.data(), frame.width, frame.height, frame.stride, 128);

    const Point origin{1000, 500};  // 窗口在屏幕上的左上角（可为负，多屏）
    CHECK(tester.HitTestScreen(Point{1002, 503}, origin) == true);
    CHECK(tester.HitTestScreen(Point{1002, 504}, origin) == false);
    CHECK(tester.NcHitTest(Point{1002, 503}, origin) == kHitClient);
    CHECK(tester.NcHitTest(Point{999, 499}, origin) == kHitTransparent);  // 窗口外
}

// 显示器负坐标下的窗口原点仍然正确
TEST_CASE("hit_negative_monitor_origin", "[hit]") {
    TestFrame frame(8, 8);
    frame.set(0, 0, 255);
    HitTester tester;
    tester.SetFrame(frame.pixels.data(), frame.width, frame.height, frame.stride, 128);
    const Point origin{-2560, -5};  // 副屏原点（实测 -2560,-5）
    CHECK(tester.HitTestScreen(Point{-2560, -5}, origin) == true);
    CHECK(tester.HitTestScreen(Point{-2561, -5}, origin) == false);
}

// 非法输入清空掩码而不是崩溃
TEST_CASE("hit_invalid_input_clears_mask", "[hit]") {
    TestFrame frame(4, 4);
    frame.set(0, 0, 255);
    HitTester tester;
    tester.SetFrame(frame.pixels.data(), frame.width, frame.height, frame.stride, 128);
    CHECK(tester.HasFrame() == true);

    tester.SetFrame(nullptr, 4, 4, 16, 128);
    CHECK(tester.HasFrame() == false);
    CHECK(tester.HitTestClient(Point{0, 0}) == false);

    tester.SetFrame(frame.pixels.data(), 0, 4, 16, 128);
    CHECK(tester.HasFrame() == false);

    // stride 小于 width*4：拒绝
    tester.SetFrame(frame.pixels.data(), 4, 4, 8, 128);
    CHECK(tester.HasFrame() == false);
}

// 无 alpha 的整帧：整窗都命中，且包围盒铺满
TEST_CASE("hit_opaque_frame_hits_everywhere", "[hit]") {
    HitTester tester;
    tester.SetOpaque(16, 9);
    CHECK(tester.HasFrame() == true);
    CHECK(tester.OpaqueBounds() == Rect{0, 0, 16, 9});
    CHECK(tester.HitTestClient(Point{0, 0}) == true);
    CHECK(tester.HitTestClient(Point{15, 8}) == true);
    CHECK(tester.HitTestClient(Point{16, 0}) == false);  // 出界
    CHECK(tester.HitTestClient(Point{-1, 0}) == false);

    // 空尺寸退回「无帧」
    tester.SetOpaque(0, 9);
    CHECK(tester.HasFrame() == false);
}

// 阈值越界被夹紧
TEST_CASE("hit_threshold_clamped", "[hit]") {
    TestFrame frame(2, 1);
    frame.set(0, 0, 0);
    frame.set(1, 0, 255);
    HitTester tester;
    tester.SetFrame(frame.pixels.data(), frame.width, frame.height, frame.stride, 0);
    CHECK(tester.Threshold() == 1);  // 0 被夹到 1
    tester.SetFrame(frame.pixels.data(), frame.width, frame.height, frame.stride, 999);
    CHECK(tester.Threshold() == 255);
}

// 命中盒换算与 legacy spriteHitRect 一致
TEST_CASE("hit_box_matches_legacy_sprite_hit_rect", "[hit][geometry]") {
    // 先钉死常量与旧版一致（legacy src/desktop/pointer-target.js 与 src/shared/constants.ts）。
    const HitBox defaults{};
    CHECK(defaults.x0 == 200);
    CHECK(defaults.y0 == 50);
    CHECK(defaults.x1 == 440);
    CHECK(defaults.y1 == 335);
    CHECK(kStageW == 640);
    CHECK(kCanvasH == 360);
    CHECK(kFeetY == 330);

    // 旧实现：窗口 = 宠物包围盒 + 四周 0.5×size 余量；stageW = width - 2×margin。
    // 配置 size=462 在 100% 屏：窗口 924×744（宽 462+2×231，高 282+462）。
    const Rect window{0, 0, 924, 744};
    const int margin = 231;
    const Rect box = HitBoxToClient(window, margin, margin);

    // 浮点参考值 = legacy spriteHitRect（旧实现全程浮点，没有截断）。
    const double refStageW = 924.0 - margin * 2.0;                               // 462
    const double refStageH = refStageW * 360.0 / 640.0;                          // 259.875
    const double refBottomPad = refStageH * (360.0 - 330.0) / 360.0;             // 21.656
    const double refLeft = margin + 200.0 / 640.0 * refStageW;                   // 375.375
    const double refRight = margin + 440.0 / 640.0 * refStageW;                  // 548.625
    const double refTop = margin + refBottomPad + 50.0 / 360.0 * refStageH;      // 288.644
    const double refBottom = margin + refBottomPad + 335.0 / 360.0 * refStageH;  // 493.658

    // C++ 版用同样的浮点口径算，再把四条边各自四舍五入到整数像素：每条边与浮点参考差 <= 0.5px，
    // 宽/高因此可能与浮点差值差 1px（这里 h 量化 205，浮点 205.83）。
    CHECK(std::abs(box.x - refLeft) <= 0.5);
    CHECK(std::abs((box.x + box.w) - refRight) <= 0.5);
    CHECK(std::abs(box.y - refTop) <= 0.5);
    CHECK(std::abs((box.y + box.h) - refBottom) <= 0.5);

    // 量化后的具体值（整数像素，与实现的 lround 同一策略）。
    CHECK(box.x == 375);  // lround(231 + 144.375)
    CHECK(box.y == 289);  // lround(231 + 21.656 + 36.094)
    CHECK(box.w == 174);  // 549 - 375
    CHECK(box.h == 205);  // 494 - 289

    // 150% 屏（配置 size 462 → 宠物 693px）：命中盒整体放大，换算口径不变。
    const Rect window150{0, 0, 1387, 1115};
    const int margin150 = 347;
    const Rect box150 = HitBoxToClient(window150, margin150, margin150);
    const double refStageW150 = 1387.0 - margin150 * 2.0;  // 693
    const double refLeft150 = margin150 + 200.0 / 640.0 * refStageW150;
    CHECK(std::abs(box150.x - refLeft150) <= 0.5);
    CHECK(box150.w > box.w);
    CHECK(box150.h > box.h);
}
