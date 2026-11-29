// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

#include <dsh/platform/dpi_geometry.h>

namespace dsh::platform {
namespace {

int RectDistanceSquared(const Rect& r, Point p) {
    const int dx = p.x < r.x ? r.x - p.x : (p.x >= r.x + r.w ? p.x - (r.x + r.w - 1) : 0);
    const int dy = p.y < r.y ? r.y - p.y : (p.y >= r.y + r.h ? p.y - (r.y + r.h - 1) : 0);
    return dx * dx + dy * dy;
}

}  // namespace

double ScaleFromDpi(unsigned dpi) {
    if (dpi == 0)
        return 1.0;
    return static_cast<double>(dpi) / 96.0;
}

int PhysicalSizeForConfig(int configSize, unsigned dpi) {
    if (configSize <= 0)
        return 0;
    const double scaled = static_cast<double>(configSize) * ScaleFromDpi(dpi);
    return static_cast<int>(std::lround(scaled));
}

bool Contains(const Rect& r, Point p) {
    return p.x >= r.x && p.x < r.x + r.w && p.y >= r.y && p.y < r.y + r.h;
}

bool IsEmpty(const Rect& r) {
    return r.w <= 0 || r.h <= 0;
}

bool Intersects(const Rect& a, const Rect& b) {
    if (IsEmpty(a) || IsEmpty(b))
        return false;
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

int MonitorIndexForPoint(std::span<const MonitorDesc> monitors, Point p) {
    for (std::size_t i = 0; i < monitors.size(); ++i) {
        if (Contains(monitors[i].bounds, p))
            return static_cast<int>(i);
    }
    return -1;
}

int NearestMonitorIndex(std::span<const MonitorDesc> monitors, Point p) {
    if (monitors.empty())
        return -1;
    int best = 0;
    int bestDist = std::numeric_limits<int>::max();
    for (std::size_t i = 0; i < monitors.size(); ++i) {
        const int d = RectDistanceSquared(monitors[i].bounds, p);
        if (d < bestDist) {
            bestDist = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

Rect HullOfWorkAreas(std::span<const MonitorDesc> monitors) {
    if (monitors.empty())
        return Rect{};
    int left = monitors[0].work.x;
    int top = monitors[0].work.y;
    int right = monitors[0].work.x + monitors[0].work.w;
    int bottom = monitors[0].work.y + monitors[0].work.h;
    for (const auto& m : monitors) {
        left = std::min(left, m.work.x);
        top = std::min(top, m.work.y);
        right = std::max(right, m.work.x + m.work.w);
        bottom = std::max(bottom, m.work.y + m.work.h);
    }
    return Rect{left, top, right - left, bottom - top};
}

Rect ClampIntoWorkArea(const Rect& r, const Rect& work) {
    if (IsEmpty(work))
        return r;
    Rect out = r;
    out.w = std::min(out.w, work.w);
    out.h = std::min(out.h, work.h);
    out.x = std::clamp(out.x, work.x, work.x + work.w - out.w);
    out.y = std::clamp(out.y, work.y, work.y + work.h - out.h);
    return out;
}

DpiTransition DetectDpiChange(unsigned from, unsigned to) {
    DpiTransition t;
    t.from = from;
    t.to = to;
    t.changed = (from != to);
    return t;
}

}  // namespace dsh::platform
