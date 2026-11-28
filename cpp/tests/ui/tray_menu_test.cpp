// 托盘菜单：动作子菜单来自 animations 池并去重。
#include <dsh/ui/model.h>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using dsh::ui::BuildTrayMenu;
using dsh::ui::CollectAnimationNamesFromJson;
using dsh::ui::ParseTrayStateJson;
using dsh::ui::TrayCommand;
using dsh::ui::TrayMenuItem;
using dsh::ui::TrayState;

namespace {

const char* const kAnimations = R"JSON({
  "idle": ["A-idle"],
  "turn": ["B-turn"],
  "drag": ["C-drag"],
  "clicks": ["D-click", "A-idle"],
  "moves": { "actions": [{ "name": "E-move" }, { "name": "C-drag" }] },
  "categories": [ { "id": "cat", "actions": ["F-cat", "D-click"] } ],
  "events": {
    "balance": ["G-balance", ["H-slot", "E-move"]],
    "whisper": ["A-idle"],
    "workStatus": ["I-work", ["J-multi", "K-multi"]]
  }
})JSON";

const char* const kTrayState = R"JSON({
  "activePet": "main",
  "pets": [ { "id": "main", "name": "pet-one" }, { "id": "pet-2" } ]
})JSON";

}  // namespace

TEST_CASE("animation names dedupe in first seen order", "[tray]") {
    const std::vector<std::string> names = CollectAnimationNamesFromJson(kAnimations);
    const std::vector<std::string> expected = {"A-idle", "B-turn", "C-drag", "D-click", "E-move",
                                               "F-cat",  "G-balance", "H-slot", "I-work", "J-multi",
                                               "K-multi"};
    REQUIRE(names == expected);

    REQUIRE(CollectAnimationNamesFromJson("{}").empty());
    REQUIRE(CollectAnimationNamesFromJson("not json").empty());
    REQUIRE(CollectAnimationNamesFromJson(R"JSON({"idle":["","A"],"clicks":["A"]})JSON").size() == 1);
}

TEST_CASE("tray menu lists settings chat actions reload quit", "[tray]") {
    TrayState state;
    state.activePet = "main";
    state.animations = {"A-idle", "B-turn"};
    const std::vector<TrayMenuItem> menu = BuildTrayMenu(state);
    REQUIRE(menu.size() == 5);
    REQUIRE(menu[0].command == TrayCommand::kSettings);
    REQUIRE(menu[1].command == TrayCommand::kChat);
    REQUIRE(menu[2].command == TrayCommand::kNone);
    REQUIRE(menu[2].children.size() == 2);
    REQUIRE(menu[2].children[0].animationName == "A-idle");
    REQUIRE(menu[2].children[0].command == static_cast<TrayCommand>(
                                        static_cast<int>(TrayCommand::kAnimationBase) + 0));
    REQUIRE(menu[2].children[1].command == static_cast<TrayCommand>(
                                        static_cast<int>(TrayCommand::kAnimationBase) + 1));
    REQUIRE(menu[3].command == TrayCommand::kReload);
    REQUIRE(menu[4].command == TrayCommand::kQuit);

    TrayState empty;
    const std::vector<TrayMenuItem> noActions = BuildTrayMenu(empty);
    REQUIRE(noActions.size() == 4);  // 空池时省略「动作」分支
}

TEST_CASE("tray state parses pets and animations", "[tray]") {
    std::string json = kTrayState;
    TrayState state;
    std::string error;
    REQUIRE(ParseTrayStateJson(json, state, &error));
    REQUIRE(state.activePet == "main");
    REQUIRE(state.pets.size() == 2);
    REQUIRE(state.pets[0].second == "pet-one");
    REQUIRE(state.pets[1].second == "pet-2");
    REQUIRE(state.animations.empty());

    json = R"JSON({"activePet":"pet-2","pets":[{"id":"pet-2"}],"animations":{"idle":["A-idle"]}})JSON";
    REQUIRE(ParseTrayStateJson(json, state, &error));
    REQUIRE(state.activePet == "pet-2");
    REQUIRE(state.pets[0].second == "pet-2");
    REQUIRE(state.animations.size() == 1);

    REQUIRE_FALSE(ParseTrayStateJson("[]", state, &error));
    REQUIRE_FALSE(error.empty());
}
