// 素材归属与目录解析 —— 「这个文件该从哪读」的唯一一处。
//
// 归属规则（动画与表情包同一套语义，只是目录后缀不同）：
//   - pet pack 宠物（pet/<素材根>-animation/ 或 -memes/ 存在）：**只查自己的**，查不到即 404，绝不回落；
//   - 其余（主宠物及用户自己加的多只实例，共用全局动画池）：
//     用户目录优先（main-animation/<webm|mov|webp>、memes/），其次包内 assets/<同后缀>。
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace dsh::host {

struct AssetPaths {
    std::filesystem::path packageRoot;
    std::filesystem::path userRoot;
    std::filesystem::path petConfigDir;
    std::filesystem::path thumbUserRoot;  // <userRoot>/main-animation
    std::filesystem::path memesUserRoot;  // <userRoot>/memes

    // 扩展名 → 素材子目录名（.mov→mov / .webm→webm / .webp→webp）
    std::string AnimSubdirFor(const std::string& ext) const;
    // 包内动画素材根（按扩展名取子目录）
    std::filesystem::path AssetRootFor(const std::string& ext) const;
    // 用户动画根（按扩展名取子目录）
    std::filesystem::path UserRootFor(const std::string& ext) const;
    // 表情包目录链：种类独占目录存在 → 只返回它；否则 用户目录 → 包内目录
    std::vector<std::filesystem::path> MemeDirsFor(const std::string& assetRoot) const;
};

AssetPaths MakeAssetPaths(const std::filesystem::path& packageRoot, const std::filesystem::path& userRoot,
                          const std::filesystem::path& petConfigDir);

// 规范化并校验请求路径仍落在 root 内（防穿越）：非法 → false
bool ResolveAsset(const std::filesystem::path& root, const std::string& relative, std::filesystem::path* out);

// 同上，并要求实体存在
bool ResolveExisting(const std::filesystem::path& root, const std::string& relative,
                     std::filesystem::path* out);

// 按扩展名取 Content-Type（未知类型回落 octet-stream）
std::string MimeOf(const std::string& file);

}  // namespace dsh::host
