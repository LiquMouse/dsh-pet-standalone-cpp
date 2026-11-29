#include "config_store.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <set>
#include <stdexcept>
#include <unordered_map>

#include "jsonc.hpp"
#include "utf8.hpp"

namespace dsh::host {
namespace {

const std::set<std::string>& CornerSet() {
    static const std::set<std::string> kSet = {"top-left", "top-right", "bottom-left", "bottom-right"};
    return kSet;
}

const std::set<std::string>& DisplaySet() {
    static const std::set<std::string> kSet = {"web", "desktop", "both", "none"};
    return kSet;
}

// font.family 白名单。candy/yahei/youyuan/kaiti/simsun/comic/system 来自旧实现；
// unifont 由 lead 的契约修正补入（宽松方向：只放宽校验，不影响既有配置的取值）。
const std::set<std::string>& FontFamilySet() {
    static const std::set<std::string> kSet = {"candy",  "yahei", "youyuan", "kaiti",
                                               "simsun", "comic", "system",  "unifont"};
    return kSet;
}

constexpr double kFontSizeMin = 4;
constexpr double kFontSizeMax = 200;

// 「全局默认 + 种类可覆盖」的顶层字段：文件宠物条目的基座取用户层而不是内置默认
const std::vector<std::string>& GlobalDefaultKeys() {
    static const std::vector<std::string> kKeys = {
        "physics",          "font",           "confineToScreen",  "sleepAfterSec", "whisperImageEnabled",
        "chatImageEnabled", "chatImageLimit", "chatMemoryRounds", "whisperModel",  "chatModel",
        "eventsRefreshSec"};
    return kKeys;
}

std::mutex gWarnMutex;
std::set<std::string> gWarnedKeys;

void WarnOnce(const LogFn& log, const std::string& key, const std::string& message) {
    {
        std::lock_guard<std::mutex> lock(gWarnMutex);
        if (!gWarnedKeys.insert(key).second)
            return;
    }
    if (log)
        log(LogLevel::kWarn, "dsh-petNG: " + message);
}

// JS 的 Number() 强转（number / bool / string）
std::optional<double> JsNumberOf(const Json& value) {
    if (value.is_number())
        return value.get<double>();
    if (value.is_boolean())
        return value.get<bool>() ? 1.0 : 0.0;
    if (value.is_string()) {
        const std::string text = TrimAscii(value.get<std::string>());
        if (text.empty())
            return 0.0;
        char* end = nullptr;
        const double parsed = std::strtod(text.c_str(), &end);
        if (end == nullptr || *end != '\0')
            return std::nullopt;
        return parsed;
    }
    return std::nullopt;
}

// JS 数字落盘：整数写成整数（避免出现 5.0），其余按浮点
Json JsonFromNumber(double value) {
    if (std::isfinite(value) && value == std::trunc(value) && std::fabs(value) < 9.0e15) {
        return Json(static_cast<std::int64_t>(value));
    }
    return Json(value);
}

bool IsObjectLike(const Json& value) {
    return value.is_object() || value.is_array();
}

bool AnimationsValid(const Json& animations) {
    if (!IsObjectLike(animations))
        return false;
    if (animations.is_array())
        return false;
    for (const char* key : {"idle", "turn", "drag", "clicks"}) {
        const auto it = animations.find(key);
        if (it == animations.end() || !it->is_array())
            return false;
    }
    const auto moves = animations.find("moves");
    if (moves == animations.end() || !moves->is_object())
        return false;
    const auto movesDefault = moves->find("default");
    if (movesDefault == moves->end() || !movesDefault->is_object())
        return false;
    const auto actions = moves->find("actions");
    if (actions == moves->end() || !actions->is_array())
        return false;
    const auto categories = animations.find("categories");
    if (categories == animations.end() || !categories->is_array())
        return false;
    const auto events = animations.find("events");
    if (events == animations.end() || !events->is_object())
        return false;
    for (auto it = events->begin(); it != events->end(); ++it) {
        if (!it->is_array() || it->empty())
            return false;
        for (const Json& slot : *it) {
            if (slot.is_string()) {
                if (slot.get<std::string>().empty())
                    return false;
            } else if (slot.is_array()) {
                if (slot.empty())
                    return false;
                for (const Json& name : slot) {
                    if (!name.is_string() || name.get<std::string>().empty())
                        return false;
                }
            } else {
                return false;
            }
        }
    }
    const auto balance = events->find("balance");
    if (balance == events->end() || !balance->is_array() || balance->empty())
        return false;
    return true;
}

bool WeightsValid(const Json& weights) {
    if (!weights.is_object())
        return false;
    for (const char* key : {"idle", "turn", "move"}) {
        const auto it = weights.find(key);
        if (it == weights.end())
            return false;
        const std::optional<double> value = JsNumberOf(*it);
        if (!value.has_value() || *value < 0)
            return false;
    }
    return true;
}

bool PhysicsValid(const Json& physics) {
    if (!physics.is_object())
        return false;
    const auto number = [&physics](const char* key) -> std::optional<double> {
        const auto it = physics.find(key);
        if (it == physics.end())
            return std::nullopt;
        return JsNumberOf(*it);
    };
    const auto gravity = number("gravity");
    const auto restitution = number("restitution");
    const auto friction = number("groundFriction");
    const auto throwPower = number("throwPower");
    const auto ceiling = physics.find("ceilingBounce");
    const auto collision = physics.find("petCollision");
    if (!gravity.has_value() || *gravity < 0)
        return false;
    if (!restitution.has_value() || *restitution < 0 || *restitution > 1)
        return false;
    if (!friction.has_value() || *friction < 0)
        return false;
    if (!throwPower.has_value() || *throwPower <= 0)
        return false;
    if (ceiling == physics.end() || !ceiling->is_boolean())
        return false;
    if (collision == physics.end() || !collision->is_boolean())
        return false;
    return true;
}

bool FontValid(const Json& font) {
    if (!font.is_object())
        return false;
    const auto family = font.find("family");
    if (family == font.end() || !family->is_string())
        return false;
    if (FontFamilySet().find(family->get<std::string>()) == FontFamilySet().end())
        return false;
    const auto size = font.find("size");
    if (size == font.end())
        return false;
    const std::optional<double> number = JsNumberOf(*size);
    if (!number.has_value() || *number < kFontSizeMin || *number > kFontSizeMax)
        return false;
    const auto followPet = font.find("followPet");
    if (followPet == font.end() || !followPet->is_boolean())
        return false;
    return true;
}

bool ModelSelectionValid(const Json& model) {
    if (!model.is_object())
        return false;
    const auto provider = model.find("provider");
    const auto name = model.find("model");
    if (provider == model.end() || !provider->is_string())
        return false;
    if (name == model.end() || !name->is_string())
        return false;
    const bool providerEmpty = TrimAscii(provider->get<std::string>()).empty();
    const bool modelEmpty = TrimAscii(name->get<std::string>()).empty();
    return providerEmpty == modelEmpty;
}

bool WorkStatusTextsValid(const Json& texts) {
    if (!texts.is_array() || texts.empty())
        return false;
    for (const Json& group : texts) {
        if (!group.is_array() || group.empty())
            return false;
        for (const Json& text : group) {
            if (!text.is_string() || text.get<std::string>().empty())
                return false;
        }
    }
    return true;
}

bool EventsRefreshSecValid(const Json& events) {
    if (!events.is_object())
        return false;
    for (auto it = events.begin(); it != events.end(); ++it) {
        const std::optional<double> value = JsNumberOf(*it);
        if (!value.has_value() || *value <= 0)
            return false;
    }
    return true;
}

bool SleepAfterSecValid(const Json& value) {
    const std::optional<double> number = JsNumberOf(value);
    return number.has_value() && *number >= 0 && *number <= 86400;
}

bool TopFieldValid(const std::string& key, const Json& value) {
    if (key == "whisperPrompt")
        return value.is_string() && !value.get<std::string>().empty();
    if (key == "chatMemoryRounds") {
        const std::optional<double> number = JsNumberOf(value);
        return number.has_value() && *number >= 0;
    }
    if (key == "chatImageLimit") {
        const std::optional<double> number = JsNumberOf(value);
        return number.has_value() && *number >= 0;
    }
    if (key == "whisperImageEnabled" || key == "chatImageEnabled" || key == "confineToScreen") {
        return value.is_boolean();
    }
    if (key == "sleepAfterSec")
        return SleepAfterSecValid(value);
    if (key == "animations")
        return AnimationsValid(value);
    if (key == "animationWeights")
        return WeightsValid(value);
    if (key == "eventsRefreshSec")
        return EventsRefreshSecValid(value);
    if (key == "physics")
        return PhysicsValid(value);
    if (key == "font")
        return FontValid(value);
    if (key == "whisperModel" || key == "chatModel")
        return ModelSelectionValid(value);
    if (key == "workStatusTexts")
        return WorkStatusTextsValid(value);
    return true;
}

double PetNumber(const Json* own, double defaultValue, double min, const std::string& label,
                 const std::string& field, const std::string& id, const LogFn& log) {
    if (own != nullptr && !own->is_null()) {
        const std::optional<double> number = JsNumberOf(*own);
        if (number.has_value() && *number >= min)
            return *number;
        WarnOnce(log, label + ":" + field + ":" + id, "宠物「" + id + "」的 " + field + " 非法，已取默认值");
    }
    return defaultValue;
}

bool PetBool(const Json* own, bool defaultValue, const std::string& label, const std::string& field,
             const std::string& id, const LogFn& log) {
    if (own != nullptr && own->is_boolean())
        return own->get<bool>();
    if (own != nullptr && !own->is_null()) {
        WarnOnce(log, label + ":" + field + ":" + id, "宠物「" + id + "」的 " + field + " 非法，已取默认值");
    }
    return defaultValue;
}

std::string PetEnum(const Json* own, const std::set<std::string>& allowed, const Json* defaultValue,
                    const std::string& label, const std::string& field, const std::string& id,
                    const LogFn& log) {
    if (own != nullptr && own->is_string() && allowed.count(own->get<std::string>()) > 0) {
        return own->get<std::string>();
    }
    if (own != nullptr && !own->is_null()) {
        WarnOnce(log, label + ":" + field + ":" + id, "宠物「" + id + "」的 " + field + " 非法，已取默认值");
    }
    return defaultValue != nullptr && defaultValue->is_string() ? defaultValue->get<std::string>()
                                                                : std::string();
}

const Json* Member(const Json& object, const char* key) {
    if (!object.is_object())
        return nullptr;
    const auto it = object.find(key);
    return it == object.end() ? nullptr : &(*it);
}

std::vector<Json> PetsArray(const Json& config) {
    std::vector<Json> out;
    const Json* pets = Member(config, "pets");
    if (pets == nullptr || !pets->is_array())
        return out;
    for (const Json& pet : *pets)
        out.push_back(pet);
    return out;
}

std::optional<Json> MergePet(const Json& basePet, const Json& raw, const std::string& label,
                             std::set<std::string>& seenIds, const LogFn& log) {
    const Json object = raw.is_object() ? raw : Json::object();
    const Json* idValue = Member(object, "id");
    std::string id =
        idValue != nullptr && idValue->is_string() ? TrimAscii(idValue->get<std::string>()) : std::string();
    if (id.empty() || CodepointCount(id) > 64 || ConfigStore::IdForbidden(id) || seenIds.count(id) > 0) {
        WarnOnce(log, label + ":id:" + (id.empty() ? "(空)" : id),
                 "「" + label + "」的宠物 id「" + (id.empty() ? "(空)" : id) +
                     "」非法、重复或已存在，已跳过该实例");
        return std::nullopt;
    }
    seenIds.insert(id);

    const Json* nameValue = Member(object, "name");
    const std::string rawName = nameValue != nullptr && nameValue->is_string()
                                    ? TrimAscii(nameValue->get<std::string>())
                                    : std::string();
    if (rawName.empty())
        WarnOnce(log, label + ":name:" + id, "宠物「" + id + "」缺少 name，已按 id 处理");
    const std::string name = rawName.empty() ? id : rawName;

    const Json* basePosition = Member(basePet, "position");
    const Json emptyPosition = Json::object();
    const Json& basePos =
        basePosition != nullptr && basePosition->is_object() ? *basePosition : emptyPosition;
    const Json* ownPosition = Member(object, "position");
    const Json& ownPos = ownPosition != nullptr && ownPosition->is_object() ? *ownPosition : emptyPosition;

    Json out = Json::object();
    out["id"] = id;
    out["name"] = name;
    out["size"] = JsonFromNumber(PetNumber(
        Member(object, "size"), JsNumberOf(*Member(basePet, "size")).value_or(0), 1, label, "size", id, log));
    const Json* baseBalance = Member(basePet, "balanceEnabled");
    out["balanceEnabled"] =
        PetBool(Member(object, "balanceEnabled"),
                baseBalance != nullptr && baseBalance->is_boolean() && baseBalance->get<bool>(), label,
                "balanceEnabled", id, log);
    const Json* baseWhisper = Member(basePet, "whisperEnabled");
    out["whisperEnabled"] =
        PetBool(Member(object, "whisperEnabled"),
                baseWhisper != nullptr && baseWhisper->is_boolean() && baseWhisper->get<bool>(), label,
                "whisperEnabled", id, log);
    const Json* baseWork = Member(basePet, "workStatusEnabled");
    out["workStatusEnabled"] = PetBool(Member(object, "workStatusEnabled"),
                                       baseWork != nullptr && baseWork->is_boolean() && baseWork->get<bool>(),
                                       label, "workStatusEnabled", id, log);
    const Json* baseFixed = Member(basePet, "fixedEnabled");
    out["fixedEnabled"] = PetBool(Member(object, "fixedEnabled"),
                                  baseFixed != nullptr && baseFixed->is_boolean() && baseFixed->get<bool>(),
                                  label, "fixedEnabled", id, log);
    out["display"] = PetEnum(Member(object, "display"), DisplaySet(), Member(basePet, "display"), label,
                             "display", id, log);
    Json position = Json::object();
    position["corner"] = PetEnum(Member(ownPos, "corner"), CornerSet(), Member(basePos, "corner"), label,
                                 "position.corner", id, log);
    const double baseMarginX = JsNumberOf(*Member(basePos, "marginX")).value_or(0);
    const double baseMarginY = JsNumberOf(*Member(basePos, "marginY")).value_or(0);
    position["marginX"] = JsonFromNumber(
        PetNumber(Member(ownPos, "marginX"), baseMarginX, -1.0e308, label, "position.marginX", id, log));
    position["marginY"] = JsonFromNumber(
        PetNumber(Member(ownPos, "marginY"), baseMarginY, -1.0e308, label, "position.marginY", id, log));
    out["position"] = std::move(position);
    return out;
}

Json MergePets(const std::vector<Json>& basePets, const Json* raw, const std::string& label,
               std::set<std::string>& seenIds, const LogFn& log) {
    const Json basePet = basePets.empty() ? Json::object() : basePets.front();
    if (raw == nullptr || !raw->is_array() || raw->empty()) {
        WarnOnce(log, label + ":pets", "「" + label + "」的 pets 缺失或为空，已取默认宠物列表");
        Json out = Json::array();
        for (const Json& pet : basePets)
            out.push_back(pet);
        return out;
    }
    Json out = Json::array();
    for (const Json& item : *raw) {
        const std::optional<Json> pet = MergePet(basePet, item, label, seenIds, log);
        if (pet.has_value())
            out.push_back(*pet);
    }
    if (out.empty()) {
        WarnOnce(log, label + ":pets",
                 "「" + label + "」的 pets 全部被跳过（id 非法/重复/冲突），已取默认宠物列表");
        Json fallback = Json::array();
        for (const Json& pet : basePets)
            fallback.push_back(pet);
        return fallback;
    }
    return out;
}

Json MergeEntry(const Json& base, const std::optional<Json>& overlay, const std::string& label,
                const std::vector<Json>& basePets, std::set<std::string>& seenIds, const LogFn& log) {
    Json out = Json::object();
    for (auto it = base.begin(); it != base.end(); ++it) {
        const std::string key = it.key();
        if (key == "pets") {
            const Json* ownPets = overlay.has_value() ? Member(*overlay, "pets") : nullptr;
            out["pets"] = MergePets(basePets, ownPets, label, seenIds, log);
            continue;
        }
        const Json* own = overlay.has_value() ? Member(*overlay, key.c_str()) : nullptr;
        if (own == nullptr) {
            out[key] = it.value();
            continue;
        }
        if (!TopFieldValid(key, *own)) {
            WarnOnce(log, label + ":" + key, "「" + label + "」的 " + key + " 非法，已取默认值");
            out[key] = it.value();
            continue;
        }
        out[key] = *own;
    }
    return out;
}

Json PackBase(const Json& base, const std::optional<Json>& mainOverlay, const LogFn& log) {
    if (!mainOverlay.has_value())
        return base;
    std::optional<Json> out;
    for (const std::string& key : GlobalDefaultKeys()) {
        const Json* own = Member(*mainOverlay, key.c_str());
        if (own == nullptr)
            continue;
        if (!TopFieldValid(key, *own))
            continue;
        if (!out.has_value())
            out = base;
        (*out)[key] = *own;
    }
    (void)log;
    return out.has_value() ? *out : base;
}

std::optional<double> MtimeMs(const std::filesystem::path& file) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec))
        return std::nullopt;
    const auto ftime = std::filesystem::last_write_time(file, ec);
    if (ec)
        return std::nullopt;
