// UTF-8 与码点工具。
//
// 旧实现里所有“长度上限”都按**码点**算（Array.from(text).length），不是字节也不是 UTF-16 单元：
// 按字节截断会把中文/emoji 切坏，按 UTF-16 截断会把代理对截成半个字符。这里逐字对齐码点口径。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace dsh::host {

// UTF-8 → 码点序列（非法字节按 U+FFFD 处理，不抛异常）
std::vector<char32_t> Utf8ToCodepoints(std::string_view text);

// 码点序列 → UTF-8
std::string CodepointsToUtf8(const std::vector<char32_t>& points);

// 码点个数
std::size_t CodepointCount(std::string_view text);

// 取前 max 个码点（max 为 0 → 空串）
std::string TruncateCodepoints(std::string_view text, std::size_t max);

// 空白折叠 + 去首尾 + 按码点截断加省略号（= 旧实现 truncateText）。
// 空白口径：ASCII 空白（空格/\t/\n/\r/\f/\v）与全角空格 U+3000；全空白 → 空串。
std::string TruncateCollapsed(std::string_view text, std::size_t max);

// 去首尾空白（同上口径）
std::string TrimAscii(std::string_view text);

}  // namespace dsh::host
