// 数据目录与配置路径解析（M2 口径）。
//
// 口径（EXECPLAN Decision Log）：DSH_HOME 环境变量优先，缺省 <用户主目录>/.dsh；
// 桌宠数据在 <DSH_HOME>/dsh-pet-ng/，文件名与旧版一致：
//   main-config.jsonc / main-config.json（旧）/ pet/ / memory.json / secrets.json / app-config.json
//   main-animation/ / memes/
// 本文件是 host 模块内的局部实现：M1 的 common 模块就绪后由宿主替换为 common 的实现。
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace dsh::host {

// std::filesystem::path ↔ UTF-8 std::string（Windows 上不能用 path::string()，那会走 ANSI 代码页）
std::string PathToUtf8(const std::filesystem::path& path);
std::filesystem::path PathFromUtf8(std::string_view utf8);

// $DSH_HOME（缺省 <用户主目录>/.dsh）
std::filesystem::path ResolveDshHome();

// <dshHome>/dsh-pet-ng
std::filesystem::path PetDataDir(const std::filesystem::path& dshHome);

// 配置路径集：内置默认 + 用户主配置 + 文件宠物目录（旧实现 ConfigPaths 的同构）
struct ConfigPaths {
    std::filesystem::path defaultFile;     // <packageRoot>/assets/config.jsonc
    std::filesystem::path userFile;        // <dataDir>/main-config.jsonc
    std::filesystem::path legacyUserFile;  // <dataDir>/main-config.json（读取回落 + 启动迁移）
    std::filesystem::path petDir;          // <dataDir>/pet
};

ConfigPaths MakeConfigPaths(const std::filesystem::path& packageRoot, const std::filesystem::path& dshHome);

// 数据目录内的固定文件名
std::filesystem::path MemoryFile(const std::filesystem::path& dataDir);
std::filesystem::path SecretsFile(const std::filesystem::path& dataDir);
std::filesystem::path AppConfigFile(const std::filesystem::path& dataDir);

}  // namespace dsh::host
