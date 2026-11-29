// 本地应用配置（app-config.json）+ OpenAI 兼容 LLM 客户端。
//
// 两份文件职责分开（与旧实现一致）：
//   - app-config.json：服务商 / 模型 / 端点 / 通知开关——不含任何秘密；
//   - secrets.json：API Key 表（SecretStore 负责 DPAPI 落盘）。
//
// 读进来的值必须可信：非法值回落默认而不是抛错（一个手改坏的字段不该让桌宠打不开）。
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "json_types.hpp"
#include "log.hpp"
#include "secret_store.hpp"

namespace dsh::host {

struct AppEndpoint {
    std::string id;
    std::string name;
    std::string baseUrl;
    std::string apiKeyRef;  // 空串 = 该端点不需要密钥（如本机 Ollama）
    std::vector<std::string> models;
    bool thinkingOff = false;
};

struct ModelRef {
    std::string provider;
    std::string model;
};

struct LlmHttpResponse {
    int status = 0;
    std::string body;
    std::string error;
};

// 注入式 HTTP 传输（测试注入假实现，绝不发真实外网请求）
using HttpFn =
    std::function<LlmHttpResponse(const std::string& url, const std::map<std::string, std::string>& headers,
                                  const std::string& body, int timeoutMs)>;

LlmHttpResponse DefaultHttp(const std::string& url, const std::map<std::string, std::string>& headers,
                            const std::string& body, int timeoutMs);

struct ChatMessage {
    std::string role;  // system / user / assistant
    std::string content;
};

struct GenerateResult {
    bool ok = false;
    std::string text;
    std::string reason;  // provider-missing / generate-error
    std::string message;
};

class AppSettings {
public:
    AppSettings(std::filesystem::path dataDir, SecretStore* secrets, LogFn log = DefaultLogFn(),
                HttpFn http = DefaultHttp);

    // app-config.json（缺失/损坏 → 内置默认）
    Json ReadAppConfig();

    std::vector<AppEndpoint> Endpoints();
    std::optional<AppEndpoint> EndpointOf(const std::string& providerId);
    std::string Provider();
    std::string Model();
    std::string BalanceProvider();
    std::string SecretFor(const std::string& apiKeyRef);

    // GET /models 的响应体（服务商 → 模型清单）
    Json ProvidersJson();

    // 一次生成（OpenAI 兼容 /chat/completions，非流式）
    GenerateResult Generate(const ModelRef& selection, const std::string& system,
                            const std::vector<ChatMessage>& messages, int timeoutMs);

private:
    std::vector<std::pair<std::string, std::vector<std::pair<std::string, std::string>>>> modelCache_ = {};
    std::filesystem::path dataDir_;
    SecretStore* secrets_ = nullptr;
    LogFn log_;
    HttpFn http_;
};

}  // namespace dsh::host
