// SPDX-License-Identifier: MIT
// 旧版数据接管（M8）。纯 std::filesystem，可单测。
//
// 口径与旧版 src/main/paths.ts 的 migrateLegacyData + src/main/index.ts 的 legacyDataDirs 一致：
//   1) 候选顺序：<exe>/../dsh-pet/data/dsh-pet → %APPDATA%/dsh-pet/dsh-pet → <home>/.dsh/dsh-pet；
//   2) 只在“新目录还没用户数据”时动作一次；app.log / app.log.1 / .initialized 不算用户数据
//      （日志初始化会先落 app.log，不排除这三个就永远迁不过来）；
//   3) 整目录**复制**而不是移动：旧数据原样留着，不满意可以直接退回旧版；
//   4) 复制失败只告警，不阻断启动——最坏是用户重配一遍，而不是应用打不开。
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace dsh::app {

struct LegacyDir {
    std::string label;  // 日志里的来源说明，例如 legacy-install
    std::filesystem::path path;
};

/// 旧目录候选（顺序即优先级，第一个存在的胜出）。
/// exeDir：当前可执行文件所在目录；appData：%APPDATA%；userHome：用户主目录。
std::vector<LegacyDir> LegacyDataDirs(const std::filesystem::path& exeDir,
                                      const std::filesystem::path& appData,
                                      const std::filesystem::path& userHome);

/// 目录里有没有“用户数据”（排除 app.log / app.log.1 / .initialized）。
bool DirectoryHasUserData(const std::filesystem::path& directory);

struct MigrationResult {
    bool migrated = false;
    std::filesystem::path source;
    std::string error;  // 非空 = 复制失败（已告警，启动继续）
};

/// 首次启动接管：targetDir 没有用户数据、且某个候选存在时，整目录复制过去。
MigrationResult MigrateLegacyData(const std::filesystem::path& targetDir,
                                  const std::vector<LegacyDir>& candidates);

}  // namespace dsh::app