#include <filesystem>
#include <map>
#include <memory>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "app_settings.hpp"
#include "config_store.hpp"
#include "jsonc.hpp"
#include "memory_store.hpp"
#include "pet_services.hpp"
#include "router.hpp"
#include "secret_store.hpp"
#include "state_store.hpp"
#include "test_util.hpp"
#include "work_status_publisher.hpp"

using dsh::host::AppSettings;
using dsh::host::ConfigStore;
using dsh::host::Json;
using dsh::host::LlmHttpResponse;
using dsh::host::MemoryStore;
using dsh::host::PetRouter;
using dsh::host::PetRouterDeps;
using dsh::host::PetServices;
using dsh::host::RouteResult;
using dsh::host::SecretStore;
using dsh::host::StateStore;
using dsh::host::WorkStatusPublisher;
using dsh::host::test::MakeLayout;
using dsh::host::test::TempDir;
using dsh::host::test::TestLayout;
using dsh::host::test::WriteTextFileOrThrow;

namespace {

// 测试里绝不出网：所有 HTTP 传输都注入这个假实现
LlmHttpResponse OfflineHttp(const std::string&, const std::map<std::string, std::string>&, const std::string&,
                            int) {
    LlmHttpResponse response;
    response.error = "network disabled in tests";
    return response;
}

class Rig {
public:
    Rig() : layout(MakeLayout(dir)) {
        config = std::make_unique<ConfigStore>(layout.configPaths);
        state = std::make_unique<StateStore>();
        publisher = std::make_unique<WorkStatusPublisher>(
            [this](const Json& data) { state->WriteSection(dsh::host::Section::kWorkStatus, data); });
        memory = std::make_unique<MemoryStore>(layout.petDataDir);
        secrets = std::make_unique<SecretStore>(layout.petDataDir);
        settings = std::make_unique<AppSettings>(layout.petDataDir, secrets.get(), dsh::host::DefaultLogFn(),
                                                 OfflineHttp);
        services = std::make_unique<PetServices>(config.get(), state.get(), memory.get(), &layout.assets,
                                                 settings.get());
        PetRouterDeps deps;
        deps.packageRoot = layout.packageRoot;
        deps.config = config.get();
        deps.userRoot = layout.petDataDir;
        deps.userConfigPath = layout.configPaths.userFile;
        deps.petConfigDir = layout.configPaths.petDir;
        deps.assets = layout.assets;
        deps.state = state.get();
        deps.workStatus = &publisher->store();
        deps.publisher = publisher.get();
        deps.memory = memory.get();
        deps.services = services.get();
        deps.settings = settings.get();
        deps.refreshBalance = [this](bool) {
            Json result = Json::object();
            result["ok"] = false;
            result["provider"] = "deepseek-official";
            result["reason"] = "credential-missing";
            state->WriteSection(dsh::host::Section::kBalance, std::move(result));
        };
        deps.resolveActivePetId = [this] { return std::string("main"); };
        deps.syncDesktop = [] {};
        router = std::make_unique<PetRouter>(std::move(deps));
    }

    RouteResult Call(const std::string& path, const std::string& method = "GET",
                     const std::string& body = "") {
        return router->Handle(path, method, body);
    }

    TempDir dir;
    TestLayout layout;
    std::unique_ptr<ConfigStore> config;
    std::unique_ptr<StateStore> state;
    std::unique_ptr<WorkStatusPublisher> publisher;
    std::unique_ptr<MemoryStore> memory;
    std::unique_ptr<SecretStore> secrets;
    std::unique_ptr<AppSettings> settings;
    std::unique_ptr<PetServices> services;
    std::unique_ptr<PetRouter> router;
};

std::string Prefix() {
    return "/dsh-pet-ng-7340";
}

}  // namespace

