#include "jsonc.hpp"

#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <sstream>

namespace dsh::host {
namespace {

// 判断 path 是否为文件（不存在 → false）
bool IsRegularFile(const std::filesystem::path& file) {
    std::error_code ec;
    return std::filesystem::is_regular_file(file, ec);
}

}  // namespace

std::string StripJsonc(std::string_view source) {
    std::string out;
    out.reserve(source.size());
    bool inString = false;
    bool inLineComment = false;
    bool inBlockComment = false;
    bool escaped = false;
    for (std::size_t i = 0; i < source.size(); ++i) {
        const char c = source[i];
        if (inLineComment) {
            if (c == '\n') {
                inLineComment = false;
                out.push_back(c);
            }
            continue;
        }
        if (inBlockComment) {
            if (c == '*' && i + 1 < source.size() && source[i + 1] == '/') {
                inBlockComment = false;
                ++i;
            }
            continue;
        }
        if (inString) {
            out.push_back(c);
            if (escaped) {
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                inString = false;
            }
            continue;
        }
        if (c == '"') {
            inString = true;
            out.push_back(c);
            continue;
        }
        if (c == '/' && i + 1 < source.size()) {
            if (source[i + 1] == '/') {
                inLineComment = true;
                ++i;
                continue;
            }
            if (source[i + 1] == '*') {
                inBlockComment = true;
                ++i;
                continue;
            }
        }
        out.push_back(c);
    }
    return out;
}

std::optional<Json> ParseJson(std::string_view text) {
    Json parsed = Json::parse(text.begin(), text.end(), nullptr, false);
    if (parsed.is_discarded())
        return std::nullopt;
    return parsed;
}

bool ReadTextFile(const std::filesystem::path& file, std::string* out) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream)
        return false;
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    *out = buffer.str();
    return true;
}

bool WriteTextFile(const std::filesystem::path& file, std::string_view text) {
    std::error_code ec;
    const std::filesystem::path parent = file.parent_path();
    if (!parent.empty())
        std::filesystem::create_directories(parent, ec);
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    if (!stream)
        return false;
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
    return stream.good();
}

std::optional<Json> ReadJsoncFile(const std::filesystem::path& file) {
    if (!IsRegularFile(file))
        return std::nullopt;
    std::string raw;
    if (!ReadTextFile(file, &raw))
        return std::nullopt;
    std::optional<Json> parsed = ParseJson(StripJsonc(raw));
    if (!parsed.has_value())
        return std::nullopt;
    if (!parsed->is_object())
        return std::nullopt;
    return parsed;
}

bool IsJsoncParsable(const std::filesystem::path& file) {
    return ReadJsoncFile(file).has_value();
}

std::string DumpPretty(const Json& value) {
    return value.dump(2);
}

std::int64_t NowMillis() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

std::string FormatJsNumber(double value) {
    if (!std::isfinite(value))
        return "0";
    if (value == std::trunc(value) && std::fabs(value) < 9.0e15) {
        return std::to_string(static_cast<std::int64_t>(value));
    }
    char buffer[64] = {0};
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (result.ec == std::errc())
        return std::string(buffer, result.ptr);
    return "0";
}

}  // namespace dsh::host
