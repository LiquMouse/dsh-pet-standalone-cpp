#include "dsh/app/app.h"
#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <variant>

#include "dsh/app/data_migration.h"
#include "dsh/app/pet_animation.h"
#include "dsh/app/pet_runtime.h"
#include "dsh/app/single_instance.h"
#include "dsh/system/crash_dump.h"
#include "dsh/system/shutdown_hooks.h"
#if DSH_HAVE_HOST
#include "host_app.hpp"
#endif
#include "json_types.hpp"
#include "dsh/common/log.h"
#include "dsh/common/paths.h"
#include "dsh/common/utf8.h"
#include "dsh/common/version.h"

namespace dsh::app {
namespace {

// 自定义消息：后台线程收到第二次启动的唤醒信号后，通过 PostThreadMessage 送回主线程。
constexpr UINT kMessageWake = WM_APP + 0x11;
// /shutdown 触发：跨线程投递到主循环线程，由消息泵退出。
constexpr UINT kMessageExit = WM_APP + 0x12;

// 包根：assets/config.jsonc 所在目录。打包版与 exe 同级，开发版在仓库根（向上最多 4 层）。
std::filesystem::path FindPackageRoot() {
    if (const auto override = dsh::common::EnvironmentVariableUtf8(L"DSH_PET_PACKAGE_ROOT");
        override.has_value() && !override->empty()) {
        return std::filesystem::path(dsh::common::WideFromUtf8(*override));
    }
    std::filesystem::path directory = dsh::common::ExecutableDirectory();
    for (int depth = 0; depth < 5 && !directory.empty(); ++depth) {
        std::error_code error;
        if (std::filesystem::exists(directory / L"assets" / L"config.jsonc", error) && !error) {
            return directory;
        }
        const auto parent = directory.parent_path();
        if (parent == directory) break;
        directory = parent;
    }
    return dsh::common::ExecutableDirectory();
}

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

