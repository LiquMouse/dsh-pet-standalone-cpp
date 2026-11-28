#include "dsh/ui/model.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <exception>
#include <initializer_list>

#include <nlohmann/json.hpp>
#include <windows.h>

namespace dsh::ui {
namespace {

using Json = nlohmann::ordered_json;

const Json* Find(const Json& object, const char* key) {
    if (!object.is_object()) {
        return nullptr;
    }
    const auto it = object.find(key);
    return it == object.end() ? nullptr : &(*it);
}

double NumberOr(const Json& object, const char* key, double fallback) {
    const Json* value = Find(object, key);
    if (value != nullptr && value->is_number()) {
        return value->get<double>();
    }
    return fallback;
}

int IntegerOr(const Json& object, const char* key, int fallback) {
    const Json* value = Find(object, key);
    if (value != nullptr && value->is_number()) {
        const double raw = value->get<double>();
        if (std::isfinite(raw) && raw >= -2147483648.0 && raw <= 2147483647.0) {
            return static_cast<int>(std::llround(raw));
        }
    }
    return fallback;
}

bool BoolOr(const Json& object, const char* key, bool fallback) {
    const Json* value = Find(object, key);
    if (value != nullptr && value->is_boolean()) {
        return value->get<bool>();
    }
    return fallback;
}

std::string StringOr(const Json& object, const char* key, std::string fallback) {
    const Json* value = Find(object, key);
    if (value != nullptr && value->is_string()) {
        return value->get<std::string>();
    }
    return fallback;
}

Json NumberForJson(double value) {
    if (std::isfinite(value) && value == std::floor(value) && std::fabs(value) <= 2147483647.0) {
        return Json(static_cast<int>(value));
    }
    return Json(value);
}

Json ModelSelectionJson(const ModelSelection& model) {
    Json out = Json::object();
    out["provider"] = model.provider;
    out["model"] = model.model;
    return out;
}

// 有效的 UTF-8 序列长度；非法字节返回 0。
std::size_t Utf8SequenceLength(unsigned char lead) {
    if (lead < 0x80) {
        return 1;
    }
    if ((lead & 0xE0) == 0xC0) {
        return 2;
    }
    if ((lead & 0xF0) == 0xE0) {
        return 3;
    }
    if ((lead & 0xF8) == 0xF0) {
        return 4;
    }
    return 0;
}

bool IsSpaceCodepoint(std::uint32_t cp) {
    return cp == 0x20 || cp == 0x09 || cp == 0x0A || cp == 0x0D;
}

// 首尾去空白（UTF-8，只处理 ASCII 空白——与宿主 trim 口径一致）。
std::string TrimAscii(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && IsSpaceCodepoint(static_cast<unsigned char>(text[begin]))) {
        ++begin;
    }
    while (end > begin && IsSpaceCodepoint(static_cast<unsigned char>(text[end - 1]))) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

// 把 JSON 顶层“条目”找出来：扁平视图 = 顶层；成品聚合 = main 或第一个带 pets 的条目。
bool ResolveSettingsEntry(const Json& root, Json& out, std::string* entryName, std::string* error) {
    if (!root.is_object()) {
        if (error != nullptr) {
            *error = "设置配置不是 JSON 对象";
        }
        return false;
    }
    const Json* pets = Find(root, "pets");
    if (pets != nullptr && pets->is_array()) {
        out = root;
        if (entryName != nullptr) {
            entryName->clear();
        }
        return true;
    }
    const Json* main = Find(root, "main");
    if (main != nullptr && main->is_object() && Find(*main, "pets") != nullptr) {
        out = *main;
        if (entryName != nullptr) {
            *entryName = "main";
        }
        return true;
    }
    for (auto it = root.begin(); it != root.end(); ++it) {
        if (it.value().is_object() && Find(it.value(), "pets") != nullptr) {
            out = it.value();
            if (entryName != nullptr) {
                *entryName = it.key();
            }
            return true;
        }
    }
    if (error != nullptr) {
        *error = "配置里找不到 pets 数组";
    }
    return false;
}

void ReadPosition(const Json& petJson, PetEntry& pet) {
    const Json* position = Find(petJson, "position");
    if (position == nullptr || !position->is_object()) {
        return;
    }
    Corner corner = pet.corner;
    if (ParseCorner(StringOr(*position, "corner", CornerId(pet.corner)), corner)) {
        pet.corner = corner;
    }
    pet.marginX = NumberOr(*position, "marginX", pet.marginX);
    pet.marginY = NumberOr(*position, "marginY", pet.marginY);
}

void ReadPet(const Json& petJson, PetEntry& pet) {
    pet.id = StringOr(petJson, "id", pet.id);
    pet.name = StringOr(petJson, "name", pet.name);
    if (pet.name.empty()) {
        pet.name = pet.id;
    }
    pet.size = IntegerOr(petJson, "size", pet.size);
    pet.balanceEnabled = BoolOr(petJson, "balanceEnabled", pet.balanceEnabled);
    pet.whisperEnabled = BoolOr(petJson, "whisperEnabled", pet.whisperEnabled);
    pet.workStatusEnabled = BoolOr(petJson, "workStatusEnabled", pet.workStatusEnabled);
    pet.fixedEnabled = BoolOr(petJson, "fixedEnabled", pet.fixedEnabled);
    DisplayMode display = pet.display;
    if (ParseDisplayMode(StringOr(petJson, "display", DisplayModeId(pet.display)), display)) {
        pet.display = display;
    }
    ReadPosition(petJson, pet);
}

bool IsReservedWindowsName(const std::string& id) {
    std::string base = id;
    const std::size_t dot = base.find('.');
    if (dot != std::string::npos) {
        base = base.substr(0, dot);
    }
    std::string upper;
    upper.reserve(base.size());
    for (const char ch : base) {
        upper.push_back(static_cast<char>((ch >= 'a' && ch <= 'z') ? ch - 32 : ch));
    }
    static const char* const kReserved[] = {"CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3",
                                            "COM4", "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1",
                                            "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8",
                                            "LPT9"};
    for (const char* name : kReserved) {
        if (upper == name) {
            return true;
        }
    }
    return false;
}

std::wstring FormatDouble(double value) {
    wchar_t buffer[64] = {};
    if (std::isfinite(value) && value == std::floor(value) && std::fabs(value) < 1e15) {
        std::swprintf(buffer, 64, L"%.0f", value);
    } else {
        std::swprintf(buffer, 64, L"%.6g", value);
    }
    return buffer;
}

}  // namespace

// ---------------------------------------------------------------------------
// 枚举
// ---------------------------------------------------------------------------

const char* DisplayModeId(DisplayMode mode) {
    switch (mode) {
        case DisplayMode::kWeb:
            return "web";
        case DisplayMode::kDesktop:
            return "desktop";
        case DisplayMode::kBoth:
            return "both";
        case DisplayMode::kNone:
            return "none";
    }
    return "both";
}

bool ParseDisplayMode(std::string_view id, DisplayMode& out) {
    if (id == "web") {
        out = DisplayMode::kWeb;
    } else if (id == "desktop") {
        out = DisplayMode::kDesktop;
    } else if (id == "both") {
        out = DisplayMode::kBoth;
    } else if (id == "none") {
        out = DisplayMode::kNone;
    } else {
        return false;
    }
    return true;
}

std::wstring DisplayModeLabel(DisplayMode mode) {
    switch (mode) {
        case DisplayMode::kWeb:
            return L"仅网页（等同不显示）";
        case DisplayMode::kDesktop:
            return L"显示在桌面";
        case DisplayMode::kBoth:
            return L"桌面（兼容 both）";
        case DisplayMode::kNone:
            return L"不显示";
    }
    return L"显示在桌面";
}

const char* CornerId(Corner corner) {
    switch (corner) {
        case Corner::kTopLeft:
            return "top-left";
        case Corner::kTopRight:
            return "top-right";
        case Corner::kBottomLeft:
            return "bottom-left";
        case Corner::kBottomRight:
            return "bottom-right";
    }
    return "top-right";
}

bool ParseCorner(std::string_view id, Corner& out) {
    if (id == "top-left") {
        out = Corner::kTopLeft;
    } else if (id == "top-right") {
        out = Corner::kTopRight;
    } else if (id == "bottom-left") {
        out = Corner::kBottomLeft;
    } else if (id == "bottom-right") {
        out = Corner::kBottomRight;
    } else {
        return false;
    }
    return true;
}

std::wstring CornerLabel(Corner corner) {
    switch (corner) {
        case Corner::kTopLeft:
            return L"左上角";
        case Corner::kTopRight:
            return L"右上角";
        case Corner::kBottomLeft:
            return L"左下角";
        case Corner::kBottomRight:
            return L"右下角";
    }
    return L"右上角";
}

const FontFamilyOption* FontFamilies(std::size_t* count) {
    static const FontFamilyOption kOptions[] = {
        {"candy", L"软糖体（内置）"},
        {"yahei", L"微软雅黑 / 苹方"},
        {"youyuan", L"幼圆"},
        {"kaiti", L"楷体"},
        {"simsun", L"宋体"},
        {"comic", L"漫画体"},
        {"system", L"系统默认"},
        {"unifont", L"统一字体（Unifont）"},
    };
    if (count != nullptr) {
        *count = sizeof(kOptions) / sizeof(kOptions[0]);
    }
    return kOptions;
}

bool IsValidFontFamily(std::string_view id) {
    std::size_t count = 0;
    const FontFamilyOption* options = FontFamilies(&count);
    for (std::size_t i = 0; i < count; ++i) {
        if (id == options[i].id) {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// 设置文档 <-> JSON
// ---------------------------------------------------------------------------

std::string SettingsEntryNameFromJson(std::string_view json) {
    const Json root = Json::parse(json.begin(), json.end(), nullptr, false);
    if (root.is_discarded()) {
        return {};
    }
    Json entry;
    std::string name;
    if (!ResolveSettingsEntry(root, entry, &name, nullptr)) {
        return {};
    }
    return name;
}

bool ParseSettingsJson(std::string_view json, SettingsDocument& out, std::string* error) {
    const Json root = Json::parse(json.begin(), json.end(), nullptr, false);
    if (root.is_discarded()) {
        if (error != nullptr) {
            *error = "设置配置不是合法 JSON";
        }
        return false;
    }
    Json entry;
    std::string entryName;
    if (!ResolveSettingsEntry(root, entry, &entryName, error)) {
        return false;
    }

    SettingsDocument document;
    document.entryName = entryName.empty() ? "main" : entryName;

    const Json* pets = Find(entry, "pets");
    document.pets.clear();
    if (pets != nullptr && pets->is_array()) {
        for (const Json& petJson : *pets) {
            if (!petJson.is_object()) {
                continue;
            }
            PetEntry pet;
            ReadPet(petJson, pet);
            document.pets.push_back(pet);
        }
    }

    document.whisperImageEnabled = BoolOr(entry, "whisperImageEnabled", document.whisperImageEnabled);
    document.chatImageEnabled = BoolOr(entry, "chatImageEnabled", document.chatImageEnabled);
    document.confineToScreen = BoolOr(entry, "confineToScreen", document.confineToScreen);
    document.sleepAfterSec = IntegerOr(entry, "sleepAfterSec", document.sleepAfterSec);
    document.chatMemoryRounds = IntegerOr(entry, "chatMemoryRounds", document.chatMemoryRounds);
    document.chatImageLimit = IntegerOr(entry, "chatImageLimit", document.chatImageLimit);
    document.autostart = BoolOr(entry, "autostart", document.autostart);
    document.version = StringOr(entry, "version", document.version);

    if (const Json* physics = Find(entry, "physics"); physics != nullptr && physics->is_object()) {
        document.physics.gravity = NumberOr(*physics, "gravity", document.physics.gravity);
        document.physics.restitution = NumberOr(*physics, "restitution", document.physics.restitution);
        document.physics.groundFriction = NumberOr(*physics, "groundFriction", document.physics.groundFriction);
        document.physics.ceilingBounce = BoolOr(*physics, "ceilingBounce", document.physics.ceilingBounce);
        document.physics.throwPower = NumberOr(*physics, "throwPower", document.physics.throwPower);
        document.physics.petCollision = BoolOr(*physics, "petCollision", document.physics.petCollision);
    }

    if (const Json* font = Find(entry, "font"); font != nullptr && font->is_object()) {
        document.font.family = StringOr(*font, "family", document.font.family);
        document.font.size = IntegerOr(*font, "size", document.font.size);
        document.font.followPet = BoolOr(*font, "followPet", document.font.followPet);
    }

    if (const Json* model = Find(entry, "whisperModel"); model != nullptr && model->is_object()) {
        document.whisperModel.provider = StringOr(*model, "provider", {});
        document.whisperModel.model = StringOr(*model, "model", {});
    }
    if (const Json* model = Find(entry, "chatModel"); model != nullptr && model->is_object()) {
        document.chatModel.provider = StringOr(*model, "provider", {});
        document.chatModel.model = StringOr(*model, "model", {});
    }

    out = document;
    return true;
}

std::string SerializeSaveRequestJson(const SettingsDocument& document) {
    Json root = Json::object();
    Json pets = Json::array();
    for (const PetEntry& pet : document.pets) {
        Json item = Json::object();
        item["id"] = pet.id;
        item["name"] = pet.name;
        item["size"] = NumberForJson(pet.size);
        item["balanceEnabled"] = pet.balanceEnabled;
        item["whisperEnabled"] = pet.whisperEnabled;
        item["workStatusEnabled"] = pet.workStatusEnabled;
        item["fixedEnabled"] = pet.fixedEnabled;
        item["display"] = DisplayModeId(pet.display);
        Json position = Json::object();
        position["corner"] = CornerId(pet.corner);
        position["marginX"] = NumberForJson(pet.marginX);
        position["marginY"] = NumberForJson(pet.marginY);
        item["position"] = std::move(position);
        pets.push_back(std::move(item));
    }
    root["pets"] = std::move(pets);

    Json physics = Json::object();
    physics["gravity"] = NumberForJson(document.physics.gravity);
    physics["restitution"] = NumberForJson(document.physics.restitution);
    physics["groundFriction"] = NumberForJson(document.physics.groundFriction);
    physics["ceilingBounce"] = document.physics.ceilingBounce;
    physics["throwPower"] = NumberForJson(document.physics.throwPower);
    physics["petCollision"] = document.physics.petCollision;
    root["physics"] = std::move(physics);

    Json font = Json::object();
    font["family"] = document.font.family;
    font["size"] = document.font.size;
    font["followPet"] = document.font.followPet;
    root["font"] = std::move(font);

    root["whisperImageEnabled"] = document.whisperImageEnabled;
    root["chatImageEnabled"] = document.chatImageEnabled;
    root["confineToScreen"] = document.confineToScreen;
    root["sleepAfterSec"] = document.sleepAfterSec;
    root["chatMemoryRounds"] = document.chatMemoryRounds;
    root["chatImageLimit"] = document.chatImageLimit;
    root["whisperModel"] = ModelSelectionJson(document.whisperModel);
    root["chatModel"] = ModelSelectionJson(document.chatModel);

    return root.dump(2);
}

// ---------------------------------------------------------------------------
// 字段校验
// ---------------------------------------------------------------------------

bool IsValidPetId(std::string_view id, std::string* reason) {
    auto fail = [reason](const char* message) {
        if (reason != nullptr) {
            *reason = message;
        }
        return false;
    };
    if (id.empty()) {
        return fail("id 不能为空");
    }
    std::size_t codepoints = 0;
    for (std::size_t i = 0; i < id.size();) {
        const auto lead = static_cast<unsigned char>(id[i]);
        const std::size_t length = Utf8SequenceLength(lead);
        if (length == 0 || i + length > id.size()) {
            return fail("id 不是合法的 UTF-8 文本");
        }
        std::uint32_t cp = lead;
        if (length > 1) {
            cp = lead & ((1u << (7u - static_cast<unsigned>(length))) - 1u);
            for (std::size_t k = 1; k < length; ++k) {
                const auto next = static_cast<unsigned char>(id[i + k]);
                if ((next & 0xC0) != 0x80) {
                    return fail("id 不是合法的 UTF-8 文本");
                }
                cp = (cp << 6u) | (next & 0x3Fu);
            }
        }
        if (cp < 0x20 || cp == 0x7F) {
            return fail("id 不能包含控制字符");
        }
        if (cp == '<' || cp == '>' || cp == ':' || cp == '"' || cp == '/' || cp == '\\' ||
            cp == '|' || cp == '?' || cp == '*') {
            return fail("id 不能包含 < > : \" / \\ | ? * 这些文件名非法字符");
        }
        ++codepoints;
        i += length;
    }
    if (codepoints > static_cast<std::size_t>(kPetIdMaxLength)) {
        return fail("id 最多 64 个字符");
    }
    if (IsReservedWindowsName(std::string(id))) {
        return fail("id 不能使用 Windows 保留名（CON/PRN/AUX/NUL/COM1-9/LPT1-9）");
    }
    if (reason != nullptr) {
        reason->clear();
    }
    return true;
}

std::string NextPetId(const std::vector<PetEntry>& pets) {
    for (int n = 2;; ++n) {
        const std::string candidate = "pet-" + std::to_string(n);
        const bool taken = std::any_of(pets.begin(), pets.end(), [&candidate](const PetEntry& pet) {
            return pet.id == candidate;
        });
        if (!taken) {
            return candidate;
        }
    }
}

PetEntry MakePetFromTemplate(const PetEntry& templatePet, std::string_view id) {
    PetEntry pet = templatePet;
    pet.id = std::string(id);
    pet.name = pet.id;
    return pet;
}

std::vector<ValidationIssue> ValidateSettings(const SettingsDocument& document) {
    std::vector<ValidationIssue> issues;
    auto global = [&issues](std::string field, std::string message) {
        issues.push_back(ValidationIssue{-1, std::move(field), std::move(message)});
    };

    if (document.pets.empty()) {
        global("pets", "至少保留一只宠物");
    }
    for (std::size_t i = 0; i < document.pets.size(); ++i) {
        const PetEntry& pet = document.pets[i];
        const auto index = static_cast<int>(i);
        std::string reason;
        if (!IsValidPetId(pet.id, &reason)) {
            issues.push_back(ValidationIssue{index, "pets[" + std::to_string(i) + "].id", reason});
        } else {
            for (std::size_t j = 0; j < i; ++j) {
                if (document.pets[j].id == pet.id) {
                    issues.push_back(ValidationIssue{index, "pets[" + std::to_string(i) + "].id",
                                                      "id 与前面的宠物重复：" + pet.id});
                    break;
                }
            }
        }
        if (pet.size <= 0) {
            issues.push_back(ValidationIssue{index, "pets[" + std::to_string(i) + "].size",
                                              "大小必须是大于 0 的数字（像素）"});
        } else if (pet.size > 4000) {
            issues.push_back(ValidationIssue{index, "pets[" + std::to_string(i) + "].size",
                                              "大小超过 4000 像素，无法显示"});
        }
    }

    if (!std::isfinite(document.physics.gravity) || document.physics.gravity < 0.0) {
        global("physics.gravity", "重力必须 ≥ 0（0 = 无重力）");
    }
    if (!std::isfinite(document.physics.restitution) || document.physics.restitution < 0.0 ||
        document.physics.restitution > 1.0) {
        global("physics.restitution", "弹性系数必须在 0~1 之间");
    }
    if (!std::isfinite(document.physics.groundFriction) || document.physics.groundFriction < 0.0) {
        global("physics.groundFriction", "地面摩擦必须 ≥ 0");
    }
    if (!std::isfinite(document.physics.throwPower) || document.physics.throwPower <= 0.0) {
        global("physics.throwPower", "抛掷力度必须 > 0");
    }

    if (!IsValidFontFamily(document.font.family)) {
        global("font.family", "字体种类不在白名单内：" + document.font.family);
    }
    if (document.font.size < kFontSizeMin || document.font.size > kFontSizeMax) {
        global("font.size", "字号必须在 4~200 之间");
    }
    if (document.sleepAfterSec < 0 || document.sleepAfterSec > kSleepAfterSecMax) {
        global("sleepAfterSec", "超时睡觉秒数必须在 0~86400 之间（0 = 不自动睡觉）");
    }
    if (document.chatMemoryRounds < 0) {
        global("chatMemoryRounds", "对话记忆轮数必须 ≥ 0");
    }
    if (document.chatImageLimit < 0) {
        global("chatImageLimit", "配图上限必须 ≥ 0（0 = 不限制）");
    }
    auto checkModel = [&global](const ModelSelection& model, const char* field) {
        const bool hasProvider = !model.provider.empty();
        const bool hasModel = !model.model.empty();
        if (hasProvider != hasModel) {
            global(field, "服务商与模型必须同时填写，或同时留空（跟随本地服务）");
        }
    };
    checkModel(document.whisperModel, "whisperModel");
    checkModel(document.chatModel, "chatModel");

    return issues;
}

// ---------------------------------------------------------------------------
// 聊天
// ---------------------------------------------------------------------------

bool ParseChatMemoryJson(std::string_view json, ChatMemory& out, std::string* error) {
    const Json root = Json::parse(json.begin(), json.end(), nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        if (error != nullptr) {
            *error = "对话记忆不是合法 JSON 对象";
        }
        return false;
    }
    ChatMemory memory;
    memory.rounds = IntegerOr(root, "rounds", memory.rounds);
    const Json* messages = Find(root, "messages");
    if (messages != nullptr && messages->is_array()) {
        for (const Json& item : *messages) {
            if (!item.is_object()) {
                continue;
            }
            const std::string role = StringOr(item, "role", {});
            const std::string content = TrimAscii(StringOr(item, "content", {}));
            if (role != "user" && role != "assistant") {
                continue;
            }
            if (content.empty()) {
                continue;
            }
            memory.messages.push_back(ChatMessage{role == "user", content});
        }
    }
    out = std::move(memory);
    return true;
}

std::string TruncateUtf8ByCodepoints(std::string_view text, int maxCodepoints) {
    if (maxCodepoints <= 0) {
        return {};
    }
    std::size_t index = 0;
    int codepoints = 0;
    while (index < text.size()) {
        const auto lead = static_cast<unsigned char>(text[index]);
        const std::size_t length = Utf8SequenceLength(lead);
        const std::size_t step = (length == 0 || index + length > text.size()) ? 1 : length;
        if (codepoints >= maxCodepoints) {
            std::string out(text.substr(0, index));
            out += "\xE2\x80\xA6";  // U+2026 …
            return out;
        }
        ++codepoints;
        index += step;
    }
    return std::string(text);
}

std::vector<ChatMessage> TruncateChatHistory(const std::vector<ChatMessage>& messages,
                                             int maxRows,
                                             int maxCodepoints) {
    std::vector<ChatMessage> rows;
    if (maxRows <= 0) {
        return rows;
    }
    for (const ChatMessage& message : messages) {
        const std::string text = TrimAscii(message.text);
        if (text.empty()) {
            continue;
        }
        rows.push_back(ChatMessage{message.fromUser, TruncateUtf8ByCodepoints(text, maxCodepoints)});
    }
    if (static_cast<int>(rows.size()) > maxRows) {
        rows.erase(rows.begin(), rows.end() - maxRows);
    }
    return rows;
}

std::wstring ChatRowPrefix(bool fromUser) {
    return fromUser ? L"你：" : L"TA：";
}

// ---------------------------------------------------------------------------
// 托盘
// ---------------------------------------------------------------------------

namespace {

void AppendAnimationName(std::vector<std::string>& names, std::vector<bool>& seen, const Json& value);

void AppendFromArray(const Json& array, std::vector<std::string>& names, std::vector<bool>& seen) {
    if (!array.is_array()) {
        return;
    }
    for (const Json& item : array) {
        AppendAnimationName(names, seen, item);
    }
}

void AppendAnimationName(std::vector<std::string>& names, std::vector<bool>& seen, const Json& value) {
    if (value.is_string()) {
        const std::string name = value.get<std::string>();
        if (name.empty()) {
            return;
        }
        if (std::find(names.begin(), names.end(), name) != names.end()) {
            return;
        }
        names.push_back(name);
        seen.push_back(true);
    } else if (value.is_array()) {
        AppendFromArray(value, names, seen);
    }
}

}  // namespace

std::vector<std::string> CollectAnimationNamesFromJson(std::string_view animationsJson) {
    std::vector<std::string> names;
    std::vector<bool> seen;
    const Json root = Json::parse(animationsJson.begin(), animationsJson.end(), nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        return names;
    }
    static const char* const kPools[] = {"idle", "turn", "drag", "clicks"};
    for (const char* pool : kPools) {
        if (const Json* value = Find(root, pool); value != nullptr) {
            AppendFromArray(*value, names, seen);
        }
    }
    if (const Json* moves = Find(root, "moves"); moves != nullptr && moves->is_object()) {
        if (const Json* actions = Find(*moves, "actions"); actions != nullptr && actions->is_array()) {
            for (const Json& action : *actions) {
                if (action.is_object()) {
                    AppendAnimationName(names, seen, Json(StringOr(action, "name", {})));
                }
            }
        }
    }
    if (const Json* categories = Find(root, "categories"); categories != nullptr && categories->is_array()) {
        for (const Json& category : *categories) {
            if (!category.is_object()) {
                continue;
            }
            if (const Json* actions = Find(category, "actions"); actions != nullptr) {
                AppendFromArray(*actions, names, seen);
            }
        }
    }
    if (const Json* events = Find(root, "events"); events != nullptr && events->is_object()) {
        for (auto it = events->begin(); it != events->end(); ++it) {
            AppendAnimationName(names, seen, it.value());
        }
    }
    return names;
}

bool ParseTrayStateJson(std::string_view json, TrayState& out, std::string* error) {
    const Json root = Json::parse(json.begin(), json.end(), nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        if (error != nullptr) {
            *error = "托盘数据不是合法 JSON 对象";
        }
        return false;
    }
    TrayState state;
    state.activePet = StringOr(root, "activePet", state.activePet);
    if (const Json* pets = Find(root, "pets"); pets != nullptr && pets->is_array()) {
        for (const Json& pet : *pets) {
            if (!pet.is_object()) {
                continue;
            }
            const std::string id = StringOr(pet, "id", {});
            if (id.empty()) {
                continue;
            }
            std::string name = StringOr(pet, "name", {});
            if (name.empty()) {
                name = id;
            }
            state.pets.emplace_back(id, name);
        }
    }
    if (const Json* animations = Find(root, "animations"); animations != nullptr) {
        state.animations = CollectAnimationNamesFromJson(animations->dump());
    }
    out = std::move(state);
    return true;
}

std::vector<TrayMenuItem> BuildTrayMenu(const TrayState& state) {
    std::vector<TrayMenuItem> menu;
    TrayMenuItem settings;
    settings.label = L"设置…";
    settings.command = TrayCommand::kSettings;
    menu.push_back(std::move(settings));

    TrayMenuItem chat;
    chat.label = L"对话…";
    chat.command = TrayCommand::kChat;
    menu.push_back(std::move(chat));

    if (!state.animations.empty()) {
        TrayMenuItem actions;
        actions.label = L"动作";
        actions.command = TrayCommand::kNone;
        int index = 0;
        for (const std::string& name : state.animations) {
            TrayMenuItem leaf;
            leaf.label = WidenOrEmpty(name);
            leaf.command = static_cast<TrayCommand>(static_cast<int>(TrayCommand::kAnimationBase) + index);
            leaf.animationName = name;
            actions.children.push_back(std::move(leaf));
            ++index;
        }
        menu.push_back(std::move(actions));
    }

    TrayMenuItem reload;
    reload.label = L"重载配置";
    reload.command = TrayCommand::kReload;
    menu.push_back(std::move(reload));

    TrayMenuItem quit;
    quit.label = L"退出";
    quit.command = TrayCommand::kQuit;
    menu.push_back(std::move(quit));
    return menu;
}

// ---------------------------------------------------------------------------
// 小工具
// ---------------------------------------------------------------------------

std::wstring WidenOrEmpty(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int length = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                                             static_cast<int>(utf8.size()), nullptr, 0);
    if (length <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    const int written = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                                              static_cast<int>(utf8.size()), wide.data(), length);
    if (written <= 0) {
        return {};
    }
    return wide;
}

std::string NarrowOrEmpty(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    const int length = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                             nullptr, 0, nullptr, nullptr);
    if (length <= 0) {
        return {};
    }
    std::string utf8(static_cast<std::size_t>(length), '\0');
    const int written = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                              utf8.data(), length, nullptr, nullptr);
    if (written <= 0) {
        return {};
    }
    return utf8;
}

std::wstring FormatNumber(double value) {
    return FormatDouble(value);
}

bool ParseNumber(std::wstring_view text, double& out) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && (text[begin] == L' ' || text[begin] == L'\t')) {
        ++begin;
    }
    while (end > begin && (text[end - 1] == L' ' || text[end - 1] == L'\t')) {
        --end;
    }
    if (begin == end) {
        return false;
    }
    const std::wstring trimmed(text.substr(begin, end - begin));
    wchar_t* stop = nullptr;
    const double value = std::wcstod(trimmed.c_str(), &stop);
    if (stop == trimmed.c_str() || stop == nullptr || *stop != L'\0') {
        return false;
    }
    if (!std::isfinite(value)) {
        return false;
    }
    out = value;
    return true;
}

bool ParseInteger(std::wstring_view text, int& out) {
    double value = 0.0;
    if (!ParseNumber(text, value)) {
        return false;
    }
    if (value != std::floor(value) || value < -2147483648.0 || value > 2147483647.0) {
        return false;
    }
    out = static_cast<int>(value);
    return true;
}

}  // namespace dsh::ui
