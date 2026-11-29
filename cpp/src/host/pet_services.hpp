// 两个「生成」入口：碎碎念与对话（人设 → 配图池 → 模型选择 → 写 pets.<id>.say）。
#pragma once

#include <string>

#include "app_settings.hpp"
#include "assets.hpp"
#include "config_store.hpp"
#include "log.hpp"
#include "memory_store.hpp"
#include "state_store.hpp"

namespace dsh::host {

struct ChatOutcome {
    bool ok = false;
    std::string reason;  // provider-missing / generate-error
    std::string message;
};

// 提示词拼装（host 侧纯逻辑）：system 必须跨请求逐字相同（prompt cache 前缀）
std::string PetSystemPrompt(const std::string& petId, const Json& mergedConfig);
std::string WithTimeContext(const std::string& text);

class PetServices {
public:
    PetServices(ConfigStore* config, StateStore* state, MemoryStore* memory, const AssetPaths* assets,
                AppSettings* settings, LogFn log = DefaultLogFn());

    // 生成/返回某宠物的一句碎碎念（周期触发与手动触发共用）；生成失败不写 S
    bool PublishWhisper(const std::string& petId);

    // 与某只宠物对话：截记忆 → 生成 → 写记忆 → 写 S
    ChatOutcome ChatWithPet(const std::string& petId, const std::string& text);

private:
    ConfigStore* config_;
    StateStore* state_;
    MemoryStore* memory_;
    const AssetPaths* assets_;
    AppSettings* settings_;
    LogFn log_;
};

}  // namespace dsh::host
