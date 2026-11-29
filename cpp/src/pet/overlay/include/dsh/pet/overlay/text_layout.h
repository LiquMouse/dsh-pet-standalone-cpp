// SPDX-License-Identifier: MIT
// 文本折行/截断的纯逻辑（无 Win32）：测量函数由调用方注入（生产用 DirectWrite，单测用定宽桩）。
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace dsh::pet::overlay {

/// 测量一段 UTF-8 文本在给定字号下的推进宽度（物理像素）。
/// 生产实现走 IDWriteTextLayout，单测实现是「每个码点固定宽度」。
using MeasureFn = std::function<float(std::string_view utf8, double fontPx)>;

inline constexpr char kEllipsis[] = "\xE2\x80\xA6";  // … (U+2026)

struct WrappedLine {
    std::string text;
    float width = 0.0f;
    bool truncated = false;
};

struct WrapResult {
    std::vector<WrappedLine> lines;
    bool truncated = false;
    float widest = 0.0f;
    bool empty() const {
        return lines.empty();
    }
};

/// 按最大宽度折行，最多 maxLines 行；放不下的尾巴用「…」收尾（最后一行的 truncated=true）。
/// 断行规则对齐旧版 CSS（white-space:normal + overflow-wrap:break-word）：
///   - 拉丁字母/数字串整体成词，只在词间断行；整词比整行还宽时按码点硬断；
///   - CJK 等宽字符逐字可断；
///   - 行首空格丢弃，行尾不留空格；'\n' 视作空格（旧版气泡换行由宽度决定）。
WrapResult WrapText(std::string_view text, double fontPx, double maxWidth, int maxLines,
                    const MeasureFn& measure);

/// 单行截断：第一行放不下就裁到放得下并补「…」。
std::string EllipsizeLine(std::string_view text, double fontPx, double maxWidth, const MeasureFn& measure);

/// 每码点固定宽度的测量桩（单测用；ASCII 0.5em、CJK 1em、其余 0.5em）。
MeasureFn FixedWidthMeasurer();

/// 按码点估算宽度（measure 为空时的兜底，保证绝不崩、绝不返回 NaN）。
float ApproximateWidth(std::string_view utf8, double fontPx);

}  // namespace dsh::pet::overlay
