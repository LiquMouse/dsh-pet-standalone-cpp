#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace dsh::common {

// 数据目录口径（与 legacy Electron 版一致，见 docs/build.md）：
//
//   DSH_HOME（或 --data-dir）= 用户数据根；桌宠自己的数据在 <数据根>/dsh-pet-ng/。
//   打包/安装版启动时把数据根设在 <exe 目录>/data（mkdir + 写探测文件，失败才回落
//   %APPDATA%\dsh-petNG）。DSH_HOME 环境变量优先，供测试与外部宿主隔离数据目录；
//   都没有时才用 <用户主目录>/.dsh。
//
// 文件名（app-config.json、secrets.json、memory.json、main-config.jsonc、pet/、
// main-animation/）由后续里程碑的 store 直接拼在 petDataDirectory 下，本文件不改结构。
inline constexpr wchar_t kDshHomeEnvironmentVariable[] = L"DSH_HOME";
inline constexpr wchar_t kPetDataDirectoryName[] = L"dsh-pet-ng";
inline constexpr wchar_t kAppDataFallbackDirectoryName[] = L"dsh-petNG";

// 数据根是怎么选出来的（日志里要写清楚，否则排查"数据去哪了"很痛苦）。
enum class DataRootKind {
    kExplicit,        // --data-dir
    kEnvironment,     // DSH_HOME
    kExecutableData,  // <exe 目录>/data
    kAppData,         // %APPDATA%\dsh-petNG
    kUserHome,        // <用户主目录>/.dsh（最后兜底）
};
const char* DataRootKindName(DataRootKind kind);

struct DataRootRequest {
    std::optional<std::string> dshHomeEnv;                  // DSH_HOME 的 UTF-8 值（未设置时为空）
    std::filesystem::path userProfile;                      // %USERPROFILE%
    std::filesystem::path executableDirectory;              // exe 所在目录
    std::optional<std::filesystem::path> explicitRoot;      // --data-dir
    std::optional<std::filesystem::path> appDataDirectory;  // 测试注入；缺省取 APPDATA
    // 判断"目录可创建且可写"，默认实现会 mkdir 并写一个临时探测文件。
    std::function<bool(const std::filesystem::path&)> ensureWritableDirectory;
};

struct DataRoot {
    std::filesystem::path dshHome;           // DSH_HOME 口径的数据根
    std::filesystem::path petDataDirectory;  // dshHome / "dsh-pet-ng"
    DataRootKind kind = DataRootKind::kUserHome;
};

// 纯函数：DSH_HOME 优先，缺省 <userProfile>/.dsh；相对路径按当前工作目录取绝对路径。
std::filesystem::path ResolveDshHome(const std::optional<std::string>& dshHomeEnv,
                                     const std::filesystem::path& userProfile);

// 目录存在并且能新建/写入临时文件（不创建目录本身）。用于只读位置探测。
bool IsWritableDirectory(const std::filesystem::path& directory);

// 目录不存在就创建，然后写一个探测文件（默认 ensureWritableDirectory）。
bool EnsureWritableDirectory(const std::filesystem::path& directory);

// 按数据目录口径解析；never returns empty paths，且 petDataDirectory 已经是
// <数据根>/dsh-pet-ng（未必存在，调用方负责创建）。
DataRoot ResolveDataRoot(const DataRootRequest& request);

// 便捷读取环境变量（UTF-16 -> UTF-8）；未设置或为空时返回 std::nullopt。
std::optional<std::string> EnvironmentVariableUtf8(const wchar_t* name);

std::filesystem::path UserProfileDirectory();
std::filesystem::path ExecutableDirectory();

std::string PathToUtf8(const std::filesystem::path& path);
std::filesystem::path PathFromUtf8(std::string_view utf8);

}  // namespace dsh::common