TEST_CASE("router_state_has_no_cache_and_config_version", "[router]") {
    Rig rig;
    const RouteResult result = rig.Call(Prefix() + "/state");
    REQUIRE(result.kind == RouteResult::Kind::kJson);
    REQUIRE(result.status == 200);
    REQUIRE(result.headers.at("cache-control") == "no-cache, no-store");
    REQUIRE(result.obj.contains("sections"));
    REQUIRE(result.obj.contains("pets"));
    REQUIRE(result.obj.contains("configVersion"));
    REQUIRE(result.obj.at("sections").at("balance").at("counter").get<std::int64_t>() == 0);
    REQUIRE(result.obj.at("configVersion").get<std::string>() == "0");
    // 方法与路径校验
    REQUIRE(rig.Call(Prefix() + "/state", "POST").status == 405);
    REQUIRE(rig.Call(Prefix() + "/state", "DELETE").obj.at("error").get<std::string>() ==
            "method not allowed");
}

TEST_CASE("router_work_status_write_readback", "[router]") {
    Rig rig;
    REQUIRE(rig.Call(Prefix() + "/work-status", "GET").status == 405);

    const RouteResult bad = rig.Call(Prefix() + "/work-status", "POST", "not json");
    REQUIRE(bad.status == 400);
    REQUIRE_FALSE(bad.obj.at("ok").get<bool>());
    REQUIRE(bad.obj.at("error").get<std::string>() == "invalid JSON body");

    const RouteResult invalid = rig.Call(Prefix() + "/work-status", "POST", R"({"state":"busy"})");
    REQUIRE(invalid.status == 400);
    REQUIRE(invalid.obj.at("error").get<std::string>().find("state 只能是") != std::string::npos);

    const RouteResult ok = rig.Call(
        Prefix() + "/work-status", "POST",
        R"({"sessionId":"session-a","sessionName":"前端会话","state":"waiting","text":"等你确认","ttlSec":0})");
    REQUIRE(ok.status == 200);
    REQUIRE(ok.obj.at("ok").get<bool>());
    REQUIRE(ok.obj.at("state").get<std::string>() == "waiting");

    // 写入后立刻能从 /state 读到（动作端点不返回数据，唯一出口是 /state）
    const RouteResult state = rig.Call(Prefix() + "/state");
    const Json& data = state.obj.at("sections").at("workStatus").at("data");
    REQUIRE(data.at("state").get<std::string>() == "waiting");
    REQUIRE(data.at("task").get<std::string>() == "等你确认");
    REQUIRE(data.at("sessionId").get<std::string>() == "session-a");
    REQUIRE(data.at("sessionName").get<std::string>() == "前端会话");
    REQUIRE(data.at("kind").get<std::string>() == "external");

    // 清空只清该会话：清 session-a 之后没有别的活跃会话 → 回到空闲
    const RouteResult cleared =
        rig.Call(Prefix() + "/work-status", "POST", R"({"sessionId":"session-a","state":null})");
    REQUIRE(cleared.status == 200);
    REQUIRE(cleared.obj.at("state").is_null());
    const RouteResult after = rig.Call(Prefix() + "/state");
    REQUIRE(after.obj.at("sections").at("workStatus").at("data").at("state").is_null());
}

TEST_CASE("router_config_get_put_post", "[router]") {
    Rig rig;
    const RouteResult get = rig.Call(Prefix() + "/config");
    REQUIRE(get.status == 200);
    REQUIRE(get.headers.at("cache-control") == "no-cache, no-store");
    REQUIRE(get.obj.contains("main"));
    REQUIRE(get.status == 200);
    REQUIRE(rig.Call(Prefix() + "/config", "DELETE").status == 405);

    // 保存用户层：白名单重建 + 返回成品聚合
    const std::string body =
        R"({"pets":[{"id":"main","name":"蓝毛小女仆","size":500,"balanceEnabled":true,"display":"none","position":{"corner":"bottom-right","marginX":24,"marginY":24}}]})";
    const RouteResult put = rig.Call(Prefix() + "/config", "PUT", body);
    REQUIRE(put.status == 200);
    REQUIRE(put.obj.at("main").at("pets").at(0).at("size").get<double>() == 500);
    REQUIRE(put.obj.at("main").at("pets").at(0).at("display").get<std::string>() == "none");
    REQUIRE(std::filesystem::exists(rig.layout.configPaths.userFile));

    // 非法请求体 → 400
    REQUIRE(rig.Call(Prefix() + "/config", "PUT", "{}").status == 400);
    REQUIRE(rig.Call(Prefix() + "/config", "PUT", "{bad").status == 400);

    // 用户层损坏 → 409 预检；带 ?force=1 才写
    WriteTextFileOrThrow(rig.layout.configPaths.userFile, "{ broken json");
    const RouteResult conflict = rig.Call(Prefix() + "/config", "PUT", body);
    REQUIRE(conflict.status == 409);
    REQUIRE(conflict.obj.at("error").get<std::string>() == "user config is unparsable");
    REQUIRE(conflict.obj.at("needConfirm").get<bool>());
    REQUIRE(conflict.obj.contains("userFile"));
    const RouteResult forced = rig.Call(Prefix() + "/config?force=1", "PUT", body);
    REQUIRE(forced.status == 200);

    // POST /config：把包内默认原文整份写入用户层
    const RouteResult post = rig.Call(Prefix() + "/config", "POST");
    REQUIRE(post.status == 200);
    REQUIRE(post.obj.contains("main"));
}

