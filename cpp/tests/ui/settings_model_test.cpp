// 设置文档 <-> JSON 映射、字段校验、枚举与数字小工具。
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <dsh/ui/model.h>

using dsh::ui::Corner;
using dsh::ui::DisplayMode;
using dsh::ui::FontFamilies;
using dsh::ui::FormatNumber;
using dsh::ui::IsValidFontFamily;
using dsh::ui::IsValidPetId;
using dsh::ui::MakePetFromTemplate;
using dsh::ui::NextPetId;
using dsh::ui::ParseCorner;
using dsh::ui::ParseDisplayMode;
using dsh::ui::ParseInteger;
using dsh::ui::ParseNumber;
using dsh::ui::ParseSettingsJson;
using dsh::ui::PetEntry;
using dsh::ui::SerializeSaveRequestJson;
using dsh::ui::SettingsDocument;
using dsh::ui::SettingsEntryNameFromJson;
using dsh::ui::ValidateSettings;

namespace {

const char* const kFlatView = R"JSON({
  "pets": [
    {
      "id": "main",
      "name": "像素鲸娘",
      "size": 462,
      "balanceEnabled": true,
      "whisperEnabled": false,
      "workStatusEnabled": true,
      "fixedEnabled": true,
      "display": "desktop",
      "position": { "corner": "bottom-left", "marginX": 12, "marginY": 34 }
    },
    {
      "id": "pet-2",
      "name": "second",
      "size": 300,
      "display": "none",
      "position": { "corner": "top-left", "marginX": 0, "marginY": 0 }
    }
  ],
  "whisperImageEnabled": false,
  "chatImageEnabled": true,
  "confineToScreen": true,
  "sleepAfterSec": 45,
  "chatMemoryRounds": 7,
  "chatImageLimit": 3,
  "physics": {
    "gravity": 900,
    "restitution": 0.5,
    "groundFriction": 1.25,
    "ceilingBounce": false,
    "throwPower": 1.5,
    "petCollision": true
  },
  "font": { "family": "kaiti", "size": 30, "followPet": false },
  "whisperModel": { "provider": "deepseek", "model": "deepseek-chat" },
  "chatModel": { "provider": "", "model": "" },
  "autostart": true,
  "version": "2.0.0-test"
})JSON";

}  // namespace

TEST_CASE("flat settings view maps to control values", "[settings]") {
    SettingsDocument document;
    std::string error;
    REQUIRE(ParseSettingsJson(kFlatView, document, &error));
    REQUIRE(error.empty());

    REQUIRE(document.pets.size() == 2);
    REQUIRE(document.pets[0].id == "main");
    REQUIRE(document.pets[0].name == "像素鲸娘");
    REQUIRE(document.pets[0].size == 462);
    REQUIRE(document.pets[0].balanceEnabled);
    REQUIRE_FALSE(document.pets[0].whisperEnabled);
    REQUIRE(document.pets[0].workStatusEnabled);
    REQUIRE(document.pets[0].fixedEnabled);
    REQUIRE(document.pets[0].display == DisplayMode::kDesktop);
    REQUIRE(document.pets[0].corner == Corner::kBottomLeft);
    REQUIRE(document.pets[0].marginX == 12.0);
    REQUIRE(document.pets[0].marginY == 34.0);

    // 缺失布尔值取默认（宿主契约是填满的成品；这里验证兜底不崩）。
    REQUIRE(document.pets[1].balanceEnabled);
    REQUIRE(document.pets[1].display == DisplayMode::kNone);
    REQUIRE(document.pets[1].corner == Corner::kTopLeft);

    REQUIRE_FALSE(document.whisperImageEnabled);
    REQUIRE(document.chatImageEnabled);
    REQUIRE(document.confineToScreen);
    REQUIRE(document.sleepAfterSec == 45);
    REQUIRE(document.chatMemoryRounds == 7);
    REQUIRE(document.chatImageLimit == 3);

    REQUIRE(document.physics.gravity == 900.0);
    REQUIRE(document.physics.restitution == 0.5);
    REQUIRE(document.physics.groundFriction == 1.25);
    REQUIRE_FALSE(document.physics.ceilingBounce);
    REQUIRE(document.physics.throwPower == 1.5);
    REQUIRE(document.physics.petCollision);

    REQUIRE(document.font.family == "kaiti");
    REQUIRE(document.font.size == 30);
    REQUIRE_FALSE(document.font.followPet);

    REQUIRE(document.whisperModel.provider == "deepseek");
    REQUIRE(document.whisperModel.model == "deepseek-chat");
    REQUIRE(document.chatModel.provider.empty());
    REQUIRE(document.autostart);
    REQUIRE(document.version == "2.0.0-test");
    REQUIRE(document.entryName == "main");
}

