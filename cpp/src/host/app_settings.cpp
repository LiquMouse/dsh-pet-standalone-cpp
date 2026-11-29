#include "app_settings.hpp"

#include <chrono>
#include <utility>

#ifdef _WIN32
#include <windows.h>

#include <winhttp.h>
#endif

#include "jsonc.hpp"
#include "paths.hpp"
#include "utf8.hpp"

namespace dsh::host {
namespace {

constexpr int kModelListTimeoutMs = 8000;
constexpr std::int64_t kModelCacheMs = 5 * 60 * 1000;

// 内置端点（endpoints 缺失/损坏时的兜底，也是首次启动的初始值）：地址写死、模型清单尽量留空
std::vector<AppEndpoint> DefaultEndpoints() {
    return {
        {"deepseek-official",
         "DeepSeek 官方",
         "https://api.deepseek.com/v1",
         "DEEPSEEK_API_KEY",
         {"deepseek-flash", "deepseek-v4-pro"},
         true},
        {"ollama", "Ollama（本机）", "http://127.0.0.1:11434/v1", "", {}, false},
        {"openai", "OpenAI", "https://api.openai.com/v1", "OPENAI_API_KEY", {}, false},
        {"dashscope",
         "阿里云百炼（通义千问）",
         "https://dashscope.aliyuncs.com/compatible-mode/v1",
         "DASHSCOPE_API_KEY",
         {"qwen-plus", "qwen-max", "qwen-long"},
         false},
        {"custom", "自定义（OpenAI 兼容）", "", "CUSTOM_API_KEY", {}, false},
    };
}

std::string TrimBase(std::string url) {
    while (!url.empty() && url.back() == '/')
        url.pop_back();
    return url;
}

std::string JsonString(const Json& object, const char* key, const std::string& fallback) {
    if (!object.is_object())
        return fallback;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_string())
        return fallback;
    return TrimAscii(it->get<std::string>());
}

}  // namespace

namespace {

#ifdef _WIN32
std::wstring Utf8ToWide(const std::string& text) {
    if (text.empty())
        return std::wstring();
    const int length =
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0)
        return std::wstring();
    std::wstring out(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(), length);
    return out;
}

std::string WideToUtf8(const std::wstring& text) {
    if (text.empty())
        return std::string();
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr,
                                           0, nullptr, nullptr);
    if (length <= 0)
        return std::string();
    std::string out(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(), length, nullptr,
                        nullptr);
    return out;
}
#endif

}  // namespace

