// JSON/JSONC 读写与时间工具。
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "json_types.hpp"

namespace dsh::host {

// 剥除 JSONC 注释（// 与 /* */），得到可交给 JSON 解析器的文本。
// 与旧实现的 stripJsonc 同口径，但按字符串状态机实现（不误伤 "http://x" 这类字符串内容）。
std::string StripJsonc(std::string_view source);

// 严格 JSON 解析（请求体用）：失败 → nullopt
std::optional<Json> ParseJson(std::string_view text);

// 读文本文件（不存在/读失败 → false）
bool ReadTextFile(const std::filesystem::path& file, std::string* out);

// 写文本文件（自动建父目录）；成功 → true
bool WriteTextFile(const std::filesystem::path& file, std::string_view text);

// 读 JSONC 文件（不存在/解析失败 → nullopt）
std::optional<Json> ReadJsoncFile(const std::filesystem::path& file);

// 文件是否是一个可解析的 JSONC（不存在 → false）
bool IsJsoncParsable(const std::filesystem::path& file);

// 与 JSON.stringify(value, null, 2) 同形的落盘文本
std::string DumpPretty(const Json& value);

// 当前毫秒时间戳（Date.now() 口径）
std::int64_t NowMillis();

// JS 的 Number → String：整数形态直接输出整数部分，否则用最短往返表示（configVersion 用）
std::string FormatJsNumber(double value);

}  // namespace dsh::host
