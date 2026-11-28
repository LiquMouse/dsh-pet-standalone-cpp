#include "dsh/system/update_check.h"
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cwchar>
#include <cwctype>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <winhttp.h>

#include <nlohmann/json.hpp>

#include "dsh/common/utf8.h"

namespace dsh::system {
namespace {

std::wstring Trim(std::wstring_view text) {
    const auto is_space = [](wchar_t character) {
        return character == L' ' || character == L'\t' || character == L'\r' || character == L'\n';
    };
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && is_space(text[begin])) {
        ++begin;
    }
    while (end > begin && is_space(text[end - 1])) {
        --end;
    }
    return std::wstring(text.substr(begin, end - begin));
}

std::wstring ToLower(std::wstring_view text) {
    std::wstring lowered(text);
    for (wchar_t& character : lowered) {
        character = static_cast<wchar_t>(std::towlower(character));
    }
    return lowered;
}

bool IsLoopbackHost(std::wstring_view host) {
    const std::wstring lowered = ToLower(host);
    return lowered == L"localhost" || lowered == L"127.0.0.1" || lowered == L"[::1]" || lowered == L"::1";
}

std::wstring HostOf(std::wstring_view authority) {
    if (authority.empty()) {
        return {};
    }
    if (authority.front() == L'[') {
        const std::size_t closing = authority.find(L']');
        if (closing == std::wstring_view::npos) {
            return {};
        }
        return std::wstring(authority.substr(0, closing + 1));
    }
    const std::size_t colon = authority.find(L':');
    return std::wstring(colon == std::wstring_view::npos ? authority : authority.substr(0, colon));
}

std::string Win32ErrorMessage(const char* what, DWORD code) {
    return std::string(what) + " failed with error " + std::to_string(code);
}

class WinHttpClient final : public HttpClient {
public:
    HttpResponse Get(const std::wstring& url, const std::wstring& user_agent, int timeout_ms) override {
        HttpResponse response;
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        wchar_t host[256] = {};
        wchar_t path[2048] = {};
        wchar_t extra[512] = {};
        parts.lpszHostName = host;
        parts.dwHostNameLength = static_cast<DWORD>(std::size(host));
        parts.lpszUrlPath = path;
        parts.dwUrlPathLength = static_cast<DWORD>(std::size(path));
        parts.lpszExtraInfo = extra;
        parts.dwExtraInfoLength = static_cast<DWORD>(std::size(extra));

        if (::WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &parts) == FALSE) {
            response.error = Win32ErrorMessage("WinHttpCrackUrl", ::GetLastError());
            return response;
        }

