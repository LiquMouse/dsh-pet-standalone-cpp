#include <windows.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include "dsh/system/crash_dump.h"

using namespace dsh::system;

namespace {

namespace fs = std::filesystem;

struct TempDirectory {
    fs::path path;
    TempDirectory() {
        path = fs::temp_directory_path() /
               (L"dsh-pet-ng-system-test-" + std::to_wstring(::GetCurrentProcessId()) + L"-" +
                std::to_wstring(reinterpret_cast<std::uintptr_t>(this)));
        fs::create_directories(path);
    }
    ~TempDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }
};

void TouchFile(const fs::path& path, std::size_t size, int seconds_offset) {
    {
        std::ofstream out(path, std::ios::binary);
        out << std::string(size, 'x');
    }
    const auto stamp = fs::file_time_type::clock::now() + std::chrono::seconds(seconds_offset);
    fs::last_write_time(path, stamp);
}

}  // namespace

TEST_CASE("crash dump file names carry local time and pid") {
    const std::wstring name = BuildDumpFileName(L"crash", 1700000000, 4321);
    CHECK(name.rfind(L"crash-", 0) == 0);
    CHECK(name.size() > 20);
    CHECK(name.rfind(L"-4321.dmp") == name.size() - 9);

    const std::wstring custom = BuildDumpFileName(L"nightly", 1700000000, 7);
    CHECK(custom.rfind(L"nightly-", 0) == 0);

    const std::wstring fallback = BuildDumpFileName(L"", 1700000000, 8);
    CHECK(fallback.rfind(L"crash-", 0) == 0);
}

TEST_CASE("crash dumps keep the newest three by count") {
    TempDirectory temp;
    for (int index = 1; index <= 5; ++index) {
        TouchFile(temp.path / (L"crash-2026010" + std::to_wstring(index) + L".dmp"), 4, index);
    }
    TouchFile(temp.path / L"unrelated.txt", 4, 100);

    CHECK(PruneCrashDumps(temp.path, 3, 1024 * 1024) == 2);
    CHECK(fs::exists(temp.path / L"crash-20260105.dmp"));
    CHECK(fs::exists(temp.path / L"crash-20260104.dmp"));
    CHECK(fs::exists(temp.path / L"crash-20260103.dmp"));
    CHECK_FALSE(fs::exists(temp.path / L"crash-20260102.dmp"));
    CHECK_FALSE(fs::exists(temp.path / L"crash-20260101.dmp"));
    CHECK(fs::exists(temp.path / L"unrelated.txt"));
}

TEST_CASE("crash dumps also respect the total size budget") {
    TempDirectory temp;
    for (int index = 1; index <= 3; ++index) {
        TouchFile(temp.path / (L"crash-size-" + std::to_wstring(index) + L".dmp"), 10, index);
    }
    CHECK(PruneCrashDumps(temp.path, 3, 15) == 2);
    CHECK(fs::exists(temp.path / L"crash-size-3.dmp"));
    CHECK_FALSE(fs::exists(temp.path / L"crash-size-2.dmp"));
    CHECK_FALSE(fs::exists(temp.path / L"crash-size-1.dmp"));
}

TEST_CASE("crash handler installs once and uninstalls") {
    if (IsCrashHandlerInstalled()) {
        UninstallCrashHandler();
    }
    TempDirectory temp;
    CrashDumpOptions options;
    options.directory = temp.path;
    std::string error;
    CHECK(InstallCrashHandler(options, &error));
    CHECK(error.empty());
    CHECK(IsCrashHandlerInstalled());

    CHECK_FALSE(InstallCrashHandler(options, &error));
    CHECK_FALSE(error.empty());

    UninstallCrashHandler();
    CHECK_FALSE(IsCrashHandlerInstalled());
}
