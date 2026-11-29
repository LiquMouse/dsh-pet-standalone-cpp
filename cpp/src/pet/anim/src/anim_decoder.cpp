#include "dsh/pet/anim/anim_decoder.hpp"
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>

#include <webp/demux.h>

namespace dsh::pet::anim {
namespace {

std::atomic<int> g_openDecoders{0};

constexpr uint32_t FourCC(char a, char b, char c, char d) {
    return static_cast<uint32_t>(static_cast<uint8_t>(a)) |
           (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 8) |
           (static_cast<uint32_t>(static_cast<uint8_t>(c)) << 16) |
           (static_cast<uint32_t>(static_cast<uint8_t>(d)) << 24);
}

constexpr uint32_t kRiff = FourCC('R', 'I', 'F', 'F');
constexpr uint32_t kWebp = FourCC('W', 'E', 'B', 'P');
constexpr uint32_t kVp8x = FourCC('V', 'P', '8', 'X');
constexpr uint32_t kAnim = FourCC('A', 'N', 'I', 'M');
constexpr uint32_t kAnmf = FourCC('A', 'N', 'M', 'F');

uint32_t ReadU32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint32_t ReadU24(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16);
}

uint16_t ReadU16(const uint8_t* p) {
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

std::string Utf8Path(const std::filesystem::path& path) {
    const std::u8string utf8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
}

int64_t NowQpcMs() {
    static const int64_t freq = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f.QuadPart > 0 ? f.QuadPart : 1;
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return static_cast<int64_t>((c.QuadPart * 1000) / freq);
}

}  // namespace

int64_t AnimDecoder::SteadyNowMs() {
    return NowQpcMs();
}

int AnimDecoder::OpenDecoderCount() {
    return g_openDecoders.load(std::memory_order_relaxed);
}

AnimDecoder::~AnimDecoder() {
    Close();
}

bool AnimDecoder::Open(const std::filesystem::path& path, std::string* error) {
    Close();

    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        if (error)
            *error = "cannot open " + Utf8Path(path);
        return false;
    }
    const std::streamoff size = in.tellg();
    if (size <= 0) {
        if (error)
            *error = "empty file " + Utf8Path(path);
        return false;
    }
    if (size > 64ll * 1024 * 1024) {
        // 单段素材最大 8.5MiB；上限只用于挡住明显不是素材的文件。
        if (error)
            *error = "file too large to be an animation clip";
        return false;
    }
    in.seekg(0, std::ios::beg);
    fileBytes_.resize(static_cast<size_t>(size));
    if (!in.read(reinterpret_cast<char*>(fileBytes_.data()), size)) {
        fileBytes_.clear();
        if (error)
            *error = "read failed " + Utf8Path(path);
        return false;
    }

    frameStartsMs_.clear();
    info_ = ClipInfo{};
    if (!ScanContainer(error)) {
        fileBytes_.clear();
        frameStartsMs_.clear();
        return false;
    }

    WebPAnimDecoderOptions opts{};
    if (!WebPAnimDecoderOptionsInit(&opts)) {
        if (error)
            *error = "libwebp: WebPAnimDecoderOptionsInit failed";
        ResetAll();
        return false;
    }
    opts.color_mode = MODE_BGRA;
    // 640x360 的解码走多线程（alpha + 颜色并行）；小图开线程反而有开销。
    // DSH_ANIM_THREADS=0/1 可强制关闭/打开，便于基准对比（默认按面积自动）。
    int useThreads = (info_.width * info_.height) >= 200000 ? 1 : 0;
    if (const char* forced = std::getenv("DSH_ANIM_THREADS")) {
        useThreads = forced[0] == '0' ? 0 : 1;
    }
    opts.use_threads = useThreads;

    const WebPData data{fileBytes_.data(), fileBytes_.size()};
    WebPAnimDecoder* decoder = WebPAnimDecoderNew(&data, &opts);
    if (decoder == nullptr) {
        if (error)
            *error = "libwebp: WebPAnimDecoderNew failed (not an animated WebP?)";
        ResetAll();
        return false;
    }

    WebPAnimInfo animInfo{};
    if (!WebPAnimDecoderGetInfo(decoder, &animInfo) || animInfo.frame_count == 0) {
        WebPAnimDecoderDelete(decoder);
        if (error)
            *error = "libwebp: animation has no frames";
        ResetAll();
        return false;
    }

