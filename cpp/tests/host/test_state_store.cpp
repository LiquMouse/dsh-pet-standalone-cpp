#include <string>

#include <catch2/catch_test_macros.hpp>

#include "state_store.hpp"

using dsh::host::Json;
using dsh::host::PetLeaf;
using dsh::host::Section;
using dsh::host::StateStore;

TEST_CASE("state_store_initial_shape", "[state]") {
    StateStore store;
    const auto state = store.Read();
    REQUIRE(state.contains("sections"));
    REQUIRE(state.contains("pets"));
    for (const char* name : {"balance", "workStatus", "notify"}) {
        REQUIRE(state.at("sections").contains(name));
        const auto& leaf = state.at("sections").at(name);
        REQUIRE(leaf.at("counter").get<std::int64_t>() == 0);
        REQUIRE(leaf.at("data").is_null());
    }
    REQUIRE(state.at("pets").is_object());
    REQUIRE(state.at("pets").empty());
}

TEST_CASE("state_store_counter_is_strictly_increasing", "[state]") {
    StateStore store;
    // 固定时钟：同一毫秒连写也必须拿到不同的 counter（旧实现用 Date.now() + 与上次取大）
    store.SetClockForTest([] { return 1000; });
    store.WriteSection(Section::kBalance, Json::object());
    store.WriteSection(Section::kBalance, Json::object());
    store.WritePet("main", PetLeaf::kSay, Json{{"text", "a"}});
    store.WritePet("main", PetLeaf::kAnim, Json{{"name", "b"}});
    const auto state = store.Read();
    const std::int64_t balance = state.at("sections").at("balance").at("counter").get<std::int64_t>();
    const std::int64_t say = state.at("pets").at("main").at("say").at("counter").get<std::int64_t>();
    const std::int64_t anim = state.at("pets").at("main").at("anim").at("counter").get<std::int64_t>();
    REQUIRE(balance == 1001);
    REQUIRE(say == 1002);
    REQUIRE(anim == 1003);
    REQUIRE(say > balance);
    REQUIRE(anim > say);
}

TEST_CASE("state_store_pet_ids_are_opaque", "[state]") {
    StateStore store;
    store.SetClockForTest([] { return 10; });
    store.WritePet("a.b", PetLeaf::kSay, Json{{"text", "dot"}});
    const auto state = store.Read();
    REQUIRE(state.at("pets").contains("a.b"));
    REQUIRE(state.at("pets").at("a.b").at("say").at("data").at("text").get<std::string>() == "dot");
    // 未写过的槽位形状恒定
    REQUIRE(state.at("pets").at("a.b").at("anim").at("counter").get<std::int64_t>() == 0);
    REQUIRE(state.at("pets").at("a.b").at("anim").at("data").is_null());
}

TEST_CASE("state_store_sections_are_independent", "[state]") {
    StateStore store;
    store.SetClockForTest([] { return 5; });
    store.WriteSection(Section::kWorkStatus, Json{{"state", "working"}});
    const auto state = store.Read();
    REQUIRE(state.at("sections").at("balance").at("counter").get<std::int64_t>() == 0);
    REQUIRE(state.at("sections").at("notify").at("counter").get<std::int64_t>() == 0);
    REQUIRE(state.at("sections").at("workStatus").at("data").at("state").get<std::string>() == "working");
}
