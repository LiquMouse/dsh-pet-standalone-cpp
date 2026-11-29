// 最小日志接口：host 模块不直接依赖 spdlog，应用层把真正的日志器注入进来。
#pragma once

#include <cstdio>
#include <functional>
#include <string>

namespace dsh::host {

enum class LogLevel { kDebug, kInfo, kWarn, kError };

using LogFn = std::function<void(LogLevel, const std::string&)>;

// 默认日志器：写 stderr（宿主未注入时至少不吞消息）
inline LogFn DefaultLogFn() {
    return [](LogLevel level, const std::string& message) {
        const char* tag = "info";
        switch (level) {
            case LogLevel::kDebug:
                tag = "debug";
                break;
            case LogLevel::kInfo:
                tag = "info";
                break;
            case LogLevel::kWarn:
                tag = "warn";
                break;
            case LogLevel::kError:
                tag = "error";
                break;
        }
        std::fprintf(stderr, "[dsh-petNG][%s] %s\n", tag, message.c_str());
    };
}

}  // namespace dsh::host
