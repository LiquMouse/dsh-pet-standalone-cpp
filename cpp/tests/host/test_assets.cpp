#include <filesystem>

#include <catch2/catch_test_macros.hpp>

#include "assets.hpp"
#include "paths.hpp"
#include "test_util.hpp"

using dsh::host::AssetPaths;
using dsh::host::MakeAssetPaths;
using dsh::host::MimeOf;
using dsh::host::PathToUtf8;
using dsh::host::ResolveAsset;
using dsh::host::ResolveExisting;
using dsh::host::test::MakeLayout;
using dsh::host::test::TempDir;
using dsh::host::test::WriteTextFileOrThrow;

TEST_CASE("assets_reject_path_traversal", "[assets]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    const std::filesystem::path root = layout.petDataDir / "main-animation";
    std::filesystem::path resolved;
    REQUIRE_FALSE(ResolveAsset(root, "", &resolved));
    REQUIRE_FALSE(ResolveAsset(root, "../escape.webm", &resolved));
    REQUIRE_FALSE(ResolveAsset(root, "..\\escape.webm", &resolved));
    REQUIRE_FALSE(ResolveAsset(root, "a/../../escape.webm", &resolved));
    // 绝对路径一律拒绝（它是标识符/文件名，不是可寻址的任意位置）
    REQUIRE_FALSE(ResolveAsset(root, "C:/Windows/win.ini", &resolved));
    REQUIRE_FALSE(ResolveAsset(root, "/etc/passwd", &resolved));
    REQUIRE(ResolveAsset(root, "webm/a.webm", &resolved));
    REQUIRE(PathToUtf8(resolved).find("main-animation") != std::string::npos);
}

TEST_CASE("assets_resolve_existing_requires_file", "[assets]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    const std::filesystem::path root = layout.packageRoot / "assets" / "fonts";
    WriteTextFileOrThrow(root / "candy.ttf", "font");
    std::filesystem::path resolved;
    REQUIRE(ResolveExisting(root, "candy.ttf", &resolved));
    REQUIRE_FALSE(ResolveExisting(root, "missing.ttf", &resolved));
    REQUIRE_FALSE(ResolveExisting(root, "../assets/config.jsonc", &resolved));
}

TEST_CASE("assets_extension_subdirs", "[assets]") {
    const AssetPaths paths = MakeAssetPaths("C:/pkg", "C:/data/dsh-pet-ng", "C:/data/dsh-pet-ng/pet");
    REQUIRE(paths.AnimSubdirFor(".webm") == "webm");
    REQUIRE(paths.AnimSubdirFor(".mov") == "mov");
    REQUIRE(paths.AnimSubdirFor(".webp") == "webp");
    REQUIRE(paths.AssetRootFor(".webp") == std::filesystem::path("C:/pkg") / "assets" / "webp");
    REQUIRE(paths.UserRootFor(".mov") ==
            std::filesystem::path("C:/data/dsh-pet-ng") / "main-animation" / "mov");
}

TEST_CASE("assets_pet_pack_memes_are_exclusive", "[assets]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    const AssetPaths paths = layout.assets;
    // 没有 pet/<根>-memes → 用户目录 → 包内目录
    const auto fallback = paths.MemeDirsFor("pig");
    REQUIRE(fallback.size() == 2);
    REQUIRE(PathToUtf8(fallback[0]).find("memes") != std::string::npos);
    REQUIRE(PathToUtf8(fallback[1]) == PathToUtf8(layout.packageRoot / "assets" / "memes"));
    // 存在独占目录 → 只查它，绝不回落
    std::error_code ec;
    std::filesystem::create_directories(layout.petDataDir / "pet" / "pig-memes", ec);
    const auto exclusive = paths.MemeDirsFor("pig");
    REQUIRE(exclusive.size() == 1);
    REQUIRE(PathToUtf8(exclusive[0]).find("pig-memes") != std::string::npos);
}

TEST_CASE("assets_mime_types", "[assets]") {
    REQUIRE(MimeOf("a.webm") == "video/webm");
    REQUIRE(MimeOf("a.MOV") == "video/quicktime");
    REQUIRE(MimeOf("a.webp") == "image/webp");
    REQUIRE(MimeOf("a.png") == "image/png");
    REQUIRE(MimeOf("a.ttf") == "font/ttf");
    REQUIRE(MimeOf("a.bin") == "application/octet-stream");
    REQUIRE(MimeOf("noext") == "application/octet-stream");
}