TEST_CASE("entries form picks main entry and reports its name", "[settings]") {
    const std::string entries = R"JSON({
      "pet1": { "pets": [ { "id": "pet1", "name": "other", "size": 200 } ] },
      "main": { "pets": [ { "id": "main", "name": "primary", "size": 320 } ], "chatMemoryRounds": 9 }
    })JSON";
    REQUIRE(SettingsEntryNameFromJson(entries) == "main");
    SettingsDocument document;
    std::string error;
    REQUIRE(ParseSettingsJson(entries, document, &error));
    REQUIRE(document.pets.size() == 1);
    REQUIRE(document.pets[0].id == "main");
    REQUIRE(document.pets[0].size == 320);
    REQUIRE(document.chatMemoryRounds == 9);

    const std::string noMain = R"JSON({
      "kindA": { "pets": [ { "id": "kindA", "size": 210 } ] }
    })JSON";
    REQUIRE(SettingsEntryNameFromJson(noMain) == "kindA");
    REQUIRE(ParseSettingsJson(noMain, document, &error));
    REQUIRE(document.pets[0].id == "kindA");

    REQUIRE(SettingsEntryNameFromJson(kFlatView).empty());
}

TEST_CASE("save request serializes whitelist fields and round trips", "[settings]") {
    SettingsDocument document;
    std::string error;
    REQUIRE(ParseSettingsJson(kFlatView, document, &error));

    const std::string json = SerializeSaveRequestJson(document);
    for (const char* key :
         {"\"pets\"", "\"physics\"", "\"font\"", "\"whisperImageEnabled\"", "\"chatImageEnabled\"",
          "\"confineToScreen\"", "\"sleepAfterSec\"", "\"chatMemoryRounds\"", "\"chatImageLimit\"",
          "\"whisperModel\"", "\"chatModel\""}) {
        INFO("key " << key);
        REQUIRE(json.find(key) != std::string::npos);
    }
    // 设置视图里只读的字段不回传。
    REQUIRE(json.find("\"autostart\"") == std::string::npos);
    REQUIRE(json.find("\"version\"") == std::string::npos);

    SettingsDocument reparsed;
    REQUIRE(ParseSettingsJson(json, reparsed, &error));
    REQUIRE(reparsed.pets.size() == document.pets.size());
    REQUIRE(reparsed.pets[0].id == document.pets[0].id);
    REQUIRE(reparsed.pets[0].corner == document.pets[0].corner);
    REQUIRE(reparsed.pets[0].marginY == document.pets[0].marginY);
    REQUIRE(reparsed.physics.restitution == document.physics.restitution);
    REQUIRE(reparsed.physics.throwPower == document.physics.throwPower);
    REQUIRE(reparsed.font.family == document.font.family);
    REQUIRE(reparsed.chatMemoryRounds == document.chatMemoryRounds);
    REQUIRE(reparsed.whisperModel.model == document.whisperModel.model);
}

TEST_CASE("validation reports field specific issues", "[settings]") {
    SettingsDocument document;
    std::string error;
    REQUIRE(ParseSettingsJson(kFlatView, document, &error));
    REQUIRE(ValidateSettings(document).empty());

    SettingsDocument bad = document;
    bad.pets.clear();
    auto issues = ValidateSettings(bad);
    REQUIRE(issues.size() == 1);
    REQUIRE(issues[0].field == "pets");
    REQUIRE_FALSE(issues[0].message.empty());

    bad = document;
    bad.pets[0].id = "a/b";
    issues = ValidateSettings(bad);
    REQUIRE_FALSE(issues.empty());
    REQUIRE(issues[0].petIndex == 0);
    REQUIRE(issues[0].field == "pets[0].id");

    bad = document;
    bad.pets[0].id = "CON";
    issues = ValidateSettings(bad);
    REQUIRE_FALSE(issues.empty());
    REQUIRE(issues[0].field == "pets[0].id");

    bad = document;
    bad.pets[1].id = bad.pets[0].id;
    issues = ValidateSettings(bad);
    REQUIRE_FALSE(issues.empty());
    REQUIRE(issues[0].petIndex == 1);

    bad = document;
    bad.pets[0].size = 0;
    issues = ValidateSettings(bad);
    REQUIRE_FALSE(issues.empty());
    REQUIRE(issues[0].field == "pets[0].size");

    bad = document;
    bad.physics.restitution = 1.5;
    REQUIRE(ValidateSettings(bad).at(0).field == "physics.restitution");

    bad = document;
    bad.physics.throwPower = 0.0;
    REQUIRE(ValidateSettings(bad).at(0).field == "physics.throwPower");

    bad = document;
    bad.physics.gravity = -1.0;
    REQUIRE(ValidateSettings(bad).at(0).field == "physics.gravity");

    bad = document;
    bad.font.size = 3;
    REQUIRE(ValidateSettings(bad).at(0).field == "font.size");

    bad = document;
    bad.font.family = "comicx";
    REQUIRE(ValidateSettings(bad).at(0).field == "font.family");

    bad = document;
    bad.chatMemoryRounds = -1;
    REQUIRE(ValidateSettings(bad).at(0).field == "chatMemoryRounds");

    bad = document;
    bad.sleepAfterSec = 90000;
    REQUIRE(ValidateSettings(bad).at(0).field == "sleepAfterSec");

    bad = document;
    bad.whisperModel.model.clear();
    REQUIRE(ValidateSettings(bad).at(0).field == "whisperModel");

    bad = document;
    bad.chatImageLimit = -2;
    REQUIRE(ValidateSettings(bad).at(0).field == "chatImageLimit");
}

