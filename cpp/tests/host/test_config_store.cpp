#include <chrono>
#include <filesystem>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#include "config_store.hpp"
#include "jsonc.hpp"
#include "test_util.hpp"

using dsh::host::ConfigStore;
using dsh::host::Json;
using dsh::host::test::MakeLayout;
using dsh::host::test::ReadTextFileOrThrow;
using dsh::host::test::TempDir;
using dsh::host::test::WriteTextFileOrThrow;

namespace {

Json MinimalPet(const std::string& id, double size = 462) {
    Json pet = Json::object();
    pet["id"] = id;
    pet["name"] = id;
    pet["size"] = size;
    pet["balanceEnabled"] = true;
    pet["display"] = "both";
    pet["position"] = Json{{"corner", "bottom-right"}, {"marginX", 24}, {"marginY", 24}};
    return pet;
}

}  // namespace

TEST_CASE("config_merge_defaults_are_filled", "[config]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    ConfigStore store(layout.configPaths);
    const Json merged = store.MergeAll();
    REQUIRE(merged.contains("main"));
    const Json& main = merged.at("main");
    REQUIRE(main.at("pets").is_array());
    REQUIRE(main.at("pets").size() == 1);
    REQUIRE(main.at("pets").at(0).at("id").get<std::string>() == "main");
    // 条目级字段已填满（消费端不做兜底）
    for (const char* key :
         {"whisperPrompt", "memes", "workStatusTexts", "animations", "animationWeights", "physics", "font",
          "eventsRefreshSec", "chatMemoryRounds", "whisperModel", "chatModel"}) {
        REQUIRE(main.contains(key));
    }
}

TEST_CASE("config_top_level_fields_are_replaced_wholesale", "[config]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    // 写了就整段用自己的：eventsRefreshSec 只写 whisper，balance 不会从默认补回来
    WriteTextFileOrThrow(layout.configPaths.userFile,
                         R"({"eventsRefreshSec":{"whisper":60},"chatMemoryRounds":3})");
    ConfigStore store(layout.configPaths);
    const Json merged = store.MergeAll();
    const Json& events = merged.at("main").at("eventsRefreshSec");
    REQUIRE(events.size() == 1);
    REQUIRE(events.at("whisper").get<int>() == 60);
    REQUIRE_FALSE(events.contains("balance"));
    REQUIRE(merged.at("main").at("chatMemoryRounds").get<int>() == 3);
}

TEST_CASE("config_invalid_explicit_value_falls_back_to_default", "[config]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    WriteTextFileOrThrow(layout.configPaths.userFile, R"({"physics":{"gravity":-1}})");
    ConfigStore store(layout.configPaths);
    const Json merged = store.MergeAll();
    // 非法 → 取内置默认（默认 gravity 1400，且整段含全部子键）
    REQUIRE(merged.at("main").at("physics").at("gravity").get<double>() == 1400);
    REQUIRE(merged.at("main").at("physics").contains("petCollision"));
}

TEST_CASE("config_pets_merge_per_instance", "[config]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    Json pet = MinimalPet("main", 500);
    pet["name"] = "蓝毛小女仆";
    Json body = Json::object();
    body["pets"] = Json::array({pet});
    WriteTextFileOrThrow(layout.configPaths.userFile, body.dump());
    ConfigStore store(layout.configPaths);
    const Json merged = store.MergeAll();
    const Json& mergedPet = merged.at("main").at("pets").at(0);
    REQUIRE(mergedPet.at("size").get<double>() == 500);
    REQUIRE(mergedPet.at("name").get<std::string>() == "蓝毛小女仆");
    // 未写的实例字段取内置默认（whisperEnabled 默认 true）
    REQUIRE(mergedPet.at("whisperEnabled").get<bool>());
}

