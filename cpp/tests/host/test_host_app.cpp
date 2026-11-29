#include <atomic>
#include <chrono>
#include <cstdlib>
#include <httplib.h>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "host_app.hpp"
#include "jsonc.hpp"
#include "paths.hpp"
#include "test_util.hpp"

using dsh::host::ChatWithPet;
using dsh::host::GetConfigJson;
using dsh::host::GetConfigMetaJson;
using dsh::host::GetMemoryJson;
using dsh::host::GetModelsJson;
using dsh::host::GetStateJson;
using dsh::host::HostHandle;
using dsh::host::HostStartOptions;
using dsh::host::Json;
using dsh::host::PlayAnimation;
using dsh::host::ReloadDesktop;
using dsh::host::SaveConfigJson;
using dsh::host::SetPetDisplay;
using dsh::host::StartHost;
using dsh::host::StopHost;
using dsh::host::SyncConfigFromDefault;
using dsh::host::test::MakeLayout;
using dsh::host::test::ReadTextFileOrThrow;
using dsh::host::test::TempDir;
using dsh::host::test::WriteTextFileOrThrow;

namespace {

int StartForTest(const HostStartOptions& options) {
    const auto started = StartHost(options);
    if (!std::holds_alternative<HostHandle>(started)) {
        FAIL("StartHost failed: " << std::get<std::string>(started));
    }
    const int port = std::get<HostHandle>(started).port;
    REQUIRE(port > 0);
    return port;
}

// 生产装配的冒烟测试：走 StartHost（app 用的同一个入口），不起 GUI
TEST_CASE("host_app_start_health_state_balance", "[host_app]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    _putenv_s("DSH_PET_PACKAGE_ROOT", dsh::host::PathToUtf8(layout.packageRoot).c_str());

    HostStartOptions options;
    options.preferredPort = 0;  // 交给系统分配，避免与真实应用/其它用例抢 7340
    options.dataRoot = layout.dataRoot;
    options.version = "2.0.0-hosttest";
    const int port = StartForTest(options);

    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(2, 0);
    client.set_read_timeout(3, 0);

    const auto health = client.Get("/health");
    REQUIRE(health);
    REQUIRE(health->status == 200);
    const Json healthBody = Json::parse(health->body);
    REQUIRE(healthBody.at("name").get<std::string>() == "dsh-petNG");
    REQUIRE(healthBody.at("version").get<std::string>() == "2.0.0-hosttest");
    // 必须是**实际**监听端口（联调时曾返回 0：捕获了已失效的局部指针）
    REQUIRE(healthBody.at("port").get<int>() == port);
    REQUIRE(healthBody.at("uptimeSec").is_number());
    REQUIRE(healthBody.at("uptimeSec").get<std::int64_t>() >= 0);

    const auto state = client.Get("/dsh-pet-ng-7340/state");
    REQUIRE(state);
    REQUIRE(state->status == 200);
    REQUIRE(state->get_header_value("cache-control") == "no-cache, no-store");
    const Json stateBody = Json::parse(state->body);
    REQUIRE(stateBody.contains("configVersion"));
    // 启动即刷新一次余额：不能留 data:null（契约 state-fresh 的形状）
    const Json& balance = stateBody.at("sections").at("balance").at("data");
    REQUIRE(balance.at("ok").get<bool>() == false);
    REQUIRE(balance.at("provider").get<std::string>() == "deepseek-official");
    REQUIRE(balance.at("reason").get<std::string>() == "credential-missing");
    REQUIRE(balance.at("message").get<std::string>() == "缺少凭证 DEEPSEEK_API_KEY");

    const auto config = client.Get("/dsh-pet-ng-7340/config");
    REQUIRE(config);
    REQUIRE(config->status == 200);
    REQUIRE(Json::parse(config->body).contains("main"));

    const auto workStatus =
        client.Post("/dsh-pet-ng-7340/work-status",
                    R"({"sessionId":"session-hosttest","state":"working","ttlSec":0})", "application/json");
    REQUIRE(workStatus);
    REQUIRE(workStatus->status == 200);
    REQUIRE(Json::parse(workStatus->body).at("ok").get<bool>());

    // 优雅停机：StopHost 可重复调用
    StopHost();
    StopHost();
}

// 进程内访问器与 request_exit：与 HTTP 行为逐字一致（直接复用路由处理函数）
TEST_CASE("host_app_inprocess_accessors_and_request_exit", "[host_app]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    _putenv_s("DSH_PET_PACKAGE_ROOT", dsh::host::PathToUtf8(layout.packageRoot).c_str());

    std::mutex logMutex;
    std::vector<std::pair<int, std::string>> logged;
    std::atomic<int> exitCalls{0};

    HostStartOptions options;
    options.preferredPort = 0;
    options.dataRoot = layout.dataRoot;
    options.version = "2.0.0-hosttest";
    options.log = [&](int level, std::string_view message) {
        std::lock_guard<std::mutex> lock(logMutex);
        logged.emplace_back(level, std::string(message));
    };
    options.request_exit = [&] { exitCalls.fetch_add(1); };
    const int port = StartForTest(options);

    // 日志回调：至少一条 info（监听地址），级别取值落在 LogLevel 的整数域内
    {
        std::lock_guard<std::mutex> lock(logMutex);
        REQUIRE_FALSE(logged.empty());
        bool sawListen = false;
        for (const auto& [level, message] : logged) {
            REQUIRE(level >= 0);
            REQUIRE(level <= 3);
            if (level == 1 && message.find("本地服务已监听") != std::string::npos)
                sawListen = true;
        }
        REQUIRE(sawListen);
    }

    // GetStateJson：与 HTTP /state 同一形状，且启动即写余额
    {
        const std::string json = GetStateJson();
        REQUIRE_FALSE(json.empty());
        const Json state = Json::parse(json);
        REQUIRE(state.at("sections").contains("balance"));
        REQUIRE(state.at("sections").at("balance").at("data").at("reason").get<std::string>() ==
                "credential-missing");
    }

    // 配置类访问器
    {
        const Json config = Json::parse(GetConfigJson());
        REQUIRE(config.contains("main"));
        REQUIRE(config.at("main").contains("pets"));

        const Json meta = Json::parse(GetConfigMetaJson());
        REQUIRE(meta.contains("user"));
        REQUIRE(meta.contains("default"));
        REQUIRE(meta.contains("animations"));
        REQUIRE(meta.contains("memes"));

        const Json models = Json::parse(GetModelsJson());
        REQUIRE(models.at("providers").is_array());
        REQUIRE_FALSE(models.at("providers").empty());
    }

    // 记忆为空；无凭证对话显式失败且不写记忆
    {
        const Json memory = Json::parse(GetMemoryJson("main"));
        REQUIRE(memory.at("ok").get<bool>());
        REQUIRE(memory.at("messages").empty());
        REQUIRE(memory.at("rounds").get<int>() == 5);

        std::string error;
        REQUIRE_FALSE(ChatWithPet("main", "你好", &error));
        REQUIRE(error.find("generate-error") != std::string::npos);
        REQUIRE(Json::parse(GetMemoryJson("main")).at("messages").empty());
    }

    // 保存用户配置：成功返回成品聚合；失败返回 HTTP 错误体原文
    {
        const std::string body =
            R"({"pets":[{"id":"main","name":"蓝毛小女仆","size":500,"balanceEnabled":true,"display":"none","position":{"corner":"bottom-right","marginX":24,"marginY":24}}]})";
        std::string error;
        REQUIRE(SaveConfigJson(body, false, &error));
        REQUIRE(error.empty());
        REQUIRE(Json::parse(GetConfigJson()).at("main").at("pets").at(0).at("display").get<std::string>() ==
                "none");

        REQUIRE_FALSE(SaveConfigJson("{}", false, &error));
        REQUIRE(error.find("error") != std::string::npos);
        REQUIRE_FALSE(SaveConfigJson("{bad", false, &error));
        REQUIRE_FALSE(SaveConfigJson("{}", true, nullptr));
    }

    // 恢复默认：用户层写回包内 config.jsonc 原文
    {
        std::string error;
        REQUIRE(SyncConfigFromDefault(&error));
        REQUIRE(error.empty());
        std::string userText;
        REQUIRE(dsh::host::ReadTextFile(layout.configPaths.userFile, &userText));
        REQUIRE(userText == ReadTextFileOrThrow(layout.configPaths.defaultFile));
    }

    // /shutdown：先回 200，随后（异步）调用 request_exit
    {
        httplib::Client client("127.0.0.1", port);
        client.set_connection_timeout(2, 0);
        client.set_read_timeout(3, 0);
        const auto shutdown = client.Post("/shutdown", "", "application/json");
        REQUIRE(shutdown);
        REQUIRE(shutdown->status == 200);
        for (int attempt = 0; attempt < 80 && exitCalls.load() == 0; ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        REQUIRE(exitCalls.load() == 1);
    }

    StopHost();
    StopHost();
    // 未启动时访问器不崩，返回空串 / false
    REQUIRE(GetStateJson().empty());
    REQUIRE_FALSE(SaveConfigJson("{}", false, nullptr));
}

// 托盘「动作/重载」与设置窗「显示位置」直接调用的三个动作访问器
TEST_CASE("host_app_pet_action_accessors", "[host_app]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    _putenv_s("DSH_PET_PACKAGE_ROOT", dsh::host::PathToUtf8(layout.packageRoot).c_str());

    HostStartOptions options;
    options.preferredPort = 0;
    options.dataRoot = layout.dataRoot;
    options.version = "2.0.0-hosttest";
    const int port = StartForTest(options);
    (void)port;

    // 点播动画：从成品配置里取一个池内名字（配置是唯一来源，不写死夹具名）
    const Json config = Json::parse(GetConfigJson());
    const std::string animation = config.at("main").at("animations").at("idle").at(0).get<std::string>();
    REQUIRE_FALSE(animation.empty());
    std::string error;
    REQUIRE(PlayAnimation("main", animation, &error));
    REQUIRE(error.empty());
    REQUIRE(Json::parse(GetStateJson())
                .at("pets")
                .at("main")
                .at("anim")
                .at("data")
                .at("name")
                .get<std::string>() == animation);

    REQUIRE_FALSE(PlayAnimation("main", "不存在的动画", &error));
    REQUIRE(error.find("unknown-animation") != std::string::npos);
    REQUIRE_FALSE(PlayAnimation("nope", animation, &error));
    REQUIRE(error.find("unknown-pet") != std::string::npos);

    // 显示位置：合法值写回成品聚合，非法值 / 未知宠物各自 400/404 原文进 *error
    REQUIRE(SetPetDisplay("main", "none", &error));
    REQUIRE(error.empty());
    REQUIRE(Json::parse(GetConfigJson()).at("main").at("pets").at(0).at("display").get<std::string>() ==
            "none");
    REQUIRE(SetPetDisplay("main", "both", &error));
    REQUIRE_FALSE(SetPetDisplay("main", "bogus", &error));
    REQUIRE(error.find("invalid display: bogus") != std::string::npos);
    REQUIRE_FALSE(SetPetDisplay("nope", "none", &error));
    REQUIRE(error.find("pet not found: nope") != std::string::npos);

    // 重载：立刻受理（不等桌面重建）
    REQUIRE(ReloadDesktop(&error));
    REQUIRE(error.empty());

    StopHost();
    // 未启动时不崩，统一 false
    REQUIRE_FALSE(PlayAnimation("main", animation, nullptr));
    REQUIRE_FALSE(ReloadDesktop(nullptr));
    REQUIRE_FALSE(SetPetDisplay("main", "none", nullptr));
}

// 周期任务：余额按 eventsRefreshSec.balance 刷新；碎碎念按 eventsRefreshSec.whisper 尝试生成
TEST_CASE("host_app_periodic_timers", "[host_app]") {
    TempDir dir;
    const auto layout = MakeLayout(dir);
    _putenv_s("DSH_PET_PACKAGE_ROOT", dsh::host::PathToUtf8(layout.packageRoot).c_str());
    // 1 秒周期：几秒内就能观察到第二拍（默认 1800/300 在测试里等不起）
    WriteTextFileOrThrow(layout.configPaths.userFile, R"({"eventsRefreshSec":{"balance":1,"whisper":1}})");

    std::mutex logMutex;
    std::vector<std::string> messages;
    HostStartOptions options;
    options.preferredPort = 0;
    options.dataRoot = layout.dataRoot;
    options.version = "2.0.0-hosttest";
    options.log = [&](int, std::string_view message) {
        std::lock_guard<std::mutex> lock(logMutex);
        messages.emplace_back(std::string(message));
    };
    StartForTest(options);

    const Json initial = Json::parse(GetStateJson());
    const std::int64_t balanceCounter =
        initial.at("sections").at("balance").at("counter").get<std::int64_t>();
    REQUIRE(initial.at("sections").at("balance").at("data").at("reason").get<std::string>() ==
            "credential-missing");

    // 余额周期：启动已写一次，1s 后应再写（counter 严格递增）
    bool balanceAdvanced = false;
    for (int attempt = 0; attempt < 80 && !balanceAdvanced; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const Json state = Json::parse(GetStateJson());
        balanceAdvanced =
            state.at("sections").at("balance").at("counter").get<std::int64_t>() > balanceCounter;
    }
    REQUIRE(balanceAdvanced);

    // 碎碎念周期：无凭证 → 走生成失败路径（记日志），且绝不写 pets.<id>.say
    bool whisperAttempted = false;
    for (int attempt = 0; attempt < 80 && !whisperAttempted; ++attempt) {
        {
            std::lock_guard<std::mutex> lock(logMutex);
            for (const std::string& message : messages) {
                if (message.find("碎碎念生成失败") != std::string::npos) {
                    whisperAttempted = true;
                    break;
                }
            }
        }
        if (!whisperAttempted)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    REQUIRE(whisperAttempted);
    REQUIRE_FALSE(Json::parse(GetStateJson()).at("pets").contains("main"));

    StopHost();
}

}  // namespace
