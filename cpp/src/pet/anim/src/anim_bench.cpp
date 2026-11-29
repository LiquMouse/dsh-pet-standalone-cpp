#include "dsh/pet/anim/anim_bench.hpp"
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <psapi.h>
#include <thread>
#include <vector>

#include "dsh/pet/anim/anim_decoder.hpp"

namespace dsh::pet::anim {
namespace {

double CpuMs() {
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user))
        return 0.0;
    ULARGE_INTEGER k{}, u{};
    k.LowPart = kernel.dwLowDateTime;
    k.HighPart = kernel.dwHighDateTime;
    u.LowPart = user.dwLowDateTime;
    u.HighPart = user.dwHighDateTime;
    return static_cast<double>(k.QuadPart + u.QuadPart) / 10000.0;
}

void MemorySnapshot(double* workingSetMiB, double* privateMiB) {
    PROCESS_MEMORY_COUNTERS counters{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) {
        *workingSetMiB = static_cast<double>(counters.PeakWorkingSetSize) / (1024.0 * 1024.0);
        *privateMiB = static_cast<double>(counters.PeakPagefileUsage) / (1024.0 * 1024.0);
    }
}

std::string PathToUtf8(const std::filesystem::path& path) {
    const std::u8string utf8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
}

std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (const char c : s) {
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                out += c;
                break;
        }
    }
    return out;
}

}  // namespace

BenchResult RunDecoderBenchmark(const BenchOptions& options) {
    BenchResult result;
    result.pets = options.pets;
    result.requestedSeconds = options.seconds;

    const int pets = std::clamp(options.pets, 1, 16);
    const int fps = std::clamp(options.fps, 1, 240);
    const int64_t frameBudgetUs = 1000000 / fps;

    std::vector<std::unique_ptr<AnimDecoder>> decoders;
    decoders.reserve(static_cast<size_t>(pets));

    // 首帧延迟：Open + 第一帧解码（单宠口径，验收项）。
    const int64_t openStart = AnimDecoder::SteadyNowMs();
    {
        auto first = std::make_unique<AnimDecoder>();
        std::string error;
        if (!first->Open(options.clipPath, &error)) {
            result.error = error;
            return result;
        }
        AnimFrame frame{};
        if (!first->NextFrame(AnimDecoder::SteadyNowMs(), &frame)) {
            result.error = "first NextFrame failed";
            return result;
        }
        result.firstFrameMs = static_cast<double>(AnimDecoder::SteadyNowMs() - openStart);
        decoders.push_back(std::move(first));
    }
    for (int i = 1; i < pets; ++i) {
        auto decoder = std::make_unique<AnimDecoder>();
        std::string error;
        if (!decoder->Open(options.clipPath, &error)) {
            result.error = error;
            return result;
        }
        AnimFrame frame{};
        if (!decoder->NextFrame(AnimDecoder::SteadyNowMs(), &frame)) {
            result.error = "first NextFrame failed (pet " + std::to_string(i) + ")";
            return result;
        }
        decoders.push_back(std::move(decoder));
    }

    const int64_t playbackStart = AnimDecoder::SteadyNowMs();
    const int64_t playbackEnd = playbackStart + static_cast<int64_t>(options.seconds) * 1000;

    int64_t lastPts = -1;
    double worstMs = 0.0;
    double totalDecodeMs = 0.0;
    int64_t calls = 0;
    int64_t ticks = 0;

    // 24fps 节拍推进：每拍按时间戳取“应显示帧”，与运行时调度一致。
    int64_t nextTickUs = 0;
    while (true) {
        const int64_t now = AnimDecoder::SteadyNowMs();
        if (now >= playbackEnd)
            break;
        const int64_t elapsedUs = (now - playbackStart) * 1000;
        if (elapsedUs < nextTickUs) {
            const int64_t sleepUs = nextTickUs - elapsedUs;
            std::this_thread::sleep_for(std::chrono::microseconds(std::min<int64_t>(sleepUs, 5000)));
            continue;
        }
        nextTickUs += frameBudgetUs;
        ++ticks;

        for (int pet = 0; pet < pets; ++pet) {
            const int64_t callStart = AnimDecoder::SteadyNowMs();
            AnimFrame frame{};
            const bool ok = decoders[static_cast<size_t>(pet)]->NextFrame(AnimDecoder::SteadyNowMs(), &frame);
            const double callMs = static_cast<double>(AnimDecoder::SteadyNowMs() - callStart);
            if (callMs > 50.0)
                ++result.slowDecodes;
            if (callMs > worstMs) {
                worstMs = callMs;
                result.worstAtPlaybackMs = AnimDecoder::SteadyNowMs() - playbackStart;
                result.worstPtsMs = frame.ptsMs;
            }
            totalDecodeMs += callMs;
            ++calls;
            if (!ok) {
                ++result.emptyFrames;
                continue;
            }
            ++result.decodedFrames;
            if (pet == 0 && frame.ptsMs != lastPts) {
                lastPts = frame.ptsMs;
                ++result.framesAdvanced;
            }
        }
    }
    const int64_t playbackMs = AnimDecoder::SteadyNowMs() - playbackStart;

    result.wallMs = static_cast<double>(playbackMs);
    result.worstFrameMs = worstMs;
    result.avgDecodeMs = calls > 0 ? totalDecodeMs / static_cast<double>(calls) : 0.0;
    // fps = 调度/present 节拍（验收口径：640x360 24fps 播放）；new-frame 速率另外单列，
    // 因为 WebP 容器会把重复帧合并（本素材 62 帧/5.29s ≈ 11.7 新帧/秒）。
    result.avgFps =
        playbackMs > 0 ? static_cast<double>(ticks) * 1000.0 / static_cast<double>(playbackMs) : 0.0;
    result.decodedPerSec =
        playbackMs > 0 ? static_cast<double>(result.framesAdvanced) * 1000.0 / static_cast<double>(playbackMs)
                       : 0.0;

    // 空闲 CPU：播完后 1s 不调用解码器，量进程 CPU；用来证明解码器不会自转。
    const double idleCpuBefore = CpuMs();
    const int64_t idleStart = AnimDecoder::SteadyNowMs();
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    const double idleWall = static_cast<double>(AnimDecoder::SteadyNowMs() - idleStart);
    const double idleCpu = CpuMs() - idleCpuBefore;
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const double cores = static_cast<double>(std::max<DWORD>(1, info.dwNumberOfProcessors));
    result.idleCpuPct = idleWall > 0 ? (idleCpu / (idleWall * cores)) * 100.0 : 0.0;

    MemorySnapshot(&result.peakWorkingSetMiB, &result.privateMiB);
    result.ok = result.emptyFrames == 0 && result.decodedFrames > 0;
    if (!result.ok) {
        result.error = "decoder returned empty frames (" + std::to_string(result.emptyFrames) + ")";
    }
    return result;
}

