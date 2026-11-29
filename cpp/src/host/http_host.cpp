#include "http_host.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <httplib.h>
#include <sstream>
#include <thread>
#include <utility>

namespace dsh::host {
namespace {

std::string ToLower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool IsLoopbackHost(const std::string& host) {
    // 去掉端口（只认 127.0.0.1 / localhost / [::1]）
    std::string name = ToLower(host);
    const std::size_t colon = name.rfind(':');
    if (colon != std::string::npos && name.find(']') == std::string::npos)
        name = name.substr(0, colon);
    if (name.rfind("[::1]", 0) == 0)
        return true;
    return name == "127.0.0.1" || name == "localhost";
}

std::string LowerOriginHost(const std::string& origin) {
    // "http://127.0.0.1:7340" → "127.0.0.1:7340"
    const std::size_t scheme = origin.find("://");
    if (scheme == std::string::npos)
        return std::string();
    const std::string schemeText = ToLower(origin.substr(0, scheme));
    if (schemeText != "http")
        return std::string();
    std::string rest = origin.substr(scheme + 3);
    const std::size_t slash = rest.find('/');
    if (slash != std::string::npos)
        rest = rest.substr(0, slash);
    return ToLower(rest);
}

bool ReadWholeFile(const std::filesystem::path& file, std::string* out) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream)
        return false;
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    *out = buffer.str();
    return true;
}

void WriteJson(httplib::Response& response, int status, const Json& body,
               const std::map<std::string, std::string>& headers) {
    response.status = status;
    response.set_content(body.dump(), "application/json; charset=utf-8");
    for (const auto& [name, value] : headers)
        response.set_header(name.c_str(), value.c_str());
}

void WriteText(httplib::Response& response, int status, const std::string& body) {
    response.status = status;
    response.set_content(body, "text/plain; charset=utf-8");
}

}  // namespace

struct HttpHost::Impl {
    HttpHostOptions options;
    std::unique_ptr<httplib::Server> server;
    std::thread thread;
    int port = 0;
    std::string error;
    bool running = false;
    std::chrono::steady_clock::time_point startedAt = std::chrono::steady_clock::now();

    explicit Impl(HttpHostOptions opts) : options(std::move(opts)) {}

    // 每个候选端口都用**全新的** Server 试绑：cpp-httplib 把「bind 失败」记成 server 已 decommissioned，
    // 复用同一个实例继续试下一个端口时，后续 bind_internal 会直接返回 -1（实测第二实例永远起不来）。
    void Configure(httplib::Server& target) {
        target.set_payload_max_length(4 * 1024 * 1024);
        // Windows 的 SO_REUSEADDR 允许**重复绑定**同一端口（httplib 默认会设它），那样「端口被占用就顺延」
        // 形同虚设：两个进程会同时监听 7340。改用 SO_EXCLUSIVEADDRUSE，绑定失败才是真的被占用。
        target.set_socket_options([](auto socket) {
            int yes = 1;
            setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&yes), sizeof(yes));
#ifdef _WIN32
            int exclusive = 1;
            setsockopt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive),
                       sizeof(exclusive));
#endif
        });
        // 不能用 set_pre_routing_handler 做统一分发：cpp-httplib 在 pre-routing 阶段**还没读请求体**，
        // POST /work-status、PUT /config 会收到空 body（实测 400 invalid JSON body）。
        // 改成「每个方法一条 catch-all 正则路由」：httplib 会先读 content 再进 handler。
        const auto dispatch = [this](const httplib::Request& request, httplib::Response& response) {
            HandleRequest(request, response);
        };
        target.Get("/.*", dispatch);
        target.Post("/.*", dispatch);
        target.Put("/.*", dispatch);
        target.Patch("/.*", dispatch);
        target.Delete("/.*", dispatch);
        target.Options("/.*", dispatch);
    }

    void HandleRequest(const httplib::Request& request, httplib::Response& response) {
        const std::string method = request.method;
        const std::string target = request.target;
        std::string pathname = target;
        const std::size_t question = pathname.find('?');
        if (question != std::string::npos)
            pathname = pathname.substr(0, question);

        // 预检：不发任何 CORS 头（跨域预检因此失败，真正的请求根本发不出去）
        if (method == "OPTIONS") {
            response.status = 204;
            return;
        }

        const std::string hostHeader = request.get_header_value("Host");
        std::optional<std::string> origin;
        const std::string originHeader = request.get_header_value("Origin");
        if (request.has_header("Origin"))
            origin = originHeader;
        const std::string crossSite = HttpHost::CrossSiteReason(hostHeader, origin, method);
        if (!crossSite.empty()) {
            if (options.log)
                options.log(LogLevel::kWarn, method + " " + pathname + " 被拒：" + crossSite);
            Json body = Json::object();
            body["error"] = crossSite;
            WriteJson(response, 403, body, {});
            return;
        }

        if (pathname == "/health") {
            Json payload = options.healthPayload ? options.healthPayload() : Json::object();
            WriteJson(response, 200, payload, {});
            return;
        }
        if (pathname == "/shutdown") {
            Json body = Json::object();
            body["ok"] = true;
            body["stopping"] = true;
            WriteJson(response, 200, body, {});
            if (options.onShutdown) {
                // 先回话再收尾：调用方要能拿到 200，而不是被自己的停机动作打断。
                // 回调必须**先拷贝**再交给独立线程：request_exit 之后 app 会立刻 StopHost 销毁本对象，
                // 线程若再去读 this->options 就是 use-after-free。
                const std::function<void()> shutdown = options.onShutdown;
                std::thread([shutdown] {
                    std::this_thread::sleep_for(std::chrono::milliseconds(150));
                    shutdown();
                }).detach();
            }
            return;
        }

        const std::string prefix = options.routePrefix;
        const bool matchesPrefix = pathname == prefix || pathname.rfind(prefix + "/", 0) == 0;
        if (!matchesPrefix) {
            WriteText(response, 404, "dsh-petNG: 没有匹配的路由（已注册：" + prefix + "）");
            return;
        }

        if (!options.handleRoute) {
            WriteText(response, 500, "dsh-petNG: route handler missing");
            return;
        }
        RouteResult result;
        try {
            const bool withBody = method == "PUT" || method == "POST";
            result = options.handleRoute(target, method, withBody ? request.body : std::string());
        } catch (const std::exception& error) {
            Json body = Json::object();
            body["error"] = error.what();
            if (options.log)
                options.log(LogLevel::kError, std::string("路由处理异常：") + error.what());
            WriteJson(response, 500, body, {});
            return;
        }

        switch (result.kind) {
            case RouteResult::Kind::kJson:
                WriteJson(response, result.status, result.obj, result.headers);
                return;
            case RouteResult::Kind::kText:
                WriteText(response, result.status, result.text);
                return;
            case RouteResult::Kind::kFile: {
                std::string bytes;
                if (!ReadWholeFile(result.file, &bytes)) {
                    WriteText(response, 404, "dsh-petNG: asset not found");
                    return;
                }
                response.status = 200;
                response.set_content(std::move(bytes), result.contentType.c_str());
                response.set_header("cache-control", "public, max-age=3600");
                return;
            }
        }
    }
};

