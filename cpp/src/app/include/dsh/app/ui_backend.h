// SPDX-License-Identifier: MIT
// ui 模块与 host/system 之间的适配器（app 层，唯一允许同时看见两边的位置）。
//
// ui 只认 JSON 字符串；host 的进程内访问器直接复用 HTTP 路由处理函数，所以这里的适配
// **不需要**再解析/重写业务字段，只做：409 预检错误的措辞转换、托盘数据拼装、回复轮询。
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "dsh/ui/backend.h"

namespace dsh::app {

class HostSettingsBackend : public dsh::ui::SettingsBackend {
public:
    std::string GetConfigJson() override;
    bool SaveConfigJson(std::string_view json, bool force, std::string* error) override;
    std::string GetMetaJson() override;
    std::string GetModelsJson() override;
    bool SetAutostart(bool enabled, std::string* error) override;
    bool TestProvider(std::string* message) override;
    bool ResetToDefaults(std::string* error) override;
};

class HostChatBackend : public dsh::ui::ChatBackend {
public:
    std::string GetMemoryJson(std::string_view petId) override;
    bool SendChat(std::string_view petId, std::string_view text, std::string* error) override;
    void SetReplySink(std::function<void(std::string_view, std::string_view)> sink) override;

    /// 主线程每 250ms 调一次：/state 里 pets.<id>.say.reply==true 且 counter 变了 → 推给聊天窗。
    void PollReplies();

private:
    std::function<void(std::string_view, std::string_view)> sink_;
    std::map<std::string, long long> last_say_counter_;
};

class HostTrayBackend : public dsh::ui::TrayBackend {
public:
    std::string GetTrayStateJson() override;
};

}  // namespace dsh::app