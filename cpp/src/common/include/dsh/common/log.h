#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include <spdlog/spdlog.h>

namespace dsh::common::log {

struct LogOptions {
    std::filesystem::path directory;   // 数据目录（<数据根>/dsh-pet-ng）
    std::string fileName = "app.log";  // 与 legacy 版同名，便于用户沿用排查习惯
    std::uint64_t maxFileBytes = 1024 * 1024;
    unsigned maxFiles = 1;  // 1 表示 app.log + app.log.1 两代
};

// 创建日志器：UTF-8 文件 + OutputDebugString（调试输出）。
// 文件打不开时返回 false 并在 error 里说明原因，但日志器仍带调试 sink 可用，
// 调用方不应因为日志失败而拒绝启动。
bool Initialize(const LogOptions& options, std::string* error);
void Shutdown();
bool IsInitialized();
std::filesystem::path LogFilePath();

// 返回已初始化的日志器；未初始化时退回 spdlog 默认日志器，保证早期日志不炸。
spdlog::logger& Logger();

// 只写调试输出（不依赖日志初始化），用于解析参数、解析数据目录阶段的早期信息。
void DebugPrint(std::wstring_view text);

}  // namespace dsh::common::log

// 调用点统一用这几个宏，方便以后换日志器或加字段。
#define DSH_LOG_TRACE(...) ::dsh::common::log::Logger().trace(__VA_ARGS__)
#define DSH_LOG_DEBUG(...) ::dsh::common::log::Logger().debug(__VA_ARGS__)
#define DSH_LOG_INFO(...) ::dsh::common::log::Logger().info(__VA_ARGS__)
#define DSH_LOG_WARN(...) ::dsh::common::log::Logger().warn(__VA_ARGS__)
#define DSH_LOG_ERROR(...) ::dsh::common::log::Logger().error(__VA_ARGS__)