LlmHttpResponse DefaultHttp(const std::string& url, const std::map<std::string, std::string>& headers,
                            const std::string& body, int timeoutMs) {
    LlmHttpResponse out;
#ifdef _WIN32
    // 走系统 WinHTTP（同时覆盖 http 与 https）：本机 Ollama 与云端 OpenAI 兼容端点共用一条实现，
    // 不需要为 TLS 额外引入 OpenSSL，也不依赖 cpp-httplib 的编译期特性。
    const std::wstring wideUrl = Utf8ToWide(url);
    URL_COMPONENTS components{};
    components.dwStructSize = sizeof(components);
    wchar_t hostBuffer[512] = {0};
    wchar_t pathBuffer[4096] = {0};
    components.lpszHostName = hostBuffer;
    components.dwHostNameLength = 512;
    components.lpszUrlPath = pathBuffer;
    components.dwUrlPathLength = 4096;
    components.dwSchemeLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wideUrl.c_str(), static_cast<DWORD>(wideUrl.size()), 0, &components)) {
        out.error = "unsupported url";
        return out;
    }
    const std::wstring host(components.lpszHostName, components.dwHostNameLength);
    std::wstring path(components.lpszUrlPath, components.dwUrlPathLength);
    if (path.empty())
        path = L"/";

    HINTERNET session = WinHttpOpen(L"dsh-petNG/2.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == nullptr) {
        out.error = "WinHttpOpen failed";
        return out;
    }
    WinHttpSetTimeouts(session, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    HINTERNET connection = WinHttpConnect(session, host.c_str(), components.nPort, 0);
    if (connection == nullptr) {
        WinHttpCloseHandle(session);
        out.error = "WinHttpConnect failed";
        return out;
    }
    const DWORD flags = components.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    const wchar_t* method = body.empty() ? L"GET" : L"POST";
    HINTERNET request = WinHttpOpenRequest(connection, method, path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (request == nullptr) {
        WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);
        out.error = "WinHttpOpenRequest failed";
        return out;
    }
    std::wstring headerText;
    for (const auto& [name, value] : headers) {
        headerText += Utf8ToWide(name) + L": " + Utf8ToWide(value) + L"\r\n";
    }
    const BOOL sent =
        WinHttpSendRequest(request, headerText.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headerText.c_str(),
                           headerText.empty() ? 0 : static_cast<DWORD>(headerText.size()),
                           body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
                           static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0);
    if (!sent) {
        out.error = "WinHttpSendRequest failed";
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);
        return out;
    }
    if (!WinHttpReceiveResponse(request, nullptr)) {
        out.error = "WinHttpReceiveResponse failed";
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);
        return out;
    }
    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
    out.status = static_cast<int>(statusCode);
    std::string responseBody;
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request, &available) || available == 0)
            break;
        std::string chunk(available, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(request, chunk.data(), available, &read) || read == 0)
            break;
        chunk.resize(read);
        responseBody += chunk;
        if (responseBody.size() > 8u * 1024u * 1024u)
            break;
    }
    out.body = std::move(responseBody);
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return out;
#else
    (void)url;
    (void)headers;
    (void)body;
    (void)timeoutMs;
    out.error = "no HTTP transport in this build";
    return out;
#endif
}

AppSettings::AppSettings(std::filesystem::path dataDir, SecretStore* secrets, LogFn log, HttpFn http)
    : dataDir_(std::move(dataDir)), secrets_(secrets), log_(std::move(log)), http_(std::move(http)) {}

Json AppSettings::ReadAppConfig() {
    Json out = Json::object();
    out["version"] = 1;
    out["provider"] = "deepseek-official";
    out["model"] = "deepseek-flash";
    out["balanceProvider"] = "";
    out["updateCheck"] = true;

    const std::optional<Json> parsed = ReadJsoncFile(AppConfigFile(dataDir_));
    Json endpointsJson = Json::array();
    std::vector<AppEndpoint> endpoints = DefaultEndpoints();
    if (parsed.has_value()) {
        const std::string provider = JsonString(*parsed, "provider", "");
        const std::string model = JsonString(*parsed, "model", "");
        if (!provider.empty())
            out["provider"] = provider;
        if (!model.empty())
            out["model"] = model;
        out["balanceProvider"] = JsonString(*parsed, "balanceProvider", "");
        const auto updateCheck = parsed->find("updateCheck");
        if (updateCheck != parsed->end() && updateCheck->is_boolean())
            out["updateCheck"] = updateCheck->get<bool>();
        const auto rawEndpoints = parsed->find("endpoints");
        if (rawEndpoints != parsed->end() && rawEndpoints->is_array()) {
            std::vector<AppEndpoint> custom;
            for (const Json& item : *rawEndpoints) {
                if (!item.is_object())
                    continue;
                AppEndpoint endpoint;
                endpoint.id = JsonString(item, "id", "");
                if (endpoint.id.empty())
                    continue;
                endpoint.name = JsonString(item, "name", endpoint.id);
                endpoint.baseUrl = JsonString(item, "baseUrl", "");
                endpoint.apiKeyRef = JsonString(item, "apiKeyRef", "");
                const auto models = item.find("models");
                if (models != item.end() && models->is_array()) {
                    for (const Json& name : *models) {
                        if (name.is_string() && !name.get<std::string>().empty())
                            endpoint.models.push_back(name.get<std::string>());
                    }
                }
                const auto thinking = item.find("thinking");
                endpoint.thinkingOff =
                    thinking != item.end() && thinking->is_string() && thinking->get<std::string>() == "off";
                custom.push_back(std::move(endpoint));
            }
            if (!custom.empty())
                endpoints = std::move(custom);
        }
    }
    for (const AppEndpoint& endpoint : endpoints) {
        Json item = Json::object();
        item["id"] = endpoint.id;
        item["name"] = endpoint.name;
        item["baseUrl"] = endpoint.baseUrl;
        item["apiKeyRef"] = endpoint.apiKeyRef;
        Json models = Json::array();
        for (const std::string& name : endpoint.models)
            models.push_back(name);
        item["models"] = std::move(models);
        if (endpoint.thinkingOff)
            item["thinking"] = "off";
        endpointsJson.push_back(std::move(item));
    }
    out["endpoints"] = std::move(endpointsJson);
    return out;
}

