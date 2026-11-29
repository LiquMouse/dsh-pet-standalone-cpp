// ui 模块与宿主（host）之间的唯一接口面。
//
// 硬约束：ui **不得** include host 的内部头文件（cpp/src/host/*.hpp）。两个模块之间
// 只通过这里声明的抽象类 + JSON 字符串通信：
//   - 真实适配器由 app 层写（把 host 的 config_store / pet_services / memory_store
//     接进来，或直接复用宿主 HTTP 的响应体）；
//   - 本模块自带 Null 实现（dsh/ui/null_backend.h），供单测与 --ui-demo 使用。
//
// JSON 口径（全部是 UTF-8 文本，字段名与 assets/config.jsonc、openapi.yaml 对齐）：
//
//   GetConfigJson() —— 设置视图。**同时接受两种形态**，适配器直接把宿主响应丢进来即可：
//     a) 扁平设置视图（推荐）：
//        {
//          "pets": [ PetEntry... ],                    // 与 SaveConfigRequest.pets 同形
//          "whisperImageEnabled": true, "chatImageEnabled": true,
//          "confineToScreen": false, "sleepAfterSec": 30,
//          "chatMemoryRounds": 5, "chatImageLimit": 10,
//          "physics": { gravity, restitution, groundFriction, ceilingBounce, throwPower, petCollision },
//          "font": { family, size, followPet },
//          "whisperModel": { "provider": "", "model": "" },
//          "chatModel": { "provider": "", "model": "" },
//          "autostart": false,                          // 以系统为准（自启状态）
//          "version": "2.0.0"
//        }
//     b) `GET /config` 的成品聚合形态：{ "main": { ...同上... }, "test1": {...} } —— 取 "main" 条目。
//        没有 "main" 时取第一个带 pets 的条目（并在设置窗里如实显示该条目名）。
//
//   SaveConfigJson(json, force, error) —— json 是 SaveConfigRequest 形状（PUT /config 请求体）：
//     { pets[], physics, font, whisperImageEnabled, chatImageEnabled, confineToScreen,
//       sleepAfterSec, chatMemoryRounds, chatImageLimit, whisperModel, chatModel }
//     宿主白名单重建 + 磁盘原值透传；成功返回 true。
//     **用户层配置不可解析（宿主的 409）时**：返回 false，并把 *error 设成
//     "NEED_CONFIRM: <用户配置文件绝对路径>"。设置窗据此弹确认框，用户确认后带 force=true 重试。
//
//   GetMetaJson()  —— GET /config/meta：{ user, default, animations, memes? }
//   GetModelsJson() —— GET /models：{ providers: [ { id, name, models: [ { id, name } ] } ] }
//   SetAutostart(bool, error) —— 立即写系统（注册表/登录项），不随「保存」走。
//   TestProvider(message)     —— 用当前已保存的「本地服务」设置试生成一句话。
//   GetAiSettingsJson() / SaveAiSettingsJson(json, error) —— 可选：
//     { "provider": "...", "model": "...", "baseUrl": "...", "hasKey": true }
//     保存时 apiKey 为空串 = 不修改已存密钥；明文由宿主落 DPAPI，ui 从不落盘。
//
//   ChatBackend::GetMemoryJson(petId) —— GET /chat?pet=：{ ok, messages:[{role,content}], rounds }
//   ChatBackend::SendChat(petId, text, error) —— POST /chat：只回是否受理；回复走 /state 的 say，
//     由宿主通过 SetReplySink 推给聊天窗（适配器也可以只在回复到达时调用 sink）。
//   TrayBackend::GetTrayStateJson() —— 托盘菜单数据：
//     { "activePet": "main", "pets": [ { "id": "main", "name": "像素鲸娘" } ],
//       "animations": { 该宠物所属条目的 animations 段（idle/turn/drag/clicks/moves/categories/events） } }
#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace dsh::ui {

// 设置窗的全部数据来源。
class SettingsBackend {
public:
    virtual ~SettingsBackend() = default;

    // 见文件头「GetConfigJson」。
    virtual std::string GetConfigJson() = 0;
    // 见文件头「SaveConfigJson」；force = 跳过“用户层不可解析”的预检。
    virtual bool SaveConfigJson(std::string_view json, bool force, std::string* error) = 0;
    // GET /config/meta
    virtual std::string GetMetaJson() = 0;
    // GET /models
    virtual std::string GetModelsJson() = 0;
    // 开机自启：立即生效；失败时 *error 带宿主给的原因。
    virtual bool SetAutostart(bool enabled, std::string* error) = 0;
    // 试生成一句话（验证端点/密钥/模型是否可用）。
    virtual bool TestProvider(std::string* message) = 0;

    // ---- 可选：「AI 模型与密钥」页签。默认实现 = 宿主未提供该能力。 ----
    virtual std::string GetAiSettingsJson() {
        return "{}";
    }
    virtual bool SaveAiSettingsJson(std::string_view /*json*/, std::string* error) {
        if (error != nullptr) {
            *error = "宿主未实现 AI 设置持久化";
        }
        return false;
    }
    // ---- 可选：「恢复默认」（宿主 POST /config）。默认实现 = 未提供。 ----
    virtual bool ResetToDefaults(std::string* error) {
        if (error != nullptr) {
            *error = "宿主未实现恢复默认";
        }
        return false;
    }
};

// 聊天窗的数据来源。
class ChatBackend {
public:
    virtual ~ChatBackend() = default;

    // 最近记忆窗口（GET /chat?pet=<petId>）。
    virtual std::string GetMemoryJson(std::string_view petId) = 0;
    // 发送一句（POST /chat?pet=<petId>）；返回 false 时 *error 直接展示给用户。
    virtual bool SendChat(std::string_view petId, std::string_view text, std::string* error) = 0;
    // 注册回复推送：宿主把 say 叶子里的新回复交给这里（可在任意线程调用）。
    // sink 为空 = 注销。
    virtual void SetReplySink(std::function<void(std::string_view petId, std::string_view text)> sink) = 0;
};

// 托盘菜单的数据来源（动作子菜单来自该宠物 animations 池）。
class TrayBackend {
public:
    virtual ~TrayBackend() = default;

    // 见文件头「GetTrayStateJson」。
    virtual std::string GetTrayStateJson() = 0;
};

}  // namespace dsh::ui
