// 对话记忆的落盘与串行化（memory.json：全存不删，读时按 chatMemoryRounds 截尾）。
#pragma once

#include <filesystem>
#include <mutex>
#include <string>

#include "json_types.hpp"
#include "log.hpp"
#include "paths.hpp"

namespace dsh::host {

class MemoryStore {
public:
    explicit MemoryStore(std::filesystem::path rootDir, LogFn log = DefaultLogFn());

    // 读记忆文件（不存在 → 空；损坏 → 备份原始文件 + 重建空记忆，绝不静默丢数据）
    Json Read();

    // 整份写回
    bool Write(const Json& book);

    // 读写锁：read-modify-write 串行执行，防并发对话交错写盘
    std::unique_lock<std::mutex> Lock();

    // 该宠物保留几轮记忆（1 轮 = 1 问 1 答）
    static int RoundsFor(const std::string& petId, const Json& mergedConfig);

    const std::filesystem::path& file() const {
        return file_;
    }

private:
    std::filesystem::path rootDir_;
    std::filesystem::path file_;
    LogFn log_;
    std::mutex mutex_;
};

}  // namespace dsh::host
