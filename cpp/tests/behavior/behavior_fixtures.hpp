#pragma once
// M5 行为与物理测试的共用夹具：实测的「右倒 T 型双屏」布局、settle 步进器与身体可见性判据。
// 布局与旧版 src/shared/displays.test.ts 完全一致（两屏 DIP 空间严丝合缝，缝隙 0）：
//   MAIN 0,0 2560x1392 / SIDE 2560,-532 1235x2147；外接矩形 23.7% 的面积不属于任何显示器。

#include <cmath>
#include <vector>

#include "dsh/pet/behavior/constants.hpp"
#include "dsh/pet/behavior/displays.hpp"
#include "dsh/pet/behavior/physics.hpp"

namespace dsh_behavior_test {

using dsh::pet::behavior::Rect;
using dsh::pet::behavior::RegionStepResult;
using dsh::pet::behavior::ThrowSpace;
using dsh::pet::behavior::ThrowState;

/** 实测宠物几何：size 462 的基准宠物 */
inline constexpr double kSize = 462.0;
/** 包围盒高 = size * 9/16 = 259.875 */
inline constexpr double kPetH = (kSize * 9.0) / 16.0;
/** 身体相对包围盒左右各内缩 (HIT_BOX.x0 / 640) * size = 144.375 */
inline constexpr double kSideAllow = (dsh::pet::behavior::kHitBox.x0 / dsh::pet::behavior::kCanvasW) * kSize;

inline const Rect& main_screen() {
    static const Rect r{0.0, 0.0, 2560.0, 1392.0};
    return r;
}

inline const Rect& side_screen() {
    static const Rect r{2560.0, -532.0, 1235.0, 2147.0};
    return r;
}

inline const std::vector<Rect>& areas() {
    static const std::vector<Rect> v{main_screen(), side_screen()};
    return v;
}

inline const ThrowSpace& space() {
    static const ThrowSpace s = dsh::pet::behavior::make_throw_space(areas(), kSize, kSideAllow);
    return s;
}

/** 抛掷步进跑到静止（或到步数上限）的终态 */
struct Settled {
    double x = 0.0;
    double y = 0.0;
    double vx = 0.0;
    double vy = 0.0;
    int screen = -1;
    int steps = 0;
};

inline Settled settle(const ThrowState& start,
                      const dsh::pet::behavior::PhysicsParams& physics = dsh::pet::behavior::kDefaultPhysics,
                      int max_steps = 4000, const ThrowSpace& sp = space(), int lock_screen = -1) {
    ThrowState s = start;
    int screen = dsh::pet::behavior::screen_of_box(sp, start.x, start.y);
    for (int i = 0; i < max_steps; ++i) {
        const RegionStepResult r =
            dsh::pet::behavior::throw_step_region(s, 1.0 / 60.0, sp, physics, lock_screen);
        s = ThrowState{r.x, r.y, r.vx, r.vy};
        screen = r.screen;
        if (r.at_rest)
            return Settled{s.x, s.y, s.vx, s.vy, screen, i + 1};
    }
    return Settled{s.x, s.y, s.vx, s.vy, screen, max_steps};
}

/** 身体（包围盒内缩 sideAllow）是否被某块屏完整盖住 = 用户看得见 */
inline bool body_visible(double x, double y) {
    const double cy = y + kPetH / 2.0;
    return dsh::pet::behavior::rect_at_point(areas(), x + kSideAllow, cy) != nullptr &&
           dsh::pet::behavior::rect_at_point(areas(), x + kSize - kSideAllow - 1.0, cy) != nullptr;
}

inline bool same_rect(const Rect& a, const Rect& b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

/** 旧版测试里的 LCG：rng = (rng * 1103515245 + 12345) & 0x7fffffff（JS number 语义，逐位复刻）*/
class JsLcg {
public:
    explicit JsLcg(double seed) : state_(seed) {}

    double next() {
        // JS 的乘法/加法都是 IEEE-754 double（逐步取整），ToInt32 取模 2^32 后再 & 0x7fffffff
        const double prod = state_ * 1103515245.0 + 12345.0;
        double mod = std::fmod(prod, 4294967296.0);
        if (mod < 0.0)
            mod += 4294967296.0;
        const double signed32 = (mod >= 2147483648.0) ? mod - 4294967296.0 : mod;
        const long long masked = static_cast<long long>(signed32) & 0x7fffffffLL;
        state_ = static_cast<double>(masked);
        return state_ / 2147483647.0;
    }

private:
    double state_;
};

}  // namespace dsh_behavior_test