TEST_CASE("config_file_pet_entry_inherits_user_global_defaults", "[config]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    WriteTextFileOrThrow(layout.configPaths.userFile, R"({"sleepAfterSec":99})");
    WriteTextFileOrThrow(layout.configPaths.petDir / "pig-config.jsonc",
                         R"({"pets":[{"id":"pig1","size":300}]})");
    ConfigStore store(layout.configPaths);
    const Json merged = store.MergeAll();
    REQUIRE(merged.contains("pig"));
    REQUIRE(merged.at("pig").at("sleepAfterSec").get<double>() == 99);
    REQUIRE(merged.at("pig").at("pets").at(0).at("id").get<std::string>() == "pig1");

    // 种类文件自己写了则覆盖自己那份
    WriteTextFileOrThrow(layout.configPaths.petDir / "pig-config.jsonc",
                         R"({"sleepAfterSec":7,"pets":[{"id":"pig1","size":300}]})");
    const Json merged2 = store.MergeAll();
    REQUIRE(merged2.at("pig").at("sleepAfterSec").get<double>() == 7);
    REQUIRE(merged2.at("main").at("sleepAfterSec").get<double>() == 99);
}

TEST_CASE("config_duplicate_pet_id_is_skipped", "[config]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    WriteTextFileOrThrow(layout.configPaths.userFile,
                         R"({"pets":[{"id":"main","size":462},{"id":"main","size":300}]})");
    ConfigStore store(layout.configPaths);
    const Json merged = store.MergeAll();
    REQUIRE(merged.at("main").at("pets").size() == 1);
}

TEST_CASE("config_save_user_layer_whitelist_and_passthrough", "[config]") {
    const Json existing = Json::parse(R"({
    "whisperPrompt": "旧人设",
    "memes": {"可爱": "卖萌"},
    "physics": {"gravity": 900, "restitution": 0.5, "groundFriction": 1, "ceilingBounce": true, "throwPower": 1, "petCollision": false}
  })");
    Json pet = MinimalPet("main", 500);
    Json body = Json::object();
    body["pets"] = Json::array({pet});
    const auto saved =
        ConfigStore::SaveUserLayer(body, std::optional<Json>(existing), dsh::host::DefaultLogFn());
    REQUIRE(saved.has_value());
    // 请求体没传的字段：透传保留磁盘原值
    REQUIRE(saved->at("whisperPrompt").get<std::string>() == "旧人设");
    REQUIRE(saved->at("memes").at("可爱").get<std::string>() == "卖萌");
    REQUIRE(saved->at("physics").at("gravity").get<double>() == 900);
    // 白名单字段按请求体重建
    REQUIRE(saved->at("pets").at(0).at("size").get<double>() == 500);
    REQUIRE(saved->at("pets").at(0).at("display").get<std::string>() == "both");
}

TEST_CASE("config_save_user_layer_rejects_invalid", "[config]") {
    const auto log = dsh::host::DefaultLogFn();
    Json empty = Json::object();
    REQUIRE_FALSE(ConfigStore::SaveUserLayer(empty, std::nullopt, log).has_value());
    REQUIRE_FALSE(ConfigStore::SaveUserLayer(Json::array(), std::nullopt, log).has_value());

    Json badDisplay = Json::object();
    Json pet = MinimalPet("main");
    pet["display"] = "everywhere";
    badDisplay["pets"] = Json::array({pet});
    REQUIRE_FALSE(ConfigStore::SaveUserLayer(badDisplay, std::nullopt, log).has_value());

    Json badBalance = Json::object();
    Json pet2 = MinimalPet("main");
    pet2["balanceEnabled"] = "yes";
    badBalance["pets"] = Json::array({pet2});
    REQUIRE_FALSE(ConfigStore::SaveUserLayer(badBalance, std::nullopt, log).has_value());

    Json badPhysics = Json::object();
    badPhysics["pets"] = Json::array({MinimalPet("main")});
    badPhysics["physics"] = Json{{"gravity", 1}};
    REQUIRE_FALSE(ConfigStore::SaveUserLayer(badPhysics, std::nullopt, log).has_value());

    Json badId = Json::object();
    Json pet3 = MinimalPet("a/b");
    badId["pets"] = Json::array({pet3});
    REQUIRE_FALSE(ConfigStore::SaveUserLayer(badId, std::nullopt, log).has_value());
}

