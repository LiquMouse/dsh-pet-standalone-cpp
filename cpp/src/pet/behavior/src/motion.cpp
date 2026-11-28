// 移动几何与角落定位实现：逐字移植 src/shared/motion.ts 与 drive-loops.ts 的漫游位置公式。
#include "dsh/pet/behavior/motion.hpp"

#include <algorithm>
#include <cmath>

#include "dsh/pet/behavior/displays.hpp"

namespace dsh::pet::behavior {

MoveSpec merge_move_spec(const MoveSpec& base, const MoveSpecOverride& over) {
    MoveSpec out = base;
    if (over.min_dist)
        out.min_dist = *over.min_dist;
    if (over.max_dist)
        out.max_dist = *over.max_dist;
    if (over.margin)
        out.margin = *over.margin;
    if (over.lead_sec)
        out.lead_sec = *over.lead_sec;
    if (over.tail_sec)
        out.tail_sec = *over.tail_sec;
    return out;
}

MoveSpec scale_move_spec(const MoveSpec& spec, double size) {
    MoveSpec out = spec;
    const double dist_scale = size / kPetRefWidth;
    out.min_dist = spec.min_dist * dist_scale;
    out.max_dist = spec.max_dist * dist_scale;
    // margin / leadSec / tailSec 不随缩放：贴边安全距是像素常量，起收步时长是动画节奏
    return out;
}

double roll_move_distance(double min_dist, double max_dist, double roll01) {
    return std::floor(min_dist + roll01 * (max_dist - min_dist));
}

std::optional<MovePlan> plan_move(const MovePlanParams& p) {
    const double side = p.side_allow;
    const double target = p.cx + static_cast<double>(p.dir) * p.distance;
    if (p.areas != nullptr && !p.areas->empty()) {
        // 身体左右缘各外扩 margin 后都得落在某块屏上（可以分属不同屏 = 允许骑缝行走）
        const double body_half = p.half_w - side;
        if (rect_at_point(*p.areas, target - body_half - p.margin, p.cy) == nullptr)
            return std::nullopt;
        if (rect_at_point(*p.areas, target + body_half + p.margin, p.cy) == nullptr)
            return std::nullopt;
    } else {
        // margin 语义 =「身体到屏幕边缘的安全距」：盒中心可到 margin + halfW - side（身体左缘 = margin）
        const double left_bound = p.margin + p.half_w - side;
        const double right_bound = p.w - p.margin - p.half_w + side;
        if (target < left_bound || target > right_bound)
            return std::nullopt;
    }
    MovePlan plan;
    plan.start_ratio = p.cx / p.w;
    plan.start_y_ratio = p.cy / p.h;
    plan.target_ratio = target / p.w;
    plan.total_ratio = std::abs(target - p.cx) / p.w;
    return plan;
}

Point anchor_pixel(const AnchorParams& p) {
    const double height = (p.size * 9.0) / 16.0;
    const Rect a = (p.area != nullptr) ? *p.area : Rect{0.0, 0.0, p.w, p.h};
    const double left = a.x + p.margin_x;
    const double top = a.y + p.margin_y;
    const double right = a.x + a.width - p.size - p.margin_x;
    const double bottom = a.y + a.height - height - p.margin_y;
    switch (p.corner) {
        case Corner::TopLeft:
            return Point{left, top};
        case Corner::TopRight:
            return Point{right, top};
        case Corner::BottomLeft:
            return Point{left, bottom};
        case Corner::BottomRight:
            return Point{right, bottom};
    }
    return Point{left, top};
}

MoveFrame compute_move_position(const MovePlanInput& plan, double anim_time, double anim_duration,
                                double view_w, double view_h, double half_w, double half_h) {
    const double duration =
        (std::isfinite(anim_duration) && anim_duration > 0.0) ? anim_duration : kFallbackMoveDurationSec;
    const double travel_window = std::max(0.1, duration - plan.lead_sec - plan.tail_sec);
    const double t = anim_time;
    double ratio_x = plan.start_ratio;
    if (t <= plan.lead_sec) {
        ratio_x = plan.start_ratio;
    } else if (t >= duration - plan.tail_sec) {
        ratio_x = plan.target_ratio;
    } else {
        ratio_x = plan.start_ratio +
                  static_cast<double>(plan.dir) * plan.total_ratio * ((t - plan.lead_sec) / travel_window);
    }
    MoveFrame frame;
    // 移动的是窗口（宠物包围盒跟随），角色在本窗口内不动
    frame.x = ratio_x * view_w - half_w;
    frame.y = plan.start_y_ratio * view_h - half_h;
    frame.dir = plan.dir;
    frame.going = t < duration - plan.tail_sec;
    return frame;
}

int move_direction(bool facing_right, const std::string& current_anim,
                   const std::vector<std::string>& turn_pool) {
    const bool playing_turn = std::find(turn_pool.begin(), turn_pool.end(), current_anim) != turn_pool.end();
    // 旧版：(facing === 'right') !== turn.includes(anim) ? 1 : -1
    return (facing_right != playing_turn) ? 1 : -1;
}

bool facing_after_anim_ended(bool facing_right, const std::string& anim,
                             const std::vector<std::string>& turn_pool) {
    if (std::find(turn_pool.begin(), turn_pool.end(), anim) == turn_pool.end())
        return facing_right;
    return !facing_right;
}

}  // namespace dsh::pet::behavior
