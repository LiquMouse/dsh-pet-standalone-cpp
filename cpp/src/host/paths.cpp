#include "paths.hpp"

#include <cstdlib>

namespace dsh::host {
namespace {

std::filesystem::path HomeDir() {
#ifdef _WIN32
    if (const char* profile = std::getenv("USERPROFILE"); profile != nullptr && *profile != '\0') {
        return PathFromUtf8(profile);
    }
    const char* drive = std::getenv("HOMEDRIVE");
    const char* homePath = std::getenv("HOMEPATH");
    if (drive != nullptr && homePath != nullptr)
        return PathFromUtf8(std::string(drive) + homePath);
#else
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0')
        return PathFromUtf8(home);
#endif
    return std::filesystem::path();
}

}  // namespace

std::string PathToUtf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::filesystem::path PathFromUtf8(std::string_view utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

std::filesystem::path ResolveDshHome() {
    if (const char* value = std::getenv("DSH_HOME"); value != nullptr && *value != '\0') {
        return PathFromUtf8(value);
    }
    return HomeDir() / L".dsh";
}

std::filesystem::path PetDataDir(const std::filesystem::path& dshHome) {
    return dshHome / L"dsh-pet-ng";
}

ConfigPaths MakeConfigPaths(const std::filesystem::path& packageRoot, const std::filesystem::path& dshHome) {
    const std::filesystem::path dataDir = PetDataDir(dshHome);
    ConfigPaths paths;
    paths.defaultFile = packageRoot / L"assets" / L"config.jsonc";
    paths.userFile = dataDir / L"main-config.jsonc";
    paths.legacyUserFile = dataDir / L"main-config.json";
    paths.petDir = dataDir / L"pet";
    return paths;
}

std::filesystem::path MemoryFile(const std::filesystem::path& dataDir) {
    return dataDir / L"memory.json";
}

std::filesystem::path SecretsFile(const std::filesystem::path& dataDir) {
    return dataDir / L"secrets.json";
}

std::filesystem::path AppConfigFile(const std::filesystem::path& dataDir) {
    return dataDir / L"app-config.json";
}

}  // namespace dsh::host