TEST_CASE("router_pet_display_branches", "[router]") {
    Rig rig;
    REQUIRE(rig.Call(Prefix() + "/pet-display", "GET").status == 405);
    REQUIRE(rig.Call(Prefix() + "/pet-display", "POST", "{bad").status == 400);
    const RouteResult missing = rig.Call(Prefix() + "/pet-display", "POST", R"({"display":"none"})");
    REQUIRE(missing.status == 400);
    REQUIRE(missing.obj.at("error").get<std::string>() == "missing pet id");
    const RouteResult badDisplay =
        rig.Call(Prefix() + "/pet-display", "POST", R"({"id":"main","display":"everywhere"})");
    REQUIRE(badDisplay.status == 400);
    REQUIRE(badDisplay.obj.at("error").get<std::string>() == "invalid display: everywhere");
    const RouteResult notFound =
        rig.Call(Prefix() + "/pet-display", "POST", R"({"id":"ghost","display":"none"})");
    REQUIRE(notFound.status == 404);
    REQUIRE(notFound.obj.at("error").get<std::string>() == "pet not found: ghost");
    const RouteResult ok = rig.Call(Prefix() + "/pet-display", "POST", R"({"id":"main","display":"none"})");
    REQUIRE(ok.status == 200);
    REQUIRE(ok.obj.at("main").at("pets").at(0).at("display").get<std::string>() == "none");
}

TEST_CASE("router_pet_display_writes_file_pet_layer", "[router]") {
    Rig rig;
    WriteTextFileOrThrow(rig.layout.configPaths.petDir / "pig-config.jsonc",
                         R"({"pets":[{"id":"pig1","size":300,"display":"desktop"}]})");
    const RouteResult ok = rig.Call(Prefix() + "/pet-display", "POST", R"({"id":"pig1","display":"none"})");
    REQUIRE(ok.status == 200);
    REQUIRE(ok.obj.at("pig").at("pets").at(0).at("display").get<std::string>() == "none");
    // 写的是**该种类自己的**配置文件，主配置不动
    const Json petFile = dsh::host::ReadJsoncFile(rig.layout.configPaths.petDir / "pig-config.jsonc").value();
    REQUIRE(petFile.at("pets").at(0).at("display").get<std::string>() == "none");
    REQUIRE_FALSE(std::filesystem::exists(rig.layout.configPaths.userFile));
}

TEST_CASE("router_models_and_meta", "[router]") {
    Rig rig;
    const RouteResult models = rig.Call(Prefix() + "/models");
    REQUIRE(models.status == 200);
    REQUIRE(models.obj.at("providers").is_array());
    REQUIRE(models.obj.at("providers").size() == 5);
    REQUIRE(models.obj.at("providers").at(0).at("id").get<std::string>() == "deepseek-official");
    REQUIRE(models.obj.at("providers").at(0).at("models").size() == 2);
    REQUIRE(rig.Call(Prefix() + "/models", "POST").status == 405);

    const RouteResult meta = rig.Call(Prefix() + "/config/meta");
    REQUIRE(meta.status == 200);
    REQUIRE(meta.obj.contains("user"));
    REQUIRE(meta.obj.contains("default"));
    REQUIRE(meta.obj.contains("animations"));
    REQUIRE(meta.obj.contains("memes"));
}

