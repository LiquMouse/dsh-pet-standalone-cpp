// 几何基元：Point / Vec2 / Rect / BodyBox。与旧版 src/shared/types.ts 的 Rect 同形同坐标语义
// （轴对齐矩形 = 左上角 + 宽高；屏幕坐标，原点不必在 0）。
//
// 本模块（behavior）是纯逻辑层：不 include <windows.h>、不碰 HWND/D3D，全部 double 计算，
// 便于逐位对齐旧 TypeScript 实现（旧版是 JS number = IEEE-754 double）。
#pragma once

namespace dsh::pet::behavior {

/** 二维点（像素坐标） */
struct Point {
    double x = 0.0;
    double y = 0.0;
};

/** 二维向量（速度 px/s、位移 px 共用；与 Point 同形但语义不同，分开写更少误用） */
struct Vec2 {
    double x = 0.0;
    double y = 0.0;
};

/** 轴对齐矩形：显示器工作区、面板、视口共用（旧版 types.ts 的 Rect） */
struct Rect {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
};

/** 身体包围盒（旧版 bodyPixelBox 的返回值）：像素坐标的左右下上四条边 */
struct BodyBox {
    double left = 0.0;
    double top = 0.0;
    double right = 0.0;
    double bottom = 0.0;
};

/** 矩形右缘（不含），旧版 displays.ts 的 rectRight */
inline double rect_right(const Rect& r) {
    return r.x + r.width;
}

/** 矩形下缘（不含），旧版 displays.ts 的 rectBottom */
inline double rect_bottom(const Rect& r) {
    return r.y + r.height;
}

/** 点是否落在矩形内（右/下缘不含：相邻两屏缝隙为 0 时点归左/上那块） */
inline bool point_in_rect(const Rect& r, double x, double y) {
    return x >= r.x && x < rect_right(r) && y >= r.y && y < rect_bottom(r);
}

/** 两矩形是否相交（旧版 physics.ts 的 rectsOverlap，碰撞检测几何） */
inline bool rects_overlap(const BodyBox& a, const BodyBox& b) {
    return a.left < b.right && a.right > b.left && a.top < b.bottom && a.bottom > b.top;
}

}  // namespace dsh::pet::behavior