std::vector<AppEndpoint> AppSettings::Endpoints() {
    std::vector<AppEndpoint> out;
    const Json config = ReadAppConfig();
    const auto raw = config.find("endpoints");
    if (raw == config.end() || !raw->is_array())
        return out;
    for (const Json& item : *raw) {
        AppEndpoint endpoint;
        endpoint.id = JsonString(item, "id", "");
        if (endpoint.id.empty())
            continue;
        endpoint.name = JsonString(item, "name", endpoint.id);
        endpoint.baseUrl = JsonString(item, "baseUrl", "");
        endpoint.apiKeyRef = JsonString(item, "apiKeyRef", "");
        const auto models = item.find("models");
        if (models != item.end() && models->is_array()) {
            for (const Json& name : *models) {
                if (name.is_string())
                    endpoint.models.push_back(name.get<std::string>());
            }
        }
        const auto thinking = item.find("thinking");
        endpoint.thinkingOff =
            thinking != item.end() && thinking->is_string() && thinking->get<std::string>() == "off";
        out.push_back(std::move(endpoint));
    }
    return out;
}

std::optional<AppEndpoint> AppSettings::EndpointOf(const std::string& providerId) {
    for (const AppEndpoint& endpoint : Endpoints()) {
        if (endpoint.id == providerId)
            return endpoint;
    }
    return std::nullopt;
}

std::string AppSettings::Provider() {
    const Json config = ReadAppConfig();
    return JsonString(config, "provider", "");
}

std::string AppSettings::Model() {
    const Json config = ReadAppConfig();
    return JsonString(config, "model", "");
}

std::string AppSettings::BalanceProvider() {
    const Json config = ReadAppConfig();
    return JsonString(config, "balanceProvider", "");
}

std::string AppSettings::SecretFor(const std::string& apiKeyRef) {
    if (secrets_ == nullptr || apiKeyRef.empty())
        return std::string();
    return secrets_->Get(apiKeyRef);
}

Json AppSettings::ProvidersJson() {
    Json providers = Json::array();
    for (const AppEndpoint& endpoint : Endpoints()) {
        Json models = Json::array();
        std::vector<std::string> names = endpoint.models;
        // 没有密钥就不发网络请求：旧版 /models 在无凭证时返回静态目录（夹具 models.json 就是这形状），
        // 而这里的请求在不可达端点上会一直等到超时（实测启动被拖慢 11.9s）。
        const std::string probe_key = SecretFor(endpoint.apiKeyRef);
        if (names.empty() && !endpoint.baseUrl.empty() && !probe_key.empty()) {
            // 显式配了清单就以配置为准；否则向端点现拉（失败只让它空着，不拖垮整张清单）
            std::map<std::string, std::string> headers;
            headers["authorization"] = "Bearer " + probe_key;
            const LlmHttpResponse response =
                http_(TrimBase(endpoint.baseUrl) + "/models", headers, "", kModelListTimeoutMs);
            if (response.status == 200) {
                const std::optional<Json> parsed = ParseJson(response.body);
                if (parsed.has_value() && parsed->is_object()) {
                    const auto data = parsed->find("data");
                    if (data != parsed->end() && data->is_array()) {
                        for (const Json& item : *data) {
                            if (item.is_object()) {
                                const std::string id = JsonString(item, "id", "");
                                if (!id.empty())
                                    names.push_back(id);
                            }
                        }
                    }
                }
            }
        }
        for (const std::string& name : names) {
            Json model = Json::object();
            model["id"] = name;
            model["name"] = name;
            models.push_back(std::move(model));
        }
        Json provider = Json::object();
        provider["id"] = endpoint.id;
        provider["name"] = endpoint.name.empty() ? endpoint.id : endpoint.name;
        provider["models"] = std::move(models);
        providers.push_back(std::move(provider));
    }
    Json out = Json::object();
    out["providers"] = std::move(providers);
    return out;
}