    // 容器解析值只作调度依据；canvas/帧数/循环以 libwebp 为准，二者不一致时以解码器为准，
    // 但帧时长表只能来自容器（libwebp 不在 GetNext 之前暴露帧边界）。
    info_.width = static_cast<int>(animInfo.canvas_width);
    info_.height = static_cast<int>(animInfo.canvas_height);
    info_.frameCount = static_cast<int>(animInfo.frame_count);
    info_.loopCount = static_cast<int>(animInfo.loop_count);
    // libwebp 1.6 的 WebPAnimInfo 没有 has_alpha：alpha 由容器 VP8X 标志给出（ScanContainer）。
    if (static_cast<int>(frameStartsMs_.size()) != info_.frameCount) {
        // 帧数对不上时退化为“只靠容器时长表”，但绝不越界访问。
        if (frameStartsMs_.size() < static_cast<size_t>(info_.frameCount)) {
            info_.frameCount = static_cast<int>(frameStartsMs_.size());
        }
    }

    decoder_ = decoder;
    startMs_ = NowQpcMs();
    ResetDecodeState();
    g_openDecoders.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool AnimDecoder::ScanContainer(std::string* error) {
    const uint8_t* p = fileBytes_.data();
    const size_t size = fileBytes_.size();
    if (size < 12) {
        if (error)
            *error = "too small to be a RIFF/WEBP file";
        return false;
    }
    if (ReadU32(p) != kRiff || ReadU32(p + 8) != kWebp) {
        if (error)
            *error = "not a RIFF/WEBP file";
        return false;
    }

    int canvasWidth = 0;
    int canvasHeight = 0;
    bool hasAlpha = false;
    int loopCount = 0;
    int64_t cumulativeMs = 0;
    int frameCount = 0;

    size_t offset = 12;
    while (offset + 8 <= size) {
        const uint32_t tag = ReadU32(p + offset);
        const uint32_t chunkSize = ReadU32(p + offset + 4);
        const size_t body = offset + 8;
        if (chunkSize > size || body + chunkSize > size) {
            if (error)
                *error = "truncated RIFF chunk";
            return false;
        }
        if (tag == kVp8x && chunkSize >= 10) {
            const uint8_t flags = p[body];
            hasAlpha = (flags & 0x10) != 0;
            canvasWidth = static_cast<int>(ReadU24(p + body + 4)) + 1;
            canvasHeight = static_cast<int>(ReadU24(p + body + 7)) + 1;
        } else if (tag == kAnim && chunkSize >= 6) {
            loopCount = static_cast<int>(ReadU16(p + body + 4));
        } else if (tag == kAnmf && chunkSize >= 16) {
            const uint32_t durationMs = ReadU24(p + body + 12);
            frameStartsMs_.push_back(cumulativeMs);
            cumulativeMs += static_cast<int64_t>(durationMs);
            ++frameCount;
        }
        offset = body + chunkSize + (chunkSize & 1u);
    }

    if (frameCount == 0) {
        if (error)
            *error = "no ANMF frames (not an animated WebP)";
        return false;
    }
    info_.width = canvasWidth;
    info_.height = canvasHeight;
    info_.hasAlpha = hasAlpha;
    info_.loopCount = loopCount;
    info_.frameCount = frameCount;
    info_.durationMs = cumulativeMs;
    info_.fileBytes = static_cast<int64_t>(fileBytes_.size());
    return true;
}

void AnimDecoder::Close() {
    ReleaseResources();
    fileBytes_.clear();
    fileBytes_.shrink_to_fit();
    frameStartsMs_.clear();
    frameStartsMs_.shrink_to_fit();
    info_ = ClipInfo{};
}

void AnimDecoder::ReleaseResources() {
    if (decoder_ != nullptr) {
        WebPAnimDecoderDelete(static_cast<WebPAnimDecoder*>(decoder_));
        decoder_ = nullptr;
        g_openDecoders.fetch_sub(1, std::memory_order_relaxed);
    }
    ResetDecodeState();
}

void AnimDecoder::ResetAll() {
    fileBytes_.clear();
    frameStartsMs_.clear();
    info_ = ClipInfo{};
    decoder_ = nullptr;
    ResetDecodeState();
}

void AnimDecoder::ResetDecodeState() {
    if (decoder_ != nullptr) {
        WebPAnimDecoderReset(static_cast<WebPAnimDecoder*>(decoder_));
    }
    currentIndex_ = -1;
    framePtr_ = nullptr;
    framePtsMs_ = 0;
}

int AnimDecoder::FrameIndexAt(int64_t tMs) const {
    if (frameStartsMs_.empty())
        return -1;
    // frameStartsMs_ 单调递增：找到最后一个 start <= t 的帧。
    const auto it = std::upper_bound(frameStartsMs_.begin(), frameStartsMs_.end(), tMs);
    if (it == frameStartsMs_.begin())
        return 0;
    return static_cast<int>(std::distance(frameStartsMs_.begin(), it) - 1);
}

int64_t AnimDecoder::ElapsedMs(int64_t nowMs) const {
    if (!IsOpen())
        return 0;
    const int64_t elapsed = nowMs - startMs_;
    return elapsed > 0 ? elapsed : 0;
}

bool AnimDecoder::PlayedOnce(int64_t nowMs) const {
    if (!IsOpen() || info_.durationMs <= 0)
        return false;
    return ElapsedMs(nowMs) >= info_.durationMs;
}

int64_t AnimDecoder::MsUntilNextFrame(int64_t nowMs) const {
    if (decoder_ == nullptr || info_.durationMs <= 0 || frameStartsMs_.empty())
        return -1;
    const int64_t t = ElapsedMs(nowMs) % info_.durationMs;
    const int index = FrameIndexAt(t);
    if (index < 0)
        return -1;
    const int64_t next_start = index + 1 < static_cast<int>(frameStartsMs_.size())
                                   ? frameStartsMs_[static_cast<std::size_t>(index) + 1]
                                   : info_.durationMs;
    const int64_t remaining = next_start - t;
    return remaining > 0 ? remaining : 0;
}

bool AnimDecoder::NextFrame(int64_t nowMs, AnimFrame* out) {
    if (decoder_ == nullptr || out == nullptr)
        return false;

    int64_t t = 0;
    if (info_.durationMs > 0) {
        t = ElapsedMs(nowMs) % info_.durationMs;
    }
    const int target = FrameIndexAt(t);
    if (target < 0)
        return false;

    auto* decoder = static_cast<WebPAnimDecoder*>(decoder_);

    // 时间倒退（Rewind 之外的情况，例如外部时钟回绕）→ 重解码。
    if (currentIndex_ > target) {
        ResetDecodeState();
    }

    // 追帧：从当前已解码帧前进到 target。掉帧时一次追多帧，而不是每 tick 只解一帧。
    int attempts = 0;
    const int maxAttempts = info_.frameCount + 2;
    while (currentIndex_ < target && attempts < maxAttempts) {
        uint8_t* buf = nullptr;
        int timestamp = 0;
        if (!WebPAnimDecoderGetNext(decoder, &buf, &timestamp)) {
            // 到了片尾：回绕重新从第 0 帧开始（loop 永远为真，见头文件注释）。
            WebPAnimDecoderReset(decoder);
            currentIndex_ = -1;
            framePtr_ = nullptr;
            ++attempts;
            continue;
        }
        framePtr_ = buf;
        framePtsMs_ = timestamp;
        ++currentIndex_;
        ++attempts;
    }

    if (framePtr_ == nullptr || currentIndex_ < 0)
        return false;

    // libwebp 的 GetNext 时间戳是“该帧显示结束时刻”（首帧返回 40ms 而不是 0ms，实测），
    // 调度与 PTs 一律用容器里 ANMF 的起点；解码器时间戳只作内部一致性参考。
    int64_t ptsMs = framePtsMs_;
    if (currentIndex_ >= 0 && static_cast<size_t>(currentIndex_) < frameStartsMs_.size()) {
        ptsMs = frameStartsMs_[static_cast<size_t>(currentIndex_)];
    }

    out->bgra = framePtr_;
    out->width = info_.width;
    out->height = info_.height;
    out->stride = info_.width * 4;
    out->ptsMs = ptsMs;
    out->hasAlpha = info_.hasAlpha;
    return true;
}

void AnimDecoder::Rewind(int64_t nowMs) {
    if (decoder_ == nullptr)
        return;
    ResetDecodeState();
    startMs_ = nowMs;
}

void AnimDecoder::Rewind() {
    Rewind(NowQpcMs());
}

}  // namespace dsh::pet::anim
