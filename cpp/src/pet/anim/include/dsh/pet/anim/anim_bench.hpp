// 解码侧性能基准（给 scripts/bench-anim.ps1 提供真实数据入口）。
//
// 只测解码与帧调度：不创建窗口、不上传纹理。合成/Present 的性能由 overlay/platform 侧测。
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace dsh::pet::anim {

struct BenchOptions {
    // 用宽字符路径：素材名是中文，避免控制台 ANSI 代码页把参数变成乱码。
    std::filesystem::path clipPath;  // assets/webp/<name>.webp
    int seconds = 30;                // 播放时长
    int pets = 1;                    // 同时解码的宠物数（各持有独立解码器）
    int fps = 24;                    // 调度节拍（与素材帧率一致）
};

struct BenchResult {
    bool ok = false;
    std::string error;
    int pets = 0;
    int64_t requestedSeconds = 0;
    double avgFps = 0.0;             // 调度节拍（present 帧率），与素材帧率一致 ≈24
    double decodedPerSec = 0.0;      // 实际推进到新帧的速率（WebP 合并重复帧后低于 24）
    double worstFrameMs = 0.0;       // 单次 NextFrame 解码耗时最大值
    int64_t worstAtPlaybackMs = -1;  // 最差那一次发生在播放的第几毫秒
    int64_t worstPtsMs = -1;         // 最差那一次解出的帧时间戳（诊断冷启动/关键帧）
    int64_t slowDecodes = 0;         // 单次解码 > 50ms 的次数（超验收线）
    double avgDecodeMs = 0.0;
    double firstFrameMs = 0.0;   // Open + 第一帧解码
    int64_t decodedFrames = 0;   // 调用 NextFrame 成功次数（所有宠物合计）
    int64_t framesAdvanced = 0;  // 推进到新帧的次数（1 号宠物）
    int64_t emptyFrames = 0;     // 返回 false 的次数（应为 0）
    double idleCpuPct = 0.0;     // 播完后 1s 空转的进程 CPU（系统口径，见实现）
    double peakWorkingSetMiB = 0.0;
    double privateMiB = 0.0;
    double wallMs = 0.0;
};

BenchResult RunDecoderBenchmark(const BenchOptions& options);

// 把结果序列化成一行 JSON（键名与 scripts/bench-anim.ps1 的契约一致）。
std::string ToJsonLine(const BenchOptions& options, const BenchResult& result);

}  // namespace dsh::pet::anim
