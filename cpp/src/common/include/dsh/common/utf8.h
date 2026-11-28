#pragma once

#include <string>
#include <string_view>

namespace dsh::common {

// UTF-8 <-> UTF-16 转换。win32 边界用 wchar_t（UTF-16），日志、JSON 与命令行输出用 UTF-8。
// 转换失败（非法字节序列、孤立代理项、超过 INT_MAX 个字符）时抛 std::runtime_error，
// 需要"失败即回落"的调用点用 Try 版本。
std::wstring WideFromUtf8(std::string_view utf8);
std::string Utf8FromWide(std::wstring_view wide);

bool TryWideFromUtf8(std::string_view utf8, std::wstring& out);
bool TryUtf8FromWide(std::wstring_view wide, std::string& out);

}  // namespace dsh::common
