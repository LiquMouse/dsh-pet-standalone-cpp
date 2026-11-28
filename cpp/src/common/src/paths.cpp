#include "dsh/common/paths.h"
#include <windows.h>

#include <system_error>
#include <utility>
#include <vector>

#include "dsh/common/utf8.h"

namespace dsh::common {
namespace {

std::optional<std::wstring> GetEnvironmentVariableWide(const wchar_t* name) {
    const DWORD required = ::GetEnvironmentVariableW(name, nullptr, 0);
    if (required == 0) {
        return std::nullopt;  // 未设置或空值，两者都按未设置处理
    }
    std::wstring value(static_cast<std::size_t>(required), L'\0');
    const DWORD written = ::GetEnvironmentVariableW(name, value.data(), required);
    if (written == 0 || written >= required) {
        return std::nullopt;
    }
    value.resize(static_cast<std::size_t>(written));
    return value;
}

std::filesystem::path AbsoluteIfRelative(std::filesystem::path path) {
    if (path.is_relative()) {
        std::error_code error;
        const auto absolute = std::filesystem::absolute(path, error);
        if (!error) {
            return absolute;
        }
    }
    return path;
}

std::filesystem::path DefaultAppDataDirectory(const std::filesystem::path& userProfile) {
    if (auto appData = GetEnvironmentVariableWide(L"APPDATA")) {
        return std::filesystem::path(*appData);
    }
    return userProfile / L"AppData" / L"Roaming";
}

}  // namespace

const char* DataRootKindName(DataRootKind kind) {
    switch (kind) {
        case DataRootKind::kExplicit:
            return "explicit";
        case DataRootKind::kEnvironment:
            return "dsh-home-env";
        case DataRootKind::kExecutableData:
            return "exe-data";
        case DataRootKind::kAppData:
            return "appdata";
        case DataRootKind::kUserHome:
            return "user-home";
    }
    return "unknown";
}

std::optional<std::string> EnvironmentVariableUtf8(const wchar_t* name) {
    const auto wide = GetEnvironmentVariableWide(name);
    if (!wide) {
        return std::nullopt;
    }
    std::string utf8;
    if (!TryUtf8FromWide(*wide, utf8)) {
        return std::nullopt;
    }
    return utf8;
}

std::filesystem::path UserProfileDirectory() {
    if (auto profile = GetEnvironmentVariableWide(L"USERPROFILE")) {
        return std::filesystem::path(*profile);
    }
    const auto drive = GetEnvironmentVariableWide(L"HOMEDRIVE");
    const auto path = GetEnvironmentVariableWide(L"HOMEPATH");
    if (drive && path) {
        return std::filesystem::path(*drive + *path);
    }
    std::error_code error;
    const auto temp = std::filesystem::temp_directory_path(error);
    return error ? std::filesystem::path(L".") : temp;
}

std::filesystem::path ExecutableDirectory() {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = ::GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return {};
        }
        if (length < buffer.size()) {
            buffer.resize(length);
            break;
        }
        if (buffer.size() >= 32768) {
            return {};
        }
        buffer.resize(buffer.size() * 2);
    }
    return std::filesystem::path(buffer).parent_path();
}

bool IsWritableDirectory(const std::filesystem::path& directory) {
    std::error_code error;
    if (!std::filesystem::is_directory(directory, error) || error) {
        return false;
    }
    const auto probe = directory / (L".write-probe-" + std::to_wstring(::GetCurrentProcessId()));
    const HANDLE handle = ::CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    const char payload[] = "dsh-pet-ng write probe";
    ::WriteFile(handle, payload, static_cast<DWORD>(sizeof(payload) - 1), &written, nullptr);
    ::CloseHandle(handle);
    return true;
}

bool EnsureWritableDirectory(const std::filesystem::path& directory) {
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) {
        return false;
    }
    return IsWritableDirectory(directory);
}

std::filesystem::path ResolveDshHome(const std::optional<std::string>& dshHomeEnv,
                                     const std::filesystem::path& userProfile) {
    if (dshHomeEnv && !dshHomeEnv->empty()) {
        return AbsoluteIfRelative(PathFromUtf8(*dshHomeEnv));
    }
    return userProfile / L".dsh";
}

DataRoot ResolveDataRoot(const DataRootRequest& request) {
    const auto ensure =
        request.ensureWritableDirectory ? request.ensureWritableDirectory : &EnsureWritableDirectory;
    const auto make_root = [](const std::filesystem::path& home, DataRootKind kind) {
        DataRoot root;
        root.dshHome = AbsoluteIfRelative(home);
        root.petDataDirectory = root.dshHome / kPetDataDirectoryName;
        root.kind = kind;
        return root;
    };

    if (request.explicitRoot && !request.explicitRoot->empty()) {
        return make_root(*request.explicitRoot, DataRootKind::kExplicit);
    }
    if (request.dshHomeEnv && !request.dshHomeEnv->empty()) {
        return make_root(PathFromUtf8(*request.dshHomeEnv), DataRootKind::kEnvironment);
    }
    if (!request.executableDirectory.empty()) {
        const auto candidate = request.executableDirectory / L"data";
        if (ensure(candidate)) {
            return make_root(candidate, DataRootKind::kExecutableData);
        }
    }
    const auto appData = request.appDataDirectory && !request.appDataDirectory->empty()
                             ? *request.appDataDirectory
                             : DefaultAppDataDirectory(request.userProfile);
    const auto fallback = appData / kAppDataFallbackDirectoryName;
    if (ensure(fallback)) {
        return make_root(fallback, DataRootKind::kAppData);
    }
    return make_root(request.userProfile / L".dsh", DataRootKind::kUserHome);
}

std::string PathToUtf8(const std::filesystem::path& path) {
    return Utf8FromWide(path.wstring());
}

std::filesystem::path PathFromUtf8(std::string_view utf8) {
    return std::filesystem::path(WideFromUtf8(utf8));
}

}  // namespace dsh::common
