// 移动几何与角落定位：纯计算（无 DOM / rAF），逐字移植 src/shared/motion.ts 的 planMove /
// anchorPixel，外加 src/shared/drive-loops.ts 的漫游位置公式（位置跟动画进度，不按时间插值）。
//
// 坐标语义：planMove 归一化为视口比例（ratio），px 换算由调用方完成；anchorPixel 返回宠物
// 包围盒左上角的像素坐标（与浏览器 CSS 角落语义一致）。
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "dsh/pet/behavior/constants.hpp"
#include "dsh/pet/behavior/geometry.hpp"

namespace dsh::pet::behavior {

/** 支持的角落（旧版类型 Corner 的枚举化） */
enum class Corner { TopLeft, TopRight, BottomLeft, BottomRight };

/** 一个移动动作的参数（config.jsonc 的 moves.default 或 actions[].params，缺字段取 default） */
struct MoveSpec {
    /** 单次行进距离下限（基准宠物宽 462px 下的像素） */
    double min_dist = 60.0;
    /** 单次行进距离上限（同上） */
    double max_dist = 240.0;
    /** 贴边安全距（px，不随缩放） */
    double margin = 20.0;
    /** 动画开头原地不动的秒数 */
    double lead_sec = 2.0;
    /** 动画结尾原地不动的秒数 */
    double tail_sec = 2.0;
};

/** 动作条目里的可选覆盖（旧版 Object.assign({}, moves.default, params) 的 params） */
struct MoveSpecOverride {
    std::optional<double> min_dist;
    std::optional<double> max_dist;
    std::optional<double> margin;
    std::optional<double> lead_sec;
    std::optional<double> tail_sec;
};

/** 合并：未写的字段取 base（只覆盖显式给出的字段） */
MoveSpec merge_move_spec(const MoveSpec& base, const MoveSpecOverride& over);

/** 按宠物实际宽度等比缩放距离：min/max x (size / 462)；margin 与 leadSec/tailSec 不缩放 */
MoveSpec scale_move_spec(const MoveSpec& spec, double size);

/** 旧版 randomBetween 的语义：floor(min + roll*(max-min))，roll ∈ [0,1) */
double roll_move_distance(double min_dist, double max_dist, double roll01);

/** 一次移动的几何规划（视口比例坐标） */
struct MovePlan {
    double start_ratio = 0.0;
    double start_y_ratio = 0.0;
    double target_ratio = 0.0;
    double total_ratio = 0.0;
};

/** plan_move 的输入（距离由调用方先用 roll_move_distance 抽好并按 size 缩放） */
struct MovePlanParams {
    /** 宠物身体中心 x（与 areas 同坐标系） */
    double cx = 0.0;
    /** 宠物身体中心 y */
    double cy = 0.0;
    /** 视口宽 */
    double w = 0.0;
    /** 视口高 */
    double h = 0.0;
    /** 水平方向：+1 向右，-1 向左 */
    int dir = 1;
    /** 本次行进距离（px，正数） */
    double distance = 0.0;
    /** 落点身体两侧各留的安全距（px） */
    double margin = 0.0;
    /** 包围盒宽的一半 */
    double half_w = 0.0;
    /** 身体相对视频盒左/右各留多少像素（默认 0 = 按视频盒贴边） */
    double side_allow = 0.0;
    /** 非空 = 落点可达性按显示器工作区并集判定（多屏；可骑缝行走，但走不进空洞） */
    const std::vector<Rect>* areas = nullptr;
};

/** 计算一次移动的起点/终点比例坐标；目标越出边界时返回 nullopt（走不过去） */
std::optional<MovePlan> plan_move(const MovePlanParams& params);

/** anchor_pixel 的输入 */
struct AnchorParams {
    Corner corner = Corner::TopLeft;
    double margin_x = 0.0;
    double margin_y = 0.0;
    /** 宠物包围盒宽 */
    double size = 0.0;
    /** 视口宽（area 为空时用它构造 {0,0,w,h}） */
    double w = 0.0;
    /** 视口高 */
    double h = 0.0;
    /** 非空 = 角落取该工作区（桌面多屏必须传主屏，否则角落可能落在空洞里） */
    const Rect* area = nullptr;
};

/** 角落 + 边距 -> 宠物包围盒左上角像素坐标 */
Point anchor_pixel(const AnchorParams& params);

/** 一次移动的规划（旧版 drive-loops.ts 的 MovePlanInput，外加动画首尾的静止段） */
struct MovePlanInput {
    double start_ratio = 0.0;
    double start_y_ratio = 0.0;
    double target_ratio = 0.0;
    int dir = 1;
    double total_ratio = 0.0;
    double lead_sec = 0.0;
    double tail_sec = 0.0;
};

/** 移动动画时长未就绪（NaN）时的兜底秒数（旧版 drive-loops 的 10.09） */
inline constexpr double kFallbackMoveDurationSec = 10.09;

/** 漫游单帧结果 */
struct MoveFrame {
    /** 包围盒左上角 x（px） */
    double x = 0.0;
    /** 包围盒左上角 y（px） */
    double y = 0.0;
    /** 本段位移方向：+1 向右，-1 向左 */
    int dir = 1;
    /** false = 已播完，该收工（调用方记下落点比例） */
    bool going = true;
};

/** 漫游位置：**由动画播放进度决定**（不是按时间线性插值），首尾各留 lead/tail 秒原地不动。
 *  公式与旧版 drive-loops.startMoveLoop 逐字一致（含 NaN 时长兜底 10.09 与 travelWindow 下限 0.1）。 */
MoveFrame compute_move_position(const MovePlanInput& plan, double anim_time, double anim_duration,
                                double view_w, double view_h, double half_w, double half_h);

/** 朝向与位移方向（旧版 sprite.tryMove）：面向右或正在播转向动画时向右走，否则向左走 */
int move_direction(bool facing_right, const std::string& current_anim,
                   const std::vector<std::string>& turn_pool);

/** 转向动画播完是否要翻转朝向（旧版 handleEnded：turn 池里的动画播完即翻转） */
bool facing_after_anim_ended(bool facing_right, const std::string& anim,
                             const std::vector<std::string>& turn_pool);

}  // namespace dsh::pet::behavior
