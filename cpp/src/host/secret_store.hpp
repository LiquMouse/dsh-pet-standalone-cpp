// 密钥落盘（DPAPI）+ enc:v1: 前缀兼容。
//
// 兼容策略（与旧实现一致）：
//   - 新写入一律 enc:v1:<base64(CryptProtectData)>；
//   - 读到时没有前缀就按旧明文处理（升级前写下的文件照样能用）；
//   - 解不开（换机器 / 换账号 / 系统密钥环被重置）→ 视为「没配」，让用户重填，
//     **不删除原文件**——否则一次环境变化就把用户的密钥永久抹掉。
#pragma once

#include <filesystem>
#include <string>

#include "json_types.hpp"
#include "log.hpp"
#include "paths.hpp"

namespace dsh::host {

inline constexpr const char* kEncPrefix = "enc:v1:";

class SecretStore {
public:
    explicit SecretStore(std::filesystem::path dataDir, LogFn log = DefaultLogFn());

    // 当前环境是否真的加密落盘（DPAPI 可用性）
    static bool EncryptionAvailable();

    // 明文 → 落盘文本（加密不可用 / 加密失败时原样返回，不让保存失败）
    static std::string Seal(const std::string& plain);

    // 落盘文本 → 明文（旧明文原样返回；解不开 → 空串，视为未配置）
    static std::string Open(const std::string& stored);

    // secrets.json：{ <密钥名>: <明文> }（读到的值已拆封；解不开的条目按未配置处理）
    Json ReadSecrets();
    // 写回（逐个 Seal；文件损坏时先备份，不静默丢）
    bool WriteSecrets(const Json& secrets);

    // 取一个密钥（不存在 / 解不开 → 空串）
    std::string Get(const std::string& name);

    const std::filesystem::path& file() const {
        return file_;
    }

private:
    std::filesystem::path dataDir_;
    std::filesystem::path file_;
    LogFn log_;
};

}  // namespace dsh::host
