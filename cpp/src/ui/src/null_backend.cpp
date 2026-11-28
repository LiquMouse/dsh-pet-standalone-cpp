#include "dsh/ui/null_backend.h"

#include <nlohmann/json.hpp>

#include "dsh/common/version.h"

namespace dsh::ui {
namespace {

using Json = nlohmann::ordered_json;

const char* const kDemoConfig = R"JSON({
  "pets": [
    {
      "id": "main",
      "name": "像素鲸娘",
      "size": 462,
      "balanceEnabled": true,
      "whisperEnabled": true,
      "workStatusEnabled": true,
      "fixedEnabled": false,
      "display": "both",
      "position": { "corner": "top-right", "marginX": 24, "marginY": 100 }
    },
    {
      "id": "pet-2",
      "name": "测试鲸",
      "size": 360,
      "balanceEnabled": true,
      "whisperEnabled": false,
      "workStatusEnabled": true,
      "fixedEnabled": true,
      "display": "desktop",
      "position": { "corner": "bottom-left", "marginX": 40, "marginY": 60 }
    }
  ],
  "whisperImageEnabled": true,
  "chatImageEnabled": true,
  "confineToScreen": false,
  "sleepAfterSec": 30,
  "chatMemoryRounds": 5,
  "chatImageLimit": 10,
  "physics": {
    "gravity": 1400,
    "restitution": 0.78,
    "groundFriction": 2.5,
    "ceilingBounce": true,
    "throwPower": 1,
    "petCollision": false
  },
  "font": { "family": "candy", "size": 21, "followPet": true },
  "whisperModel": { "provider": "", "model": "" },
  "chatModel": { "provider": "", "model": "" },
  "autostart": false,
  "version": "2.0.0-demo",
  "entryName": "main"
})JSON";

const char* const kDemoMeta = R"JSON({
  "user": "D:\\demo\\dsh-pet-ng\\main-config.jsonc",
  "default": "D:\\demo\\app\\assets\\config.jsonc",
  "animations": "D:\\demo\\dsh-pet-ng\\main-animation",
  "memes": "D:\\demo\\dsh-pet-ng\\main-animation\\memes"
})JSON";

const char* const kDemoModels = R"JSON({
  "providers": [
    {
      "id": "deepseek",
      "name": "DeepSeek",
      "models": [
        { "id": "deepseek-chat", "name": "deepseek-chat" },
        { "id": "deepseek-reasoner", "name": "deepseek-reasoner" }
      ]
    },
    {
      "id": "qwen",
      "name": "通义千问（本地服务）",
      "models": [{ "id": "qwen-plus", "name": "qwen-plus" }]
    }
  ]
})JSON";

const char* const kDemoTray = R"JSON({
  "activePet": "main",
  "pets": [
    { "id": "main", "name": "像素鲸娘" },
    { "id": "pet-2", "name": "测试鲸" }
  ],
  "animations": {
    "idle": ["鲸娘-待机眨眼"],
    "turn": ["鲸娘-东张西望"],
    "drag": ["鲸娘-被拎起来"],
    "clicks": ["鲸娘-被挠痒痒", "鲸娘-戳右边"],
    "moves": { "actions": [{ "name": "鲸娘-游来游去" }] },
    "categories": [
      { "id": "陪伴", "actions": ["鲸娘-待机眨眼", "鲸娘-戴耳机听歌"] },
      { "id": "玩耍", "actions": ["鲸娘-游来游去", "鲸娘-开心喷水"] }
    ],
    "events": {
      "balance": ["鲸娘-看着微笑冒爱心", "鲸娘-开心喷水"],
      "whisper": ["鲸娘-待机眨眼"],
      "workStatus": ["鲸娘-思考中", "鲸娘-敲代码", ["鲸娘-抱书搬运", "鲸娘-看着举大拇指"]]
    }
  }
})JSON";

const char* const kDemoMemory = R"JSON({
  "ok": true,
  "rounds": 5,
  "messages": [
    { "role": "user", "content": "今天在把设置页换成原生控件。" },
    { "role": "assistant", "content": "听起来很忙，记得中途看看窗外。" },
    { "role": "user", "content": "顺便验一下中文输入法。" },
    { "role": "assistant", "content": "原生 RichEdit 走系统输入法，候选窗应该跟着光标走。" }
  ]
})JSON";

}  // namespace

SettingsDocument NullDemoSettingsDocument() {
    SettingsDocument document;
    std::string error;
    if (!ParseSettingsJson(kDemoConfig, document, &error)) {
        return SettingsDocument{};
    }
    return document;
}

std::string NullDemoConfigJson() {
    return kDemoConfig;
}

std::string NullDemoMetaJson() {
    Json meta = Json::parse(kDemoMeta, nullptr, false);
    if (meta.is_discarded()) {
        return "{}";
    }
    meta["user"] = "D:\\demo\\dsh-pet-ng\\main-config.jsonc";
    return meta.dump(2);
}

