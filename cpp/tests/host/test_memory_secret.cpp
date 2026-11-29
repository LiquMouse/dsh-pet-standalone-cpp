#include <chrono>
#include <filesystem>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "config_store.hpp"
#include "jsonc.hpp"
#include "memory_store.hpp"
#include "secret_store.hpp"
#include "test_util.hpp"

using dsh::host::ConfigStore;
using dsh::host::Json;
using dsh::host::MemoryStore;
using dsh::host::SecretStore;
using dsh::host::test::MakeLayout;
using dsh::host::test::ReadTextFileOrThrow;
using dsh::host::test::TempDir;
using dsh::host::test::WriteTextFileOrThrow;

TEST_CASE("memory_store_roundtrip_and_rounds", "[memory]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    MemoryStore store(layout.petDataDir);
    REQUIRE(store.Read().is_object());
    REQUIRE(store.Read().empty());

    Json book = Json::object();
    Json bucket = Json::object();
    Json entry = Json::object();
    Json messages = Json::array();
    for (int i = 0; i < 4; ++i) {
        Json message = Json::object();
        message["role"] = i % 2 == 0 ? "user" : "assistant";
        message["content"] = "m" + std::to_string(i);
        message["ts"] = i;
        messages.push_back(message);
    }
    entry["messages"] = std::move(messages);
    bucket["main"] = std::move(entry);
    book["main"] = std::move(bucket);
    REQUIRE(store.Write(book));

    const Json reread = store.Read();
    REQUIRE(reread.at("main").at("main").at("messages").size() == 4);

    ConfigStore config(layout.configPaths);
    REQUIRE(MemoryStore::RoundsFor("main", config.MergeAll()) == 5);
    WriteTextFileOrThrow(layout.configPaths.userFile, R"({"chatMemoryRounds":0})");
    REQUIRE(MemoryStore::RoundsFor("main", config.MergeAll()) == 0);
    WriteTextFileOrThrow(layout.configPaths.userFile, R"({"chatMemoryRounds":3})");
    REQUIRE(MemoryStore::RoundsFor("main", config.MergeAll()) == 3);
}

TEST_CASE("memory_store_corrupt_file_is_backed_up", "[memory]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    WriteTextFileOrThrow(layout.petDataDir / "memory.json", "{ not json");
    MemoryStore store(layout.petDataDir);
    REQUIRE(store.Read().empty());
    int backups = 0;
    for (const auto& item : std::filesystem::directory_iterator(layout.petDataDir)) {
        if (item.path().filename().string().rfind("memory.json.bak-", 0) == 0)
            ++backups;
    }
    REQUIRE(backups == 1);
    REQUIRE(ReadTextFileOrThrow(layout.petDataDir / "memory.json") == "{ not json");
}

TEST_CASE("secret_store_dpapi_roundtrip", "[secret]") {
    REQUIRE(SecretStore::EncryptionAvailable());
    const std::string sealed = SecretStore::Seal("sk-test-value");
    REQUIRE(sealed.rfind(dsh::host::kEncPrefix, 0) == 0);
    REQUIRE(sealed.find("sk-test-value") == std::string::npos);
    REQUIRE(SecretStore::Open(sealed) == "sk-test-value");
    // 旧版明文原样返回
    REQUIRE(SecretStore::Open("plain-legacy") == "plain-legacy");
    // 解不开 → 空串（视为未配置），不抛异常
    REQUIRE(SecretStore::Open("enc:v1:!!!!not-base64!!!!").empty());
    REQUIRE(SecretStore::Open(std::string(dsh::host::kEncPrefix) + "AAAA").empty());
}

TEST_CASE("secret_store_file_keeps_enc_prefix_and_plaintext_compat", "[secret]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    SecretStore store(layout.petDataDir);
    Json secrets = Json::object();
    secrets["DEEPSEEK_API_KEY"] = "sk-roundtrip";
    REQUIRE(store.WriteSecrets(secrets));
    const std::string raw = ReadTextFileOrThrow(dsh::host::SecretsFile(layout.petDataDir));
    REQUIRE(raw.find(dsh::host::kEncPrefix) != std::string::npos);
    REQUIRE(raw.find("sk-roundtrip") == std::string::npos);
    REQUIRE(store.Get("DEEPSEEK_API_KEY") == "sk-roundtrip");
    REQUIRE(store.Get("MISSING").empty());

    // 旧明文文件照样能读
    WriteTextFileOrThrow(dsh::host::SecretsFile(layout.petDataDir), R"({"OPENAI_API_KEY":"legacy-plain"})");
    REQUIRE(store.Get("OPENAI_API_KEY") == "legacy-plain");
}
