#include "dsh/app/data_migration.h"

#include <system_error>

namespace dsh::app {
namespace {

bool IsIgnorable(const std::string& name) {
    return name == "app.log" || name == "app.log.1" || name == ".initialized";
}

}  // namespace

std::vector<LegacyDir> LegacyDataDirs(const std::filesystem::path& exeDir,
                                      const std::filesystem::path& appData,
                                      const std::filesystem::path& userHome) {
    std::vector<LegacyDir> dirs;
    if (!exeDir.empty()) {
        dirs.push_back({"legacy-install", exeDir / L".." / L"dsh-pet" / L"data" / L"dsh-pet"});
    }
    if (!appData.empty()) {
        dirs.push_back({"legacy-appdata", appData / L"dsh-pet" / L"dsh-pet"});
    }
    if (!userHome.empty()) {
        dirs.push_back({"legacy-plugin", userHome / L".dsh" / L"dsh-pet"});
    }
    return dirs;
}

bool DirectoryHasUserData(const std::filesystem::path& directory) {
    std::error_code error;
    std::filesystem::directory_iterator it(directory, error);
    if (error)
        return false;
    for (const auto& entry : it) {
        if (!entry.is_regular_file(error) || error) {
            // 子目录（pet/、main-animation/ 等）一律算用户数据
            if (entry.is_directory(error) && !error)
                return true;
            error.clear();
            continue;
        }
        if (!IsIgnorable(entry.path().filename().string()))
            return true;
    }
    return false;
}

MigrationResult MigrateLegacyData(const std::filesystem::path& targetDir,
                                  const std::vector<LegacyDir>& candidates) {
    MigrationResult result;
    if (DirectoryHasUserData(targetDir))
        return result;

    const LegacyDir* source = nullptr;
    std::error_code error;
    for (const auto& candidate : candidates) {
        if (candidate.path.empty())
            continue;
        if (std::filesystem::is_directory(candidate.path, error) && !error) {
            source = &candidate;
            break;
        }
    }
    if (source == nullptr)
        return result;

    result.source = source->path;
    std::filesystem::create_directories(targetDir, error);
    if (error) {
        result.error = "cannot create " + targetDir.string() + ": " + error.message();
        return result;
    }
    std::filesystem::copy(
        source->path, targetDir,
        std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, error);
    if (error) {
        result.error = "copy " + source->path.string() + " failed: " + error.message();
        return result;
    }
    result.migrated = true;
    return result;
}

}  // namespace dsh::app