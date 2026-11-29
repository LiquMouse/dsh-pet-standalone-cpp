// 宠物业务的 HTTP 契约层：/dsh-pet-ng-7340/ 前缀下的全部端点。
//
// 这一层只做「协议 ↔ 业务」的翻译：解析路径与查询、校验入参、把业务结果包成 RouteResult。
// 真正的业务在 host 模块的 store 与 service 里（config/state/work_status/memory/assets/pet_services）。
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <string>

#include "app_settings.hpp"
#include "assets.hpp"
#include "config_store.hpp"
#include "json_types.hpp"
#include "log.hpp"
#include "memory_store.hpp"
#include "pet_services.hpp"
#include "state_store.hpp"
#include "work_status.hpp"
#include "work_status_publisher.hpp"

namespace dsh::host {

struct RouteResult {
    enum class Kind { kJson, kText, kFile };
    Kind kind = Kind::kJson;
    int status = 200;
    Json obj;
    std::string text;
    std::filesystem::path file;
    std::string contentType;
    std::map<std::string, std::string> headers;

    static RouteResult JsonResult(int status, Json obj, std::map<std::string, std::string> headers = {});
    static RouteResult TextResult(int status, std::string body);
    static RouteResult FileResult(std::filesystem::path file, std::string contentType);
};

struct PetRouterDeps {
    std::string routePrefix = "/dsh-pet-ng-7340";
    std::filesystem::path packageRoot;
    ConfigStore* config = nullptr;
    std::filesystem::path userRoot;
    std::filesystem::path userConfigPath;
    std::filesystem::path petConfigDir;
    AssetPaths assets;
    StateStore* state = nullptr;
    WorkStatusStore* workStatus = nullptr;
    WorkStatusPublisher* publisher = nullptr;
    MemoryStore* memory = nullptr;
    PetServices* services = nullptr;
    AppSettings* settings = nullptr;
    std::function<void(bool manual)> refreshBalance;
    std::function<std::string()> resolveActivePetId;
    std::function<void()> syncDesktop;
    LogFn log = DefaultLogFn();
};

class PetRouter {
public:
    explicit PetRouter(PetRouterDeps deps);

    // rawUrl 含查询串（/dsh-pet-ng-7340/... ?query）；body 只在 PUT/POST 时提供
    RouteResult Handle(const std::string& rawUrl, const std::string& method, const std::string& body);

private:
    RouteResult HandleConfig(const std::string& rest, const std::string& method, const std::string& body,
                             const std::map<std::string, std::string>& query);
    RouteResult HandlePetDisplay(const std::string& method, const std::string& body);
    RouteResult HandleChat(const std::string& method, const std::string& body,
                           const std::map<std::string, std::string>& query);
    RouteResult HandleWorkStatus(const std::string& method, const std::string& body);
    RouteResult HandleAssets(const std::string& rest);
    // 本地对话的合成 turn 事件（旧版 emitTurn → session/event 消费者的同一语义）：
    // turn/start 建条目并切 thinking（清上一轮任务文案），turn/end 落终态并写通知帧。
    void EmitTurnStart();
    void EmitTurnEnd(bool ok, const std::string& message);

    PetRouterDeps deps_;
};

}  // namespace dsh::host