std::string ToJsonLine(const BenchOptions& options, const BenchResult& result) {
    char buffer[1024];
    std::snprintf(buffer, sizeof(buffer),
                  "{\"status\":\"%s\",\"clip\":\"%s\",\"seconds\":%d,\"pets\":%d,\"frames\":%lld,"
                  "\"fps\":%.2f,\"decodedPerSec\":%.2f,\"worstFrameMs\":%.3f,\"firstFrameMs\":%.3f,"
                  "\"avgDecodeMs\":%.3f,"
                  "\"worstAtPlaybackMs\":%lld,\"worstPtsMs\":%lld,\"slowDecodes\":%lld,"
                  "\"peakWorkingSetMiB\":%.2f,\"privateMiB\":%.2f,\"idleCpuPct\":%.3f,\"wallMs\":%.0f}",
                  result.ok ? "ok" : "error", JsonEscape(PathToUtf8(options.clipPath)).c_str(),
                  static_cast<int>(result.requestedSeconds), result.pets,
                  static_cast<long long>(result.framesAdvanced), result.avgFps, result.decodedPerSec,
                  result.worstFrameMs, result.firstFrameMs, result.avgDecodeMs,
                  static_cast<long long>(result.worstAtPlaybackMs), static_cast<long long>(result.worstPtsMs),
                  static_cast<long long>(result.slowDecodes), result.peakWorkingSetMiB, result.privateMiB,
                  result.idleCpuPct, result.wallMs);
    return std::string(buffer);
}

}  // namespace dsh::pet::anim