TEST_CASE("router_chat_get_and_post_validation", "[router]") {
    Rig rig;
    const RouteResult get = rig.Call(Prefix() + "/chat?pet=main");
    REQUIRE(get.status == 200);
    REQUIRE(get.obj.at("ok").get<bool>());
    REQUIRE(get.obj.at("messages").is_array());
    REQUIRE(get.obj.at("rounds").get<int>() == 5);

    const RouteResult empty = rig.Call(Prefix() + "/chat?pet=main", "POST", R"({"text":"   "})");
    REQUIRE(empty.status == 200);
    REQUIRE(empty.obj.at("reason").get<std::string>() == "bad-request");
    REQUIRE(empty.obj.at("message").get<std::string>() == "消息为空");

    std::string longText(2001, 'x');
    const RouteResult tooLong =
        rig.Call(Prefix() + "/chat?pet=main", "POST", Json{{"text", longText}}.dump());
    REQUIRE(tooLong.status == 200);
    REQUIRE(tooLong.obj.at("reason").get<std::string>() == "bad-request");

    // 测试环境不出网：生成侧显式失败，不写 S、不崩
    const RouteResult generated = rig.Call(Prefix() + "/chat?pet=main", "POST", R"({"text":"你好"})");
    REQUIRE(generated.status == 200);
    REQUIRE_FALSE(generated.obj.at("ok").get<bool>());
    REQUIRE(generated.obj.at("reason").get<std::string>() == "generate-error");
    // 缺 Key 在发请求之前就按旧版文案失败（chat-post 夹具逐字）
    REQUIRE(generated.obj.at("message").get<std::string>() ==
            "缺少 API Key：DEEPSEEK_API_KEY（设置页「本地服务」里填写）");

    // 失败对话也要收尾：工作状态落 error、显示名用 id 前 8 码兜底、并写一条 turn/end 通知帧
    const RouteResult after = rig.Call(Prefix() + "/state");
    const Json& workStatus = after.obj.at("sections").at("workStatus").at("data");
    REQUIRE(workStatus.at("state").get<std::string>() == "error");
    REQUIRE(workStatus.at("task").is_null());
    REQUIRE(workStatus.at("sessionId").get<std::string>() == "dsh-pet-ng-local");
    REQUIRE(workStatus.at("sessionName").get<std::string>() == "dsh-pet-");
    REQUIRE(workStatus.at("kind").is_null());
    const Json& notify = after.obj.at("sections").at("notify").at("data");
    REQUIRE(notify.at("type").get<std::string>() == "session/event");
    REQUIRE(notify.at("event").at("type").get<std::string>() == "turn/end");
    REQUIRE(notify.at("event").at("data").at("reason").at("kind").get<std::string>() == "error");
    REQUIRE(notify.at("event").at("data").at("reason").at("error").at("message").get<std::string>() ==
            "缺少 API Key：DEEPSEEK_API_KEY（设置页「本地服务」里填写）");
    // 失败不写记忆
    REQUIRE(rig.Call(Prefix() + "/chat?pet=main").obj.at("messages").empty());
}