#if defined(__cpp_lib_chrono) && __cpp_lib_chrono >= 201907L
    const auto sys = std::chrono::clock_cast<std::chrono::system_clock>(ftime);
#else
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        ftime - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
#endif
    return std::chrono::duration<double, std::milli>(sys.time_since_epoch()).count();
}

}  // namespace

ConfigStore::ConfigStore(ConfigPaths paths, LogFn log) : paths_(std::move(paths)), log_(std::move(log)) {}

bool ConfigStore::IdForbidden(const std::string& id) {
    for (unsigned char c : id) {
        if (c == '\\' || c == '/' || c == ':' || c < 0x20)
            return true;
    }
    return false;
}

std::vector<PetFileEntry> ConfigStore::ScanPetFiles() const {
    std::vector<PetFileEntry> out;
    std::error_code ec;
    if (!std::filesystem::is_directory(paths_.petDir, ec))
        return out;
    std::vector<std::filesystem::directory_entry> entries;
    for (const auto& entry : std::filesystem::directory_iterator(paths_.petDir, ec)) {
        if (ec)
            break;
        entries.push_back(entry);
    }
    std::sort(entries.begin(), entries.end(),
              [](const std::filesystem::directory_entry& a, const std::filesystem::directory_entry& b) {
                  return PathToUtf8(a.path().filename()) < PathToUtf8(b.path().filename());
              });
    for (const auto& entry : entries) {
        std::error_code fileEc;
        if (!entry.is_regular_file(fileEc))
            continue;
        const std::string name = PathToUtf8(entry.path().filename());
        std::string prefix;
        const std::string suffixJson = "-config.json";
        const std::string suffixJsonc = "-config.jsonc";
        if (name.size() > suffixJsonc.size() &&
            name.compare(name.size() - suffixJsonc.size(), suffixJsonc.size(), suffixJsonc) == 0) {
            prefix = name.substr(0, name.size() - suffixJsonc.size());
        } else if (name.size() > suffixJson.size() &&
                   name.compare(name.size() - suffixJson.size(), suffixJson.size(), suffixJson) == 0) {
            prefix = name.substr(0, name.size() - suffixJson.size());
        } else {
            continue;
        }
        if (prefix.empty())
            continue;
        PetFileEntry item;
        item.prefix = prefix;
        item.path = entry.path();
        out.push_back(std::move(item));
    }
    return out;
}

