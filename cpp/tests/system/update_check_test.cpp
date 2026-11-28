#include "dsh/system/update_check.h"

#include <chrono>
#include <string>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#if defined(DSH_SYSTEM_HAVE_HTTPLIB)
#include <httplib.h>
#endif

using namespace dsh::system;

namespace {

class FakeHttpClient final : public HttpClient {
public:
    HttpResponse Get(const std::wstring& url, const std::wstring& user_agent, int timeout_ms) override {
        (void)user_agent;
        (void)timeout_ms;
        ++calls;
        last_url = url;
        return response;
    }

    HttpResponse response;
    int calls = 0;
    std::wstring last_url;
};

}  // namespace

TEST_CASE("update url allows https and loopback http only") {
    CHECK(IsAllowedUpdateUrl(L"https://api.github.com/repos/x/y/releases/latest"));
    CHECK(IsAllowedUpdateUrl(L"https://mirror.example.com/latest.json"));
    CHECK(IsAllowedUpdateUrl(L"http://127.0.0.1:8080/latest"));
    CHECK(IsAllowedUpdateUrl(L"http://localhost/latest"));
    CHECK(IsAllowedUpdateUrl(L"http://[::1]:9000/latest"));

    CHECK_FALSE(IsAllowedUpdateUrl(L""));
    CHECK_FALSE(IsAllowedUpdateUrl(L"http://example.com/latest"));
    CHECK_FALSE(IsAllowedUpdateUrl(L"ftp://example.com/latest"));
    CHECK_FALSE(IsAllowedUpdateUrl(L"https://"));
    CHECK_FALSE(IsAllowedUpdateUrl(L"https:///path"));
    CHECK_FALSE(IsAllowedUpdateUrl(L"https://api.example.com/with space"));
}

TEST_CASE("version parsing and comparison mirror the legacy rules") {
    CHECK(ParseVersionCore(L"1.2.3").has_value());
    CHECK(ParseVersionCore(L"v1.2.3").has_value());
    CHECK(ParseVersionCore(L"1.2.3-beta.1").has_value());
    CHECK_FALSE(ParseVersionCore(L"1.2").has_value());
    CHECK_FALSE(ParseVersionCore(L"abc").has_value());
    CHECK_FALSE(ParseVersionCore(L"").has_value());

    CHECK(CompareVersions(L"1.2.3", L"1.2.2") > 0);
    CHECK(CompareVersions(L"1.2.2", L"1.2.3") < 0);
    CHECK(CompareVersions(L"v1.2.3", L"1.2.3") == 0);
    CHECK(CompareVersions(L"2.0.0", L"1.99.99") > 0);
    CHECK(CompareVersions(L"1.2.3-beta.1", L"1.2.3") < 0);
    CHECK(CompareVersions(L"1.2.3", L"1.2.3-beta.1") > 0);
    CHECK(CompareVersions(L"garbage", L"1.0.0") < 0);
    CHECK(CompareVersions(L"garbage", L"also-garbage") == 0);
    CHECK(IsPrereleaseVersion(L"1.2.3-beta.1"));
    CHECK_FALSE(IsPrereleaseVersion(L"1.2.3"));
}

