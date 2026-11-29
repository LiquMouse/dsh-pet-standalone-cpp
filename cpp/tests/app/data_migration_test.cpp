#include "dsh/app/data_migration.h"

#include <filesystem>
#include <fstream>

#include <catch2/catch_test_macros.hpp>

using dsh::app::DirectoryHasUserData;
using dsh::app::LegacyDataDirs;
using dsh::app::MigrateLegacyData;

namespace {

std::filesystem::path Scratch(const char* name) {
    const auto path = std::filesystem::temp_directory_path() / (std::string("dsh-pet-ng-test-") + name);
    std::error_code error;
    std::filesystem::remove_all(path, error);
    std::filesystem::create_directories(path, error);
    return path;
}

void WriteFile(const std::filesystem::path& path, const char* text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path);
    out << text;
}

}  // namespace

TEST_CASE("legacy_dirs_order_matches_legacy_app") {
    const auto dirs = LegacyDataDirs("C:/apps/dsh-pet-ng", "C:/Users/u/AppData/Roaming", "C:/Users/u");
    REQUIRE(dirs.size() == 3);
    REQUIRE(dirs[0].label == "legacy-install");
    REQUIRE(dirs[0].path == std::filesystem::path("C:/apps/dsh-pet-ng/../dsh-pet/data/dsh-pet"));
    REQUIRE(dirs[1].label == "legacy-appdata");
    REQUIRE(dirs[1].path == std::filesystem::path("C:/Users/u/AppData/Roaming/dsh-pet/dsh-pet"));
    REQUIRE(dirs[2].label == "legacy-plugin");
    REQUIRE(dirs[2].path == std::filesystem::path("C:/Users/u/.dsh/dsh-pet"));
}

TEST_CASE("user_data_predicate_ignores_logs_and_marker") {
    const auto dir = Scratch("predicate");
    REQUIRE_FALSE(DirectoryHasUserData(dir));
    WriteFile(dir / "app.log", "log");
    WriteFile(dir / "app.log.1", "log");
    WriteFile(dir / ".initialized", "1");
    REQUIRE_FALSE(DirectoryHasUserData(dir));
    WriteFile(dir / "memory.json", "{}");
    REQUIRE(DirectoryHasUserData(dir));
}

TEST_CASE("subdirectory_counts_as_user_data") {
    const auto dir = Scratch("subdir");
    std::filesystem::create_directories(dir / "pet");
    REQUIRE(DirectoryHasUserData(dir));
}

TEST_CASE("migrate_copies_first_existing_candidate") {
    const auto root = Scratch("migrate");
    const auto legacy_a = root / "a";
    const auto legacy_b = root / "b";
    const auto target = root / "target";
    WriteFile(legacy_b / "main-config.jsonc", "{}");
    WriteFile(legacy_b / "memory.json", "{}");
    const std::vector<dsh::app::LegacyDir> candidates = {{"a", legacy_a}, {"b", legacy_b}};
    const auto result = MigrateLegacyData(target, candidates);
    REQUIRE(result.migrated);
    REQUIRE(result.source == legacy_b);
    REQUIRE(std::filesystem::exists(target / "main-config.jsonc"));
    REQUIRE(std::filesystem::exists(legacy_b / "main-config.jsonc"));
}

TEST_CASE("migrate_skips_when_target_has_user_data") {
    const auto root = Scratch("skip");
    const auto legacy = root / "legacy";
    const auto target = root / "target";
    WriteFile(legacy / "memory.json", "{}");
    WriteFile(target / "main-config.jsonc", "{}");
    const std::vector<dsh::app::LegacyDir> candidates = {{"legacy", legacy}};
    const auto result = MigrateLegacyData(target, candidates);
    REQUIRE_FALSE(result.migrated);
}

TEST_CASE("migrate_reports_missing_candidates") {
    const auto root = Scratch("missing");
    const std::vector<dsh::app::LegacyDir> candidates = {{"nope", root / "nope"}};
    const auto result = MigrateLegacyData(root / "target", candidates);
    REQUIRE_FALSE(result.migrated);
    REQUIRE(result.error.empty());
}