// SPDX-License-Identifier: MIT
// dsh-pet-ng platform: DPI 与多屏几何的纯逻辑（不依赖 Win32，可单测）。
//
// 背景：旧 Electron 版为了绕开 Chromium 逐显示器 DIP 换算的「分身闪烁」，用
// --force-device-scale-factor=1 把全部屏塌缩成物理像素坐标系，再用 petScale() 把宠物放大回
// base × primary/forced（见 legacy src/desktop/dpi-linearization.js）。原生实现进程级声明
// Per-Monitor V2，窗口直接按物理像素定位，**不需要**线性化与补偿这套绕行；
// 但可观察结果必须对齐：宠物在某块屏上的物理宽度 == 配置 size × 该屏缩放。
// 因此本文件只保留「配置像素 → 物理像素」这一条换算，并把 legacy 的补偿公式作为对齐基准
// 写在注释与单测里（EqualToLegacyPetScale）。
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace dsh::platform {

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    friend bool operator==(const Rect&, const Rect&) = default;
};

struct Point {
    int x = 0;
    int y = 0;

    friend bool operator==(const Point&, const Point&) = default;
};

/// 一块显示器（物理像素；坐标可为负，多屏原点由系统决定）。
struct MonitorDesc {
    Rect bounds;
    Rect work;
    unsigned dpi = 96;
    bool primary = false;
};

/// 96 DPI = 1.0。
double ScaleFromDpi(unsigned dpi);

/// 配置里的 size（旧版是 DIP/CSS 像素）→ 目标屏上的物理像素。
/// 对齐旧版观感：旧版 petScale = base × primary/forced，forced=1，故物理宽度 = size × 屏缩放。
int PhysicalSizeForConfig(int configSize, unsigned dpi);

/// 点是否落在矩形内（左闭右开，与 Win32 RECT/PtInRect 的取向一致）。
bool Contains(const Rect& r, Point p);

bool IsEmpty(const Rect& r);

/// 两矩形是否相交（面积 > 0 才算）。
bool Intersects(const Rect& a, const Rect& b);

/// 点所属显示器下标；不在任何屏内返回 -1。
int MonitorIndexForPoint(std::span<const MonitorDesc> monitors, Point p);

/// 最近显示器下标（按矩形距离，非面积）；monitors 为空返回 -1。
int NearestMonitorIndex(std::span<const MonitorDesc> monitors, Point p);

/// 所有工作区的外接矩形（多屏不规则摆放时里面有「空洞」，只用作坐标系基准）。
Rect HullOfWorkAreas(std::span<const MonitorDesc> monitors);

/// 把矩形夹进工作区（左上角优先，尺寸超出时取工作区尺寸）。
Rect ClampIntoWorkArea(const Rect& r, const Rect& work);

/// DPI 变化事件：窗口跨屏时用。
struct DpiTransition {
    bool changed = false;
    unsigned from = 96;
    unsigned to = 96;
};

DpiTransition DetectDpiChange(unsigned from, unsigned to);

}  // namespace dsh::platform