std::optional<PetFileEntry> ConfigStore::FindPetFile(const std::string& entry) const {
    for (const PetFileEntry& item : ScanPetFiles()) {
        if (item.prefix == entry)
            return item;
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> ConfigStore::EffectiveUserFile() const {
    std::error_code ec;
    if (std::filesystem::is_regular_file(paths_.userFile, ec))
        return paths_.userFile;
    if (std::filesystem::is_regular_file(paths_.legacyUserFile, ec))
        return paths_.legacyUserFile;
    return std::nullopt;
}

std::optional<Json> ConfigStore::ReadUserConfig() const {
    const std::optional<std::filesystem::path> file = EffectiveUserFile();
    return file.has_value() ? ReadJsoncFile(*file) : std::nullopt;
}

bool ConfigStore::UserConfigUnparsable() const {
    const std::optional<std::filesystem::path> file = EffectiveUserFile();
    return file.has_value() && !ReadJsoncFile(*file).has_value();
}

bool ConfigStore::MigrateUserConfig() const {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(paths_.legacyUserFile, ec))
        return false;
    if (std::filesystem::is_regular_file(paths_.userFile, ec))
        return false;
    std::filesystem::rename(paths_.legacyUserFile, paths_.userFile, ec);
    if (ec)
        return false;
    if (log_) {
        log_(LogLevel::kInfo, "dsh-petNG: 用户配置已迁移到 JSONC：" + PathToUtf8(paths_.legacyUserFile) +
                                  " → " + PathToUtf8(paths_.userFile));
    }
    return true;
}

Json ConfigStore::MergeAll() const {
    const std::optional<Json> base = ReadJsoncFile(paths_.defaultFile);
    if (!base.has_value()) {
        throw std::runtime_error("dsh-petNG: 内置默认配置缺失或解析失败（安装损坏）：" +
                                 PathToUtf8(paths_.defaultFile));
    }
    const std::vector<Json> basePets = PetsArray(*base);
    std::set<std::string> seenIds;
    Json out = Json::object();

    const std::optional<std::filesystem::path> userFile = EffectiveUserFile();
    std::optional<Json> mainOverlay;
    if (userFile.has_value()) {
        mainOverlay = ReadJsoncFile(*userFile);
        if (!mainOverlay.has_value()) {
            WarnOnce(log_, "file:" + PathToUtf8(*userFile),
                     "用户主配置解析失败，已按无用户配置处理：" + PathToUtf8(*userFile));
        }
    }
    out["main"] = MergeEntry(*base, mainOverlay, "main-config.jsonc", basePets, seenIds, log_);

    const Json filePetBase = PackBase(*base, mainOverlay, log_);
    for (const PetFileEntry& file : ScanPetFiles()) {
        const std::optional<Json> parsed = ReadJsoncFile(file.path);
        if (!parsed.has_value()) {
            WarnOnce(log_, "file:" + PathToUtf8(file.path),
                     "文件宠物配置解析失败，已跳过：" + PathToUtf8(file.path));
            continue;
        }
        out[file.prefix] =
            MergeEntry(filePetBase, parsed, file.prefix + "-config.json", basePets, seenIds, log_);
    }
    return out;
}

std::string ConfigStore::ConfigVersion() const {
    double max = 0;
    const auto bump = [&max](const std::filesystem::path& file) {
        const std::optional<double> value = MtimeMs(file);
        if (value.has_value() && *value > max)
            max = *value;
    };
    bump(paths_.userFile);
    bump(paths_.legacyUserFile);
    for (const PetFileEntry& file : ScanPetFiles())
        bump(file.path);
    return FormatJsNumber(max);
}

bool ConfigStore::SyncFromDefault() const {
    std::string raw;
    if (!ReadTextFile(paths_.defaultFile, &raw))
        return false;
    return WriteTextFile(paths_.userFile, raw);
}

std::optional<Json> ConfigStore::SaveUserLayer(const Json& body, const std::optional<Json>& existing,
                                               LogFn log) {
    const Json empty = Json::object();
    const Json& source = body.is_object() ? body : empty;
    const Json* petsValue = Member(source, "pets");
    if (petsValue == nullptr || !petsValue->is_array() || petsValue->empty())
        return std::nullopt;

    Json pets = Json::array();
    for (const Json& item : *petsValue) {
        if (!item.is_object())
            return std::nullopt;
        const Json* idValue = Member(item, "id");
        std::string id;
        if (idValue != nullptr) {
            if (idValue->is_string()) {
                id = idValue->get<std::string>();
            } else if (!idValue->is_null()) {
                id = idValue->dump();
            }
        }
        if (id.empty() || CodepointCount(id) > 64 || IdForbidden(id))
            return std::nullopt;

        const std::optional<double> size =
            JsNumberOf(*Member(item, "size") != nullptr ? *Member(item, "size") : Json());
        if (!size.has_value() || *size <= 0)
            return std::nullopt;

        const Json* nameValue = Member(item, "name");
        std::string name = nameValue != nullptr && nameValue->is_string()
                               ? TrimAscii(nameValue->get<std::string>())
                               : std::string();
        if (name.empty()) {
            if (log)
                log(LogLevel::kWarn,
                    "dsh-petNG: pet「" + id + "」缺少 name，已按默认 " + id + "（宠物 id）处理");
            name = id;
        }

        const Json* balanceValue = Member(item, "balanceEnabled");
        if (balanceValue == nullptr || !balanceValue->is_boolean())
            return std::nullopt;
        const Json* whisperValue = Member(item, "whisperEnabled");
        if (whisperValue != nullptr && !whisperValue->is_boolean())
            return std::nullopt;
        const Json* workValue = Member(item, "workStatusEnabled");
        if (workValue != nullptr && !workValue->is_boolean())
            return std::nullopt;
        const Json* fixedValue = Member(item, "fixedEnabled");
        if (fixedValue != nullptr && !fixedValue->is_boolean())
            return std::nullopt;

        const Json* displayValue = Member(item, "display");
        std::string display;
        if (displayValue != nullptr) {
            if (displayValue->is_string()) {
                display = displayValue->get<std::string>();
            } else if (!displayValue->is_null()) {
                display = displayValue->dump();
            }
        }
        if (DisplaySet().count(display) == 0)
            return std::nullopt;

        const Json* positionValue = Member(item, "position");
        const Json& position =
            positionValue != nullptr && positionValue->is_object() ? *positionValue : empty;
        const Json* cornerValue = Member(position, "corner");
        std::string corner;
        if (cornerValue != nullptr) {
            if (cornerValue->is_string()) {
                corner = cornerValue->get<std::string>();
            } else if (!cornerValue->is_null()) {
                corner = cornerValue->dump();
            }
        }
        if (CornerSet().count(corner) == 0)
            return std::nullopt;
        const std::optional<double> marginX =
            JsNumberOf(*Member(position, "marginX") != nullptr ? *Member(position, "marginX") : Json());
        const std::optional<double> marginY =
            JsNumberOf(*Member(position, "marginY") != nullptr ? *Member(position, "marginY") : Json());
        if (!marginX.has_value() || !marginY.has_value())
            return std::nullopt;

        Json pet = Json::object();
        pet["id"] = id;
        pet["name"] = name;
        pet["size"] = JsonFromNumber(*size);
        pet["balanceEnabled"] = balanceValue->get<bool>();
        if (whisperValue != nullptr)
            pet["whisperEnabled"] = whisperValue->get<bool>();
        if (workValue != nullptr)
            pet["workStatusEnabled"] = workValue->get<bool>();
        if (fixedValue != nullptr)
            pet["fixedEnabled"] = fixedValue->get<bool>();
        pet["display"] = display;
        Json outPosition = Json::object();
        outPosition["corner"] = corner;
        outPosition["marginX"] = JsonFromNumber(*marginX);
        outPosition["marginY"] = JsonFromNumber(*marginY);
        pet["position"] = std::move(outPosition);
        pets.push_back(std::move(pet));
    }

    const Json* wie = Member(source, "whisperImageEnabled");
    if (wie != nullptr && !wie->is_boolean())
        return std::nullopt;
    const Json* cie = Member(source, "chatImageEnabled");
    if (cie != nullptr && !cie->is_boolean())
        return std::nullopt;
    const Json* cts = Member(source, "confineToScreen");
    if (cts != nullptr && !cts->is_boolean())
        return std::nullopt;
    const Json* sas = Member(source, "sleepAfterSec");
    if (sas != nullptr && !SleepAfterSecValid(*sas))
        return std::nullopt;
    const Json* physics = Member(source, "physics");
    if (physics != nullptr && !PhysicsValid(*physics))
        return std::nullopt;
    const Json* font = Member(source, "font");
    if (font != nullptr && !FontValid(*font))
        return std::nullopt;
    const Json* whisperModel = Member(source, "whisperModel");
    if (whisperModel != nullptr && !ModelSelectionValid(*whisperModel))
        return std::nullopt;
    const Json* chatModel = Member(source, "chatModel");
    if (chatModel != nullptr && !ModelSelectionValid(*chatModel))
        return std::nullopt;
    const Json* rounds = Member(source, "chatMemoryRounds");
    if (rounds != nullptr && !TopFieldValid("chatMemoryRounds", *rounds))
        return std::nullopt;
    const Json* imageLimit = Member(source, "chatImageLimit");
    if (imageLimit != nullptr && !TopFieldValid("chatImageLimit", *imageLimit))
        return std::nullopt;

    const auto cleanModel = [](const Json& value) {
        Json out = Json::object();
        out["provider"] = TrimAscii(value.at("provider").get<std::string>());
        out["model"] = TrimAscii(value.at("model").get<std::string>());
        return out;
    };

    Json outConfig = Json::object();
    outConfig["pets"] = std::move(pets);
    std::set<std::string> bodyOwned = {"pets"};
    if (wie != nullptr) {
        outConfig["whisperImageEnabled"] = wie->get<bool>();
        bodyOwned.insert("whisperImageEnabled");
    }
    if (cie != nullptr) {
        outConfig["chatImageEnabled"] = cie->get<bool>();
        bodyOwned.insert("chatImageEnabled");
    }
    if (cts != nullptr) {
        outConfig["confineToScreen"] = cts->get<bool>();
        bodyOwned.insert("confineToScreen");
    }
    if (sas != nullptr) {
        outConfig["sleepAfterSec"] = JsonFromNumber(*JsNumberOf(*sas));
        bodyOwned.insert("sleepAfterSec");
    }
    if (physics != nullptr) {
        outConfig["physics"] = *physics;
        bodyOwned.insert("physics");
    }
    if (font != nullptr) {
        outConfig["font"] = *font;
        bodyOwned.insert("font");
    }
    if (whisperModel != nullptr) {
        outConfig["whisperModel"] = cleanModel(*whisperModel);
        bodyOwned.insert("whisperModel");
    }
    if (chatModel != nullptr) {
        outConfig["chatModel"] = cleanModel(*chatModel);
        bodyOwned.insert("chatModel");
    }
    if (rounds != nullptr) {
        outConfig["chatMemoryRounds"] = JsonFromNumber(*JsNumberOf(*rounds));
        bodyOwned.insert("chatMemoryRounds");
    }
    if (imageLimit != nullptr) {
        outConfig["chatImageLimit"] = JsonFromNumber(*JsNumberOf(*imageLimit));
        bodyOwned.insert("chatImageLimit");
    }

    // 透传保留：请求体未携带的顶层字段，从现有用户文件原样带回
    if (existing.has_value() && existing->is_object()) {
        for (auto it = existing->begin(); it != existing->end(); ++it) {
            if (bodyOwned.count(it.key()) > 0)
                continue;
            outConfig[it.key()] = it.value();
        }
    }
    return outConfig;
}

std::optional<FoundPet> ConfigStore::FindPetInstance(const Json& merged, const std::string& petId) {
    if (!merged.is_object())
        return std::nullopt;
    for (auto it = merged.begin(); it != merged.end(); ++it) {
        const Json* pets = Member(it.value(), "pets");
        if (pets == nullptr || !pets->is_array())
            continue;
        for (const Json& pet : *pets) {
            const Json* id = Member(pet, "id");
            if (id != nullptr && id->is_string() && id->get<std::string>() == petId) {
                FoundPet found;
                found.entry = it.key();
                found.conf = it.value();
                found.pet = pet;
                return found;
            }
        }
    }
    return std::nullopt;
}

std::vector<Json> ConfigStore::FlattenPetList(const Json& merged) {
    std::vector<Json> out;
    if (!merged.is_object())
        return out;
    for (auto it = merged.begin(); it != merged.end(); ++it) {
        const Json* pets = Member(it.value(), "pets");
        if (pets == nullptr || !pets->is_array())
            continue;
        for (const Json& pet : *pets)
            out.push_back(pet);
    }
    return out;
}

std::vector<Json> ConfigStore::SliceMemoryRounds(const std::vector<Json>& messages, int rounds) {
    if (rounds <= 0)
        return {};
    const std::size_t keep = static_cast<std::size_t>(rounds) * 2;
    if (messages.size() <= keep)
        return messages;
    return std::vector<Json>(messages.end() - static_cast<std::ptrdiff_t>(keep), messages.end());
}

}  // namespace dsh::host
