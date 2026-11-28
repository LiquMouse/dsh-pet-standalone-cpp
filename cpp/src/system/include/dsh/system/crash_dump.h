#pragma once

#include <windows.h>

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <string>
#include <string_view>

namespace dsh::system {

inline constexpr unsigned kDefaultMaxCrashDumps = 3;
inline constexpr std::uint64_t kDefaultMaxCrashDumpBytes = 64ull * 1024 * 1024;

struct CrashDumpOptions {
    std::filesystem::path directory;  // 崩溃转储目录，通常是 <数据根>/dsh-pet-ng
    unsigned max_dumps = kDefaultMaxCrashDumps;
    std::uint64_t max_total_bytes = kDefaultMaxCrashDumpBytes;
};

// crash-20261129-024500-12345.dmp（本地时间 + pid），便于用户一眼看出时间。
std::wstring BuildDumpFileName(std::wstring_view prefix, std::time_t timestamp, unsigned long process_id);

// 删除最旧的 crash-*.dmp，直到同时满足“数量 <= max_dumps”和“总字节 <= max_total_bytes”。
// 返回删除的文件数；目录不存在时返回 0。
unsigned PruneCrashDumps(const std::filesystem::path& directory, unsigned max_dumps,
                         std::uint64_t max_total_bytes);

// 安装进程级未处理异常过滤器：写 dump -> 保留策略 -> 交回之前的过滤器。
// 只应在 UI 主线程启动完成后调用一次；重复调用返回 false。
bool InstallCrashHandler(const CrashDumpOptions& options, std::string* error);
void UninstallCrashHandler();
bool IsCrashHandlerInstalled();

}  // namespace dsh::system
