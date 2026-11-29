#include "assets.hpp"

#include <algorithm>
#include <cctype>

#include "paths.hpp"

namespace dsh::host {
namespace {

bool FileExists(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}

std::string ToLower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string ExtensionOf(const std::string& file) {
    const std::size_t dot = file.find_last_of('.');
    if (dot == std::string::npos)
        return std::string();
    return ToLower(file.substr(dot));
}

}  // namespace

std::string AssetPaths::AnimSubdirFor(const std::string& ext) const {
    if (ext == ".mov")
        return "mov";
    if (ext == ".webp")
        return "webp";
    return "webm";
}

std::filesystem::path AssetPaths::AssetRootFor(const std::string& ext) const {
    return packageRoot / L"assets" / PathFromUtf8(AnimSubdirFor(ext));
}

std::filesystem::path AssetPaths::UserRootFor(const std::string& ext) const {
    return thumbUserRoot / PathFromUtf8(AnimSubdirFor(ext));
}

std::vector<std::filesystem::path> AssetPaths::MemeDirsFor(const std::string& assetRoot) const {
    std::filesystem::path own;
    if (ResolveAsset(petConfigDir, assetRoot + "-memes", &own) && FileExists(own))
        return {own};
    return {memesUserRoot, packageRoot / L"assets" / L"memes"};
}

AssetPaths MakeAssetPaths(const std::filesystem::path& packageRoot, const std::filesystem::path& userRoot,
                          const std::filesystem::path& petConfigDir) {
    AssetPaths paths;
    paths.packageRoot = packageRoot;
    paths.userRoot = userRoot;
    paths.petConfigDir = petConfigDir;
    paths.thumbUserRoot = userRoot / L"main-animation";
    paths.memesUserRoot = userRoot / L"memes";
    return paths;
}

bool ResolveAsset(const std::filesystem::path& root, const std::string& relative,
                  std::filesystem::path* out) {
    if (relative.empty())
        return false;
    const std::filesystem::path raw = PathFromUtf8(relative);
    // 绝对路径一律拒绝：它是「标识符/文件名」，不是可寻址的任意位置
    if (raw.has_root_name() || raw.has_root_directory())
        return false;
    const std::filesystem::path rootNormalized = root.lexically_normal();
    const std::filesystem::path candidate = (root / raw).lexically_normal();
    const std::wstring rootText = rootNormalized.native();
    const std::wstring candidateText = candidate.native();
    if (candidateText.size() <= rootText.size())
        return false;
    if (candidateText.compare(0, rootText.size(), rootText) != 0)
        return false;
    const wchar_t separator = candidateText[rootText.size()];
    if (separator != L'\\' && separator != L'/')
        return false;
    if (out != nullptr)
        *out = candidate;
    return true;
}

bool ResolveExisting(const std::filesystem::path& root, const std::string& relative,
                     std::filesystem::path* out) {
    std::filesystem::path candidate;
    if (!ResolveAsset(root, relative, &candidate))
        return false;
    if (!FileExists(candidate))
        return false;
    if (out != nullptr)
        *out = candidate;
    return true;
}

std::string MimeOf(const std::string& file) {
    const std::string ext = ExtensionOf(file);
    if (ext == ".webm")
        return "video/webm";
    if (ext == ".mov")
        return "video/quicktime";
    if (ext == ".mp4")
        return "video/mp4";
    if (ext == ".webp")
        return "image/webp";
    if (ext == ".png")
        return "image/png";
    if (ext == ".jpg" || ext == ".jpeg")
        return "image/jpeg";
    if (ext == ".gif")
        return "image/gif";
    if (ext == ".json" || ext == ".jsonc")
        return "application/json; charset=utf-8";
    if (ext == ".ttf")
        return "font/ttf";
    if (ext == ".woff")
        return "font/woff";
    if (ext == ".woff2")
        return "font/woff2";
    return "application/octet-stream";
}

}  // namespace dsh::host
