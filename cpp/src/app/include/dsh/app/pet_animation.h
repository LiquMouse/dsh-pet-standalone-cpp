// SPDX-License-Identifier: MIT
// 动画 → 画布 → 窗口 的胶水层（app 负责，模块之间不许互相依赖）。
//
// 数据流：anim::AnimDecoder 按时间戳解一帧 640x360 RGBA/BGRA → overlay::FrameComposer
// 缩放进窗口画布的宠物矩形并叠加气泡/菜单 → 输出窗口等大预乘 BGRA → PetRuntime::Tick
// 交给 platform::OverlayWindow::Present。
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <dsh/pet/overlay/menu_layout.h>
#include <dsh/platform/dpi_geometry.h>

#include "dsh/app/pet_runtime.h"

namespace dsh::app {

struct AnimationAssets {
    std::filesystem::path webpDir;          // 包内 assets/webp
    std::filesystem::path userAnimWebpDir;  // <数据目录>/dsh-pet-ng/main-animation/webp（可空）
    std::filesystem::path fontFile;         // assets/fonts/上首软糖体.ttf（可空 → 回落系统字体）
    std::filesystem::path memesDir;         // assets/memes（可空）
};

class PetAnimation {
public:
    struct Options {
        AnimationAssets assets;
        std::string animationsJson;  // 该宠物所属条目的 animations 段（JSON 文本）
        std::string fontJson;        // 全局 font 段（JSON 文本；空则用默认）
        platform::Rect canvas;       // 窗口画布尺寸（物理像素，原点 0,0）
        platform::Rect petRect;      // 宠物 stage 盒在画布内的位置（不含 bottomPad）
        int bottomPadPx = 0;         // 旧版 stage 的 translateY(bottomPad)
        double dpiScale = 1.0;
        std::uint32_t seed = 0;  // 0 = 用随机种子；测试传固定值
    };

    static std::unique_ptr<PetAnimation> Create(const Options& options, std::string* error);
    ~PetAnimation();
    PetAnimation(const PetAnimation&) = delete;
    PetAnimation& operator=(const PetAnimation&) = delete;

    /// 产生下一帧画布（预乘 BGRA）。返回 false = 这一拍没有可画的帧。
    bool Produce(std::vector<std::uint8_t>* bgra, int* width, int* height);

    /// 气泡主行（来自 /state 的 pets.<id>.say.data.text；空串 = 收起气泡）。
    void SetSayText(std::string text);

    /// 立即播放指定动画（/state 的 pets.<id>.anim 叶子，POST /anim 的落地方式）。
    void PlayNamed(std::string name);

    /// 右键菜单：设置当前要画的菜单项与锚点（画布坐标），ClearMenu 关闭。
    void SetMenu(std::vector<dsh::pet::overlay::MenuItem> items, platform::Point anchor);
    void ClearMenu();
    /// 菜单命中：画布坐标 → actionId（-1 = 没点到可用项）。
    int HitTestMenu(platform::Point canvas_point) const;
    bool MenuOpen() const;

    /// 从动画池随机播一个：pool ∈ {"drag","clicks","turn","idle","sleep","wake"}。
    void PlayPool(std::string_view pool);

    /// 睡眠/被吵醒动画名（events.sleep[0][0] / events.wake[0][0]；未配置返回空）。
    std::string SleepClipName() const;
    std::string WakeClipName() const;
    /// 播睡眠 / 被吵醒（成功返回 true）。
    bool PlaySleepClip();
    bool PlayWakeClip();

    /// 工作状态档位（thinking/working/result/waiting/success/error/compacting/subagent；空串 = 空闲）。
    /// 档位变化时切到 events.workStatus 对应动画。
    void SetWorkState(std::string state);

    /// 当前帧标识（同一段动画里同一帧 = 同一个非负整数；-1 = 解码器未就绪）。
    /// 配合 PetRuntime 的帧缓存使用：key 相同则可以跳过解码/合成直接呈现。
    int FrameKey() const;

    /// 这一拍是否「只有宠物在动、没有气泡/菜单」——只有这种情况才允许走帧缓存。
    bool Cacheable() const;

    /// 距下一帧还有多少毫秒（-1 = 无可用帧/未打开）；主循环据此决定睡多久。
    std::int64_t MsUntilNextFrame() const;

    /// 当前正在播的动画名（日志/验收用）。
    const std::string& CurrentClip() const;

    /// 合成器诊断（字体族、是否用内嵌字体）。
    std::string DescribeFont() const;

private:
    explicit PetAnimation(const Options& options);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// 把 PetAnimation 包成 PetRuntime 用的帧生产者（共享所有权，热重载时由 runtime 保留）。
FrameProducer MakeAnimationProducer(std::shared_ptr<PetAnimation> animation);

}  // namespace dsh::app