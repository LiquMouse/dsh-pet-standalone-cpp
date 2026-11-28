#include "dsh/system/crash_dump.h"
#include <windows.h>

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <dbghelp.h>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

namespace dsh::system {
namespace {

struct PruneEntry {
    std::filesystem::path path;
    std::filesystem::file_time_type write_time;
    std::uintmax_t size = 0;
};

std::mutex g_mutex;
bool g_installed = false;
std::filesystem::path g_directory;
unsigned g_max_dumps = kDefaultMaxCrashDumps;
std::uint64_t g_max_bytes = kDefaultMaxCrashDumpBytes;
LPTOP_LEVEL_EXCEPTION_FILTER g_previous_filter = nullptr;

bool LooksLikeDump(const std::filesystem::path& path) {
    const std::wstring name = path.filename().wstring();
    return name.rfind(L"crash-", 0) == 0 && name.size() > 6 && name.rfind(L".dmp") == name.size() - 4;
}

LONG WINAPI HandleUnhandledException(EXCEPTION_POINTERS* info) {
    std::filesystem::path dump_path;
    unsigned max_dumps = kDefaultMaxCrashDumps;
    std::uint64_t max_bytes = kDefaultMaxCrashDumpBytes;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_installed) {
            return g_previous_filter != nullptr ? g_previous_filter(info) : EXCEPTION_CONTINUE_SEARCH;
        }
        const std::wstring file_name =
            BuildDumpFileName(L"crash", std::time(nullptr), ::GetCurrentProcessId());
        dump_path = g_directory / file_name;
        max_dumps = g_max_dumps;
        max_bytes = g_max_bytes;
    }

    std::error_code error;
    std::filesystem::create_directories(dump_path.parent_path(), error);
    const HANDLE file = ::CreateFileW(dump_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION exception_info{};
        exception_info.ThreadId = ::GetCurrentThreadId();
        exception_info.ExceptionPointers = info;
        exception_info.ClientPointers = FALSE;
        ::MiniDumpWriteDump(
            ::GetCurrentProcess(), ::GetCurrentProcessId(), file,
            static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory),
            &exception_info, nullptr, nullptr);
        ::CloseHandle(file);
        PruneCrashDumps(dump_path.parent_path(), max_dumps, max_bytes);
    }

    if (g_previous_filter != nullptr) {
        return g_previous_filter(info);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

}  // namespace

std::wstring BuildDumpFileName(std::wstring_view prefix, std::time_t timestamp, unsigned long process_id) {
    std::tm local_time{};
    localtime_s(&local_time, &timestamp);
    wchar_t buffer[128] = {};
    const std::wstring normalized_prefix = prefix.empty() ? std::wstring(L"crash") : std::wstring(prefix);
    swprintf_s(buffer, L"%ls-%04d%02d%02d-%02d%02d%02d-%lu.dmp", normalized_prefix.c_str(),
               local_time.tm_year + 1900, local_time.tm_mon + 1, local_time.tm_mday, local_time.tm_hour,
               local_time.tm_min, local_time.tm_sec, process_id);
    return std::wstring(buffer);
}

unsigned PruneCrashDumps(const std::filesystem::path& directory, unsigned max_dumps,
                         std::uint64_t max_total_bytes) {
    std::error_code error;
    if (!std::filesystem::is_directory(directory, error) || error) {
        return 0;
    }

    std::vector<PruneEntry> entries;
    for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end;
         it.increment(error)) {
        const auto& entry = *it;
        if (!entry.is_regular_file(error) || error) {
            continue;
        }
        if (!LooksLikeDump(entry.path())) {
            continue;
        }
        PruneEntry prune;
        prune.path = entry.path();
        prune.write_time = entry.last_write_time(error);
        prune.size = entry.file_size(error);
        if (error) {
            error.clear();
            continue;
        }
        entries.push_back(std::move(prune));
    }

    std::sort(entries.begin(), entries.end(), [](const PruneEntry& left, const PruneEntry& right) {
        return left.write_time > right.write_time;
    });

    unsigned removed = 0;
    std::uint64_t total = 0;
    for (std::size_t index = 0; index < entries.size(); ++index) {
        const bool within_count = index < max_dumps;
        const bool within_size = total + entries[index].size <= max_total_bytes;
        if (within_count && within_size) {
            total += entries[index].size;
            continue;
        }
        std::error_code remove_error;
        if (std::filesystem::remove(entries[index].path, remove_error) && !remove_error) {
            ++removed;
        }
    }
    return removed;
}

bool InstallCrashHandler(const CrashDumpOptions& options, std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    if (options.directory.empty()) {
        if (error != nullptr) {
            *error = "crash dump directory is empty";
        }
        return false;
    }
    std::error_code directory_error;
    std::filesystem::create_directories(options.directory, directory_error);
    if (directory_error) {
        if (error != nullptr) {
            *error = "cannot create crash dump directory: " + directory_error.message();
        }
        return false;
    }

    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_installed) {
        if (error != nullptr) {
            *error = "crash handler is already installed";
        }
        return false;
    }
    g_directory = options.directory;
    g_max_dumps = options.max_dumps == 0 ? 1u : options.max_dumps;
    g_max_bytes = options.max_total_bytes;
    g_installed = true;
    g_previous_filter = ::SetUnhandledExceptionFilter(&HandleUnhandledException);
    return true;
}

void UninstallCrashHandler() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_installed) {
        return;
    }
    ::SetUnhandledExceptionFilter(g_previous_filter);
    g_previous_filter = nullptr;
    g_installed = false;
    g_directory.clear();
}

bool IsCrashHandlerInstalled() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_installed;
}

}  // namespace dsh::system