GenerateResult AppSettings::Generate(const ModelRef& selection, const std::string& system,
                                     const std::vector<ChatMessage>& messages, int timeoutMs) {
    GenerateResult result;
    if (selection.provider.empty() || selection.model.empty()) {
        result.reason = "provider-missing";
        result.message = "当前对话未配置模型";
        return result;
    }
    const std::optional<AppEndpoint> endpoint = EndpointOf(selection.provider);
    if (!endpoint.has_value() || endpoint->baseUrl.empty()) {
        result.reason = "provider-missing";
        result.message = "当前对话未配置模型";
        return result;
    }

    Json payload = Json::object();
    payload["model"] = selection.model;
    Json jsonMessages = Json::array();
    if (!system.empty()) {
        Json item = Json::object();
        item["role"] = "system";
        item["content"] = system;
        jsonMessages.push_back(std::move(item));
    }
    for (const ChatMessage& message : messages) {
        Json item = Json::object();
        item["role"] = message.role;
        item["content"] = message.content;
        jsonMessages.push_back(std::move(item));
    }
    payload["messages"] = std::move(jsonMessages);
    payload["temperature"] = 1;
    payload["stream"] = false;

    std::map<std::string, std::string> headers;
    headers["content-type"] = "application/json";
    const std::string key = SecretFor(endpoint->apiKeyRef);
    // 需要密钥的端点没有密钥：**发请求之前**就按旧版文案失败。发出去只会拿到 401/403，
    // 文案对不上契约（chat-post 夹具要求 message == 缺少 API Key：<ref>（设置页「本地服务」里填写））。
    if (!endpoint->apiKeyRef.empty() && key.empty()) {
        result.reason = "generate-error";
        result.message = "缺少 API Key：" + endpoint->apiKeyRef + "（设置页「本地服务」里填写）";
        return result;
    }
    if (!key.empty())
        headers["authorization"] = "Bearer " + key;

    const LlmHttpResponse response =
        http_(TrimBase(endpoint->baseUrl) + "/chat/completions", headers, payload.dump(), timeoutMs);
    if (!response.error.empty()) {
        result.reason = "generate-error";
        result.message = response.error;
        return result;
    }
    if (response.status != 200) {
        result.reason = "generate-error";
        result.message = "HTTP " + std::to_string(response.status);
        const std::optional<Json> errorBody = ParseJson(response.body);
        if (errorBody.has_value() && errorBody->is_object()) {
            const auto error = errorBody->find("error");
            if (error != errorBody->end() && error->is_object()) {
                const std::string message = JsonString(*error, "message", "");
                if (!message.empty())
                    result.message += ": " + message;
            }
        }
        return result;
    }
    const std::optional<Json> parsed = ParseJson(response.body);
    if (!parsed.has_value() || !parsed->is_object()) {
        result.reason = "generate-error";
        result.message = "模型未返回文本";
        return result;
    }
    std::string text;
    const auto choices = parsed->find("choices");
    if (choices != parsed->end() && choices->is_array() && !choices->empty()) {
        const Json& first = choices->front();
        const auto message = first.find("message");
        if (message != first.end() && message->is_object()) {
            text = JsonString(*message, "content", "");
        }
    }
    text = TrimAscii(text);
    if (text.empty()) {
        result.reason = "generate-error";
        result.message = "模型未返回文本";
        return result;
    }
    result.ok = true;
    result.text = std::move(text);
    return result;
}

}  // namespace dsh::host
