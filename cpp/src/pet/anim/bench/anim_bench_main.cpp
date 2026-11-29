// 解码侧基准入口（开发期工具，不随产品打包）。
//
// 用法（与 scripts/bench-anim.ps1 的契约一致）：
//   dsh_anim_bench.exe --bench-anim --clip assets/webp/<name>.webp --seconds 30 --pets 1 --json
//
// 输出：一行 JSON（键见 anim_bench.hpp 的 ToJsonLine）。
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "dsh/pet/anim/anim_bench.hpp"

namespace {

std::string ToUtf8(const std::wstring& wide) {
    if (wide.empty())
        return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0,
                                        nullptr, nullptr);
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), len, nullptr,
                        nullptr);
    return out;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    dsh::pet::anim::BenchOptions options;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = ToUtf8(argv[i]);
        auto nextValue = [&](const char* name) -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "missing value for %s\n", name);
                std::exit(2);
            }
            return ToUtf8(argv[++i]);
        };
        if (arg == "--bench-anim") {
            continue;
        } else if (arg == "--clip") {
            // 直接保留宽字符路径：中文素材名不受控制台 ANSI 代码页影响。
            if (i + 1 >= argc) {
                std::fprintf(stderr, "missing value for --clip\n");
                return 2;
            }
            options.clipPath = std::filesystem::path(argv[++i]);
        } else if (arg == "--seconds") {
            options.seconds = std::atoi(nextValue("--seconds").c_str());
        } else if (arg == "--pets") {
            options.pets = std::atoi(nextValue("--pets").c_str());
        } else if (arg == "--fps") {
            options.fps = std::atoi(nextValue("--fps").c_str());
        } else if (arg == "--json") {
            continue;
        } else if (arg == "--help" || arg == "-h") {
            std::printf(
                "usage: dsh_anim_bench --bench-anim --clip <file.webp> [--seconds N] [--pets N] [--fps N] "
                "[--json]\n");
            return 0;
        } else {
            std::fprintf(stderr, "unknown argument: %s\n", arg.c_str());
            return 2;
        }
    }
    if (options.clipPath.empty()) {
        std::fprintf(stderr, "missing --clip\n");
        return 2;
    }
    const dsh::pet::anim::BenchResult result = dsh::pet::anim::RunDecoderBenchmark(options);
    std::printf("%s\n", dsh::pet::anim::ToJsonLine(options, result).c_str());
    if (!result.ok) {
        std::fprintf(stderr, "benchmark failed: %s\n", result.error.c_str());
        return 1;
    }
    return 0;
}
