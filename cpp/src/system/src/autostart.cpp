#include "dsh/system/autostart.h"
#include <windows.h>

#include <system_error>

namespace dsh::system {
namespace {

class Win32RegistryBackend final : public RegistryBackend {
public:
    bool ReadString(std::wstring_view subkey, std::wstring_view value_name, std::wstring& value,
                    bool& found) override {
        value.clear();
        found = false;
        HKEY key = nullptr;
        if (::RegOpenKeyExW(HKEY_CURRENT_USER, std::wstring(subkey).c_str(), 0,
                            KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS) {
            return true;  // 键不存在 = 未启用，不是错误
        }
        DWORD type = 0;
        DWORD bytes = 0;
        LONG status =
            ::RegQueryValueExW(key, std::wstring(value_name).c_str(), nullptr, &type, nullptr, &bytes);
        if (status == ERROR_FILE_NOT_FOUND) {
            ::RegCloseKey(key);
            return true;
        }
        if (status != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || bytes == 0 ||
            bytes % sizeof(wchar_t) != 0) {
            ::RegCloseKey(key);
            return false;
        }
        std::wstring buffer(bytes / sizeof(wchar_t), L'\0');
        status = ::RegQueryValueExW(key, std::wstring(value_name).c_str(), nullptr, &type,
                                    reinterpret_cast<LPBYTE>(buffer.data()), &bytes);
        ::RegCloseKey(key);
        if (status != ERROR_SUCCESS) {
            return false;
        }
        if (!buffer.empty() && buffer.back() == L'\0') {
            buffer.pop_back();
        }
        value = std::move(buffer);
        found = true;
        return true;
    }

    bool WriteString(std::wstring_view subkey, std::wstring_view value_name,
                     std::wstring_view value) override {
        HKEY key = nullptr;
        if (::RegCreateKeyExW(HKEY_CURRENT_USER, std::wstring(subkey).c_str(), 0, nullptr,
                              REG_OPTION_NON_VOLATILE, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &key,
                              nullptr) != ERROR_SUCCESS) {
            return false;
        }
        const DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
        const LONG status = ::RegSetValueExW(key, std::wstring(value_name).c_str(), 0, REG_SZ,
                                             reinterpret_cast<const BYTE*>(value.data()), bytes);
        ::RegCloseKey(key);
        return status == ERROR_SUCCESS;
    }

    bool DeleteValue(std::wstring_view subkey, std::wstring_view value_name) override {
        HKEY key = nullptr;
        if (::RegOpenKeyExW(HKEY_CURRENT_USER, std::wstring(subkey).c_str(), 0,
                            KEY_SET_VALUE | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS) {
            return true;
        }
        const LONG status = ::RegDeleteValueW(key, std::wstring(value_name).c_str());
        ::RegCloseKey(key);
        return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND;
    }
};

std::wstring CurrentExecutablePath() {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = ::GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return {};
        }
        if (length < buffer.size()) {
            buffer.resize(length);
            return buffer;
        }
        if (buffer.size() >= 32768) {
            return {};
        }
        buffer.resize(buffer.size() * 2);
    }
}

std::wstring EscapeForQuoted(std::wstring_view argument) {
    std::wstring escaped;
    escaped.reserve(argument.size() + 4);
    std::size_t backslashes = 0;
    for (const wchar_t character : argument) {
        if (character == L'\\') {
            ++backslashes;
            continue;
        }
        if (character == L'"') {
            escaped.append(backslashes * 2 + 1, L'\\');
            escaped.push_back(L'"');
            backslashes = 0;
            continue;
        }
        escaped.append(backslashes, L'\\');
        backslashes = 0;
        escaped.push_back(character);
    }
    escaped.append(backslashes * 2, L'\\');
    return escaped;
}

bool NeedsQuotes(std::wstring_view argument) {
    if (argument.empty()) {
        return true;
    }
    return argument.find_first_of(L" \t") != std::wstring_view::npos;
}

}  // namespace

std::wstring QuoteWindowsArgument(std::wstring_view argument, bool force_quote) {
    if (!force_quote && !NeedsQuotes(argument)) {
        return std::wstring(argument);
    }
    std::wstring quoted = L"\"";
    quoted.append(EscapeForQuoted(argument));
    quoted.push_back(L'"');
    return quoted;
}

std::wstring BuildAutoStartCommandLine(const std::filesystem::path& executable,
                                       const std::vector<std::wstring>& arguments) {
    std::wstring command = QuoteWindowsArgument(executable.wstring(), true);
    for (const std::wstring& argument : arguments) {
        command.push_back(L' ');
        command.append(QuoteWindowsArgument(argument));
    }
    return command;
}

std::shared_ptr<RegistryBackend> MakeWin32RegistryBackend() {
    return std::make_shared<Win32RegistryBackend>();
}

AutoStart::AutoStart()
    : backend_(MakeWin32RegistryBackend()), value_name_(kAutoStartValueName), executable_() {}

AutoStart::AutoStart(std::shared_ptr<RegistryBackend> backend, std::wstring value_name,
                     std::filesystem::path executable)
    : backend_(std::move(backend)), value_name_(std::move(value_name)), executable_(std::move(executable)) {}

std::filesystem::path AutoStart::ExecutablePath() const {
    if (!executable_.empty()) {
        return executable_;
    }
    const std::wstring current = CurrentExecutablePath();
    return current.empty() ? std::filesystem::path() : std::filesystem::path(current);
}

AutoStartState AutoStart::Query() const {
    AutoStartState state;
    state.target = std::wstring(L"HKEY_CURRENT_USER\\") + kRunKeyPath;
    bool found = false;
    std::wstring value;
    if (!backend_->ReadString(kRunKeyPath, value_name_, value, found)) {
        state.supported = false;
        state.reason = L"无法读取注册表 Run 项";
        return state;
    }
    state.enabled = found;
    state.command = found ? value : L"";
    return state;
}

bool AutoStart::SetEnabled(bool enabled, std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    if (enabled) {
        const std::filesystem::path executable = ExecutablePath();
        if (executable.empty()) {
            if (error != nullptr) {
                *error = "cannot resolve the current executable path";
            }
            return false;
        }
        const std::wstring command = BuildAutoStartCommandLine(executable, {});
        if (!backend_->WriteString(kRunKeyPath, value_name_, command)) {
            if (error != nullptr) {
                *error = "failed to write HKCU Run value";
            }
            return false;
        }
    } else {
        if (!backend_->DeleteValue(kRunKeyPath, value_name_)) {
            if (error != nullptr) {
                *error = "failed to delete HKCU Run value";
            }
            return false;
        }
    }

    const AutoStartState state = Query();
    if (state.enabled != enabled) {
        if (error != nullptr) {
            *error = enabled ? "registry write did not stick" : "registry value still present";
        }
        return false;
    }
    return true;
}

}  // namespace dsh::system
