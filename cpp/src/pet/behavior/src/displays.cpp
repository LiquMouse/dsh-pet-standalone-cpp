// 多显示器几何（工作区并集）实现：逐字移植 src/shared/displays.ts。
#include "dsh/pet/behavior/displays.hpp"

#include <algorithm>
#include <limits>

namespace dsh::pet::behavior {

Rect bounding_rect(const std::vector<Rect>& rects) {
    if (rects.empty())
        return Rect{};
    double x0 = std::numeric_limits<double>::infinity();
    double y0 = std::numeric_limits<double>::infinity();
    double x1 = -std::numeric_limits<double>::infinity();
    double y1 = -std::numeric_limits<double>::infinity();
    for (const Rect& r : rects) {
        x0 = std::min(x0, r.x);
        y0 = std::min(y0, r.y);
        x1 = std::max(x1, rect_right(r));
        y1 = std::max(y1, rect_bottom(r));
    }
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

const Rect* rect_at_point(const std::vector<Rect>& rects, double x, double y) {
    for (const Rect& r : rects) {
        if (point_in_rect(r, x, y))
            return &r;
    }
    return nullptr;
}

int index_at_point(const std::vector<Rect>& rects, double x, double y) {
    for (std::size_t i = 0; i < rects.size(); ++i) {
        if (point_in_rect(rects[i], x, y))
            return static_cast<int>(i);
    }
    return -1;
}

double dist_to_rect_sq(const Rect& r, double x, double y) {
    const double dx = std::max(std::max(r.x - x, 0.0), x - rect_right(r));
    const double dy = std::max(std::max(r.y - y, 0.0), y - rect_bottom(r));
    return dx * dx + dy * dy;
}

int nearest_index(const std::vector<Rect>& rects, double x, double y) {
    int best = -1;
    double best_d = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < rects.size(); ++i) {
        const double d = dist_to_rect_sq(rects[i], x, y);
        if (d < best_d) {
            best_d = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

const Rect* resolve_rect(const std::vector<Rect>& rects, double x, double y) {
    const Rect* hit = rect_at_point(rects, x, y);
    if (hit != nullptr)
        return hit;
    const int i = nearest_index(rects, x, y);
    return i < 0 ? nullptr : &rects[static_cast<std::size_t>(i)];
}

Point clamp_point_in_rect(const Rect& r, double x, double y) {
    return Point{std::min(std::max(x, r.x), rect_right(r) - 1.0),
                 std::min(std::max(y, r.y), rect_bottom(r) - 1.0)};
}

Point clamp_point_to_region(const std::vector<Rect>& rects, double x, double y) {
    if (rect_at_point(rects, x, y) != nullptr)
        return Point{x, y};
    const int i = nearest_index(rects, x, y);
    if (i < 0)
        return Point{x, y};
    return clamp_point_in_rect(rects[static_cast<std::size_t>(i)], x, y);
}

double region_area(const std::vector<Rect>& rects) {
    double sum = 0.0;
    for (const Rect& r : rects)
        sum += r.width * r.height;
    return sum;
}

double region_hole_ratio(const std::vector<Rect>& rects) {
    const Rect hull = bounding_rect(rects);
    const double hull_area = hull.width * hull.height;
    if (hull_area <= 0.0)
        return 0.0;
    return std::max(0.0, 1.0 - region_area(rects) / hull_area);
}

std::vector<Rect> translate_rects(const std::vector<Rect>& rects, double dx, double dy) {
    std::vector<Rect> out;
    out.reserve(rects.size());
    for (const Rect& r : rects)
        out.push_back(Rect{r.x + dx, r.y + dy, r.width, r.height});
    return out;
}

}  // namespace dsh::pet::behavior