        // 回环地址强制直连，避免系统代理把测试/本地源拦掉；其余走系统代理设置。
        const DWORD access_type =
            IsLoopbackHost(host) ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_DEFAULT_PROXY;
        HINTERNET session =
            ::WinHttpOpen(user_agent.c_str(), access_type, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (session == nullptr) {
            response.error = Win32ErrorMessage("WinHttpOpen", ::GetLastError());
            return response;
        }
        ::WinHttpSetTimeouts(session, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

        std::wstring target(path, parts.dwUrlPathLength);
        if (parts.dwExtraInfoLength > 0) {
            target.append(extra, parts.dwExtraInfoLength);
        }
        if (target.empty()) {
            target = L"/";
        }

        HINTERNET connection = ::WinHttpConnect(session, host, parts.nPort, 0);
        if (connection == nullptr) {
            response.error = Win32ErrorMessage("WinHttpConnect", ::GetLastError());
            ::WinHttpCloseHandle(session);
            return response;
        }

        const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
        HINTERNET request =
            ::WinHttpOpenRequest(connection, L"GET", target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                 WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
        if (request == nullptr) {
            response.error = Win32ErrorMessage("WinHttpOpenRequest", ::GetLastError());
            ::WinHttpCloseHandle(connection);
            ::WinHttpCloseHandle(session);
            return response;
        }

        const wchar_t headers[] = L"Accept: application/vnd.github+json\r\n";
        if (::WinHttpSendRequest(request, headers, static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0,
                                 0) == FALSE) {
            response.error = Win32ErrorMessage("WinHttpSendRequest", ::GetLastError());
        } else if (::WinHttpReceiveResponse(request, nullptr) == FALSE) {
            response.error = Win32ErrorMessage("WinHttpReceiveResponse", ::GetLastError());
        } else {
            DWORD status = 0;
            DWORD status_size = sizeof(status);
            if (::WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                      WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                                      WINHTTP_NO_HEADER_INDEX) == FALSE) {
                response.error = Win32ErrorMessage("WinHttpQueryHeaders", ::GetLastError());
            } else {
                response.status = status;
                for (;;) {
                    DWORD available = 0;
                    if (::WinHttpQueryDataAvailable(request, &available) == FALSE) {
                        response.error = Win32ErrorMessage("WinHttpQueryDataAvailable", ::GetLastError());
                        break;
                    }
                    if (available == 0) {
                        response.ok = true;
                        break;
                    }
                    std::string chunk(available, '\0');
                    DWORD read = 0;
                    if (::WinHttpReadData(request, chunk.data(), available, &read) == FALSE) {
                        response.error = Win32ErrorMessage("WinHttpReadData", ::GetLastError());
                        break;
                    }
                    response.body.append(chunk.data(), read);
                }
            }
        }

        ::WinHttpCloseHandle(request);
        ::WinHttpCloseHandle(connection);
        ::WinHttpCloseHandle(session);
        return response;
    }
};

}  // namespace

bool IsAllowedUpdateUrl(std::wstring_view url) {
    const std::wstring trimmed = Trim(url);
    if (trimmed.empty()) {
        return false;
    }
    if (trimmed.find_first_of(L" \t\r\n") != std::wstring::npos) {
        return false;
    }
    const std::wstring lowered = ToLower(trimmed);

    constexpr std::wstring_view kHttps = L"https://";
    constexpr std::wstring_view kHttp = L"http://";
    std::wstring_view rest;
    bool require_loopback = false;
    if (lowered.rfind(kHttps, 0) == 0) {
        rest = std::wstring_view(lowered).substr(kHttps.size());
    } else if (lowered.rfind(kHttp, 0) == 0) {
        rest = std::wstring_view(lowered).substr(kHttp.size());
        require_loopback = true;
    } else {
        return false;
    }
    if (rest.empty()) {
        return false;
    }
    const std::size_t end = rest.find_first_of(L"/?#");
    const std::wstring authority(rest.substr(0, end));
    if (authority.empty() || authority.front() == L'@') {
        return false;
    }
    const std::wstring host = HostOf(authority);
    if (host.empty()) {
        return false;
    }
    return require_loopback ? IsLoopbackHost(host) : true;
}

std::optional<std::array<unsigned, 3>> ParseVersionCore(std::wstring_view raw) {
    std::wstring text = Trim(raw);
    if (!text.empty() && (text.front() == L'v' || text.front() == L'V')) {
        text.erase(text.begin());
    }
    std::array<unsigned, 3> core{};
    std::size_t position = 0;
    for (std::size_t index = 0; index < core.size(); ++index) {
        if (index > 0) {
            if (position >= text.size() || text[position] != L'.') {
                return std::nullopt;
            }
            ++position;
        }
        if (position >= text.size() || !std::iswdigit(text[position])) {
            return std::nullopt;
        }
        unsigned value = 0;
        while (position < text.size() && std::iswdigit(text[position]) != 0) {
            const unsigned digit = static_cast<unsigned>(text[position] - L'0');
            if (value > (1000000u - digit) / 10u) {
                return std::nullopt;
            }
            value = value * 10u + digit;
            ++position;
        }
        core[index] = value;
    }
    return core;
}

bool IsPrereleaseVersion(std::wstring_view raw) {
    const std::wstring text = Trim(raw);
    if (text.empty()) {
        return false;
    }
    const std::wstring_view view =
        (text.front() == L'v' || text.front() == L'V') ? std::wstring_view(text).substr(1) : text;
    const std::size_t dash = view.find(L'-');
    if (dash == std::wstring_view::npos) {
        return false;
    }
    return ParseVersionCore(view.substr(0, dash)).has_value();
}

int CompareVersions(std::wstring_view a, std::wstring_view b) {
    const auto core_a = ParseVersionCore(a);
    const auto core_b = ParseVersionCore(b);
    if (!core_a && !core_b) {
        return 0;
    }
    if (!core_a) {
        return -1;
    }
    if (!core_b) {
        return 1;
    }
    for (std::size_t index = 0; index < core_a->size(); ++index) {
        if ((*core_a)[index] != (*core_b)[index]) {
            return (*core_a)[index] < (*core_b)[index] ? -1 : 1;
        }
    }
    const bool pre_a = IsPrereleaseVersion(a);
    const bool pre_b = IsPrereleaseVersion(b);
    if (pre_a == pre_b) {
        return 0;
    }
    return pre_a ? -1 : 1;
}

std::optional<LatestRelease> ParseLatestReleaseJson(std::string_view body, std::wstring_view fallback_url) {
    nlohmann::json parsed = nlohmann::json::parse(body.begin(), body.end(), nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return std::nullopt;
    }
    const auto flag_is_true = [&parsed](const char* key) {
        const auto it = parsed.find(key);
        return it != parsed.end() && it->is_boolean() && it->get<bool>();
    };
    if (flag_is_true("draft") || flag_is_true("prerelease")) {
        return std::nullopt;
    }

    std::string version_utf8;
    for (const char* key : {"tag_name", "version"}) {
        const auto it = parsed.find(key);
        if (it != parsed.end() && it->is_string()) {
            version_utf8 = it->get<std::string>();
            break;
        }
    }
    if (version_utf8.empty()) {
        return std::nullopt;
    }
    std::wstring version = dsh::common::WideFromUtf8(version_utf8);
    version = Trim(version);
    if (!version.empty() && (version.front() == L'v' || version.front() == L'V')) {
        version.erase(version.begin());
    }
    if (!ParseVersionCore(version)) {
        return std::nullopt;
    }

    std::string url_utf8;
    for (const char* key : {"html_url", "url"}) {
        const auto it = parsed.find(key);
        if (it != parsed.end() && it->is_string()) {
            url_utf8 = it->get<std::string>();
            break;
        }
    }
    LatestRelease release;
    release.version = version;
    std::wstring page;
    if (!url_utf8.empty()) {
        page = Trim(dsh::common::WideFromUtf8(url_utf8));
    }
    const std::wstring lowered = ToLower(page);
    if (lowered.rfind(L"https://", 0) == 0 || lowered.rfind(L"http://", 0) == 0) {
        release.url = page;
    } else {
        release.url = std::wstring(fallback_url);
    }
    return release;
}

std::shared_ptr<HttpClient> MakeWinHttpClient() {
    return std::make_shared<WinHttpClient>();
}

UpdateCheckResult CheckForUpdate(std::wstring_view current_version, const UpdateCheckOptions& options,
                                 HttpClient* client) {
    UpdateCheckResult result;
    const std::wstring url = Trim(options.url);
    if (url.empty()) {
        result.kind = UpdateCheckResult::Kind::kDisabled;
        result.message = L"update check disabled: no url configured";
        return result;
    }
    if (!IsAllowedUpdateUrl(url)) {
        result.kind = UpdateCheckResult::Kind::kError;
        result.message = L"update url rejected: only https or loopback http is allowed";
        return result;
    }

    std::shared_ptr<HttpClient> owned_client;
    if (client == nullptr) {
        owned_client = MakeWinHttpClient();
        client = owned_client.get();
    }

    const HttpResponse response = client->Get(url, options.user_agent, options.timeout_ms);
    if (!response.ok) {
        result.kind = UpdateCheckResult::Kind::kError;
        result.message = dsh::common::WideFromUtf8(response.error);
        return result;
    }
    if (response.status < 200 || response.status >= 300) {
        result.kind = UpdateCheckResult::Kind::kError;
        result.message = L"update endpoint returned HTTP " + std::to_wstring(response.status);
        return result;
    }

    const auto latest = ParseLatestReleaseJson(response.body, kDefaultReleasesPage);
    if (!latest) {
        result.kind = UpdateCheckResult::Kind::kError;
        result.message = L"unrecognized update response";
        return result;
    }

    result.version = latest->version;
    result.url = latest->url;
    result.kind = CompareVersions(latest->version, current_version) > 0 ? UpdateCheckResult::Kind::kNewer
                                                                        : UpdateCheckResult::Kind::kLatest;
    return result;
}

}  // namespace dsh::system
