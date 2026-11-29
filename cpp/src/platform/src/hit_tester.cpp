// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>

#include <dsh/platform/hit_tester.h>

namespace dsh::platform {

void HitTester::SetFrame(const std::uint8_t* bgra, int width, int height, int stride, int threshold) {
    if (bgra == nullptr || width <= 0 || height <= 0 || stride < width * 4) {
        Clear();
        return;
    }
    const int thr = std::clamp(threshold, 1, 255);
    const std::size_t need = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (alpha_.size() != need)
        alpha_.assign(need, 0);
    // 只抽 alpha 通道（一次顺序 memcpy 量级），掩码推迟到第一次命中查询再算。
    for (int y = 0; y < height; ++y) {
        const std::uint8_t* row = bgra + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride);
        std::uint8_t* out = alpha_.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
        for (int x = 0; x < width; ++x)
            out[x] = row[x * 4 + 3];
    }
    width_ = width;
    height_ = height;
    threshold_ = thr;
    hasFrame_ = true;
    maskDirty_ = true;
}

void HitTester::EnsureMask() const {
    if (!maskDirty_ || !hasFrame_ || width_ <= 0 || height_ <= 0)
        return;
    const std::size_t need = static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_);
    if (mask_.size() != need)
        mask_.assign(need, 0);
    int minX = width_;
    int minY = height_;
    int maxX = -1;
    int maxY = -1;
    for (int y = 0; y < height_; ++y) {
        const std::uint8_t* row =
            alpha_.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width_);
        std::uint8_t* out = mask_.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width_);
        for (int x = 0; x < width_; ++x) {
            const std::uint8_t hit = (row[x] >= threshold_) ? 1 : 0;
            out[x] = hit;
            if (hit) {
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
            }
        }
    }
    opaqueBounds_ = maxX < 0 ? Rect{} : Rect{minX, minY, maxX - minX + 1, maxY - minY + 1};
    maskDirty_ = false;
}

std::span<const std::uint8_t> HitTester::Mask() {
    EnsureMask();
    return mask_;
}

void HitTester::SetOpaque(int width, int height) {
    if (width <= 0 || height <= 0) {
        Clear();
        return;
    }
    const std::size_t need = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (mask_.size() != need)
        mask_.assign(need, 1);
    std::fill(mask_.begin(), mask_.end(), static_cast<std::uint8_t>(1));
    width_ = width;
    height_ = height;
    hasFrame_ = true;
    maskDirty_ = false;
    opaqueBounds_ = Rect{0, 0, width, height};
}

void HitTester::Clear() {
    mask_.clear();
    alpha_.clear();
    maskDirty_ = false;
    width_ = 0;
    height_ = 0;
    hasFrame_ = false;
    opaqueBounds_ = Rect{};
}

bool HitTester::HitTestClient(Point clientPoint) const {
    EnsureMask();
    if (!hasFrame_)
        return false;
    if (!Contains(opaqueBounds_, clientPoint))
        return false;
    const std::size_t index = static_cast<std::size_t>(clientPoint.y) * static_cast<std::size_t>(width_) +
                              static_cast<std::size_t>(clientPoint.x);
    if (index >= mask_.size())
        return false;
    return mask_[index] != 0;
}

bool HitTester::HitTestScreen(Point screenPoint, Point windowOrigin) const {
    const Point client{screenPoint.x - windowOrigin.x, screenPoint.y - windowOrigin.y};
    return HitTestClient(client);
}

int HitTester::NcHitTest(Point screenPoint, Point windowOrigin) const {
    return HitTestScreen(screenPoint, windowOrigin) ? kHitClient : kHitTransparent;
}

Rect HitBoxToClient(const Rect& clientRect, int marginLeft, int marginTop, HitBox box) {
    const double stageW = clientRect.w - marginLeft * 2.0;
    if (stageW <= 0.0)
        return Rect{};
    // 旧实现全程浮点；这里用同样的浮点口径算，最后把四条边各自四舍五入到整数像素
    // （每条边误差 ≤ 0.5px，宽/高因此可能与浮点差值差 1px）。
    const double stageH = stageW * kCanvasH / kStageW;
    // legacy spriteHitRect 把「脚底以下的画布余量」也算进纵向偏移，这里保持一致。
    const double bottomPad = stageH * (kCanvasH - kFeetY) / kCanvasH;
    const double originX = clientRect.x + marginLeft;
    const double originY = clientRect.y + marginTop + bottomPad;
    const int left = static_cast<int>(std::lround(originX + box.x0 / static_cast<double>(kStageW) * stageW));
    const int right = static_cast<int>(std::lround(originX + box.x1 / static_cast<double>(kStageW) * stageW));
    const int top = static_cast<int>(std::lround(originY + box.y0 / static_cast<double>(kCanvasH) * stageH));
    const int bottom =
        static_cast<int>(std::lround(originY + box.y1 / static_cast<double>(kCanvasH) * stageH));
    return Rect{left, top, right - left, bottom - top};
}

}  // namespace dsh::platform
