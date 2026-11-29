// 配置读取 / 合并 / 写盘（全项目唯一的配置入口与出口）。
//
// 合并规则（与旧实现逐条一致）：
//   - 内置默认 assets/config.jsonc 是唯一默认值来源；用户层 main-config.jsonc 与文件宠物
//     pet/<名>-config.json(c) 逐顶层字段覆盖；
//   - 所有顶层字段都是**整段替换**（写了就整段用自己的，缺的子键不从默认补回来）；
//   - 显式写了但非法 → 告警 + 取内置默认值（同 文件+字段 进程内只告警一次）；
//   - 例外：全局默认 11 个字段（physics/font/confineToScreen/sleepAfterSec/…）的文件宠物条目基座
//     取**用户层**而不是内置默认（设置页改一次对所有宠物生效，种类文件仍可在自己顶层覆盖）；
//   - 身份字段（id）无默认可填：缺失/重复/非法 → 跳过该实例并告警；name 缺失按 id 处理。
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "json_types.hpp"
#include "log.hpp"
#include "paths.hpp"

namespace dsh::host {

struct PetFileEntry {
    std::string prefix;  // 文件名前缀 = 条目 key = 素材根
    std::filesystem::path path;
};

struct FoundPet {
    std::string entry;
    Json conf;
    Json pet;
};

class ConfigStore {
public:
    explicit ConfigStore(ConfigPaths paths, LogFn log = DefaultLogFn());

    const ConfigPaths& paths() const {
        return paths_;
    }

    // 合并成品（{ main: {...}, test1: {...} }）。内置默认缺失/损坏 → 抛 std::runtime_error。
    Json MergeAll() const;

    // 磁盘上的用户层原对象（JSONC 容忍解析；不存在/损坏 → nullopt）
    std::optional<Json> ReadUserConfig() const;

    // 用户层存在但连 JSONC 都解析不了（真损坏）
    bool UserConfigUnparsable() const;

    // 老用户一次性迁移 main-config.json → main-config.jsonc（重命名）
    bool MigrateUserConfig() const;

    // pet/ 目录扫描（<名>-config.json / .jsonc，按文件名排序）
    std::vector<PetFileEntry> ScanPetFiles() const;
    std::optional<PetFileEntry> FindPetFile(const std::string& entry) const;

    // 配置版本指纹：参与合并的全部配置文件 mtime 最大值（毫秒字符串，缺失为 "0"）
    std::string ConfigVersion() const;

    // POST /config：把内置默认原文整份写入用户层
    bool SyncFromDefault() const;

    // 实际生效的用户层文件（.jsonc 优先，回落 .json）
    std::optional<std::filesystem::path> EffectiveUserFile() const;

    // PUT /config 与 POST /pet-display 的白名单重建（失败 → nullopt）
    static std::optional<Json> SaveUserLayer(const Json& body, const std::optional<Json>& existing,
                                             LogFn log);

    // 在成品聚合里按实例 id 定位宠物及其所属条目
    static std::optional<FoundPet> FindPetInstance(const Json& merged, const std::string& petId);

    // 拍平全部条目的 pets
    static std::vector<Json> FlattenPetList(const Json& merged);

    // 对话记忆截尾：尾部 rounds 轮（1 轮 = 1 问 1 答）；rounds = 0 → 空列表
    static std::vector<Json> SliceMemoryRounds(const std::vector<Json>& messages, int rounds);

    // id 禁用字符（Windows 文件名保留符 + 控制字符）；thumb/pic 的素材根复用同一份规则
    static bool IdForbidden(const std::string& id);

private:
    ConfigPaths paths_;
    LogFn log_;
};

}  // namespace dsh::host
