// 画布 / 几何 / 计时常量：与 640x360 播放变体强耦合，属于运行时几何，不作为配置。
// 对应旧版 src/shared/constants.ts（唯一来源，浏览器与桌面共用）。
#pragma once

namespace dsh::pet::behavior {

/** thumb 画布宽 */
inline constexpr double kCanvasW = 640.0;
/** thumb 画布高 */
inline constexpr double kCanvasH = 360.0;

/** 点击/拖拽命中矩形（thumb 640x360 像素坐标） */
struct HitBox {
    double x0 = 200.0;
    double y0 = 50.0;
    double x1 = 440.0;
    double y1 = 335.0;
};

/** 命中矩形常量（旧版 HIT_BOX） */
inline constexpr HitBox kHitBox{};

/** 拖拽判定阈值（px） */
inline constexpr double kDragThreshold = 5.0;

/** 长时间没有工作状态后进入睡眠的默认等待时间（秒）。0 = 不自动睡眠。 */
inline constexpr double kDefaultIdleSleepSec = 30.0;

/** 默认睡眠等待时间（ms）。任务开始会立即打断睡眠。 */
inline constexpr double kIdleSleepMs = kDefaultIdleSleepSec * 1000.0;

/** 移动距离缩放基准（px）：moves.minDist/maxDist 是「基准宠物宽 462px」下的绝对像素，
 *  运行时乘以 实际size/基准 等比缩放——任何缩放下行进距离与人物自身大小成比例。 */
inline constexpr double kPetRefWidth = 462.0;

}  // namespace dsh::pet::behavior
