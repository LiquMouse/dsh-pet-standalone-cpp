#include "dsh/app/app.h"
#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

#include "dsh/app/single_instance.h"
#include "dsh/common/log.h"
#include "dsh/common/paths.h"
#include "dsh/common/utf8.h"
#include "dsh/common/version.h"

namespace dsh::app {
namespace {

// 自定义消息：后台线程收到第二次启动的唤醒信号后，通过 PostThreadMessage 送回主线程。
constexpr UINT kMessageWake = WM_APP + 0x11;

void WriteToStderr(std::string_view text) {
    const HANDLE handle = ::GetStdHandle(STD_ERROR_HANDLE);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        dsh::common::log::DebugPrint(dsh::common::WideFromUtf8(text));
        return;
    }
    DWORD written = 0;
    ::WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

void ReportFatal(std::string_view message) {
    std::string line = "dsh-pet-ng: ";
    line.append(message);
    line.append("\n");
    WriteToStderr(line);
    dsh::common::log::DebugPrint(dsh::common::WideFromUtf8(line));
}

}  // namespace

void PrintLineToConsole(std::string_view utf8) {
    HANDLE handle = ::GetStdHandle(STD_OUTPUT_HANDLE);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        if (!::AttachConsole(ATTACH_PARENT_PROCESS)) {
            dsh::common::log::DebugPrint(dsh::common::WideFromUtf8(utf8));
            return;
        }
        handle = ::GetStdHandle(STD_OUTPUT_HANDLE);
        if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
            dsh::common::log::DebugPrint(dsh::common::WideFromUtf8(utf8));
            return;
        }
    }

    DWORD console_mode = 0;
    if (::GetConsoleMode(handle, &console_mode) != 0) {
        const std::wstring wide = dsh::common::WideFromUtf8(utf8);
        DWORD written = 0;
        ::WriteConsoleW(handle, wide.data(), static_cast<DWORD>(wide.size()), &written, nullptr);
        return;
    }

    DWORD written = 0;
    ::WriteFile(handle, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
}

int Run(HINSTANCE instance, const AppOptions& options) {
    (void)instance;

    for (const std::string& warning : options.warnings) {
        dsh::common::log::DebugPrint(dsh::common::WideFromUtf8("dsh-pet-ng: " + warning));
    }

    dsh::common::DataRootRequest request;
    request.dshHomeEnv = dsh::common::EnvironmentVariableUtf8(dsh::common::kDshHomeEnvironmentVariable);
    request.userProfile = dsh::common::UserProfileDirectory();
    request.executableDirectory = dsh::common::ExecutableDirectory();
    request.explicitRoot = options.dataRoot;
    const dsh::common::DataRoot data_root = dsh::common::ResolveDataRoot(request);

    std::error_code directory_error;
    std::filesystem::create_directories(data_root.petDataDirectory, directory_error);
    if (directory_error) {
        ReportFatal("cannot create data directory " + dsh::common::PathToUtf8(data_root.petDataDirectory) +
                    ": " + directory_error.message());
        return 2;
    }

    dsh::common::log::LogOptions log_options;
    log_options.directory = data_root.petDataDirectory;
    std::string log_error;
    const bool log_ready = dsh::common::log::Initialize(log_options, &log_error);
    if (!log_ready) {
        dsh::common::log::DebugPrint(dsh::common::WideFromUtf8("dsh-pet-ng: log unavailable: " + log_error));
    }

    DSH_LOG_INFO("dsh-pet-ng starting: {} (pid {})", dsh::common::FormatVersionLine(),
                 ::GetCurrentProcessId());
    if (!log_ready) {
        DSH_LOG_WARN("log file unavailable: {}", log_error);
    }
    for (const std::string& warning : options.warnings) {
        DSH_LOG_WARN("{}", warning);
    }
    DSH_LOG_INFO("data root: kind={} dsh_home={} pet_data={}", dsh::common::DataRootKindName(data_root.kind),
                 dsh::common::PathToUtf8(data_root.dshHome),
                 dsh::common::PathToUtf8(data_root.petDataDirectory));
    DSH_LOG_INFO("preferred port {} (HTTP host is not started in M1)", options.port);

    // 单实例检查放在日志初始化之后：第二次启动也要在 app.log 里留下痕迹。
    SingleInstance instance_lock;
    std::string instance_error;
    if (!instance_lock.Acquire(data_root.petDataDirectory, &instance_error)) {
        DSH_LOG_INFO(
            "another instance is already running for this data directory; wake signal sent, "
            "exiting (pid {})",
            ::GetCurrentProcessId());
        if (!instance_error.empty()) {
            DSH_LOG_WARN("single-instance: {}", instance_error);
        }
        dsh::common::log::Shutdown();
        return 0;
    }
    if (!instance_error.empty()) {
        DSH_LOG_WARN("single-instance: {}", instance_error);
    }

    DSH_LOG_INFO("M1 skeleton ready: no HTTP host, window or tray yet; entering message loop");

    // 先建出消息队列，后台线程的 PostThreadMessage 才有落点。
    MSG message{};
    ::PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    const DWORD main_thread_id = ::GetCurrentThreadId();
    instance_lock.StartWatching([main_thread_id]() {
        DSH_LOG_INFO("wake request received from a second instance");
        ::PostThreadMessageW(main_thread_id, kMessageWake, 0, 0);
    });

    int exit_code = 0;
    BOOL result = FALSE;
    while ((result = ::GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (message.message == kMessageWake) {
            DSH_LOG_INFO("wake request handled (no settings window wired up in M1)");
            continue;
        }
        ::TranslateMessage(&message);
        ::DispatchMessageW(&message);
    }
    if (result == -1) {
        DSH_LOG_ERROR("message loop failed with error {}", ::GetLastError());
        exit_code = 1;
    }

    instance_lock.StopWatching();
    DSH_LOG_INFO("dsh-pet-ng shutdown (exit code {})", exit_code);
    dsh::common::log::Shutdown();
    return exit_code;
}

}  // namespace dsh::app
