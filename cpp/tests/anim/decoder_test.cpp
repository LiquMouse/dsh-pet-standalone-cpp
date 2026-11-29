// AnimDecoder 单测：时间戳推进、循环回绕、Rewind、打开失败、Close 幂等、解码器计数。
// 用例名一律 ASCII（catch_discover_tests 在 CP936 argv 下会把中文名变乱码）。
#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "dsh/pet/anim/anim_decoder.hpp"

#include "webp_fixture.hpp"

using dsh::pet::anim::AnimDecoder;
using dsh::pet::anim::AnimFrame;

namespace {

std::filesystem::path FromUtf8(const char* utf8) {
    const int wideLen = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    std::wstring wide(static_cast<size_t>(wideLen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wide.data(), wideLen);
    if (!wide.empty() && wide.back() == L'\0')
        wide.pop_back();
    return std::filesystem::path(wide);
}

std::filesystem::path FromUtf8(const char8_t* utf8) {
    return FromUtf8(reinterpret_cast<const char*>(utf8));
}

std::filesystem::path MissingPath() {
    return std::filesystem::temp_directory_path() / "dsh-anim-missing-clip-does-not-exist.webp";
}

}  // namespace

TEST_CASE("anim decoder opens fixture and reports metadata", "[anim][decoder]") {
    const auto path = dsh::test::MakeAnimatedWebpFixture();
    REQUIRE_FALSE(path.empty());

    AnimDecoder decoder;
    std::string error;
    REQUIRE(decoder.Open(path, &error));
    CHECK(error.empty());
    CHECK(decoder.IsOpen());

    const auto& info = decoder.Info();
    CHECK(info.width == 8);
    CHECK(info.height == 8);
    CHECK(info.frameCount == 3);
    CHECK(info.durationMs == 120);
    CHECK(info.loopCount == 0);
    CHECK(info.hasAlpha);
    CHECK(info.fileBytes > 0);

    decoder.Close();
    CHECK_FALSE(decoder.IsOpen());
    std::filesystem::remove(path);
}

TEST_CASE("anim decoder maps timestamps to the displayed frame", "[anim][decoder]") {
    const auto path = dsh::test::MakeAnimatedWebpFixture();
    AnimDecoder decoder;
    std::string error;
    REQUIRE(decoder.Open(path, &error));
    decoder.Rewind(1000);  // 固定时间基准，避免依赖 Open 耗时

    CAPTURE(decoder.Info().durationMs, decoder.Info().frameCount);
    AnimFrame frame{};
    REQUIRE(decoder.NextFrame(1000, &frame));
    CHECK(frame.ptsMs == 0);
    CHECK(frame.width == 8);
    CHECK(frame.height == 8);
    CHECK(frame.stride == 32);
    CHECK(frame.bgra != nullptr);
    CHECK(frame.hasAlpha);

    REQUIRE(decoder.NextFrame(1039, &frame));
    CHECK(frame.ptsMs == 0);  // 同一帧内不推进

    REQUIRE(decoder.NextFrame(1040, &frame));
    CHECK(frame.ptsMs == 40);

    REQUIRE(decoder.NextFrame(1080, &frame));
    CHECK(frame.ptsMs == 80);
    CHECK(decoder.CurrentFrameIndex() == 2);

    // 片长 120ms：1120 应回绕到第 0 帧。
    REQUIRE(decoder.NextFrame(1120, &frame));
    CHECK(frame.ptsMs == 0);
    CHECK(decoder.CurrentFrameIndex() == 0);

    REQUIRE(decoder.NextFrame(1160, &frame));
    CAPTURE(frame.ptsMs, decoder.CurrentFrameIndex(), decoder.Info().durationMs);
    CHECK(frame.ptsMs == 40);

    // 时间倒退（外部时钟回绕）时重新从头解码，不返回过期帧。
    REQUIRE(decoder.NextFrame(1001, &frame));
    CHECK(frame.ptsMs == 0);

    std::filesystem::remove(path);
}

TEST_CASE("anim decoder rewind restarts the clip", "[anim][decoder]") {
    const auto path = dsh::test::MakeAnimatedWebpFixture();
    AnimDecoder decoder;
    std::string error;
    REQUIRE(decoder.Open(path, &error));

    decoder.Rewind(5000);
    AnimFrame frame{};
    REQUIRE(decoder.NextFrame(5050, &frame));
    CHECK(frame.ptsMs == 40);
    CHECK(decoder.ElapsedMs(5050) == 50);
    CHECK_FALSE(decoder.PlayedOnce(5050));

    decoder.Rewind(9000);
    CHECK(decoder.CurrentFrameIndex() == -1);
    REQUIRE(decoder.NextFrame(9000, &frame));
    CHECK(frame.ptsMs == 0);
    CHECK(decoder.ElapsedMs(9000) == 0);

    CHECK(decoder.PlayedOnce(9120));
    CHECK_FALSE(decoder.PlayedOnce(9119));

    std::filesystem::remove(path);
}

TEST_CASE("anim decoder reports open failures", "[anim][decoder]") {
    AnimDecoder decoder;
    std::string error;
    CHECK_FALSE(decoder.Open(MissingPath(), &error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(decoder.IsOpen());

    // 非 WebP 内容：写一段垃圾字节，必须被容器扫描拦下。
    const auto badPath = std::filesystem::temp_directory_path() / "dsh-anim-bad-clip.webp";
    {
        std::ofstream out(badPath, std::ios::binary | std::ios::trunc);
        out << "this is definitely not a webp file";
    }
    std::string badError;
    CHECK_FALSE(decoder.Open(badPath, &badError));
    CHECK_FALSE(badError.empty());
    std::filesystem::remove(badPath);
}

TEST_CASE("anim decoder close is idempotent and releases the slot", "[anim][decoder]") {
    const auto path = dsh::test::MakeAnimatedWebpFixture();
    const int before = AnimDecoder::OpenDecoderCount();

    {
        AnimDecoder decoder;
        std::string error;
        REQUIRE(decoder.Open(path, &error));
        CHECK(AnimDecoder::OpenDecoderCount() == before + 1);
        decoder.Close();
        decoder.Close();  // 幂等
        CHECK(AnimDecoder::OpenDecoderCount() == before);
        CHECK_FALSE(decoder.IsOpen());
    }
    CHECK(AnimDecoder::OpenDecoderCount() == before);

    // 析构时仍打开的解码器也必须释放（“播完即释放”的兜底）。
    {
        AnimDecoder decoder;
        std::string error;
        REQUIRE(decoder.Open(path, &error));
        CHECK(AnimDecoder::OpenDecoderCount() == before + 1);
    }
    CHECK(AnimDecoder::OpenDecoderCount() == before);

    std::filesystem::remove(path);
}

TEST_CASE("anim decoder instances are independent", "[anim][decoder]") {
    const auto path = dsh::test::MakeAnimatedWebpFixture();
    const int before = AnimDecoder::OpenDecoderCount();

    AnimDecoder first;
    AnimDecoder second;
    std::string error;
    REQUIRE(first.Open(path, &error));
    REQUIRE(second.Open(path, &error));
    CHECK(AnimDecoder::OpenDecoderCount() == before + 2);

    first.Rewind(1000);
    second.Rewind(2000);
    AnimFrame frame{};
    REQUIRE(first.NextFrame(1080, &frame));
    CHECK(frame.ptsMs == 80);
    REQUIRE(second.NextFrame(2040, &frame));
    CHECK(frame.ptsMs == 40);
    CHECK(first.CurrentFrameIndex() == 2);
    CHECK(second.CurrentFrameIndex() == 1);

    first.Close();
    CHECK(AnimDecoder::OpenDecoderCount() == before + 1);
    second.Close();
    CHECK(AnimDecoder::OpenDecoderCount() == before);

    std::filesystem::remove(path);
}

TEST_CASE("ten clips can be switched without empty frames or leaks", "[anim][decoder][asset]") {
#ifdef DSH_ANIM_ASSET_DIR
    const auto dir = FromUtf8(DSH_ANIM_ASSET_DIR);
    if (!std::filesystem::exists(dir)) {
        SUCCEED("bundled assets not present, skipping");
        return;
    }
    std::vector<std::filesystem::path> clips;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (!entry.is_regular_file())
            continue;
        if (entry.path().extension() != ".webp")
            continue;
        clips.push_back(entry.path());
        if (clips.size() == 10)
            break;
    }
    if (clips.empty()) {
        SUCCEED("no bundled clips, skipping");
        return;
    }

    const int before = AnimDecoder::OpenDecoderCount();
    // 模拟"播完即释放、切下一段"：每段只开一个解码器，出帧后立刻关。
    for (const auto& clip : clips) {
        AnimDecoder decoder;
        std::string error;
        REQUIRE(decoder.Open(clip, &error));
        CHECK(AnimDecoder::OpenDecoderCount() == before + 1);
        AnimFrame frame{};
        REQUIRE(decoder.NextFrame(AnimDecoder::SteadyNowMs(), &frame));
        CHECK(frame.bgra != nullptr);
        CHECK(frame.width == 640);
        CHECK(frame.height == 360);
        decoder.Close();
        CHECK(AnimDecoder::OpenDecoderCount() == before);
    }
#else
    SUCCEED("DSH_ANIM_ASSET_DIR not defined");
#endif
}

TEST_CASE("anim decoder reads a real bundled clip", "[anim][decoder][asset]") {
#ifdef DSH_ANIM_ASSET_DIR
    const auto assetPath = FromUtf8(DSH_ANIM_ASSET_DIR) / FromUtf8(u8"鲸娘-待机眨眼.webp");
    if (!std::filesystem::exists(assetPath)) {
        SUCCEED("bundled asset not present, skipping");
        return;
    }
    AnimDecoder decoder;
    std::string error;
    REQUIRE(decoder.Open(assetPath, &error));
    const auto& info = decoder.Info();
    CHECK(info.width == 640);
    CHECK(info.height == 360);
    CHECK(info.frameCount > 0);
    CHECK(info.durationMs >= 5000);
    CHECK(info.durationMs <= 5400);
    CHECK(info.hasAlpha);

    decoder.Rewind(0);
    AnimFrame frame{};
    REQUIRE(decoder.NextFrame(0, &frame));
    CHECK(frame.width == 640);
    CHECK(frame.height == 360);
    CHECK(frame.stride == 2560);
    CHECK(frame.ptsMs == 0);
    CHECK(decoder.PlayedOnce(info.durationMs));
    CHECK_FALSE(decoder.PlayedOnce(info.durationMs - 1));
#else
    SUCCEED("DSH_ANIM_ASSET_DIR not defined");
#endif
}
