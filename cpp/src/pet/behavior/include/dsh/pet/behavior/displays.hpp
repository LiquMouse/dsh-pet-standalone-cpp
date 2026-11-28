// 多显示器几何：把「桌面」建模为**工作区矩形的并集**，而不是它们的外接矩形。
//
// 为什么必须是并集：显示器摆放不规则时（副屏竖置且上下都超出主屏、屏幕错位排列等），
// 外接矩形里会出现大片不属于任何显示器的**空洞**，以外接矩形为边界的漫游/抛掷/角落定位
// 会把宠物放进空洞里——用户完全看不到它。实测一例右倒 T 型双屏：外接矩形 23.7% 是空洞。
//
// 逐字移植自 src/shared/displays.ts（纯函数、同坐标系），旧用例见 tests 里的
// behavior/displays/* 与 docs/behavior-port.md 的对照表。
#pragma once

#include <vector>

#include "dsh/pet/behavior/geometry.hpp"

namespace dsh::pet::behavior {

/** 外接矩形：VIEW 仍取它（坐标系原点与比例换算基准），但**边界判定一律走并集**。
 *  空列表返回 0×0（调用方兜底）。 */
Rect bounding_rect(const std::vector<Rect>& rects);

/** 点被哪块屏覆盖；无则 nullptr。重叠时取列表中第一块（与 Chromium「先发现者优先」一致） */
const Rect* rect_at_point(const std::vector<Rect>& rects, double x, double y);

/** 同上，返回下标（-1 = 无覆盖）：抛掷需要用下标记住「当前所在屏」 */
int index_at_point(const std::vector<Rect>& rects, double x, double y);

/** 点到矩形的最短距离平方（点在矩形内为 0） */
double dist_to_rect_sq(const Rect& r, double x, double y);

/** 离点最近的屏下标（并集非空时恒有解；空列表返回 -1） */
int nearest_index(const std::vector<Rect>& rects, double x, double y);

/** 点所在屏；不在任何屏上时取最近的那块（空列表返回 nullptr） */
const Rect* resolve_rect(const std::vector<Rect>& rects, double x, double y);

/** 把点夹进指定矩形（右/下缘留 1px，保证夹取结果仍满足 point_in_rect） */
Point clamp_point_in_rect(const Rect& r, double x, double y);

/** 把点夹进并集：已在并集内原样返回，否则夹进最近的那块屏（拔插显示器后把空洞里的宠物拉回） */
Point clamp_point_to_region(const std::vector<Rect>& rects, double x, double y);

/** 并集面积（各屏不重叠时 = 面积和；重叠会重复计，仅作诊断用） */
double region_area(const std::vector<Rect>& rects);

/** 外接矩形中不属于任何显示器的面积占比 0~1（诊断/日志用；矩形不重叠时精确） */
double region_hole_ratio(const std::vector<Rect>& rects);

/** 把一组矩形整体平移（屏幕坐标 → 视口相对坐标：减去 VIEW 原点） */
std::vector<Rect> translate_rects(const std::vector<Rect>& rects, double dx, double dy);

}  // namespace dsh::pet::behavior
