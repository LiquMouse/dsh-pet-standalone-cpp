// 崩溃 dump 端到端验收工装：安装系统模块的 crash handler，然后触发一次未处理访问冲突。
// 不作为产品组件构建进安装包；只在 tests/system 下由 CTest 的 CMake 脚本调用并清理产物。
#include <windows.h>

#include <filesystem>
#include <string>

#include "dsh/system/crash_dump.h"

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        return 2;
    }
    dsh::system::CrashDumpOptions options;
    options.directory = std::filesystem::path(argv[1]);
    std::string error;
    if (!dsh::system::InstallCrashHandler(options, &error)) {
        return 3;
    }

    volatile int* invalid = nullptr;
    *invalid = 42;  // 触发 EXCEPTION_ACCESS_VIOLATION，交给 SetUnhandledExceptionFilter
    return 0;
}