    // 崩溃转储尽早装上：越早，越能抓到启动期（配置/图形初始化）的崩溃。
    dsh::system::CrashDumpOptions crash_options;
    crash_options.directory = data_root.petDataDirectory;
    std::string crash_error;
    if (dsh::system::InstallCrashHandler(crash_options, &crash_error)) {
        DSH_LOG_INFO("crash handler installed: {}", dsh::common::PathToUtf8(data_root.petDataDirectory));
    } else {
        DSH_LOG_WARN("crash handler unavailable: {}", crash_error);
    }
    if (!log_ready) {
        DSH_LOG_WARN("log file unavailable: {}", log_error);
    }
    for (const std::string& warning : options.warnings) {
        DSH_LOG_WARN("{}", warning);
    }
    // 首次启动接管旧版数据：候选是旧安装目录 / %APPDATA% / ~/.dsh 三处，只复制不移动。
    // 放在日志初始化之后：日志已存在不算用户数据（DirectoryHasUserData 会忽略 app.log），
    // 但这样“到底迁没迁、从哪迁的”能留下证据。
    {
        std::vector<LegacyDir> candidates;
        const auto app_data = dsh::common::EnvironmentVariableUtf8(L"APPDATA");
        candidates = LegacyDataDirs(
            dsh::common::ExecutableDirectory(),
            app_data.has_value() ? dsh::common::PathFromUtf8(*app_data) : std::filesystem::path(),
            dsh::common::UserProfileDirectory());
        for (const LegacyDir& candidate : candidates) {
            std::error_code exists_error;
            const bool exists = std::filesystem::is_directory(candidate.path, exists_error) && !exists_error;
            DSH_LOG_INFO("legacy data candidate {}: {} ({})", candidate.label,
                         dsh::common::PathToUtf8(candidate.path), exists ? "exists" : "absent");
        }
        // 与旧版逐字对齐：DSH_PET_SKIP_MIGRATION=1 时不接管（自动化测试/临时 profile 用）。
        const auto skip_migration = dsh::common::EnvironmentVariableUtf8(L"DSH_PET_SKIP_MIGRATION");
        const bool migration_disabled = skip_migration.has_value() && *skip_migration == "1";
        if (migration_disabled) {
            DSH_LOG_INFO("legacy data migration disabled by DSH_PET_SKIP_MIGRATION=1");
        }
        const MigrationResult migration =
            migration_disabled ? MigrationResult{} : MigrateLegacyData(data_root.petDataDirectory, candidates);
        if (migration.migrated) {
            DSH_LOG_INFO("migrated legacy data from {}", dsh::common::PathToUtf8(migration.source));
        } else if (!migration.error.empty()) {
            DSH_LOG_WARN("legacy data migration failed: {}", migration.error);
        }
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

    // 本地 HTTP 服务：契约的唯一入口。host 失败时直接退出，不要留下“进程活着但没有任何
    // 服务”的半死状态——bridge 与脚本会把那当成端口冲突无限重试。
    std::optional<int> host_port;
    if (!options.noHost) {
#if DSH_HAVE_HOST
        dsh::host::HostStartOptions host_options;
        host_options.preferredPort = options.port;
        host_options.dataRoot = data_root.dshHome;
        host_options.version = dsh::common::kVersionString;
        host_options.log = [](int level, std::string_view message) {
            const std::string text(message);
            switch (level) {
                case 0: DSH_LOG_DEBUG("{}", text); break;
                case 1: DSH_LOG_INFO("{}", text); break;
                case 2: DSH_LOG_WARN("{}", text); break;
                default: DSH_LOG_ERROR("{}", text); break;
            }
        };
        const DWORD loop_thread_id = ::GetCurrentThreadId();
        host_options.request_exit = [loop_thread_id]() {
            DSH_LOG_INFO("shutdown requested via POST /shutdown");
            ::PostThreadMessageW(loop_thread_id, kMessageExit, 0, 0);
        };
        auto started = dsh::host::StartHost(host_options);
        if (const auto* handle = std::get_if<dsh::host::HostHandle>(&started)) {
            host_port = handle->port;
            DSH_LOG_INFO("http host listening on 127.0.0.1:{}", *host_port);
            if (*host_port != options.port) {
                DSH_LOG_WARN("preferred port {} was busy; serving on {}", options.port, *host_port);
            }
        } else {
            ReportFatal("http host failed to start: " + std::get<std::string>(started));
            instance_lock.StopWatching();
            dsh::common::log::Shutdown();
            return 3;
        }
#else
        DSH_LOG_WARN("http host is not linked in this build (host_app.hpp missing); --no-host implied");
#endif
    } else {
        DSH_LOG_INFO("--no-host: local HTTP service disabled");
    }

    // 宠物窗口：按配置把每只 desktop/both 的宠物落成一个透明覆盖层窗口。
    // 包根用于找 assets/config.jsonc：优先 DSH_PET_PACKAGE_ROOT，其次从 exe 目录向上找。
    PetRuntime pets;
    std::string pet_error;
    PetRuntimeOptions pet_options;
    pet_options.dshHome = data_root.dshHome;
    pet_options.packageRoot = FindPackageRoot();
    if (pets.Reload(pet_options, &pet_error)) {
        DSH_LOG_INFO("pet windows: {} ({})", pets.WindowCount(), pets.DescribeWindows());
    } else {
        DSH_LOG_WARN("pet windows unavailable: {}", pet_error);
    }
    // 动画与「状态 → 表现」的胶水：声明在分支外，消息循环里每 250ms 调一次 poll_state。
    std::vector<std::pair<std::string, std::shared_ptr<PetAnimation>>> animations;
    std::function<void()> poll_state;
    std::map<std::string, std::int64_t> say_counters;
    std::map<std::string, std::int64_t> anim_counters;
    std::string applied_work_state;
    bool has_applied_work_state = false;
    std::int64_t last_state_poll_ms = 0;

    if (options.testPattern) {
        for (const std::string& id : pets.PetIds()) {
            pets.SetFrameProducer(id, MakeTestPatternProducer());
        }
        const int presented = pets.PresentAll();
        DSH_LOG_INFO("--test-pattern: presented {} pet window(s)", presented);
    } else if (pets.WindowCount() > 0) {
        // 真实动画管线：每只宠物一个 AnimDecoder + FrameComposer，喂给窗口层 Present。
        AnimationAssets assets;
        assets.webpDir = pet_options.packageRoot / L"assets" / L"webp";
        assets.userAnimWebpDir = data_root.petDataDirectory / L"main-animation" / L"webp";
        assets.fontFile = pet_options.packageRoot / L"assets" / L"fonts" / L"上首软糖体.ttf";
        assets.memesDir = pet_options.packageRoot / L"assets" / L"memes";
        int running = 0;
        for (const PetWindowInfo& info : pets.Windows()) {
            const std::string entry_json = pets.EntryConfigJson(info.entry);
            std::string animations_json;
            std::string font_json;
            try {
                const auto entry_value = dsh::host::Json::parse(entry_json);
                if (const auto it = entry_value.find("animations"); it != entry_value.end()) {
                    animations_json = it->dump();
                }
                if (const auto it = entry_value.find("font"); it != entry_value.end()) {
                    font_json = it->dump();
                }
            } catch (const std::exception&) {
                DSH_LOG_WARN("pet {} has no readable entry config; skipping animation", info.id);
                continue;
            }
            PetAnimation::Options animation_options;
            animation_options.assets = assets;
            animation_options.animationsJson = animations_json;
            animation_options.fontJson = font_json;
            animation_options.canvas = platform::Rect{0, 0, info.bounds.w, info.bounds.h};
            animation_options.petRect = platform::Rect{info.petRect.x - info.bounds.x,
                                                      info.petRect.y - info.bounds.y,
                                                      info.petRect.w, info.petRect.h};
            animation_options.bottomPadPx = info.bottomPad;
            std::string animation_error;
            std::shared_ptr<PetAnimation> animation =
                PetAnimation::Create(animation_options, &animation_error);
            if (!animation) {
                DSH_LOG_WARN("pet {} animation unavailable: {}", info.id, animation_error);
                continue;
            }
            DSH_LOG_INFO("pet {} animation: clip={} font={}", info.id, animation->CurrentClip(),
                         animation->DescribeFont());
            pets.SetFrameProducer(info.id, MakeAnimationProducer(animation));
            animations.emplace_back(info.id, std::move(animation));
            ++running;
        }
        const int presented = pets.PresentAll();
        DSH_LOG_INFO("animation pipeline: {} pet(s), first frame presented on {} window(s)", running,
                     presented);

        // 状态 → 表现：每 250ms 拉一次宿主的 /state（进程内访问器，不走 HTTP），
        // 把 pets.<id>.say 写进气泡、pets.<id>.anim 点播、sections.workStatus 切档位动画。
        poll_state = [&]() {
            const std::string state_json = dsh::host::GetStateJson();
            if (state_json.empty()) return;
            dsh::host::Json state;
            try {
                state = dsh::host::Json::parse(state_json);
            } catch (const std::exception&) {
                return;
            }
            const auto pets_it = state.find("pets");
            if (pets_it != state.end() && pets_it->is_object()) {
                for (const auto& [id, animation] : animations) {
                    const auto pet_it = pets_it->find(id);
                    if (pet_it == pets_it->end()) continue;
                    if (const auto say = pet_it->find("say"); say != pet_it->end()) {
                        const std::int64_t counter =
                            say->value("counter", static_cast<std::int64_t>(0));
                        if (say_counters[id] != counter) {
                            say_counters[id] = counter;
                            std::string text;
                            if (const auto data = say->find("data");
                                data != say->end() && data->is_object()) {
                                text = data->value("text", std::string());
                            }
                            animation->SetSayText(std::move(text));
                        }
                    }
                    if (const auto anim = pet_it->find("anim"); anim != pet_it->end()) {
                        const std::int64_t counter =
                            anim->value("counter", static_cast<std::int64_t>(0));
                        if (anim_counters[id] != counter) {
                            anim_counters[id] = counter;
                            if (const auto data = anim->find("data");
                                data != anim->end() && data->is_object()) {
                                animation->PlayNamed(data->value("name", std::string()));
                            }
                        }
                    }
                }
            }
            if (const auto sections = state.find("sections");
                sections != state.end() && sections->is_object()) {
                if (const auto work = sections->find("workStatus");
                    work != sections->end() && work->is_object()) {
                    std::string display_state;
                    if (const auto data = work->find("data");
                        data != work->end() && data->is_object()) {
                        if (const auto value = data->find("state");
                            value != data->end() && value->is_string()) {
                            display_state = value->get<std::string>();
                        }
                    }
                    if (!has_applied_work_state || display_state != applied_work_state) {
                        has_applied_work_state = true;
                        applied_work_state = display_state;
                        for (const auto& [id, animation] : animations) {
                            animation->SetWorkState(display_state);
                        }
                        DSH_LOG_INFO("work status changed: {}",
                                     display_state.empty() ? "idle" : display_state);
                    }
                }
            }
        };
    }
    DSH_LOG_INFO("entering message loop");

    // 消息泵 + 帧节拍：不用 SetTimer（NULL hwnd 的 WM_TIMER 在本进程实测收不到），
    // 改成 PeekMessage + MsgWaitForMultipleObjects 的循环——动画管线后续要靠它稳定出帧，
    // 也避免定时器消息和窗口消息抢优先级。

    // 先建出消息队列，后台线程的 PostThreadMessage 才有落点。
    MSG message{};
    ::PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    const DWORD main_thread_id = ::GetCurrentThreadId();
    instance_lock.StartWatching([main_thread_id]() {
        DSH_LOG_INFO("wake request received from a second instance");
        ::PostThreadMessageW(main_thread_id, kMessageWake, 0, 0);
    });

    int exit_code = 0;
    bool running = true;
    while (running) {
        while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != 0) {
            if (message.message == WM_QUIT) {
                exit_code = static_cast<int>(message.wParam);
                running = false;
                break;
            }
            if (message.message == kMessageExit) {
                DSH_LOG_INFO("exit requested; leaving message loop");
                running = false;
                break;
            }
            if (message.message == kMessageWake) {
                DSH_LOG_INFO("wake request handled (no settings window wired up yet)");
                continue;
            }
            ::TranslateMessage(&message);
            ::DispatchMessageW(&message);
        }
        if (!running) break;
        if (poll_state) {
            const std::int64_t now_ms = static_cast<std::int64_t>(::GetTickCount64());
            if (now_ms - last_state_poll_ms >= 250) {
                last_state_poll_ms = now_ms;
                poll_state();
            }
        }
        pets.Tick();
        // 等下一拍（最多 8ms）：有输入或被唤醒立刻返回，空闲时也不烧 CPU。
        ::MsgWaitForMultipleObjectsEx(0, nullptr, 8, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }

    instance_lock.StopWatching();
    // 退出清理按 LIFO：后注册先执行，保证宠物窗先释放、HTTP 服务后停。
    dsh::system::ShutdownHooks hooks;
    hooks.Register("pet-windows", [&pets] { pets.Stop(); });
#if DSH_HAVE_HOST
    if (!options.noHost) {
        hooks.Register("http-host", [] {
            dsh::host::StopHost();
            DSH_LOG_INFO("http host stopped");
        });
    }
#endif
    hooks.RunAll();
    dsh::system::UninstallCrashHandler();
    DSH_LOG_INFO("dsh-pet-ng shutdown (exit code {})", exit_code);
    dsh::common::log::Shutdown();
    return exit_code;
}

}  // namespace dsh::app