TEST_CASE("latest release JSON accepts GitHub and simplified shapes") {
    const std::wstring fallback = kDefaultReleasesPage;

    const auto github = ParseLatestReleaseJson(
        R"({"tag_name":"v2.1.0","html_url":"https://example.com/releases/tag/v2.1.0"})", fallback);
    REQUIRE(github.has_value());
    CHECK(github->version == L"2.1.0");
    CHECK(github->url == L"https://example.com/releases/tag/v2.1.0");

    const auto simplified =
        ParseLatestReleaseJson(R"({"version":"3.0.0","url":"https://example.com/dl"})", fallback);
    REQUIRE(simplified.has_value());
    CHECK(simplified->version == L"3.0.0");
    CHECK(simplified->url == L"https://example.com/dl");

    const auto draft = ParseLatestReleaseJson(R"({"tag_name":"v9.0.0","draft":true})", fallback);
    CHECK_FALSE(draft.has_value());
    const auto prerelease = ParseLatestReleaseJson(R"({"tag_name":"v9.0.0","prerelease":true})", fallback);
    CHECK_FALSE(prerelease.has_value());

    const auto bad = ParseLatestReleaseJson("not json", fallback);
    CHECK_FALSE(bad.has_value());
    const auto no_version = ParseLatestReleaseJson(R"({"html_url":"https://example.com"})", fallback);
    CHECK_FALSE(no_version.has_value());
    const auto bad_url =
        ParseLatestReleaseJson(R"({"tag_name":"v1.0.0","html_url":"javascript:x"})", fallback);
    REQUIRE(bad_url.has_value());
    CHECK(bad_url->url == fallback);
}

TEST_CASE("update check is disabled without a url and never calls the network") {
    FakeHttpClient client;
    UpdateCheckOptions options;  // url 为空
    const UpdateCheckResult result = CheckForUpdate(L"2.0.0", options, &client);
    CHECK(result.kind == UpdateCheckResult::Kind::kDisabled);
    CHECK(client.calls == 0);
}

TEST_CASE("update check rejects plain http to non-loopback hosts") {
    FakeHttpClient client;
    UpdateCheckOptions options;
    options.url = L"http://example.com/latest";
    const UpdateCheckResult result = CheckForUpdate(L"2.0.0", options, &client);
    CHECK(result.kind == UpdateCheckResult::Kind::kError);
    CHECK(client.calls == 0);
}

TEST_CASE("update check reports newer and latest from the injected client") {
    FakeHttpClient client;
    client.response.ok = true;
    client.response.status = 200;
    client.response.body = R"({"tag_name":"v2.1.0","html_url":"https://example.com/dl"})";

    UpdateCheckOptions options;
    options.url = L"https://example.com/latest";
    UpdateCheckResult result = CheckForUpdate(L"2.0.0", options, &client);
    CHECK(result.kind == UpdateCheckResult::Kind::kNewer);
    CHECK(result.version == L"2.1.0");
    CHECK(result.url == L"https://example.com/dl");
    CHECK(client.calls == 1);

    result = CheckForUpdate(L"2.1.0", options, &client);
    CHECK(result.kind == UpdateCheckResult::Kind::kLatest);

    client.response.status = 503;
    result = CheckForUpdate(L"2.0.0", options, &client);
    CHECK(result.kind == UpdateCheckResult::Kind::kError);

    client.response.status = 200;
    client.response.body = "not json";
    result = CheckForUpdate(L"2.0.0", options, &client);
    CHECK(result.kind == UpdateCheckResult::Kind::kError);
}

#if defined(DSH_SYSTEM_HAVE_HTTPLIB)
TEST_CASE("update check fetches a loopback endpoint through WinHTTP") {
    httplib::Server server;
    server.Get("/latest", [](const httplib::Request&, httplib::Response& response) {
        response.set_content(R"({"tag_name":"v9.9.9","html_url":"https://example.com/releases/tag/v9.9.9"})",
                             "application/json");
    });
    const int port = server.bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);

    struct ServerGuard {
        httplib::Server& server;
        std::thread thread;
        ~ServerGuard() {
            server.stop();
            if (thread.joinable()) {
                thread.join();
            }
        }
    } guard{server, std::thread([&server]() { server.listen_after_bind(); })};

    for (int attempt = 0; attempt < 200 && !server.is_running(); ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    REQUIRE(server.is_running());

    UpdateCheckOptions options;
    options.url = L"http://127.0.0.1:" + std::to_wstring(port) + L"/latest";
    options.timeout_ms = 5000;
    const UpdateCheckResult result = CheckForUpdate(L"2.0.0", options);
    CHECK(result.kind == UpdateCheckResult::Kind::kNewer);
    CHECK(result.version == L"9.9.9");
    CHECK(result.url == L"https://example.com/releases/tag/v9.9.9");
}
#endif
