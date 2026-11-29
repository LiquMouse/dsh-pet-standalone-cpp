// SPDX-License-Identifier: MIT
#include "dsh/pet/overlay/text_layout.h"

#include <algorithm>
#include <cmath>

namespace dsh::pet::overlay {
namespace {

struct CodePoint {
    char32_t cp = 0;
    std::size_t begin = 0;
    std::size_t len = 0;
};

bool DecodeNext(std::string_view text, std::size_t& index, CodePoint* out) {
    if (index >= text.size())
        return false;
    const unsigned char lead = static_cast<unsigned char>(text[index]);
    std::size_t len = 1;
    char32_t cp = lead;
    if ((lead & 0x80) == 0x00) {
        len = 1;
        cp = lead;
    } else if ((lead & 0xE0) == 0xC0) {
        len = 2;
        cp = lead & 0x1Fu;
    } else if ((lead & 0xF0) == 0xE0) {
        len = 3;
        cp = lead & 0x0Fu;
    } else if ((lead & 0xF8) == 0xF0) {
        len = 4;
        cp = lead & 0x07u;
    } else {
        len = 1;
        cp = 0xFFFD;
    }
    if (index + len > text.size()) {
        len = 1;
        cp = 0xFFFD;
    }
    for (std::size_t k = 1; k < len; ++k) {
        cp = (cp << 6) | (static_cast<unsigned char>(text[index + k]) & 0x3Fu);
    }
    out->cp = cp;
    out->begin = index;
    out->len = len;
    index += len;
    return true;
}

bool IsSpace(char32_t cp) {
    return cp == U' ' || cp == U'\t' || cp == U'\n' || cp == U'\r' || cp == 0x3000;
}

bool IsWide(char32_t cp) {
    return (cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0x303E) ||
           (cp >= 0x3041 && cp <= 0x33FF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
           (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xA000 && cp <= 0xA4CF) ||
           (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
           (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1FAFF);
}

/// 词元：word = 可断行单位（拉丁词整体 / 单个 CJK 字符），space = 词间空格。
struct Token {
    std::string text;
    bool space = false;
};

std::vector<Token> Tokenize(std::string_view text) {
    std::vector<Token> tokens;
    std::string word;
    std::size_t index = 0;
    CodePoint cp;
    while (DecodeNext(text, index, &cp)) {
        if (IsSpace(cp.cp)) {
            if (!word.empty()) {
                tokens.push_back(Token{word, false});
                word.clear();
            }
            tokens.push_back(Token{" ", true});
            continue;
        }
        if (IsWide(cp.cp)) {
            if (!word.empty()) {
                tokens.push_back(Token{word, false});
                word.clear();
            }
            tokens.push_back(Token{std::string(text.substr(cp.begin, cp.len)), false});
            continue;
        }
        // 非空格、非 CJK（含标点）一律并进当前词：避免把 "85%"、"abc," 拆到两行。
        word.append(text.substr(cp.begin, cp.len));
    }
    if (!word.empty())
        tokens.push_back(Token{word, false});
    return tokens;
}

float Width(const MeasureFn& measure, std::string_view text, double fontPx) {
    if (text.empty())
        return 0.0f;
    if (!measure)
        return ApproximateWidth(text, fontPx);
    const float measured = measure(text, fontPx);
    return std::isfinite(measured) && measured >= 0.0f ? measured : ApproximateWidth(text, fontPx);
}

std::string TrimTrailingSpaces(std::string text) {
    while (!text.empty() && text.back() == ' ')
        text.pop_back();
    return text;
}

/// 从 tokens[start] 开始尽量填满（预算里已扣掉省略号宽度），末尾补「…」。
std::string FitWithEllipsis(const std::vector<Token>& tokens, std::size_t start, double fontPx,
                            double maxWidth, const MeasureFn& measure) {
    const float ellipsisWidth = Width(measure, kEllipsis, fontPx);
    const double budget = maxWidth - static_cast<double>(ellipsisWidth);
    std::string out;
    for (std::size_t i = start; i < tokens.size(); ++i) {
        const Token& token = tokens[i];
        if (token.space) {
            if (out.empty())
                continue;
            const std::string probe = out + " ";
            if (static_cast<double>(Width(measure, probe, fontPx)) <= budget)
                out = probe;
            continue;
        }
        const std::string candidate = out + token.text;
        if (static_cast<double>(Width(measure, candidate, fontPx)) <= budget) {
            out = candidate;
            continue;
        }
        // 整词放不下：按码点尽量塞，后面一律丢弃。
        std::size_t index = 0;
        CodePoint cp;
        while (DecodeNext(token.text, index, &cp)) {
            const std::string piece = out + std::string(token.text.substr(cp.begin, cp.len));
            if (static_cast<double>(Width(measure, piece, fontPx)) <= budget) {
                out = piece;
            } else {
                break;
            }
        }
        break;
    }
    out = TrimTrailingSpaces(out);
    out += kEllipsis;
    return out;
}

/// 强制在 text 后补省略号（即使 text 本身放得下）：从尾部按码点裁到「text + …」放得下为止。
std::string ForceEllipsis(std::string_view text, double fontPx, double maxWidth, const MeasureFn& measure) {
    std::string out(text);
    while (!out.empty() && static_cast<double>(Width(measure, out + kEllipsis, fontPx)) > maxWidth) {
        std::size_t cut = out.size();
        while (cut > 0 && (static_cast<unsigned char>(out[cut - 1]) & 0xC0u) == 0x80u)
            --cut;
        if (cut > 0)
            --cut;
        out.erase(cut);
    }
    out = TrimTrailingSpaces(out);
    out += kEllipsis;
    return out;
}

}  // namespace

float ApproximateWidth(std::string_view utf8, double fontPx) {
    const double size = std::isfinite(fontPx) && fontPx > 0.0 ? fontPx : 1.0;
    double total = 0.0;
    std::size_t index = 0;
    CodePoint cp;
    while (DecodeNext(utf8, index, &cp)) {
        if (IsSpace(cp.cp)) {
            total += 0.3 * size;
        } else if (IsWide(cp.cp)) {
            total += size;
        } else {
            total += 0.5 * size;
        }
    }
    return static_cast<float>(total);
}

MeasureFn FixedWidthMeasurer() {
    return [](std::string_view utf8, double fontPx) { return ApproximateWidth(utf8, fontPx); };
}

std::string EllipsizeLine(std::string_view text, double fontPx, double maxWidth, const MeasureFn& measure) {
    const std::string full(text);
    if (static_cast<double>(Width(measure, full, fontPx)) <= maxWidth)
        return full;
    const float ellipsisWidth = Width(measure, kEllipsis, fontPx);
    const double budget = maxWidth - static_cast<double>(ellipsisWidth);
    std::string out;
    std::size_t index = 0;
    CodePoint cp;
    while (DecodeNext(full, index, &cp)) {
        const std::string candidate = out + std::string(full.substr(cp.begin, cp.len));
        if (static_cast<double>(Width(measure, candidate, fontPx)) > budget)
            break;
        out = candidate;
    }
    out = TrimTrailingSpaces(out);
    out += kEllipsis;
    return out;
}

WrapResult WrapText(std::string_view text, double fontPx, double maxWidth, int maxLines,
                    const MeasureFn& measure) {
    WrapResult result;
    if (maxLines <= 0 || !(maxWidth > 0.0))
        return result;
    std::vector<Token> tokens = Tokenize(text);
    if (tokens.empty())
        return result;

    std::vector<std::size_t> lineStarts;
    std::size_t ti = 0;
    while (ti < tokens.size() && static_cast<int>(result.lines.size()) < maxLines) {
        lineStarts.push_back(ti);
        std::string line;
        float lineWidth = 0.0f;
        while (ti < tokens.size()) {
            Token& token = tokens[ti];
            if (token.space) {
                if (line.empty()) {
                    ++ti;
                    continue;
                }
                const std::string probe = line + " ";
                const float probeWidth = Width(measure, probe, fontPx);
                if (static_cast<double>(probeWidth) <= maxWidth) {
                    line = probe;
                    lineWidth = probeWidth;
                    ++ti;
                    continue;
                }
                ++ti;
                break;
            }
            const std::string candidate = line + token.text;
            const float candidateWidth = Width(measure, candidate, fontPx);
            if (static_cast<double>(candidateWidth) <= maxWidth) {
                line = candidate;
                lineWidth = candidateWidth;
                ++ti;
                continue;
            }
            if (!line.empty())
                break;  // 本行到此为止，token 留给下一行
            // 单个词元比整行还宽：按码点硬断（与 CSS overflow-wrap:break-word 同语义）。
            std::size_t take = 0;
            std::size_t index = 0;
            CodePoint cp;
            while (index < token.text.size()) {
                std::size_t next = index;
                CodePoint cur;
                if (!DecodeNext(token.text, next, &cur))
                    break;
                const std::string piece = token.text.substr(0, next);
                if (!piece.empty() && static_cast<double>(Width(measure, piece, fontPx)) > maxWidth)
                    break;
                take = next;
                index = next;
            }
            if (take == 0) {
                std::size_t first = 0;
                DecodeNext(token.text, first, &cp);
                take = first > 0 ? first : token.text.size();
            }
            line = token.text.substr(0, take);
            lineWidth = Width(measure, line, fontPx);
            token.text = token.text.substr(take);
            if (token.text.empty())
                ++ti;
            break;
        }
        line = TrimTrailingSpaces(std::move(line));
        if (line.empty() && ti >= tokens.size())
            break;  // 纯空格文本：一行都不产出
        lineWidth = Width(measure, line, fontPx);
        WrappedLine wrapped;
        wrapped.text = line;
        wrapped.width = lineWidth;
        result.lines.push_back(wrapped);
    }

    const bool truncated = ti < tokens.size();
    result.truncated = truncated;
    if (truncated && !result.lines.empty()) {
        WrappedLine& tail = result.lines.back();
        // 最后一行已经尽力填满了：只需收窄到「+省略号」放得下。空行（整行没内容）才从剩余词元重排。
        const std::string refit = tail.text.empty()
                                      ? FitWithEllipsis(tokens, lineStarts.back(), fontPx, maxWidth, measure)
                                      : ForceEllipsis(tail.text, fontPx, maxWidth, measure);
        tail.text = refit;
        tail.width = Width(measure, refit, fontPx);
        tail.truncated = true;
    }
    for (const WrappedLine& line : result.lines) {
        result.widest = std::max(result.widest, line.width);
    }
    return result;
}

}  // namespace dsh::pet::overlay
