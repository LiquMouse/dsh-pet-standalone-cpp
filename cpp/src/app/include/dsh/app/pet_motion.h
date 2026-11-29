// SPDX-License-Identifier: MIT
// 宠物运动胶水（app 层）：把 behavior 模块的纯物理接到窗口/指针事件上。
//
// 单位约定：**配置像素（DIP）**。behavior 的常数来自旧版 CSS 像素世界（size=462 基准），
// 用物理像素跑会让 150% 屏上的重力/甩抛速度变快约 1.5 倍；因此这里保持 DIP，
// 由调用方在“屏幕坐标 ↔ DIP”边界上乘除该宠物所在屏的 scale。
#pragma once

#include <cstdint>
#include <vector>

#include "dsh/pet/behavior/drive.hpp"
#include "dsh/pet/behavior/geometry.hpp"
#include "dsh/pet/behavior/physics.hpp"

namespace dsh::app {

struct MotionConfig {
    double size_dip = 462.0;
    double side_allow_dip = 144.4;  // 身体左右内缩（旧版 HIT_BOX.x0/640 × size）
    dsh::pet::behavior::PhysicsParams physics;
    bool confine_to_screen = false;
    std::vector<dsh::pet::behavior::Rect> work_areas_dip;
    std::vector<dsh::pet::behavior::Rect> panels_dip;
};

class PetMotion {
public:
    PetMotion() = default;
    explicit PetMotion(const MotionConfig& config, double x_dip, double y_dip);

    void Reset(const MotionConfig& config, double x_dip, double y_dip);

    /// 抓住：记录抓取偏移（宠物左上角 - 指针），清空轨迹。
    void BeginDrag(double pointer_x_dip, double pointer_y_dip, double now_ms);
    /// 拖动中：记录采样点并更新弹簧目标。
    void DragTo(double pointer_x_dip, double pointer_y_dip, double now_ms);

    struct ReleaseResult {
        bool thrown = false;  // 估算出初速并进入飞行
        bool click = false;   // 位移与时长都很小 = 点击（调用方播 clicks 动画）
    };
    /// 松手：估算初速；够快则起飞，否则停在原地。
    ReleaseResult EndDrag(double now_ms);

    struct StepResult {
        double x = 0.0;
        double y = 0.0;
        bool moved = false;
        bool landed = false;
    };
    /// 推进一帧（秒）。拖拽中走弹簧，飞行中走固定步长抛掷，静止时返回当前位置。
    StepResult Tick(double dt_seconds);

    /// DPI/显示器变化时更新工作区（DIP）。
    void Relayout(const MotionConfig& config);

    bool dragging() const {
        return dragging_;
    }
    bool flying() const {
        return throw_driver_.running();
    }
    double x() const {
        return x_;
    }
    double y() const {
        return y_;
    }

private:
    void ClampIntoWorkArea();

    MotionConfig config_;
    dsh::pet::behavior::DragSpring spring_;
    dsh::pet::behavior::ThrowDriver throw_driver_;
    std::vector<dsh::pet::behavior::DragSample> trail_;
    double x_ = 0.0;
    double y_ = 0.0;
    double grab_offset_x_ = 0.0;
    double grab_offset_y_ = 0.0;
    double drag_start_x_ = 0.0;
    double drag_start_y_ = 0.0;
    double drag_start_ms_ = 0.0;
    double target_x_ = 0.0;
    double target_y_ = 0.0;
    bool dragging_ = false;
};

}  // namespace dsh::app