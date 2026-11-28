// 拖拽抛掷物理实现：逐字移植 src/shared/physics.ts（纯 double 运算，无平台依赖）。
#include "dsh/pet/behavior/physics.hpp"

#include <algorithm>
#include <cmath>

#include "dsh/pet/behavior/constants.hpp"
#include "dsh/pet/behavior/displays.hpp"

namespace dsh::pet::behavior {
namespace {

// 旧版 Math.hypot 的等价物（两参数版本即可满足全部调用点）
inline double hypot(double a, double b) {
    return std::hypot(a, b);
}

}  // namespace

PhysicsParams PhysicsParams::sanitized() const {
    PhysicsParams out = *this;
    if (!std::isfinite(out.gravity) || out.gravity < 0.0)
        out.gravity = 0.0;
    if (!std::isfinite(out.restitution) || out.restitution < 0.0)
        out.restitution = 0.0;
    if (out.restitution > 1.0)
        out.restitution = 1.0;
    if (!std::isfinite(out.ground_friction) || out.ground_friction < 0.0)
        out.ground_friction = 0.0;
    if (!std::isfinite(out.throw_power) || out.throw_power <= 0.0)
        out.throw_power = kDefaultThrowPower;
    return out;
}

double landing_squash(double impact_speed) {
    const double t =
        std::min(std::max((std::abs(impact_speed) - kSqSoftSpeed) / (kSqHardSpeed - kSqSoftSpeed), 0.0), 1.0);
    return std::min(0.8, 1.0 - t * (1.0 - kSqMaxSquash));
}

double squash_scale(double u, double squash) {
    if (u < 0.45) {
        const double p = u / 0.45;
        return 1.0 - (1.0 - squash) * p * p;
    }
    const double p = (u - 0.45) / 0.55;
    const double c1 = 1.70158;
    const double c3 = c1 + 1.0;
    const double f = 1.0 + c3 * std::pow(p - 1.0, 3.0) + c1 * std::pow(p - 1.0, 2.0);
    return std::min(1.12, squash + (1.0 - squash) * std::max(f, 0.0));
}

ThrowBounds throw_bounds(double view_w, double view_h, double size, double side_allow) {
    const double h = (size * 9.0) / 16.0;
    ThrowBounds b;
    b.min_x = -side_allow;
    b.min_y = 0.0;
    b.max_x = view_w - size + side_allow;
    b.max_y = view_h - h;
    return b;
}

ThrowBounds throw_bounds_in(const Rect& area, double size, double side_allow) {
    const double h = (size * 9.0) / 16.0;
    ThrowBounds b;
    b.min_x = area.x - side_allow;
    b.min_y = area.y;
    b.max_x = rect_right(area) - size + side_allow;
    b.max_y = rect_bottom(area) - h;
    return b;
}

ThrowSpace make_throw_space(const std::vector<Rect>& areas, const std::vector<Rect>& panels, double size,
                            double side_allow) {
    ThrowSpace space;
    space.areas = areas;
    // 面板缺失/不同序：退化用工作区（保持旧行为）
    space.panels = (panels.size() == areas.size()) ? panels : areas;
    space.size = size;
    space.side_allow = side_allow;
    space.bounds.reserve(areas.size());
    for (const Rect& a : areas)
        space.bounds.push_back(throw_bounds_in(a, size, side_allow));
    return space;
}

ThrowSpace make_throw_space(const std::vector<Rect>& areas, double size, double side_allow) {
    return make_throw_space(areas, areas, size, side_allow);
}

int screen_of_box(const ThrowSpace& space, double x, double y) {
    const double cx = x + space.size / 2.0;
    const double cy = y + (space.size * 9.0) / 16.0 / 2.0;
    const int hit = index_at_point(space.areas, cx, cy);
    return hit >= 0 ? hit : nearest_index(space.areas, cx, cy);
}

std::vector<DragSample> trim_trail(const std::vector<DragSample>& trail, double now) {
    const double cutoff = now - kTrailKeepMs;
    std::size_t i = 0;
    while (i < trail.size() && trail[i].t < cutoff)
        ++i;
    if (i == 0)
        return trail;
    return std::vector<DragSample>(trail.begin() + static_cast<std::ptrdiff_t>(i), trail.end());
}

double spring_step(double v, double x, double target, double dt, double power) {
    return v + ((target - x) * kSpringK - v * kSpringC) * power * dt;
}

double soft_clamp_speed(double speed) {
    if (speed <= 0.0)
        return 0.0;
    return kMaxThrowSpeed * (1.0 - std::exp(-speed / kMaxThrowSpeed));
}

std::optional<Vec2> estimate_release_velocity(const std::vector<DragSample>& trail, double now,
                                              const PhysicsParams& physics) {
    if (trail.empty())
        return std::nullopt;
    const DragSample& last = trail.back();
    if (now - last.t > kReleaseStaleMs)
        return std::nullopt;

    std::vector<DragSample> win;
    win.reserve(trail.size());
    for (const DragSample& s : trail) {
        if (now - s.t <= kReleaseWindowMs)
            win.push_back(s);
    }
    if (win.size() < 2)
        return std::nullopt;

    const double t0 = win.front().t;
    const double x0 = win.front().x;
    const double y0 = win.front().y;
    const double t1 = win.back().t;
    const double x1 = win.back().x;
    const double y1 = win.back().y;
    const double span_ms = t1 - t0;
    if (span_ms < kMinSpanMs)
        return std::nullopt;

    const double base_vx = ((x1 - x0) / span_ms) * 1000.0;
    const double base_vy = ((y1 - y0) / span_ms) * 1000.0;
    const double base_speed = hypot(base_vx, base_vy);
    if (base_speed < 1e-6)
        return std::nullopt;  // 窗口内几乎纯抖动：按原地放下处理

    // 分段速度（过密采样向前合并，dt 下限 kSegMinDtMs）
    struct Seg {
        double speed;
        double t_end;
    };
    std::vector<Seg> segs;
    segs.reserve(win.size());
    double px = x0;
    double py = y0;
    double pt = t0;
    for (std::size_t i = 1; i < win.size(); ++i) {
        const double dt = win[i].t - pt;
        if (dt >= kSegMinDtMs) {
            segs.push_back({hypot(win[i].x - px, win[i].y - py) / dt * 1000.0, win[i].t});
            px = win[i].x;
            py = win[i].y;
            pt = win[i].t;
        }
    }
    double peak_speed = base_speed;
    if (!segs.empty()) {
        peak_speed = segs.front().speed;
        for (const Seg& s : segs)
            peak_speed = std::max(peak_speed, s.speed);
    }
    // 末段加速度：末段峰值速度相对首段的斜率（仍在加速的甩动放大初速）
    double accel = 0.0;
    if (segs.size() >= 2) {
        const Seg& last_seg = segs.back();
        const Seg& first_seg = segs.front();
        accel = (last_seg.speed - first_seg.speed) /
                std::max((last_seg.t_end - first_seg.t_end) / 1000.0, kMinSpanMs / 1000.0);
    }
    const double before_clamp = ((1.0 - kPeakWeight) * base_speed + kPeakWeight * peak_speed) *
                                (1.0 + std::min(std::max(accel, 0.0) / kAccelRef, 1.0) * kAccelGainMax);
    const double speed = soft_clamp_speed(before_clamp) * physics.throw_power;
    if (speed < kDeadZoneSpeed)
        return std::nullopt;
    return Vec2{(base_vx / base_speed) * speed, (base_vy / base_speed) * speed};
}

StepResult throw_step(const ThrowState& s, double dt_raw, const ThrowBounds& b,
                      const PhysicsParams& physics) {
    const double dt = std::min(std::max(dt_raw, 0.0), kMaxStepDt);
    double x = s.x;
    double y = s.y;
    double vx = s.vx;
    double vy = s.vy;
    vy += physics.gravity * dt;
    x += vx * dt;
    y += vy * dt;
    bool bounced = false;
    if (x < b.min_x) {
        x = b.min_x;
        vx = std::abs(vx) * physics.restitution;
        bounced = true;
    } else if (x > b.max_x) {
        x = b.max_x;
        vx = -std::abs(vx) * physics.restitution;
        bounced = true;
    }
    if (y < b.min_y) {
        // ceiling_bounce=false：顶部无边界，不夹不弹——宠物飞出屏幕顶部，靠重力落回
        if (physics.ceiling_bounce) {
            y = b.min_y;
            vy = std::abs(vy) * physics.restitution;
            bounced = true;
        }
    } else if (y >= b.max_y) {
        y = b.max_y;
        vx *= std::max(0.0, 1.0 - physics.ground_friction * dt);
        if (std::abs(vy) < kRestVy) {
            vy = 0.0;
        } else {
            vy = -std::abs(vy) * physics.restitution;
        }
        bounced = true;
    }
    const double speed = hypot(vx, vy);
    const bool at_rest = (y >= b.max_y - 1.0 && std::abs(vy) < 1.0 && std::abs(vx) < kRestVx) ||
                         (bounced && speed < kRestVy && std::abs(vy) < 1.0);
    return StepResult{x, y, vx, vy, bounced, at_rest};
}

RegionStepResult throw_step_region(const ThrowState& s, double dt_raw, const ThrowSpace& space,
                                   const PhysicsParams& physics, int lock_screen) {
    const double dt = std::min(std::max(dt_raw, 0.0), kMaxStepDt);
    double x = s.x;
    double y = s.y;
    double vx = s.vx;
    double vy = s.vy;
    vy += physics.gravity * dt;
    x += vx * dt;
    y += vy * dt;
    RegionStepResult out;
    if (space.areas.empty()) {
        out = RegionStepResult{x, y, vx, vy, -1, false, false};
        return out;
    }

    const double h = (space.size * 9.0) / 16.0;
    bool bounced = false;
    // 锁定屏（confineToScreen）：索引越界（飞行途中拔掉显示器导致屏数变少）即视为不锁定
    const bool locked = lock_screen >= 0 && static_cast<std::size_t>(lock_screen) < space.areas.size();
    auto pick = [locked, lock_screen](int i) { return locked ? lock_screen : i; };
    auto index_of = [locked, lock_screen](int i) {
        return static_cast<std::size_t>(locked ? lock_screen : i);
    };
    // 手工构造的 ThrowSpace 可能漏填 panels：与 make_throw_space 同一退化口径（面板 -> 工作区）
    const std::vector<Rect>& panels =
        (space.panels.size() == space.areas.size()) ? space.panels : space.areas;

    // ---- 横向：边界来自身体中心所在屏，放行与否看缝外同高度处有没有像素 ----
    int cur = screen_of_box(space, x, y);
    ThrowBounds b = space.bounds[index_of(cur)];
    const Rect& pa = panels[index_of(cur)];
    const double cy = y + h / 2.0;
    if (x < b.min_x) {
        if (locked || index_at_point(panels, pa.x - 1.0, cy) < 0) {
            x = b.min_x;
            vx = std::abs(vx) * physics.restitution;
            bounced = true;
        }
    } else if (x > b.max_x) {
        if (locked || index_at_point(panels, rect_right(pa), cy) < 0) {
            x = b.max_x;
            vx = -std::abs(vx) * physics.restitution;
            bounced = true;
        }
    }

    // ---- 纵向（横向若被夹回，身体中心可能已换屏，重新定位）----
    cur = screen_of_box(space, x, y);
    b = space.bounds[index_of(cur)];
    const Rect& pa2 = panels[index_of(cur)];
    const double cx = x + space.size / 2.0;
    if (y < b.min_y) {
        // ceiling_bounce=false：顶部无边界，不夹不弹——宠物飞出屏幕顶部，靠重力落回
        if (physics.ceiling_bounce && (locked || index_at_point(panels, cx, pa2.y - 1.0) < 0)) {
            y = b.min_y;
            vy = std::abs(vy) * physics.restitution;
            bounced = true;
        }
    } else if (y >= b.max_y) {
        // 下方还有一块屏（上下排布的桌面）⇒ 不当地面，继续往下掉
        if (locked || index_at_point(panels, cx, rect_bottom(pa2)) < 0) {
            y = b.max_y;
            vx *= std::max(0.0, 1.0 - physics.ground_friction * dt);
            if (std::abs(vy) < kRestVy) {
                vy = 0.0;
            } else {
                vy = -std::abs(vy) * physics.restitution;
            }
            bounced = true;
        }
    }

    cur = pick(screen_of_box(space, x, y));
    b = space.bounds[static_cast<std::size_t>(cur)];
    const double speed = hypot(vx, vy);
    const bool at_rest = (y >= b.max_y - 1.0 && std::abs(vy) < 1.0 && std::abs(vx) < kRestVx) ||
                         (bounced && speed < kRestVy && std::abs(vy) < 1.0);
    out = RegionStepResult{x, y, vx, vy, cur, bounced, at_rest};
    return out;
}

BodyBox body_pixel_box(double x, double y, double size, double bottom_pad) {
    const double h = (size * 9.0) / 16.0;
    BodyBox box;
    box.left = x + (kHitBox.x0 / kCanvasW) * size;
    box.top = y + bottom_pad + (kHitBox.y0 / kCanvasH) * h;
    box.right = x + (kHitBox.x1 / kCanvasW) * size;
    box.bottom = y + bottom_pad + (kHitBox.y1 / kCanvasH) * h;
    return box;
}

std::optional<CollideResult> collide_pet(const PetCollider& fly, const PetCollider& hit) {
    const double hf = (fly.size * 9.0) / 16.0 / 2.0;
    const double hh = (hit.size * 9.0) / 16.0 / 2.0;
    const double cx = hit.x + hit.size / 2.0 - (fly.x + fly.size / 2.0);
    const double cy = hit.y + hh - (fly.y + hf);
    const double dist = hypot(cx, cy);
    if (dist < 1e-6)
        return std::nullopt;  // 中心重合：无法定碰撞法向，跳过本帧
    const double nx = cx / dist;
    const double ny = cy / dist;
    // 相对速度在法向的投影（碰撞方向 = fly -> hit，正 = 正在接近）
    const double vrel = (fly.vx - hit.vx) * nx + (fly.vy - hit.vy) * ny;
    if (vrel <= 0.0)
        return std::nullopt;  // 正在分离：不再弹（避免重叠帧反复触发）
    const double e = kPetBounceE;
    const double m1 = fly.size * fly.size;
    const double m2 = hit.size * hit.size;
    const double v1n = fly.vx * nx + fly.vy * ny;
    const double v2n = hit.vx * nx + hit.vy * ny;
    const double v1n2 = ((m1 - e * m2) * v1n + (1.0 + e) * m2 * v2n) / (m1 + m2);
    const double v2n2 = ((m2 - e * m1) * v2n + (1.0 + e) * m1 * v1n) / (m1 + m2);
    // 组合：切向分量（原速度 - 法向分量）不变 + 新法向分量
    CollideResult r;
    r.fvx = fly.vx - v1n * nx + v1n2 * nx;
    r.fvy = fly.vy - v1n * ny + v1n2 * ny;
    r.hvx = hit.vx - v2n * nx + v2n2 * nx;
    r.hvy = hit.vy - v2n * ny + v2n2 * ny;
    return r;
}

}  // namespace dsh::pet::behavior
