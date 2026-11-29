// host 单测共用的临时目录与配置夹具。
//
// 夹具口径：包根用**仓库内真实的 assets/config.jsonc**（复制到临时目录），
// 这样合并/校验测试跑的就是线上那份默认配置；临时数据目录里不写任何真实密钥、
// 真实 session id 或 memory.json 内容。
#pragma once

#include <filesystem>
#include <fstream>
#include <process.h>
#include <sstream>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "assets.hpp"
#include "json_types.hpp"
#include "jsonc.hpp"
#include "paths.hpp"

#ifndef DSH_HOST_TEST_SOURCE_DIR
#define DSH_HOST_TEST_SOURCE_DIR "."
#endif

namespace dsh::host::test {

inline std::filesystem::path RepoRoot() {
    return std::filesystem::path(DSH_HOST_TEST_SOURCE_DIR);
}

// 非 ASCII 文件名必须走 UTF-8 → 宽字符：std::filesystem::path(const char*) 在 Windows 上按**系统代码页**
// 解释窄字符串，UTF-8 字节会被解释成乱码（写出来的文件名对不上）。
inline std::filesystem::path U8(const char* text) {
    return PathFromUtf8(text);
}

inline std::string ReadTextFileOrThrow(const std::filesystem::path& file) {
    std::string text;
    REQUIRE(ReadTextFile(file, &text));
    return text;
}

inline void WriteTextFileOrThrow(const std::filesystem::path& file, const std::string& text) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    REQUIRE(WriteTextFile(file, text));
}

class TempDir {
public:
    TempDir() {
        static int counter = 0;
        ++counter;
        path_ = std::filesystem::temp_directory_path() /
                ("dsh-host-test-" + std::to_string(static_cast<long long>(::_getpid())) + "-" +
                 std::to_string(counter));
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        std::filesystem::create_directories(path_, ec);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& path() const {
        return path_;
    }
    std::filesystem::path File(const std::string& name) const {
        return path_ / std::filesystem::path(name);
    }

private:
    std::filesystem::path path_;
};

// 一套完整的测试目录：<temp>/package/assets/config.jsonc（仓库内真实默认配置）
//                     <temp>/data/dsh-pet-ng/（桌宠数据目录）
struct TestLayout {
    std::filesystem::path packageRoot;
    std::filesystem::path dataRoot;
    std::filesystem::path petDataDir;
    ConfigPaths configPaths;
    AssetPaths assets;
};

inline TestLayout MakeLayout(const TempDir& dir) {
    TestLayout layout;
    layout.packageRoot = dir.path() / "package";
    layout.dataRoot = dir.path() / "data";
    layout.petDataDir = layout.dataRoot / "dsh-pet-ng";
    layout.configPaths.defaultFile = layout.packageRoot / "assets" / "config.jsonc";
    layout.configPaths.userFile = layout.petDataDir / "main-config.jsonc";
    layout.configPaths.legacyUserFile = layout.petDataDir / "main-config.json";
    layout.configPaths.petDir = layout.petDataDir / "pet";
    layout.assets = MakeAssetPaths(layout.packageRoot, layout.petDataDir, layout.configPaths.petDir);
    const std::filesystem::path source = RepoRoot() / "assets" / "config.jsonc";
    WriteTextFileOrThrow(layout.configPaths.defaultFile, ReadTextFileOrThrow(source));
    return layout;
}

}  // namespace dsh::host::test
