#include "balance_client.hpp"

#include <chrono>
#include <cmath>
#include <ctime>

#include "jsonc.hpp"

namespace dsh::host {
namespace {

struct ProviderDef {
    std::string id;
    std::string keyRef;  // 空串 = 无密钥路由（账号）
    std::string shape;
};

const std::vector<ProviderDef>& Providers() {
    static const std::vector<ProviderDef> kProviders = {
        {"opencode-go", "OPENCODE_GO_API_KEY", "windows"},
        {"commandcode", "COMMANDCODE_API_KEY", "windows"},
        {"deepseek-official", "DEEPSEEK_API_KEY", "money"},
        {"deepseek-account", "", "money"},
    };
    return kProviders;
}

Json Failed(const std::string& provider, const std::string& reason) {
    Json out = Json::object();
    out["ok"] = false;
    out["provider"] = provider;
    out["reason"] = reason;
    return out;
}

Json FailedWithMessage(const std::string& provider, const std::string& reason, const std::string& message) {
    Json out = Failed(provider, reason);
    out["message"] = message;
    return out;
}

// 高峰/低谷计价档位（北京时间）：工作日 9:00–12:00、14:00–18:00 为高峰，周末全天低谷
std::string DeepseekPricingTier() {
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    const std::time_t beijing = now + 8 * 3600;
    std::tm local{};
#ifdef _WIN32
    gmtime_s(&local, &beijing);
#else
    gmtime_r(&beijing, &local);
#endif
    const int weekday = local.tm_wday;  // 0 = 周日
    const int hour = local.tm_hour;
    if (weekday == 0 || weekday == 6)
        return "idle";
    return (hour >= 9 && hour < 12) || (hour >= 14 && hour < 18) ? "peak" : "idle";
}

Json FetchDeepseekOfficial(const ProviderDef& def, const std::string& key, const HttpFn& http) {
    std::map<std::string, std::string> headers;
    headers["authorization"] = "Bearer " + key;
    const LlmHttpResponse response = http("https://api.deepseek.com/user/balance", headers, "", 10000);
    if (!response.error.empty())
        return FailedWithMessage(def.id, "fetch-error", response.error);
    if (response.status != 200) {
        return FailedWithMessage(def.id, "fetch-error",
                                 "deepseek balance HTTP " + std::to_string(response.status));
    }
    const std::optional<Json> parsed = ParseJson(response.body);
    if (!parsed.has_value() || !parsed->is_object()) {
        return FailedWithMessage(def.id, "fetch-error", "dsh-petNG: deepseek balance 响应不是 JSON 对象");
    }
    const auto infos = parsed->find("balance_infos");
    if (infos == parsed->end() || !infos->is_array() || infos->empty()) {
        return FailedWithMessage(def.id, "fetch-error", "dsh-petNG: deepseek balance 响应缺少 balance_infos");
    }
    const Json& first = infos->front();
    if (!first.is_object()) {
        return FailedWithMessage(def.id, "fetch-error", "dsh-petNG: deepseek balance 响应格式不符");
    }
    const auto readString = [&first](const char* name, const char* fallback) {
        const auto it = first.find(name);
        if (it == first.end())
            return std::string(fallback);
        if (it->is_string())
            return it->get<std::string>();
        if (it->is_number())
            return it->dump();
        return std::string(fallback);
    };
    Json data = Json::object();
    data["currency"] = readString("currency", "currency");
    data["total"] = readString("total_balance", "total_balance");
    data["granted"] = readString("granted_balance", "granted_balance");
    data["toppedUp"] = readString("topped_up_balance", "topped_up_balance");
    data["fullBalance"] = "20";
    data["tier"] = DeepseekPricingTier();

    Json out = Json::object();
    out["ok"] = true;
    out["provider"] = def.id;
    out["shape"] = def.shape;
    out["data"] = std::move(data);
    return out;
}

}  // namespace

Json QueryBalance(const std::string& provider, const KeyResolver& resolveKey, const HttpFn& http) {
    const ProviderDef* def = nullptr;
    for (const ProviderDef& candidate : Providers()) {
        if (candidate.id == provider) {
            def = &candidate;
            break;
        }
    }
    if (def == nullptr)
        return Failed(provider, "unsupported");

    // 账号路由没有 API Key：本构建没有账号服务 → 明确报缺账号服务（不伪造数字）
    if (def->keyRef.empty()) {
        return FailedWithMessage(provider, "credential-missing", "缺少账号服务（" + provider + "）");
    }

    std::string key;
    if (resolveKey)
        key = resolveKey(def->keyRef);
    if (key.empty())
        return FailedWithMessage(provider, "credential-missing", "缺少凭证 " + def->keyRef);

    if (provider == "deepseek-official")
        return FetchDeepseekOfficial(*def, key, http);

    // opencode-go / commandcode 的三窗口用量解析尚未移植（M7 补齐）：显式 fetch-error，不伪造 0%
    return FailedWithMessage(provider, "fetch-error", "余额查询未在本构建实现（" + provider + "）");
}

}  // namespace dsh::host
