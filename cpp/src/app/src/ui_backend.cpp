#include "dsh/app/ui_backend.h"

#include <algorithm>
#include <string>

#include "dsh/common/log.h"
#include "dsh/system/autostart.h"

#include "host_app.hpp"
#include "json_types.hpp"

namespace dsh::app {
namespace {

using dsh::host::Json;

}  // namespace

// ---------------------------------------------------------------- 设置

std::string HostSettingsBackend::GetConfigJson() {
    return dsh::host::GetConfigJson();
}

bool HostSettingsBackend::SaveConfigJson(std::string_view json, bool force, std::string* error) {
    std::string host_error;
    if (dsh::host::SaveConfigJson(json, force, &host_error))
        return true;
    if (error != nullptr) {
        // host 的 409 响应体：{"error":"user config is unparsable","needConfirm":true,"userFile":"..."}
        // ui 的约定是 "NEED_CONFIRM: <绝对路径>"，在这里翻译，别让两个模块互相猜。
        std::string user_file;
        bool need_confirm = false;
        try {
            const Json body = Json::parse(host_error);
            need_confirm = body.value("needConfirm", false);
            user_file = body.value("userFile", std::string());
        } catch (const std::exception&) {
            // 不是 JSON：原样回给 ui。
        }
        if (need_confirm && !user_file.empty()) {
            *error = "NEED_CONFIRM: " + user_file;
        } else {
            *error = host_error;
        }
    }
    return false;
}

std::string HostSettingsBackend::GetMetaJson() {
    return dsh::host::GetConfigMetaJson();
}

std::string HostSettingsBackend::GetModelsJson() {
    return dsh::host::GetModelsJson();
}

bool HostSettingsBackend::SetAutostart(bool enabled, std::string* error) {
    dsh::system::AutoStart autostart;
    return autostart.SetEnabled(enabled, error);
}

bool HostSettingsBackend::TestProvider(std::string* message) {
    // 诚实口径：宿主没有“试生成一句”的进程内访问器，这里只报告服务商清空与否，
    // 不伪造一次成功生成。真正的生成验证由聊天窗/碎碎念完成。
    const std::string models = dsh::host::GetModelsJson();
    try {
        const Json body = Json::parse(models);
        const auto providers = body.find("providers");
        if (providers != body.end() && providers->is_array() && !providers->empty()) {
            if (message != nullptr) {
                *message =
                    "已找到 " + std::to_string(providers->size()) + " 个服务商；真实生成验证请用「对话」。";
            }
            return true;
        }
    } catch (const std::exception&) {
    }
    if (message != nullptr) {
        *message = "还没有可用的服务商：先在「本地服务」里配置端点与密钥。";
    }
    return false;
}

bool HostSettingsBackend::ResetToDefaults(std::string* error) {
    return dsh::host::SyncConfigFromDefault(error);
}

// ---------------------------------------------------------------- 聊天

std::string HostChatBackend::GetMemoryJson(std::string_view petId) {
    return dsh::host::GetMemoryJson(std::string(petId));
}

bool HostChatBackend::SendChat(std::string_view petId, std::string_view text, std::string* error) {
    return dsh::host::ChatWithPet(std::string(petId), text, error);
}

void HostChatBackend::SetReplySink(std::function<void(std::string_view, std::string_view)> sink) {
    sink_ = std::move(sink);
}

void HostChatBackend::PollReplies() {
    if (!sink_)
        return;
    const std::string state_json = dsh::host::GetStateJson();
    if (state_json.empty())
        return;
    Json state;
    try {
        state = Json::parse(state_json);
    } catch (const std::exception&) {
        return;
    }
    const auto pets = state.find("pets");
    if (pets == state.end() || !pets->is_object())
        return;
    for (auto pet = pets->begin(); pet != pets->end(); ++pet) {
        const auto say = pet.value().find("say");
        if (say == pet.value().end())
            continue;
        const long long counter = say->value("counter", 0LL);
        if (last_say_counter_[pet.key()] == counter)
            continue;
        last_say_counter_[pet.key()] = counter;
        const auto data = say->find("data");
        if (data == say->end() || !data->is_object())
            continue;
        if (!data->value("reply", false))
            continue;
        const std::string text = data->value("text", std::string());
        if (!text.empty())
            sink_(pet.key(), text);
    }
}

// ---------------------------------------------------------------- 托盘

std::string HostTrayBackend::GetTrayStateJson() {
    Json out = Json::object();
    out["activePet"] = "main";
    out["pets"] = Json::array();
    out["animations"] = Json::object();
    const std::string config_json = dsh::host::GetConfigJson();
    if (config_json.empty())
        return out.dump();
    try {
        const Json config = Json::parse(config_json);
        if (!config.is_object())
            return out.dump();
        Json entry = Json::object();
        if (const auto main = config.find("main"); main != config.end()) {
            entry = *main;
        } else {
            for (auto it = config.begin(); it != config.end(); ++it) {
                if (it.value().is_object() && it.value().contains("pets")) {
                    entry = it.value();
                    break;
                }
            }
        }
        Json pets = Json::array();
        if (const auto list = entry.find("pets"); list != entry.end() && list->is_array()) {
            for (const Json& pet : *list) {
                if (!pet.is_object())
                    continue;
                Json item = Json::object();
                item["id"] = pet.value("id", std::string());
                item["name"] = pet.value("name", item["id"].get<std::string>());
                if (item["id"].get<std::string>().empty())
                    continue;
                pets.push_back(std::move(item));
            }
        }
        if (!pets.empty()) {
            out["pets"] = pets;
            out["activePet"] = pets.front().value("id", std::string("main"));
        }
        if (const auto animations = entry.find("animations"); animations != entry.end()) {
            out["animations"] = *animations;
        }
    } catch (const std::exception& exception) {
        DSH_LOG_WARN("tray state build failed: {}", exception.what());
    }
    return out.dump();
}

}  // namespace dsh::app