#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace dsh::system {

// 默认更新源（GitHub latest release）。默认不启用：调用方必须在配置里显式给出 URL
// （例如 DSH_PET_UPDATE_API），SystemOptions.update_url 为空时 CheckForUpdate 直接返回 Disabled，
// 不发生任何网络请求。
inline constexpr wchar_t kDefaultUpdateApi[] =
    L"https://api.github.com/repos/luoqingciya/dsh-pet-ng/releases/latest";
inline constexpr wchar_t kDefaultReleasesPage[] =
    L"https://github.com/luoqingciya/dsh-pet-ng/releases/latest";

struct UpdateCheckOptions {
    std::wstring url;  // 空 = 关闭（默认）
    std::wstring user_agent = L"dsh-pet-ng-update-check";
    int timeout_ms = 8000;
};

struct UpdateCheckResult {
    enum class Kind {
        kDisabled,
        kLatest,
        kNewer,
        kError,
    };
    Kind kind = Kind::kDisabled;
    std::wstring version;  // 远端最新版本（kLatest/kNewer）
    std::wstring url;      // 下载页（kNewer）
    std::wstring message;  // kError/kDisabled 的诊断
};

// 只允许 https，或回环地址上的 http（测试/自建源）。
bool IsAllowedUpdateUrl(std::wstring_view url);

// v1.2.3 / 1.2.3-beta.1 的前三段数字；不合法返回 nullopt。
std::optional<std::array<unsigned, 3>> ParseVersionCore(std::wstring_view raw);
bool IsPrereleaseVersion(std::wstring_view raw);
// >0 表示 a 比 b 新；预发布同数字段视为更旧；解析失败按最旧处理。
int CompareVersions(std::wstring_view a, std::wstring_view b);

struct LatestRelease {
    std::wstring version;
    std::wstring url;
};

// 兼容 GitHub 形状（tag_name/html_url）与简化形状（version/url）；draft/prerelease 忽略。
// 不合法 JSON 或缺少版本号返回 nullopt。
std::optional<LatestRelease> ParseLatestReleaseJson(std::string_view body, std::wstring_view fallback_url);

struct HttpResponse {
    bool ok = false;
    unsigned status = 0;
    std::string body;
    std::string error;
};

// 便于单测注入；真实实现是 WinHTTP。
class HttpClient {
public:
    virtual ~HttpClient() = default;
    virtual HttpResponse Get(const std::wstring& url, const std::wstring& user_agent, int timeout_ms) = 0;
};

std::shared_ptr<HttpClient> MakeWinHttpClient();

// 只读检查：写日志/通知的行为由调用方决定，本函数绝不替换文件。
UpdateCheckResult CheckForUpdate(std::wstring_view current_version, const UpdateCheckOptions& options,
                                 HttpClient* client = nullptr);

}  // namespace dsh::system