TEST_CASE("pet ids follow the host filename rules", "[settings]") {
    std::string reason;
    REQUIRE(IsValidPetId("main", &reason));
    REQUIRE(IsValidPetId("pet-2", &reason));
    REQUIRE_FALSE(IsValidPetId("", &reason));
    REQUIRE_FALSE(IsValidPetId("a:b", &reason));
    REQUIRE_FALSE(IsValidPetId("a\\b", &reason));
    REQUIRE_FALSE(IsValidPetId("a*b", &reason));
    REQUIRE_FALSE(IsValidPetId("a\x01b", &reason));
    REQUIRE_FALSE(IsValidPetId("NUL", &reason));
    REQUIRE_FALSE(IsValidPetId("lpt3.txt", &reason));

    std::vector<PetEntry> pets;
    PetEntry main;
    main.id = "main";
    pets.push_back(main);
    PetEntry second;
    second.id = "pet-2";
    pets.push_back(second);
    REQUIRE(NextPetId(pets) == "pet-3");

    const PetEntry templ = MakePetFromTemplate(main, "pet-9");
    REQUIRE(templ.id == "pet-9");
    REQUIRE(templ.name == "pet-9");
    REQUIRE(templ.size == main.size);
}

TEST_CASE("enums and font whitelist round trip", "[settings]") {
    for (const DisplayMode mode :
         {DisplayMode::kWeb, DisplayMode::kDesktop, DisplayMode::kBoth, DisplayMode::kNone}) {
        DisplayMode parsed = DisplayMode::kBoth;
        REQUIRE(ParseDisplayMode(dsh::ui::DisplayModeId(mode), parsed));
        REQUIRE(parsed == mode);
        REQUIRE_FALSE(dsh::ui::DisplayModeLabel(mode).empty());
    }
    DisplayMode ignored = DisplayMode::kBoth;
    REQUIRE_FALSE(ParseDisplayMode("desk", ignored));

    for (const Corner corner :
         {Corner::kTopLeft, Corner::kTopRight, Corner::kBottomLeft, Corner::kBottomRight}) {
        Corner parsed = Corner::kTopLeft;
        REQUIRE(ParseCorner(dsh::ui::CornerId(corner), parsed));
        REQUIRE(parsed == corner);
        REQUIRE_FALSE(dsh::ui::CornerLabel(corner).empty());
    }
    Corner ignoredCorner = Corner::kTopLeft;
    REQUIRE_FALSE(ParseCorner("middle", ignoredCorner));

    std::size_t count = 0;
    const auto* families = FontFamilies(&count);
    REQUIRE(count == 8);
    for (std::size_t i = 0; i < count; ++i) {
        REQUIRE(IsValidFontFamily(families[i].id));
        REQUIRE(families[i].label != nullptr);
    }
    REQUIRE(IsValidFontFamily("unifont"));
    REQUIRE_FALSE(IsValidFontFamily("nope"));
}

TEST_CASE("number helpers match edit box rules", "[settings]") {
    REQUIRE(FormatNumber(1400.0) == L"1400");
    REQUIRE(FormatNumber(0.78) == L"0.78");
    REQUIRE(FormatNumber(1.5) == L"1.5");

    int integer = 0;
    REQUIRE(ParseInteger(L" 42 ", integer));
    REQUIRE(integer == 42);
    REQUIRE_FALSE(ParseInteger(L"4.5", integer));
    REQUIRE_FALSE(ParseInteger(L"abc", integer));
    REQUIRE_FALSE(ParseInteger(L"", integer));

    double number = 0.0;
    REQUIRE(ParseNumber(L"0.5", number));
    REQUIRE(number == 0.5);
    REQUIRE_FALSE(ParseNumber(L"1.2.3", number));
}
