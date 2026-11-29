#include <chrono>
#include <httplib.h>
#include <map>
#include <process.h>
#include <string>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#include "http_host.hpp"
#include "jsonc.hpp"

using dsh::host::HttpHost;
using dsh::host::HttpHostOptions;
using dsh::host::Json;
using dsh::host::RouteResult;

namespace {

int FreeBasePort() {
    return 17900 + static_cast<int>(_getpid() % 60) * 3;
}

}  // namespace

TEST_CASE("http_host_cross_site_rules", "[http_host]") {
    // Host 必须是回环名（防 DNS rebinding）
    REQUIRE_FALSE(HttpHost::CrossSiteReason("", std::nullopt, "GET").empty());
    REQUIRE_FALSE(HttpHost::CrossSiteReason("evil.example:7340", std::nullopt, "GET").empty());
    REQUIRE(HttpHost::CrossSiteReason("127.0.0.1:7340", std::nullopt, "GET").empty());
    REQUIRE(HttpHost::CrossSiteReason("localhost:7340", std::nullopt, "POST").empty());
    // 带 Origin 必须同源
    REQUIRE(
        HttpHost::CrossSiteReason("127.0.0.1:7340", std::string("http://127.0.0.1:7340"), "POST").empty());
    REQUIRE_FALSE(
        HttpHost::CrossSiteReason("127.0.0.1:7340", std::string("http://evil.example"), "POST").empty());
    REQUIRE_FALSE(
        HttpHost::CrossSiteReason("127.0.0.1:7340", std::string("http://127.0.0.1:7341"), "POST").empty());
    // Origin: null（file:// 页面）只放行只读方法
    REQUIRE(HttpHost::CrossSiteReason("127.0.0.1:7340", std::string("null"), "GET").empty());
    REQUIRE(HttpHost::CrossSiteReason("127.0.0.1:7340", std::string("null"), "HEAD").empty());
    REQUIRE_FALSE(HttpHost::CrossSiteReason("127.0.0.1:7340", std::string("null"), "POST").empty());
}

TEST_CASE("http_host_serves_health_state_and_guards", "[http_host]") {
    int port = 0;
    HttpHostOptions options;
    options.preferredPort = 0;  // 交给系统分配
    options.version = "2.0.0-test";
    options.healthPayload = [] {
        Json payload = Json::object();
        payload["name"] = "dsh-petNG";
        payload["version"] = "2.0.0-test";
        payload["port"] = 4321;
        payload["uptimeSec"] = 7;
        return payload;
    };
    options.handleRoute = [](const std::string& rawUrl, const std::string& method, const std::string&) {
        const std::string prefix = "/dsh-pet-ng-7340";
        if (method != "GET")
            return RouteResult::JsonResult(405, Json{{"error", "method not allowed"}});
        if (rawUrl.rfind(prefix + "/state", 0) == 0) {
            Json out = Json::object();
            out["sections"] = Json::object();
            out["pets"] = Json::object();
            out["configVersion"] = "0";
            return RouteResult::JsonResult(200, std::move(out), {{"cache-control", "no-cache, no-store"}});
        }
        return RouteResult::TextResult(400, "dsh-petNG: unexpected");
    };

    HttpHost* hostRef = nullptr;
    options.onShutdown = [&hostRef] {
        if (hostRef != nullptr)
            hostRef->Stop();
    };
    HttpHost host(options);
    hostRef = &host;
    REQUIRE(host.Start());
    port = host.port();
    REQUIRE(port > 0);

    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(2, 0);
    client.set_read_timeout(2, 0);

    const auto health = client.Get("/health");
    REQUIRE(health);
    REQUIRE(health->status == 200);
    const Json healthBody = Json::parse(health->body);
    REQUIRE(healthBody.at("name").get<std::string>() == "dsh-petNG");
    REQUIRE(healthBody.contains("version"));
    REQUIRE(healthBody.contains("port"));
    REQUIRE(healthBody.contains("uptimeSec"));

    const auto state = client.Get("/dsh-pet-ng-7340/state");
    REQUIRE(state);
    REQUIRE(state->status == 200);
    REQUIRE(state->get_header_value("cache-control") == "no-cache, no-store");
    REQUIRE(state->get_header_value("access-control-allow-origin").empty());

    const auto wrongMethod = client.Post("/dsh-pet-ng-7340/state", "", "application/json");
    REQUIRE(wrongMethod);
    REQUIRE(wrongMethod->status == 405);

    // 预检不发明任何 CORS 头
    const auto preflight = client.Options("/dsh-pet-ng-7340/state");
    REQUIRE(preflight);
    REQUIRE(preflight->status == 204);
    REQUIRE(preflight->get_header_value("access-control-allow-origin").empty());
    REQUIRE(preflight->get_header_value("access-control-allow-methods").empty());

    // 跨站 Origin → 403
    httplib::Headers hostile;
    hostile.emplace("Origin", "http://evil.example");
    const auto blocked = client.Get("/dsh-pet-ng-7340/state", hostile);
    REQUIRE(blocked);
    REQUIRE(blocked->status == 403);
    REQUIRE(Json::parse(blocked->body).contains("error"));

    // 未知路径 → 404 纯文本
    const auto missing = client.Get("/nope");
    REQUIRE(missing);
    REQUIRE(missing->status == 404);

    // /shutdown 先回 200 再收尾
    const auto shutdown = client.Post("/shutdown", "", "application/json");
    REQUIRE(shutdown);
    REQUIRE(shutdown->status == 200);
    REQUIRE(Json::parse(shutdown->body).at("ok").get<bool>());

    bool closed = false;
    for (int attempt = 0; attempt < 40; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        httplib::Client probe("127.0.0.1", port);
        probe.set_connection_timeout(0, 200000);
        if (!probe.Get("/health")) {
            closed = true;
            break;
        }
    }
    REQUIRE(closed);
    host.Stop();
}

TEST_CASE("http_host_port_scan_falls_forward", "[http_host]") {
    const int preferred = FreeBasePort();
    HttpHostOptions first;
    first.preferredPort = preferred;
    first.handleRoute = [](const std::string&, const std::string&, const std::string&) {
        return RouteResult::JsonResult(200, Json::object());
    };
    HttpHostOptions second = first;
    HttpHost hostA(first);
    HttpHost hostB(second);
    if (!hostA.Start()) {
        SUCCEED("preferred port range unavailable on this machine");
        return;
    }
    const bool startedB = hostB.Start();
    INFO("hostB error: " << hostB.error());
    REQUIRE(startedB);
    REQUIRE(hostB.port() > hostA.port());
    REQUIRE(hostB.port() <= hostA.port() + 25);
    hostB.Stop();
    hostA.Stop();
}
