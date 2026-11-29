// HTTP 宿主：只监听 127.0.0.1、端口从 preferred 起顺延、Host/Origin 校验、无 CORS 头。
//
// 安全边界（与旧实现一致）：
//   - 不发任何 CORS 头，跨域预检直接失败；
//   - Host 必须是 127.0.0.1 / localhost / [::1]（防 DNS rebinding）；
//   - 带 Origin 的请求必须与 Host 同源；Origin: null（file:// 页面）只放行只读方法；
//   - 不带 Origin 的客户端（curl / IDE 插件 / CI / 脚本）照旧放行。
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "json_types.hpp"
#include "log.hpp"
#include "router.hpp"

namespace dsh::host {

struct HttpHostOptions {
    std::string version = "0.0.0";
    int preferredPort = 7340;
    int portScanLimit = 25;
    std::string routePrefix = "/dsh-pet-ng-7340";
    std::function<RouteResult(const std::string& rawUrl, const std::string& method, const std::string& body)>
        handleRoute;
    std::function<Json()> healthPayload;
    std::function<void()> onShutdown;
    LogFn log = DefaultLogFn();
};

class HttpHost {
public:
    explicit HttpHost(HttpHostOptions options);
    ~HttpHost();

    HttpHost(const HttpHost&) = delete;
    HttpHost& operator=(const HttpHost&) = delete;

    // 绑定 127.0.0.1 并从 preferredPort 起顺延；成功 → true（端口见 port()）
    bool Start();
    void Stop();

    int port() const;
    const std::string& error() const;

    // 跨站判定：返回拒绝原因，空串 = 放行（导出供单测直接喂假请求）
    static std::string CrossSiteReason(const std::string& host, const std::optional<std::string>& origin,
                                       const std::string& method);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace dsh::host