TEST_CASE("router_broadcast_and_anim", "[router]") {
    Rig rig;
    const RouteResult emptyText = rig.Call(Prefix() + "/broadcast?pet=main", "POST", R"({"text":"  "})");
    REQUIRE(emptyText.status == 200);
    REQUIRE(emptyText.obj.at("reason").get<std::string>() == "bad-request");

    const RouteResult unknownPet = rig.Call(Prefix() + "/broadcast?pet=ghost", "POST", R"({"text":"hi"})");
    REQUIRE(unknownPet.obj.at("reason").get<std::string>() == "unknown-pet");

    const RouteResult ok = rig.Call(Prefix() + "/broadcast?pet=main", "POST", R"({"text":"巡检完毕"})");
    REQUIRE(ok.status == 200);
    REQUIRE(ok.obj.at("ok").get<bool>());
    const RouteResult state = rig.Call(Prefix() + "/state");
    REQUIRE(state.obj.at("pets").at("main").at("say").at("data").at("text").get<std::string>() == "巡检完毕");

    const RouteResult unknownImage = rig.Call(Prefix() + "/broadcast?pet=main", "POST",
                                              R"({"text":"hi","image":"https://evil.example/x.png"})");
    REQUIRE(unknownImage.obj.at("reason").get<std::string>() == "unknown-image");

    const RouteResult emptyName = rig.Call(Prefix() + "/anim?pet=main", "POST", R"({"name":"  "})");
    REQUIRE(emptyName.obj.at("reason").get<std::string>() == "bad-request");
    const RouteResult unknownAnimation =
        rig.Call(Prefix() + "/anim?pet=main", "POST", R"({"name":"不存在的动画"})");
    REQUIRE(unknownAnimation.obj.at("reason").get<std::string>() == "unknown-animation");
    const RouteResult anim = rig.Call(Prefix() + "/anim?pet=main", "POST", R"({"name":"鲸娘-东张西望"})");
    REQUIRE(anim.status == 200);
    REQUIRE(anim.obj.at("ok").get<bool>());
    const RouteResult afterAnim = rig.Call(Prefix() + "/state");
    REQUIRE(afterAnim.obj.at("pets").at("main").at("anim").at("data").at("name").get<std::string>() ==
            "鲸娘-东张西望");
}

TEST_CASE("router_balance_action", "[router]") {
    Rig rig;
    REQUIRE(rig.Call(Prefix() + "/balance").status == 405);
    const RouteResult post = rig.Call(Prefix() + "/balance", "POST");
    REQUIRE(post.status == 200);
    REQUIRE(post.obj.at("ok").get<bool>());
    const RouteResult state = rig.Call(Prefix() + "/state");
    const Json& data = state.obj.at("sections").at("balance").at("data");
    REQUIRE_FALSE(data.at("ok").get<bool>());
    REQUIRE(data.at("reason").get<std::string>() == "credential-missing");
}

TEST_CASE("router_reload", "[router]") {
    Rig rig;
    REQUIRE(rig.Call(Prefix() + "/reload").status == 405);
    const RouteResult post = rig.Call(Prefix() + "/reload", "POST");
    REQUIRE(post.status == 200);
    REQUIRE(post.obj.at("reloading").get<bool>());
}

TEST_CASE("router_asset_routes_reject_bad_input", "[router][assets]") {
    Rig rig;
    REQUIRE(rig.Call(Prefix() + "/thumb/main").status == 400);
    REQUIRE(rig.Call(Prefix() + "/thumb/main").text.find("expected") != std::string::npos);
    const RouteResult badId = rig.Call(Prefix() + "/thumb/a:b/a.webm");
    REQUIRE(badId.status == 400);
    REQUIRE(badId.text == "dsh-petNG: invalid pet id");
    const RouteResult badExt = rig.Call(Prefix() + "/thumb/main/a.png");
    REQUIRE(badExt.status == 400);
    REQUIRE(badExt.text.find("unsupported animation format") != std::string::npos);
    const RouteResult missing = rig.Call(Prefix() + "/thumb/main/none.webm");
    REQUIRE(missing.status == 404);
    REQUIRE(missing.text == "dsh-petNG: asset not found");
    // 穿越（URL 解码后仍是 .. 段）→ 404，绝不落到根目录外
    const RouteResult escape = rig.Call(Prefix() + "/thumb/main/..%2f..%2fescape.webm");
    REQUIRE(escape.status == 404);
    // 非法百分号编码 → 500（与旧实现一致：解码抛错由宿主兜底）
    REQUIRE(rig.Call(Prefix() + "/thumb/main/%zz.webm").status == 500);
    // 未知 scope
    const RouteResult unknownScope = rig.Call(Prefix() + "/nope/x");
    REQUIRE(unknownScope.status == 400);
    REQUIRE(unknownScope.text.find("expected") != std::string::npos);
}

TEST_CASE("router_thumb_ownership_chain", "[router][assets]") {
    Rig rig;
    WriteTextFileOrThrow(
        rig.layout.petDataDir / "main-animation" / "webm" / dsh::host::test::U8("鲸娘-待机眨眼.webm"),
        "user");
    WriteTextFileOrThrow(
        rig.layout.packageRoot / "assets" / "webm" / dsh::host::test::U8("鲸娘-待机眨眼.webm"), "pkg");
    WriteTextFileOrThrow(rig.layout.packageRoot / "assets" / "webm" / dsh::host::test::U8("只在包内.webm"),
                         "pkg-only");

    const RouteResult userFirst = rig.Call(Prefix() + "/thumb/main/鲸娘-待机眨眼.webm");
    REQUIRE(userFirst.kind == RouteResult::Kind::kFile);
    REQUIRE(dsh::host::PathToUtf8(userFirst.file).find("main-animation") != std::string::npos);

    const RouteResult packageOnly = rig.Call(Prefix() + "/thumb/main/只在包内.webm");
    REQUIRE(packageOnly.kind == RouteResult::Kind::kFile);
    REQUIRE(dsh::host::PathToUtf8(packageOnly.file).find("assets") != std::string::npos);

    // pet pack 独占：只查 pet/<根>-animation/，绝不回落到主素材链
    WriteTextFileOrThrow(
        rig.layout.petDataDir / "pet" / "pig-animation" / dsh::host::test::U8("只在包内.webm"), "pack");
    const RouteResult pack = rig.Call(Prefix() + "/thumb/pig/只在包内.webm");
    REQUIRE(pack.kind == RouteResult::Kind::kFile);
    REQUIRE(dsh::host::PathToUtf8(pack.file).find("pig-animation") != std::string::npos);
    const RouteResult packMiss = rig.Call(Prefix() + "/thumb/pig/鲸娘-待机眨眼.webm");
    REQUIRE(packMiss.status == 404);

    // .webp 也接受（运行时已改用动态 WebP）
    WriteTextFileOrThrow(
        rig.layout.packageRoot / "assets" / "webp" / dsh::host::test::U8("鲸娘-待机眨眼.webp"), "webp");
    const RouteResult webp = rig.Call(Prefix() + "/thumb/main/鲸娘-待机眨眼.webp");
    REQUIRE(webp.kind == RouteResult::Kind::kFile);
    REQUIRE(dsh::host::PathToUtf8(webp.file).find("assets") != std::string::npos);
}

TEST_CASE("router_font_and_pic_routes", "[router][assets]") {
    Rig rig;
    REQUIRE(rig.Call(Prefix() + "/font/missing.ttf").status == 404);
    REQUIRE(rig.Call(Prefix() + "/font/missing.ttf").text == "dsh-petNG: font not found");
    WriteTextFileOrThrow(rig.layout.packageRoot / "assets" / "fonts" / "candy.ttf", "font");
    const RouteResult font = rig.Call(Prefix() + "/font/candy.ttf");
    REQUIRE(font.kind == RouteResult::Kind::kFile);
    REQUIRE(font.contentType == "font/ttf");

    WriteTextFileOrThrow(rig.layout.packageRoot / "assets" / "pic" / "icon.png", "png");
    REQUIRE(rig.Call(Prefix() + "/pic/icon.png").kind == RouteResult::Kind::kFile);
    REQUIRE(rig.Call(Prefix() + "/pic/missing.png").text == "dsh-petNG: pic not found");

    WriteTextFileOrThrow(rig.layout.packageRoot / "assets" / "memes" / dsh::host::test::U8("可爱.png"),
                         "png");
    REQUIRE(rig.Call(Prefix() + "/pic/memes/可爱.png").kind == RouteResult::Kind::kFile);
    REQUIRE(rig.Call(Prefix() + "/pic/memes/main/可爱.png").kind == RouteResult::Kind::kFile);
    // 素材根非法 → 400
    const RouteResult badRoot = rig.Call(Prefix() + "/pic/memes/a:b/可爱.png");
    REQUIRE(badRoot.status == 400);
    REQUIRE(badRoot.text == "dsh-petNG: invalid asset root");
    // 没有 pet/pig-memes/ 的素材根不是独占宠物：与 /thumb 同一套归属语义，回落主链（包内 memes）
    REQUIRE(rig.Call(Prefix() + "/pic/memes/pig/可爱.png").kind == RouteResult::Kind::kFile);
    // 一旦该种类有了自己的 memes 目录（哪怕目录里没有这个文件），只查自己的，绝不回落主链
    std::error_code ec;
    std::filesystem::create_directories(rig.layout.petDataDir / "pet" / "pig-memes", ec);
    const RouteResult packOnly = rig.Call(Prefix() + "/pic/memes/pig/可爱.png");
    REQUIRE(packOnly.status == 404);
    REQUIRE(packOnly.text == "dsh-petNG: pic not found");
}
