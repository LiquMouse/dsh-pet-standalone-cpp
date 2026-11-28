// 单测夹具：运行时用 libwebp 的 WebPAnimEncoder 生成一个小的动画 WebP，
// 不往仓库里放二进制夹具，也不需要 ffmpeg。
#pragma once

#include <webp/encode.h>
#include <webp/mux.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace dsh::test {

// 进程内唯一后缀（多个 ctest 并行时不互相覆盖），不引入 windows.h。
inline unsigned long long UniqueSuffix() {
    return static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count());
}

struct FixtureSpec {
    int width = 8;
    int height = 8;
    int frames = 3;
    int frameMs = 40;
    int loopCount = 0;
};

// 生成动画 WebP 并返回临时文件路径。每帧颜色不同，保证编码器不会合并帧。
inline std::filesystem::path MakeAnimatedWebpFixture(const FixtureSpec& spec = {}) {
    WebPAnimEncoderOptions encoderOptions;
    if (!WebPAnimEncoderOptionsInit(&encoderOptions)) return {};
    encoderOptions.anim_params.loop_count = spec.loopCount;
    encoderOptions.minimize_size = 0;

    WebPAnimEncoder* encoder = WebPAnimEncoderNew(spec.width, spec.height, &encoderOptions);
    if (encoder == nullptr) return {};

    WebPConfig config;
    if (!WebPConfigInit(&config)) {
        WebPAnimEncoderDelete(encoder);
        return {};
    }
    config.lossless = 1;
    config.quality = 75.0f;
    config.method = 4;

    WebPPicture picture;
    if (!WebPPictureInit(&picture)) {
        WebPAnimEncoderDelete(encoder);
        return {};
    }
    picture.use_argb = 1;
    picture.width = spec.width;
    picture.height = spec.height;
    if (!WebPPictureAlloc(&picture)) {
        WebPAnimEncoderDelete(encoder);
        return {};
    }

    for (int frame = 0; frame < spec.frames; ++frame) {
        for (int y = 0; y < spec.height; ++y) {
            for (int x = 0; x < spec.width; ++x) {
                const uint8_t alpha =
                    spec.width > 1 ? static_cast<uint8_t>((x * 255) / (spec.width - 1)) : 255;
                const uint8_t red = static_cast<uint8_t>(40 + frame * 60);
                const uint8_t green = static_cast<uint8_t>(y * 20);
                const uint8_t blue = static_cast<uint8_t>(x * 20);
                picture.argb[y * spec.width + x] = (static_cast<uint32_t>(alpha) << 24) |
                                                   (static_cast<uint32_t>(red) << 16) |
                                                   (static_cast<uint32_t>(green) << 8) |
                                                   static_cast<uint32_t>(blue);
            }
        }
        if (!WebPAnimEncoderAdd(encoder, &picture, frame * spec.frameMs, &config)) {
            WebPPictureFree(&picture);
            WebPAnimEncoderDelete(encoder);
            return {};
        }
    }
    WebPAnimEncoderAdd(encoder, nullptr, spec.frames * spec.frameMs, &config);

    WebPData data{};
    if (!WebPAnimEncoderAssemble(encoder, &data) || data.size == 0) {
        WebPDataClear(&data);
        WebPPictureFree(&picture);
        WebPAnimEncoderDelete(encoder);
        return {};
    }

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() /
        ("dsh_anim_fixture_" + std::to_string(UniqueSuffix()) + "_" +
         std::to_string(spec.frames) + "f_" + std::to_string(spec.width) + "x" +
         std::to_string(spec.height) + ".webp");
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(data.bytes), static_cast<std::streamsize>(data.size));
    }
    WebPDataClear(&data);
    WebPPictureFree(&picture);
    WebPAnimEncoderDelete(encoder);
    return path;
}

}  // namespace dsh::test
