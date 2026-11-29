#include "utf8.hpp"

#include <algorithm>

namespace dsh::host {
namespace {

constexpr char32_t kReplacement = 0xFFFD;

void AppendUtf8(std::string* out, char32_t cp) {
    if (cp <= 0x7F) {
        out->push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out->push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool IsCollapsibleSpace(char32_t cp) {
    switch (cp) {
        case U' ':
        case U'\t':
        case U'\n':
        case U'\r':
        case U'\f':
        case U'\v':
        case static_cast<char32_t>(0x3000):  // 全角空格
        case static_cast<char32_t>(0x00A0):  // 不换行空格
            return true;
        default:
            return false;
    }
}

}  // namespace

std::vector<char32_t> Utf8ToCodepoints(std::string_view text) {
    std::vector<char32_t> out;
    out.reserve(text.size());
    std::size_t i = 0;
    const std::size_t n = text.size();
    while (i < n) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        char32_t cp = kReplacement;
        std::size_t len = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0) {
            len = 2;
            if (i + 1 < n)
                cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3Fu);
            else {
                cp = kReplacement;
            }
            if (cp < 0x80)
                cp = kReplacement;
        } else if ((c & 0xF0) == 0xE0) {
            len = 3;
            if (i + 2 < n) {
                cp = ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(text[i + 1]) & 0x3Fu) << 6) |
                     (static_cast<unsigned char>(text[i + 2]) & 0x3Fu);
            } else {
                cp = kReplacement;
            }
            if (cp < 0x800)
                cp = kReplacement;
        } else if ((c & 0xF8) == 0xF0) {
            len = 4;
            if (i + 3 < n) {
                cp = ((c & 0x07u) << 18) | ((static_cast<unsigned char>(text[i + 1]) & 0x3Fu) << 12) |
                     ((static_cast<unsigned char>(text[i + 2]) & 0x3Fu) << 6) |
                     (static_cast<unsigned char>(text[i + 3]) & 0x3Fu);
            } else {
                cp = kReplacement;
            }
            if (cp < 0x10000 || cp > 0x10FFFF)
                cp = kReplacement;
        } else {
            cp = kReplacement;
        }
        out.push_back(cp);
        i += len;
    }
    return out;
}

std::string CodepointsToUtf8(const std::vector<char32_t>& points) {
    std::string out;
    out.reserve(points.size());
    for (char32_t cp : points)
        AppendUtf8(&out, cp);
    return out;
}

std::size_t CodepointCount(std::string_view text) {
    return Utf8ToCodepoints(text).size();
}

std::string TruncateCodepoints(std::string_view text, std::size_t max) {
    const std::vector<char32_t> points = Utf8ToCodepoints(text);
    if (points.size() <= max)
        return std::string(text);
    return CodepointsToUtf8(
        std::vector<char32_t>(points.begin(), points.begin() + static_cast<std::ptrdiff_t>(max)));
}

std::string TruncateCollapsed(std::string_view text, std::size_t max) {
    const std::vector<char32_t> points = Utf8ToCodepoints(text);
    std::vector<char32_t> squeezed;
    squeezed.reserve(points.size());
    bool pendingSpace = false;
    bool started = false;
    for (char32_t cp : points) {
        if (IsCollapsibleSpace(cp)) {
            if (started)
                pendingSpace = true;
            continue;
        }
        if (pendingSpace) {
            squeezed.push_back(U' ');
            pendingSpace = false;
        }
        squeezed.push_back(cp);
        started = true;
    }
    if (squeezed.empty())
        return std::string();
    if (squeezed.size() > max) {
        std::vector<char32_t> cut(squeezed.begin(), squeezed.begin() + static_cast<std::ptrdiff_t>(max));
        std::string out = CodepointsToUtf8(cut);
        out += "…";
        return out;
    }
    return CodepointsToUtf8(squeezed);
}

std::string TrimAscii(std::string_view text) {
    const std::vector<char32_t> points = Utf8ToCodepoints(text);
    std::size_t begin = 0;
    std::size_t end = points.size();
    while (begin < end && IsCollapsibleSpace(points[begin]))
        ++begin;
    while (end > begin && IsCollapsibleSpace(points[end - 1]))
        --end;
    return CodepointsToUtf8(std::vector<char32_t>(points.begin() + static_cast<std::ptrdiff_t>(begin),
                                                  points.begin() + static_cast<std::ptrdiff_t>(end)));
}

}  // namespace dsh::host
