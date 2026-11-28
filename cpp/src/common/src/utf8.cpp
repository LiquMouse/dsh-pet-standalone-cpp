#include "dsh/common/utf8.h"
#include <windows.h>

#include <climits>
#include <stdexcept>

namespace dsh::common {
namespace {

int CheckedLength(std::size_t length) {
    if (length > static_cast<std::size_t>(INT_MAX)) {
        throw std::runtime_error("UTF-8/UTF-16 conversion input is too long");
    }
    return static_cast<int>(length);
}

}  // namespace

std::wstring WideFromUtf8(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int length = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                                             CheckedLength(utf8.size()), nullptr, 0);
    if (length <= 0) {
        throw std::runtime_error("invalid UTF-8 input");
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    if (::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), CheckedLength(utf8.size()),
                              wide.data(), length) <= 0) {
        throw std::runtime_error("invalid UTF-8 input");
    }
    return wide;
}

std::string Utf8FromWide(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    const int length = ::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(),
                                             CheckedLength(wide.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0) {
        throw std::runtime_error("invalid UTF-16 input");
    }
    std::string utf8(static_cast<std::size_t>(length), '\0');
    if (::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), CheckedLength(wide.size()),
                              utf8.data(), length, nullptr, nullptr) <= 0) {
        throw std::runtime_error("invalid UTF-16 input");
    }
    return utf8;
}

bool TryWideFromUtf8(std::string_view utf8, std::wstring& out) {
    try {
        out = WideFromUtf8(utf8);
        return true;
    } catch (const std::runtime_error&) {
        out.clear();
        return false;
    }
}

bool TryUtf8FromWide(std::wstring_view wide, std::string& out) {
    try {
        out = Utf8FromWide(wide);
        return true;
    } catch (const std::runtime_error&) {
        out.clear();
        return false;
    }
}

}  // namespace dsh::common