TEST_CASE("config_unparsable_user_layer_precheck", "[config]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    ConfigStore store(layout.configPaths);
    REQUIRE_FALSE(store.UserConfigUnparsable());  // 文件不存在 → 没有东西可丢
    WriteTextFileOrThrow(layout.configPaths.userFile, "{ this is not json");
    REQUIRE(store.UserConfigUnparsable());
    // 解析得动（含注释）→ 不算损坏
    WriteTextFileOrThrow(layout.configPaths.userFile, "// c\n{\"chatMemoryRounds\":2}");
    REQUIRE_FALSE(store.UserConfigUnparsable());
    REQUIRE(store.ReadUserConfig().has_value());
}

TEST_CASE("config_version_is_mtime_fingerprint", "[config]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    ConfigStore store(layout.configPaths);
    REQUIRE(store.ConfigVersion() == "0");
    WriteTextFileOrThrow(layout.configPaths.userFile, R"({"chatMemoryRounds":2})");
    const std::string first = store.ConfigVersion();
    REQUIRE(first != "0");
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    WriteTextFileOrThrow(layout.configPaths.userFile, R"({"chatMemoryRounds":3})");
    const std::string second = store.ConfigVersion();
    REQUIRE(second != first);
    // pet/<名>-config.json 也参与指纹
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    WriteTextFileOrThrow(layout.configPaths.petDir / "pig-config.jsonc", R"({"pets":[{"id":"pig1"}]})");
    REQUIRE(store.ConfigVersion() != second);
}

TEST_CASE("config_find_pet_and_pet_file", "[config]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    WriteTextFileOrThrow(layout.configPaths.petDir / "pig-config.jsonc",
                         R"({"pets":[{"id":"pig1","size":300}]})");
    ConfigStore store(layout.configPaths);
    const Json merged = store.MergeAll();
    const auto found = ConfigStore::FindPetInstance(merged, "pig1");
    REQUIRE(found.has_value());
    REQUIRE(found->entry == "pig");
    REQUIRE(found->pet.at("id").get<std::string>() == "pig1");
    REQUIRE_FALSE(ConfigStore::FindPetInstance(merged, "ghost").has_value());
    const auto file = store.FindPetFile("pig");
    REQUIRE(file.has_value());
    REQUIRE(file->path.filename().string() == "pig-config.jsonc");
}

TEST_CASE("config_sync_from_default_copies_raw_text", "[config]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    ConfigStore store(layout.configPaths);
    REQUIRE(store.SyncFromDefault());
    REQUIRE(ReadTextFileOrThrow(layout.configPaths.userFile) ==
            ReadTextFileOrThrow(layout.configPaths.defaultFile));
    // 合并结果与「没有用户层」等价
    const Json merged = store.MergeAll();
    REQUIRE(merged.at("main").at("pets").at(0).at("id").get<std::string>() == "main");
}

TEST_CASE("config_slice_memory_rounds_handles_zero", "[config]") {
    std::vector<Json> messages;
    for (int i = 0; i < 6; ++i) {
        Json message = Json::object();
        message["role"] = i % 2 == 0 ? "user" : "assistant";
        message["content"] = std::to_string(i);
        message["ts"] = i;
        messages.push_back(message);
    }
    REQUIRE(ConfigStore::SliceMemoryRounds(messages, 0).empty());
    REQUIRE(ConfigStore::SliceMemoryRounds(messages, 1).size() == 2);
    REQUIRE(ConfigStore::SliceMemoryRounds(messages, 5).size() == 6);
    REQUIRE(ConfigStore::SliceMemoryRounds(messages, 1).front().at("content").get<std::string>() == "4");
}

TEST_CASE("config_id_forbidden_matches_windows_reserved", "[config]") {
    REQUIRE(ConfigStore::IdForbidden("a/b"));
    REQUIRE(ConfigStore::IdForbidden("a\\b"));
    REQUIRE(ConfigStore::IdForbidden("a:b"));
    REQUIRE(ConfigStore::IdForbidden(std::string("a\x01b")));
    REQUIRE_FALSE(ConfigStore::IdForbidden("pig1"));
    REQUIRE_FALSE(ConfigStore::IdForbidden("鲸娘"));
}
