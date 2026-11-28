// Null 后端：全静态假数据，给单测与 --ui-demo / dsh-ui-demo.exe 用。
//
// 约束（与 AGENTS.md 的夹具规则一致）：不联网、不落盘、不含真实 API Key、
// 不含真实 session id、不含 memory.json 原文、不含私人路径——这里的路径全是 D:\demo\。
#pragma once

#include <mutex>
#include <string>

#include "dsh/ui/backend.h"
#include "dsh/ui/model.h"

namespace dsh::ui {

// 演示配置（单测直接复用同一份 JSON，避免两处漂移）。
std::string NullDemoConfigJson();
std::string NullDemoMetaJson();
std::string NullDemoModelsJson();
std::string NullDemoTrayStateJson();
std::string NullDemoMemoryJson();
SettingsDocument NullDemoSettingsDocument();

class NullSettingsBackend final : public SettingsBackend {
 public:
    NullSettingsBackend();

    std::string GetConfigJson() override;
    bool SaveConfigJson(std::string_view json, bool force, std::string* error) override;
    std::string GetMetaJson() override;
    std::string GetModelsJson() override;
    bool SetAutostart(bool enabled, std::string* error) override;
    bool TestProvider(std::string* message) override;
    std::string GetAiSettingsJson() override;
    bool SaveAiSettingsJson(std::string_view json, std::string* error) override;
    bool ResetToDefaults(std::string* error) override;

    // 单测用：最近一次保存请求体（校验 ui 发出的字段集）。
    std::string LastSaveRequestJson() const;

 private:
    mutable std::mutex mutex_;
    SettingsDocument document_;
    std::string lastSaveRequest_;
    std::string aiProvider_ = "deepseek";
    std::string aiModel_ = "deepseek-chat";
    std::string aiBaseUrl_ = "https://api.deepseek.com/v1";
    bool aiHasKey_ = false;
};

class NullChatBackend final : public ChatBackend {
 public:
    NullChatBackend();

    std::string GetMemoryJson(std::string_view petId) override;
    bool SendChat(std::string_view petId, std::string_view text, std::string* error) override;
    void SetReplySink(std::function<void(std::string_view, std::string_view)> sink) override;

 private:
    std::mutex mutex_;
    std::function<void(std::string_view, std::string_view)> sink_;
    int sentCount_ = 0;
};

class NullTrayBackend final : public TrayBackend {
 public:
    std::string GetTrayStateJson() override;
};

}  // namespace dsh::ui
