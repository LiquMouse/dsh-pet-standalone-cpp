// 动态 WebP 解码器（libwebp WebPAnimDecoder 的薄封装）。
//
// 设计要点（M4b）：
//  - 按时间戳出帧：调用方给一个单调时钟毫秒值，解码器返回“此刻应当显示”的那一帧；
//    而不是每个 tick 盲目 WebPAnimDecoderGetNext（那会按调用次数推进，掉帧时越播越慢）。
//  - 零拷贝：返回的像素指针指向 libwebp 的内部合成 canvas，在下一次 NextFrame/Reset/Close 前有效。
//  - 稳态不逐帧分配：只在 Open 时读一次文件、解析一次容器、建一次解码器。
//  - 帧时长表来自容器本身（ANMF 的 duration），不依赖外部 ffprobe：
//    libwebp 的 demux API 不提供“下一帧时间戳”，要按时间戳定位必须先知道帧边界。
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace dsh::pet::anim {

// 一帧解码结果。bgra 指向 libwebp 内部 canvas，生命周期见类注释。
struct AnimFrame {
    const uint8_t* bgra = nullptr;  // BGRA8（非预乘，libwebp MODE_BGRA）
    int width = 0;
    int height = 0;
    int stride = 0;     // 字节/行 = width * 4
    int64_t ptsMs = 0;  // 该帧在片内的起始时间戳
    bool hasAlpha = false;
};

// 片段元信息（Open 成功后可用）。
struct ClipInfo {
    int width = 0;
    int height = 0;
    int frameCount = 0;
    int64_t durationMs = 0;  // 容器 ANMF 时长之和
    int loopCount = 0;       // 0 = 无限循环（WebP 规范：ANIM 里的 loop count）
    bool hasAlpha = false;
    int64_t fileBytes = 0;
};

// 单个 WebP 动画的解码器。非线程安全：一个实例只给一个线程用。
class AnimDecoder {
public:
    AnimDecoder() = default;
    ~AnimDecoder();

    AnimDecoder(const AnimDecoder&) = delete;
    AnimDecoder& operator=(const AnimDecoder&) = delete;

    // 打开失败时返回 false，并把原因写进 error（可为 nullptr）。
    bool Open(const std::filesystem::path& path, std::string* error = nullptr);
    void Close();
    bool IsOpen() const {
        return decoder_ != nullptr;
    }
    const ClipInfo& Info() const {
        return info_;
    }

    // 取 nowMs（任意单调时钟）对应的一帧。循环播放，nowMs 跨过片长时自动回绕。
    // 返回 false 表示未打开或数据不可解码；成功后 out 填写，像素指针在下一次调用前有效。
    bool NextFrame(int64_t nowMs, AnimFrame* out);

    // 回到片头（下一帧从 t=0 开始）。nowMs 用作新的播放起点。
    void Rewind(int64_t nowMs);
    void Rewind();

    // 从当前起点算已经过的毫秒数（未打开返回 0）。
    int64_t ElapsedMs(int64_t nowMs) const;

    // 距“下一帧应当显示”还有多少毫秒（调用方据此决定睡多久，避免空转烧 CPU）。
    // 未打开 / 片长为 0 返回 -1。
    int64_t MsUntilNextFrame(int64_t nowMs) const;
    // 一次性播放用：是否已经播完一遍（未打开或片长为 0 时返回 false）。
    bool PlayedOnce(int64_t nowMs) const;

    int CurrentFrameIndex() const {
        return currentIndex_;
    }

    // 当前进程里打开着的解码器数量（单测用来断言“播完即释放”）。
    static int OpenDecoderCount();

    // 单调时钟毫秒（QueryPerformanceCounter 包装），供调用方统一时间基准。
    static int64_t SteadyNowMs();

private:
    bool ScanContainer(std::string* error);
    void ResetAll();
    int FrameIndexAt(int64_t tMs) const;
    void ResetDecodeState();
    void ReleaseResources();

    std::vector<uint8_t> fileBytes_;
    std::vector<int64_t> frameStartsMs_;
    void* decoder_ = nullptr;  // WebPAnimDecoder*（用 void* 隔离 <webp/demux.h>）
    ClipInfo info_{};
    int currentIndex_ = -1;
    const uint8_t* framePtr_ = nullptr;
    int64_t framePtsMs_ = 0;
    int64_t startMs_ = 0;
};

}  // namespace dsh::pet::anim
