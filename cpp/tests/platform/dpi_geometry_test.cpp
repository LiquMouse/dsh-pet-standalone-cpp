// SPDX-License-Identifier: MIT
// DPI 与多屏几何换算：缩放、物理像素尺寸、屏归属、工作区夹取、外接矩形。
//
// 对齐基准（legacy src/desktop/dpi-linearization.js）：旧版 forced=1 时
// petScale = base × primary/forced = primary，即「物理宽度 = 配置 size × 该屏缩放」。
// 原生实现声明 Per-Monitor V2 直接按物理像素定位，不需要线性化，但结果必须一致。
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <dsh/platform/dpi_geometry.h>

using dsh::platform::ClampIntoWorkArea;
using dsh::platform::Contains;
using dsh::platform::DetectDpiChange;
using dsh::platform::HullOfWorkAreas;
using dsh::platform::Intersects;
using dsh::platform::MonitorDesc;
using dsh::platform::MonitorIndexForPoint;
using dsh::platform::NearestMonitorIndex;
using dsh::platform::PhysicalSizeForConfig;
using dsh::platform::Point;
using dsh::platform::Rect;
using dsh::platform::ScaleFromDpi;

namespace {

// 本机实测布局：主屏 1920×1080@96（原点 0,0），副屏 2560×1600@144（原点 -2560,-5）。
std::vector<MonitorDesc> LabMonitors() {
    MonitorDesc primary;
    primary.bounds = Rect{0, 0, 1920, 1080};
    primary.work = Rect{0, 0, 1920, 1032};
    primary.dpi = 96;
    primary.primary = true;

    MonitorDesc secondary;
    secondary.bounds = Rect{-2560, -5, 2560, 1600};
    secondary.work = Rect{-2560, -5, 2560, 1528};
    secondary.dpi = 144;
    secondary.primary = false;
    return {primary, secondary};
}

}  // namespace

// DPI 缩放：96 = 1.0
TEST_CASE("dpi_scale_from_dpi", "[dpi]") {
    CHECK(ScaleFromDpi(96) == 1.0);
    CHECK(ScaleFromDpi(120) == 1.25);
    CHECK(ScaleFromDpi(144) == 1.5);
    CHECK(ScaleFromDpi(168) == 1.75);
    CHECK(ScaleFromDpi(192) == 2.0);
    CHECK(ScaleFromDpi(0) == 1.0);  // 未知 DPI 按 100% 处理，不放大也不缩小
}

// 配置尺寸到物理像素：对齐 legacy petScale
TEST_CASE("dpi_config_size_to_physical_pixels", "[dpi]") {
    CHECK(PhysicalSizeForConfig(462, 96) == 462);
    CHECK(PhysicalSizeForConfig(462, 120) == 578);  // 577.5 四舍五入
    CHECK(PhysicalSizeForConfig(462, 144) == 693);  // 150% 屏：462 × 1.5（实测 693）
    CHECK(PhysicalSizeForConfig(462, 168) == 809);  // 808.5
    CHECK(PhysicalSizeForConfig(462, 192) == 924);
    CHECK(PhysicalSizeForConfig(0, 144) == 0);
    CHECK(PhysicalSizeForConfig(-10, 144) == 0);
}

// 矩形包含与相交：左闭右开
TEST_CASE("geometry_rect_contains_and_intersects", "[geometry]") {
    const Rect r{10, 20, 100, 50};
    CHECK(Contains(r, Point{10, 20}) == true);
    CHECK(Contains(r, Point{109, 69}) == true);
    CHECK(Contains(r, Point{110, 69}) == false);  // 右边开区间
    CHECK(Contains(r, Point{109, 70}) == false);
    CHECK(Contains(r, Point{9, 20}) == false);

    CHECK(Intersects(Rect{0, 0, 20, 20}, Rect{19, 19, 20, 20}) == true);
    CHECK(Intersects(Rect{0, 0, 20, 20}, Rect{20, 0, 20, 20}) == false);  // 贴边不算相交
    CHECK(Intersects(Rect{0, 0, 0, 20}, Rect{0, 0, 20, 20}) == false);    // 空矩形
}

// 点所属显示器：负坐标多屏
TEST_CASE("monitors_point_lookup", "[geometry][monitors]") {
    const std::vector<MonitorDesc> monitors = LabMonitors();
    const std::span<const MonitorDesc> view(monitors);
    CHECK(MonitorIndexForPoint(view, Point{100, 100}) == 0);
    CHECK(MonitorIndexForPoint(view, Point{-2559, 0}) == 1);
    CHECK(MonitorIndexForPoint(view, Point{-1, -5}) == 1);
    CHECK(MonitorIndexForPoint(view, Point{1920, 10}) == -1);  // 屏外
    CHECK(MonitorIndexForPoint(view, Point{-3000, 10}) == -1);
    CHECK(MonitorIndexForPoint(std::span<const MonitorDesc>(), Point{0, 0}) == -1);
}

// 最近显示器：按矩形距离取
TEST_CASE("monitors_nearest_lookup", "[geometry][monitors]") {
    const std::vector<MonitorDesc> monitors = LabMonitors();
    const std::span<const MonitorDesc> view(monitors);
    CHECK(NearestMonitorIndex(view, Point{100, 100}) == 0);
    CHECK(NearestMonitorIndex(view, Point{-2600, 100}) == 1);
    CHECK(NearestMonitorIndex(view, Point{2000, 500}) == 0);   // 主屏右外侧，离主屏更近
    CHECK(NearestMonitorIndex(view, Point{-2700, 100}) == 1);  // 副屏左外侧
    CHECK(NearestMonitorIndex(std::span<const MonitorDesc>(), Point{0, 0}) == -1);
}

// 工作区外接矩形：覆盖双屏并包含负原点
TEST_CASE("monitors_hull_of_work_areas", "[geometry][monitors]") {
    const std::vector<MonitorDesc> monitors = LabMonitors();
    const Rect hull = HullOfWorkAreas(std::span<const MonitorDesc>(monitors));
    CHECK(hull.x == -2560);
    CHECK(hull.y == -5);
    CHECK(hull.w == 2560 + 1920);  // 4480（与机器虚拟屏宽度一致）
    CHECK(hull.h == 1528);         // 副屏工作区从 -5 到 1523
    CHECK(HullOfWorkAreas(std::span<const MonitorDesc>()) == Rect{0, 0, 0, 0});
}

// 夹进工作区：越界回推，超大截断
TEST_CASE("geometry_clamp_into_work_area", "[geometry]") {
    const Rect work{0, 0, 1920, 1032};
    CHECK(ClampIntoWorkArea(Rect{-100, -50, 200, 100}, work) == Rect{0, 0, 200, 100});
    CHECK(ClampIntoWorkArea(Rect{1900, 1000, 200, 100}, work) == Rect{1720, 932, 200, 100});
    CHECK(ClampIntoWorkArea(Rect{0, 0, 3000, 2000}, work) == Rect{0, 0, 1920, 1032});
    CHECK(ClampIntoWorkArea(Rect{10, 10, 100, 100}, Rect{}) == Rect{10, 10, 100, 100});
}

// DPI 变化检测
TEST_CASE("dpi_change_detection", "[dpi]") {
    const auto same = DetectDpiChange(144, 144);
    CHECK(same.changed == false);
    CHECK(same.from == 144);
    CHECK(same.to == 144);

    const auto changed = DetectDpiChange(96, 144);
    CHECK(changed.changed == true);
    CHECK(changed.from == 96);
    CHECK(changed.to == 144);
}