HttpHost::HttpHost(HttpHostOptions options) : impl_(std::make_unique<Impl>(std::move(options))) {}

HttpHost::~HttpHost() {
    Stop();
}

std::string HttpHost::CrossSiteReason(const std::string& host, const std::optional<std::string>& origin,
                                      const std::string& method) {
    if (host.empty())
        return "缺少 Host 头";
    if (!IsLoopbackHost(host))
        return "只接受本机访问（Host: " + host + "）";
    if (!origin.has_value())
        return std::string();

    const std::string sameOrigin = LowerOriginHost(*origin);
    if (!sameOrigin.empty() && sameOrigin == ToLower(host))
        return std::string();

    std::string upper = method;
    std::transform(upper.begin(), upper.end(), upper.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (*origin == "null" && (upper == "GET" || upper == "HEAD"))
        return std::string();

    return "跨站请求被拒绝（Origin: " + *origin + "）";
}

bool HttpHost::Start() {
    Impl& impl = *impl_;
    const int preferred = impl.options.preferredPort;
    int bound = -1;
    if (preferred <= 0) {
        auto candidate = std::make_unique<httplib::Server>();
        impl.Configure(*candidate);
        bound = candidate->bind_to_any_port("127.0.0.1");
        if (bound <= 0) {
            impl.error = "无法绑定 127.0.0.1 的任意端口";
            return false;
        }
        impl.server = std::move(candidate);
    } else {
        const int limit = std::max(1, impl.options.portScanLimit);
        for (int port = preferred; port < preferred + limit; ++port) {
            auto candidate = std::make_unique<httplib::Server>();
            impl.Configure(*candidate);
            if (candidate->bind_to_port("127.0.0.1", port)) {
                impl.server = std::move(candidate);
                bound = port;
                break;
            }
        }
        if (bound < 0) {
            impl.error =
                "从 " + std::to_string(preferred) + " 起连续 " + std::to_string(limit) + " 个端口都被占用";
            return false;
        }
        if (bound != preferred && impl.options.log) {
            impl.options.log(LogLevel::kWarn,
                             "端口 " + std::to_string(preferred) + " 被占用，改用 " + std::to_string(bound));
        }
    }

    impl.port = bound;
    impl.startedAt = std::chrono::steady_clock::now();
    impl.running = true;
    httplib::Server* active = impl.server.get();
    impl.thread = std::thread([active] { active->listen_after_bind(); });
    // 必须等监听线程真正进入 accept 循环再返回：httplib 的 stop() 只在 is_running_ 为真时
    // 才关闭监听 socket。若 Start() 之后立刻 Stop()（测试或 /shutdown 抢在同一毫秒），
    // stop() 会什么都不做，listen 线程永远阻塞在 accept 上，join() 就挂死。
    // 本机实测：http_host_port_scan_falls_forward 因此偶发挂起 30s+。
    impl.server->wait_until_ready();
    if (impl.options.log) {
        impl.options.log(LogLevel::kInfo, "本地服务已监听 http://127.0.0.1:" + std::to_string(bound) + "/");
    }
    return true;
}

void HttpHost::Stop() {
    if (!impl_)
        return;
    Impl& impl = *impl_;
    if (!impl.running)
        return;
    impl.running = false;
    if (impl.server != nullptr)
        impl.server->stop();
    if (impl.thread.joinable())
        impl.thread.join();
}

int HttpHost::port() const {
    return impl_ ? impl_->port : 0;
}

const std::string& HttpHost::error() const {
    static const std::string kEmpty;
    return impl_ ? impl_->error : kEmpty;
}

}  // namespace dsh::host