std::string NullDemoModelsJson() {
    return kDemoModels;
}

std::string NullDemoTrayStateJson() {
    return kDemoTray;
}

std::string NullDemoMemoryJson() {
    return kDemoMemory;
}

NullSettingsBackend::NullSettingsBackend() : document_(NullDemoSettingsDocument()) {
    document_.version = std::string(dsh::common::kVersionString) + "-demo";
}

std::string NullSettingsBackend::GetConfigJson() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string json = SerializeSaveRequestJson(document_);
    Json root = Json::parse(json, nullptr, false);
    if (root.is_discarded()) {
        return json;
    }
    root["autostart"] = document_.autostart;
    root["version"] = document_.version;
    root["entryName"] = document_.entryName;
    return root.dump(2);
}

bool NullSettingsBackend::SaveConfigJson(std::string_view json, bool /*force*/, std::string* error) {
    SettingsDocument parsed;
    std::string parseError;
    if (!ParseSettingsJson(json, parsed, &parseError)) {
        if (error != nullptr) {
            *error = "保存失败：" + parseError;
        }
        return false;
    }
    const std::vector<ValidationIssue> issues = ValidateSettings(parsed);
    if (!issues.empty()) {
        if (error != nullptr) {
            *error = "保存失败：" + issues.front().message;
        }
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const bool autostart = document_.autostart;
    const std::string version = document_.version;
    const std::string entryName = document_.entryName;
    document_ = std::move(parsed);
    document_.autostart = autostart;
    document_.version = version;
    document_.entryName = entryName;
    lastSaveRequest_ = std::string(json);
    return true;
}

std::string NullSettingsBackend::GetMetaJson() {
    return NullDemoMetaJson();
}

std::string NullSettingsBackend::GetModelsJson() {
    return NullDemoModelsJson();
}

bool NullSettingsBackend::SetAutostart(bool enabled, std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    document_.autostart = enabled;
    return true;
}

bool NullSettingsBackend::TestProvider(std::string* message) {
    if (message != nullptr) {
        *message = "演示后端：未联网，跳过真实生成";
    }
    return true;
}

std::string NullSettingsBackend::GetAiSettingsJson() {
    std::lock_guard<std::mutex> lock(mutex_);
    Json root = Json::object();
    root["provider"] = aiProvider_;
    root["model"] = aiModel_;
    root["baseUrl"] = aiBaseUrl_;
    root["hasKey"] = aiHasKey_;
    return root.dump(2);
}

bool NullSettingsBackend::SaveAiSettingsJson(std::string_view json, std::string* error) {
    const Json root = Json::parse(json.begin(), json.end(), nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        if (error != nullptr) {
            *error = "AI 设置不是合法 JSON 对象";
        }
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (root.contains("provider") && root["provider"].is_string()) {
        aiProvider_ = root["provider"].get<std::string>();
    }
    if (root.contains("model") && root["model"].is_string()) {
        aiModel_ = root["model"].get<std::string>();
    }
    if (root.contains("baseUrl") && root["baseUrl"].is_string()) {
        aiBaseUrl_ = root["baseUrl"].get<std::string>();
    }
    if (root.contains("apiKey") && root["apiKey"].is_string() && !root["apiKey"].get<std::string>().empty()) {
        // 演示后端只记“有没有配”，绝不保存明文。
        aiHasKey_ = true;
    }
    return true;
}

bool NullSettingsBackend::ResetToDefaults(std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    document_ = NullDemoSettingsDocument();
    return true;
}

std::string NullSettingsBackend::LastSaveRequestJson() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return lastSaveRequest_;
}

NullChatBackend::NullChatBackend() = default;

std::string NullChatBackend::GetMemoryJson(std::string_view /*petId*/) {
    return NullDemoMemoryJson();
}

bool NullChatBackend::SendChat(std::string_view petId, std::string_view text, std::string* error) {
    if (text.empty()) {
        if (error != nullptr) {
            *error = "bad-request：消息不能为空";
        }
        return false;
    }
    if (text.size() > 2000) {
        if (error != nullptr) {
            *error = "bad-request：消息超过 2000 字";
        }
        return false;
    }
    std::function<void(std::string_view, std::string_view)> sink;
    int count = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        sink = sink_;
        count = ++sentCount_;
    }
    if (sink) {
        const std::string reply = "演示回复 #" + std::to_string(count) + "：我收到啦，这条来自 NullBackend。";
        sink(petId, reply);
    }
    return true;
}

void NullChatBackend::SetReplySink(std::function<void(std::string_view, std::string_view)> sink) {
    std::lock_guard<std::mutex> lock(mutex_);
    sink_ = std::move(sink);
}

std::string NullTrayBackend::GetTrayStateJson() {
    return NullDemoTrayStateJson();
}

}  // namespace dsh::ui
