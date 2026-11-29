#include "dsh/app/app.h"
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mmsystem.h>
#include <optional>
#include <psapi.h>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <variant>

#include "dsh/app/data_migration.h"
#include "dsh/app/pet_animation.h"
#include "dsh/app/pet_motion.h"
#include "dsh/app/pet_runtime.h"
#include "dsh/app/single_instance.h"
#include "dsh/app/ui_backend.h"
#include "dsh/pet/anim/anim_decoder.hpp"
#include "dsh/system/toast.h"
#include "dsh/pet/behavior/physics.hpp"
#include "dsh/pet/behavior/sleep.hpp"
#include "dsh/system/crash_dump.h"
#include "dsh/system/shutdown_hooks.h"
#include "dsh/ui/chat_window.h"
#include "dsh/ui/model.h"
#include "dsh/ui/settings_window.h"
#include "dsh/ui/tray_icon.h"
#if DSH_HAVE_HOST
#include "host_app.hpp"
#endif
#include "dsh/common/log.h"
#include "dsh/common/paths.h"
#include "dsh/common/utf8.h"
#include "dsh/common/version.h"

#include "json_types.hpp"

namespace dsh::app {
namespace {

// 自定义消息：后台线程收到第二次启动的唤醒信号后，通过 PostThreadMessage 送回主线程。
constexpr UINT kMessageWake = WM_APP + 0x11;
// /shutdown 触发：跨线程投递到主循环线程，由消息泵退出。
constexpr UINT kMessageExit = WM_APP + 0x12;
// 帧节拍定时器（挂在托盘 owner 窗口上；NULL hwnd 的 WM_TIMER 在本进程收不到）。
constexpr UINT_PTR kFrameTimerId = 0x71;

// 托盘需要一个真实（非 message-only）的隐藏窗口：TrackPopupMenu 必须挂在可见桌面窗口上。
using TrayMessageHandler = std::function<bool(UINT, WPARAM, LPARAM, LRESULT*)>;
TrayMessageHandler g_tray_handler;

LRESULT CALLBACK TrayOwnerProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (g_tray_handler) {
        LRESULT result = 0;
        if (g_tray_handler(message, wparam, lparam, &result))
            return result;
    }
    return ::DefWindowProcW(hwnd, message, wparam, lparam);
}

HWND CreateTrayOwnerWindow(HINSTANCE instance) {
    constexpr wchar_t kClass[] = L"dsh.pet.ng.tray.owner";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = TrayOwnerProc;
    wc.hInstance = instance;
    wc.lpszClassName = kClass;
    ::RegisterClassExW(&wc);  // 已注册会失败，CreateWindowExW 仍可用
    return ::CreateWindowExW(0, kClass, L"dsh-pet-ng tray", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr,
                             instance, nullptr);
}

// 高精度计时（微秒），用于 --perf-probe 的相位拆分。
double QpcMicros() {
    static const double frequency = [] {
        LARGE_INTEGER value{};
        ::QueryPerformanceFrequency(&value);
        return value.QuadPart > 0 ? static_cast<double>(value.QuadPart) : 1.0;
    }();
    LARGE_INTEGER counter{};
    ::QueryPerformanceCounter(&counter);
    return static_cast<double>(counter.QuadPart) * 1000000.0 / frequency;
}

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
        if (parent == directory)
            break;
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

// 验收工具：把资产目录里的每个 .webp 都真正打开并解一帧，统计可用性。
int VerifyClips(const std::string& directory) {
    const std::filesystem::path dir = dsh::common::PathFromUtf8(directory);
    std::error_code error;
    int total = 0;
    int ok = 0;
    int with_alpha = 0;
    std::int64_t total_frames = 0;
    std::vector<std::string> failures;
    for (const auto& entry : std::filesystem::directory_iterator(dir, error)) {
        if (error)
            break;
        if (!entry.is_regular_file())
            continue;
        if (entry.path().extension() != L".webp")
            continue;
        ++total;
        dsh::pet::anim::AnimDecoder decoder;
        std::string clip_error;
        if (!decoder.Open(entry.path(), &clip_error)) {
            failures.push_back(dsh::common::PathToUtf8(entry.path().filename()) + ": " + clip_error);
            continue;
        }
        dsh::pet::anim::AnimFrame frame;
        if (!decoder.NextFrame(dsh::pet::anim::AnimDecoder::SteadyNowMs(), &frame) || frame.bgra == nullptr ||
            frame.width <= 0) {
            failures.push_back(dsh::common::PathToUtf8(entry.path().filename()) + ": no frame");
            continue;
        }
        ++ok;
        if (frame.hasAlpha)
            ++with_alpha;
        total_frames += decoder.Info().frameCount;
    }
    std::printf("verify-clips: total=%d decoded=%d with_alpha=%d frames=%lld failures=%d\n", total, ok,
                with_alpha, static_cast<long long>(total_frames), static_cast<int>(failures.size()));
    for (const std::string& failure : failures)
        std::printf("  FAIL %s\n", failure.c_str());
    return failures.empty() && total > 0 ? 0 : 1;
}

int Run(HINSTANCE instance, const AppOptions& options) {
    (void)instance;

    if (options.verifyClipsDir.has_value()) {
        return VerifyClips(*options.verifyClipsDir);
    }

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
        const MigrationResult migration = migration_disabled
                                              ? MigrationResult{}
                                              : MigrateLegacyData(data_root.petDataDirectory, candidates);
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
                case 0:
                    DSH_LOG_DEBUG("{}", text);
                    break;
                case 1:
                    DSH_LOG_INFO("{}", text);
                    break;
                case 2:
                    DSH_LOG_WARN("{}", text);
                    break;
                default:
                    DSH_LOG_ERROR("{}", text);
                    break;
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
        const std::string adapter = dsh::common::Utf8FromWide(pets.FirstAdapterName());
        if (!adapter.empty())
            DSH_LOG_INFO("overlay d3d adapter: {}", adapter);
    } else {
        DSH_LOG_WARN("pet windows unavailable: {}", pet_error);
    }
    // 动画与「状态 → 表现」的胶水：声明在分支外，消息循环里每 250ms 调一次 poll_state。
    std::vector<std::pair<std::string, std::shared_ptr<PetAnimation>>> animations;
    // 运动（拖拽/抛掷）：每只宠物一个 PetMotion；DIP 与物理像素的换算用本机主屏缩放。
    std::map<std::string, std::shared_ptr<PetMotion>> motions;
    std::map<std::string, std::pair<int, int>> motion_margins;  // (marginL, marginT) 物理像素
    // 右键「动作」菜单：每只宠物可点播的动画名（去重、首次出现顺序）。
    std::map<std::string, std::vector<std::string>> animation_names;
    // 超时睡觉/被吵醒状态机（behavior 纯逻辑）：每只宠物一个。
    std::map<std::string, std::shared_ptr<dsh::pet::behavior::SleepController>> sleepers;
    std::map<std::string, std::shared_ptr<PetAnimation>> animation_by_id;
    std::map<std::string, std::set<int>> cached_frame_keys;
    // 通知帧：sections.notify 的 counter 变了就弹一次托盘气泡（回话完成/余额告急）。
    std::int64_t last_notify_counter = -1;
    struct ToastSink {
        HWND owner = nullptr;
    } toast_sink;
    double motion_scale = 1.0;
    std::int64_t last_motion_tick_ms = 0;
    std::function<void()> poll_state;
    std::map<std::string, std::int64_t> say_counters;
    std::map<std::string, std::int64_t> anim_counters;
    std::string applied_work_state;
    bool has_applied_work_state = false;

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
            animation_options.petRect =
                platform::Rect{info.petRect.x - info.bounds.x, info.petRect.y - info.bounds.y, info.petRect.w,
                               info.petRect.h};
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

            // 运动：物理参数取自该条目（physics 是全局默认字段，合并后每个条目都有）。
            dsh::pet::behavior::PhysicsParams physics;
            bool confine = false;
            try {
                const auto entry_value = dsh::host::Json::parse(entry_json);
                if (const auto it = entry_value.find("confineToScreen");
                    it != entry_value.end() && it->is_boolean()) {
                    confine = it->get<bool>();
                }
                if (const auto it = entry_value.find("physics"); it != entry_value.end() && it->is_object()) {
                    physics.gravity = it->value("gravity", physics.gravity);
                    physics.restitution = it->value("restitution", physics.restitution);
                    physics.ground_friction = it->value("groundFriction", physics.ground_friction);
                    physics.ceiling_bounce = it->value("ceilingBounce", physics.ceiling_bounce);
                    physics.throw_power = it->value("throwPower", physics.throw_power);
                    physics.pet_collision = it->value("petCollision", physics.pet_collision);
                }
            } catch (const std::exception&) {
            }
            MotionConfig motion_config;
            motion_config.size_dip = static_cast<double>(info.configSize);
            motion_config.side_allow_dip = motion_config.size_dip * (200.0 / 640.0);
            motion_config.physics = physics;
            motion_config.confine_to_screen = confine;
            const auto& monitors = pets.Monitors();
            if (!monitors.empty()) {
                motion_scale = platform::ScaleFromDpi(monitors.front().dpi);
                for (const platform::MonitorDesc& monitor : monitors) {
                    const double s = platform::ScaleFromDpi(monitor.dpi);
                    motion_config.work_areas_dip.push_back(dsh::pet::behavior::Rect{
                        monitor.work.x / s, monitor.work.y / s, monitor.work.w / s, monitor.work.h / s});
                    motion_config.panels_dip.push_back(
                        dsh::pet::behavior::Rect{monitor.bounds.x / s, monitor.bounds.y / s,
                                                 monitor.bounds.w / s, monitor.bounds.h / s});
                }
            }
            const double scale = motion_scale > 0 ? motion_scale : 1.0;
            const auto motion =
                std::make_shared<PetMotion>(motion_config, info.petRect.x / scale, info.petRect.y / scale);
            motions[info.id] = motion;
            motion_margins[info.id] = {info.petRect.x - info.bounds.x, info.petRect.y - info.bounds.y};

            animation_names[info.id] = dsh::ui::CollectAnimationNamesFromJson(animations_json);

            const std::string pet_id = info.id;
            PetPointerCallbacks pointer_callbacks;
            const auto& names = animation_names[info.id];
            pointer_callbacks.button = [pet_id, motion, animation, scale, names, &pets](
                                           int button, bool down, platform::Point screen) {
                platform::Rect bounds{};
                if (!pets.BoundsOf(pet_id, &bounds))
                    return;
                const double now = static_cast<double>(::GetTickCount64());
                const platform::Point canvas{screen.x - bounds.x, screen.y - bounds.y};
                if (button == 1) {
                    if (!down)
                        return;
                    // 右键：在光标处弹「动作」菜单（画布坐标）。
                    // 菜单锚点夹进画布：动画池可能有一二十项，按光标弹会被窗口下沿裁掉。
                    // 行高约 38px（overlay 的 MENU_CSS 口径）；保守按 40px 估，留 12px 边距。
                    const double row_height = 40.0;
                    const double menu_height = row_height * static_cast<double>(names.size()) + 24.0;
                    platform::Point anchor = canvas;
                    if (anchor.y + menu_height > bounds.h - 12) {
                        const double shifted = bounds.h - 12 - menu_height;
                        anchor.y = shifted < 12 ? 12 : static_cast<int>(std::lround(shifted));
                    }
                    if (anchor.x + 220 > bounds.w - 12)
                        anchor.x = bounds.w - 232;
                    if (anchor.x < 12)
                        anchor.x = 12;
                    std::vector<dsh::pet::overlay::MenuItem> items;
                    items.reserve(names.size());
                    for (std::size_t index = 0; index < names.size(); ++index) {
                        items.push_back({names[index], static_cast<int>(index), true});
                    }
                    animation->SetMenu(std::move(items), anchor);
                    return;
                }
                if (button != 0)
                    return;
                if (down) {
                    if (animation->MenuOpen()) {
                        const int action = animation->HitTestMenu(canvas);
                        animation->ClearMenu();
                        if (action >= 0 && static_cast<std::size_t>(action) < names.size()) {
                            animation->PlayNamed(names[static_cast<std::size_t>(action)]);
                        }
                        return;
                    }
                    motion->BeginDrag(screen.x / scale, screen.y / scale, now);
                    animation->PlayPool("drag");
                } else {
                    const auto release = motion->EndDrag(now);
                    if (release.click)
                        animation->PlayPool("clicks");
                }
            };
            pointer_callbacks.move = [motion, scale](platform::Point screen) {
                if (!motion->dragging())
                    return;
                const double now = static_cast<double>(::GetTickCount64());
                motion->DragTo(screen.x / scale, screen.y / scale, now);
            };
            pointer_callbacks.hit_test = [pet_id, animation, &pets](platform::Point screen) {
                if (!animation->MenuOpen())
                    return false;
                platform::Rect bounds{};
                if (!pets.BoundsOf(pet_id, &bounds))
                    return false;
                const platform::Point canvas{screen.x - bounds.x, screen.y - bounds.y};
                return animation->HitTestMenu(canvas) >= 0;
            };
            pets.SetPointerCallbacks(info.id, std::move(pointer_callbacks));

            // 超时睡觉：sleepAfterSec 来自该条目配置（默认 30s）；睡眠/被吵醒动画取 events.sleep/wake。
            double sleep_after_sec = 30.0;
            try {
                const auto entry_value = dsh::host::Json::parse(entry_json);
                if (const auto it = entry_value.find("sleepAfterSec");
                    it != entry_value.end() && it->is_number()) {
                    sleep_after_sec = it->get<double>();
                }
            } catch (const std::exception&) {
            }
            dsh::pet::behavior::SleepController::Config sleep_config;
            sleep_config.sleep_after_sec = sleep_after_sec;
            sleep_config.pick_sleep_anim = [animation]() { return animation->SleepClipName(); };
            sleep_config.pick_wake_anim = [animation]() { return animation->WakeClipName(); };
            auto sleeper = std::make_shared<dsh::pet::behavior::SleepController>(sleep_config);
            sleeper->arm(static_cast<double>(::GetTickCount64()));
            sleepers[info.id] = sleeper;
            animation_by_id[info.id] = animation;
            pets.SetFrameProducer(info.id, MakeAnimationProducer(animation));
            animations.emplace_back(info.id, std::move(animation));
            ++running;
        }
        if (options.demoMenu) {
            for (const PetWindowInfo& info : pets.Windows()) {
                const auto& names = animation_names[info.id];
                if (names.empty())
                    continue;
                std::vector<dsh::pet::overlay::MenuItem> items;
                items.reserve(names.size());
                for (std::size_t index = 0; index < names.size(); ++index) {
                    items.push_back({names[index], static_cast<int>(index), true});
                }
                for (auto& [id, animation] : animations) {
                    if (id != info.id)
                        continue;
                    animation->SetMenu(std::move(items), platform::Point{20, 20});
                    break;
                }
            }
        }
        if (options.captureFrameDir.has_value()) {
            // 自检读回：RequestCapture 让窗口层在下一次 Present 后复制后台缓冲，再由 TakeCapture 取回。
            const std::filesystem::path directory =
                std::filesystem::path(dsh::common::WideFromUtf8(*options.captureFrameDir));
            std::error_code error;
            std::filesystem::create_directories(directory, error);
            for (const PetWindowInfo& info : pets.Windows()) {
                std::vector<std::uint8_t> pixels;
                int width = 0;
                int height = 0;
                if (!pets.CaptureFrame(info.id, &pixels, &width, &height)) {
                    DSH_LOG_WARN("capture frame failed for {}", info.id);
                    continue;
                }
                const auto file = directory / (info.id + ".bgra");
                std::ofstream out(file, std::ios::binary);
                out.write(reinterpret_cast<const char*>(pixels.data()),
                          static_cast<std::streamsize>(pixels.size()));
                std::ofstream meta(directory / (info.id + ".txt"));
                meta << width << " " << height << "\n";
                DSH_LOG_INFO("captured {}x{} canvas to {}", width, height, dsh::common::PathToUtf8(file));
            }
        }
        const int presented = pets.PresentAll();
        DSH_LOG_INFO("animation pipeline: {} pet(s), first frame presented on {} window(s)", running,
                     presented);

        // 状态 → 表现：每 250ms 拉一次宿主的 /state（进程内访问器，不走 HTTP），
        // 把 pets.<id>.say 写进气泡、pets.<id>.anim 点播、sections.workStatus 切档位动画。
        poll_state = [&]() {
            const std::string state_json = dsh::host::GetStateJson();
            if (state_json.empty())
                return;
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
                    if (pet_it == pets_it->end())
                        continue;
                    if (const auto say = pet_it->find("say"); say != pet_it->end()) {
                        const std::int64_t counter = say->value("counter", static_cast<std::int64_t>(0));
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
                        const std::int64_t counter = anim->value("counter", static_cast<std::int64_t>(0));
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
                // 通知帧：只在 counter 变化时弹一次。0 = 从未写过，跳过。
                if (const auto notify = sections->find("notify");
                    notify != sections->end() && notify->is_object()) {
                    const std::int64_t counter =
                        notify->value("counter", static_cast<std::int64_t>(0));
                    const bool fresh = last_notify_counter >= 0 && counter != last_notify_counter;
                    if (last_notify_counter < 0) last_notify_counter = counter;
                    if (fresh && counter > 0 && toast_sink.owner != nullptr) {
                        // 通知帧的形状是 {counter, data:{type, ...}}（见 state_store 的 appendFrame）。
                        // type 形如 session/event；气泡里给人看的是 event.kind 或 type 本身。
                        std::string text;
                        if (const auto data = notify->find("data");
                            data != notify->end() && data->is_object()) {
                            if (const auto event = data->find("event");
                                event != data->end() && event->is_object()) {
                                if (const auto kind = event->find("kind");
                                    kind != event->end() && kind->is_string()) {
                                    text = kind->get<std::string>();
                                }
                            }
                            if (text.empty()) {
                                if (const auto frame_type = data->find("type");
                                    frame_type != data->end() && frame_type->is_string()) {
                                    text = frame_type->get<std::string>();
                                }
                            }
                        }
                        if (!text.empty()) {
                            std::string toast_error;
                            if (dsh::system::ShowTrayBubble(toast_sink.owner, 1, nullptr, L"dsh-petNG",
                                                            dsh::common::WideFromUtf8(text).c_str(),
                                                            NIIF_INFO, &toast_error)) {
                                DSH_LOG_INFO("toast shown: {}", text);
                            } else {
                                DSH_LOG_WARN("toast failed: {}", toast_error);
                            }
                        }
                        last_notify_counter = counter;
                    }
                }
                if (const auto work = sections->find("workStatus");
                    work != sections->end() && work->is_object()) {
                    std::string display_state;
                    if (const auto data = work->find("data"); data != work->end() && data->is_object()) {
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
#if DSH_HAVE_HOST
    // 原生 UI：设置窗、聊天窗、托盘。三者共用主线程与消息泵。
    HostSettingsBackend settings_backend;
    HostChatBackend chat_backend;
    HostTrayBackend tray_backend;
    dsh::ui::SettingsWindow settings_window(&settings_backend);
    std::unique_ptr<dsh::ui::ChatWindow> chat_window;
    const bool settings_ready = settings_window.Create(instance);
    if (!settings_ready) {
        DSH_LOG_WARN("settings window unavailable");
    } else {
        const double t0 = QpcMicros();
        const std::string config_json = settings_backend.GetConfigJson();
        const double t1 = QpcMicros();
        const std::string meta_json = settings_backend.GetMetaJson();
        const double t2 = QpcMicros();
        const std::string models_json = settings_backend.GetModelsJson();
        const double t3 = QpcMicros();
        DSH_LOG_INFO("settings backend: config {} bytes ({:.0f}ms), meta {} bytes ({:.0f}ms), models {} "
                     "bytes ({:.0f}ms)",
                     config_json.size(), (t1 - t0) / 1000.0, meta_json.size(), (t2 - t1) / 1000.0,
                     models_json.size(), (t3 - t2) / 1000.0);
        if (options.openSettings) {
            settings_window.Show();
            ::SetForegroundWindow(settings_window.hwnd());
        }
    }
    const std::vector<std::string> pet_ids = pets.PetIds();
    const std::string active_pet = pet_ids.empty() ? std::string("main") : pet_ids.front();
    chat_backend.SetReplySink([&chat_window](std::string_view pet_id, std::string_view text) {
        if (chat_window && chat_window->pet_id() == pet_id)
            chat_window->AppendAssistant(text);
    });
    HWND tray_owner = CreateTrayOwnerWindow(instance);
    dsh::ui::TrayCallbacks tray_callbacks;
    tray_callbacks.onSettings = [&settings_window]() { settings_window.Show(); };
    tray_callbacks.onChat = [&]() {
        if (!chat_window) {
            chat_window = std::make_unique<dsh::ui::ChatWindow>(&chat_backend, active_pet, active_pet);
            if (chat_window->Create(instance)) {
                chat_window->LoadHistory();
            } else {
                DSH_LOG_WARN("chat window create failed");
                chat_window.reset();
                return;
            }
        }
        chat_window->Show();
    };
    tray_callbacks.onAnimation = [](std::string pet_id, std::string animation) {
        std::string error;
        if (!dsh::host::PlayAnimation(pet_id, animation, &error)) {
            DSH_LOG_WARN("play animation '{}' for {} failed: {}", animation, pet_id, error);
        }
    };
    tray_callbacks.onReload = [&]() {
        std::string error;
        if (pets.Reload(pet_options, &error)) {
            DSH_LOG_INFO("windows reloaded from tray menu ({} pet(s))", pets.WindowCount());
        } else {
            DSH_LOG_WARN("reload from tray failed: {}", error);
        }
    };
    const DWORD quit_thread_id = ::GetCurrentThreadId();
    tray_callbacks.onQuit = [quit_thread_id]() { ::PostThreadMessageW(quit_thread_id, kMessageExit, 0, 0); };
    if (options.openChat) {
        // 兜住 C++ 异常：ui 模块的解析错误不该把整个进程 abort 掉（托盘路径同理）。
        // 注意必须放在 std::move(tray_callbacks) 之前——移动后的 std::function 调用会抛
        // std::bad_function_call（这里踩过一次）。
        try {
            tray_callbacks.onChat();
        } catch (const std::exception& exception) {
            DSH_LOG_ERROR("chat window failed: {}", exception.what());
        } catch (...) {
            DSH_LOG_ERROR("chat window failed: unknown exception");
        }
    }
    dsh::ui::TrayIcon tray_icon(&tray_backend, std::move(tray_callbacks));
    toast_sink.owner = tray_owner;
    if (tray_owner != nullptr) {
        g_tray_handler = [&tray_icon](UINT message, WPARAM wparam, LPARAM lparam, LRESULT* result) {
            return tray_icon.HandleMessage(message, wparam, lparam, result);
        };
        if (!tray_icon.Install(tray_owner, instance)) {
            DSH_LOG_WARN("tray icon install failed");
        }
    } else {
        DSH_LOG_WARN("tray owner window create failed ({}), tray disabled", ::GetLastError());
    }
#endif

    // 帧节拍：用真实窗口的 WM_TIMER 驱动（GetMessage 阻塞等消息，空闲时 CPU ≈ 0）。
    const HWND frame_timer_target = tray_owner;
    const auto arm_frame_timer = [frame_timer_target](DWORD delay_ms) {
        if (frame_timer_target == nullptr)
            return;
        ::SetTimer(frame_timer_target, kFrameTimerId, delay_ms < 4 ? 4 : delay_ms, nullptr);
    };
    arm_frame_timer(8);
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

    std::int64_t last_ui_poll_ms = 0;
    // ---- 性能探针（--perf-probe）：测真实管线（解码 → 合成 → Present）的帧耗时与资源 ----
    struct ProbeState {
        bool active = false;
        double seconds = 0;
        std::int64_t started_ms = 0;
        int frames = 0;
        int ticks = 0;
        double worst_frame_ms = 0;
        double total_frame_ms = 0;
        std::uint64_t cpu_start_100ns = 0;
        std::uint64_t wall_start_100ns = 0;
        double first_frame_ms = -1;
        // 相位耗时（微秒）：定位“空闲 CPU 为何不为 0”。
        double us_msg = 0;
        double us_poll = 0;
        double us_tick = 0;
        double us_wait = 0;
        double us_loop = 0;
        // 消息类型直方图：找出“每拍 15ms 到底在处理什么消息”。
        std::map<UINT, long long> message_counts;
    } probe;
    const std::int64_t run_started_ms = static_cast<std::int64_t>(::GetTickCount64());
    if (options.perfProbeSeconds > 0.0) {
        FILETIME creation{}, exit_time{}, kernel{}, user{};
        ::GetProcessTimes(::GetCurrentProcess(), &creation, &exit_time, &kernel, &user);
        probe.active = true;
        probe.seconds = options.perfProbeSeconds;
        probe.started_ms = run_started_ms;
        probe.cpu_start_100ns =
            (static_cast<std::uint64_t>(kernel.dwHighDateTime) << 32 | kernel.dwLowDateTime) +
            (static_cast<std::uint64_t>(user.dwHighDateTime) << 32 | user.dwLowDateTime);
        probe.wall_start_100ns = static_cast<std::uint64_t>(::GetTickCount64()) * 10000ULL;
        ::timeBeginPeriod(1);
        DSH_LOG_INFO("perf probe: {} seconds", probe.seconds);
    }

    int exit_code = 0;
    bool running = true;
    // 阻塞等消息：空闲时 GetMessage 不占 CPU；帧节拍由 kFrameTimerId 的 WM_TIMER 驱动。
    while (running) {
        const BOOL got = ::GetMessageW(&message, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0)
                exit_code = static_cast<int>(message.wParam);
            break;
        }
        if (probe.active)
            ++probe.message_counts[message.message];
        if (message.message == kMessageExit) {
            DSH_LOG_INFO("exit requested; leaving message loop");
            running = false;
            break;
        }
        if (message.message == kMessageWake) {
            DSH_LOG_INFO("wake request: opening settings window");
#if DSH_HAVE_HOST
            if (settings_ready)
                settings_window.Show();
#endif
            continue;
        }
        if (!(message.message == WM_TIMER && message.wParam == kFrameTimerId)) {
            ::TranslateMessage(&message);
            ::DispatchMessageW(&message);
            continue;
        }
        const double loop_start_us = probe.active ? QpcMicros() : 0.0;
        const double after_msg_us = loop_start_us;
        const std::int64_t now_ms = static_cast<std::int64_t>(::GetTickCount64());
        static const bool poll_disabled =
            dsh::common::EnvironmentVariableUtf8(L"DSH_PET_NO_POLL").has_value();
        if (!poll_disabled && now_ms - last_ui_poll_ms >= 250) {
            last_ui_poll_ms = now_ms;
            if (poll_state)
                poll_state();
#if DSH_HAVE_HOST
            chat_backend.PollReplies();
#endif
        }
        const double before_poll_us = probe.active ? QpcMicros() : 0.0;
        const std::int64_t tick_start_ms = static_cast<std::int64_t>(::GetTickCount64());
        const double tick_start_us = probe.active ? QpcMicros() : 0.0;
        // 注意：GPU 帧缓存实测是负收益（62 帧 × 486KB 显存导致 WDDM 换页，CPU 反升到 15.9%），
        // 已回退。platform 的 CacheFrame/PresentCached 保留给「少帧 + 命中率高」的场景，默认不用。
        const int presented_now = pets.Tick();

        // 运动推进：拖拽弹簧 / 抛掷飞行 → 移动窗口（窗口原点 = 宠物盒 - 余量）。
        if (!motions.empty()) {
            const std::int64_t motion_now = static_cast<std::int64_t>(::GetTickCount64());
            double dt = last_motion_tick_ms == 0
                            ? 1.0 / 60.0
                            : static_cast<double>(motion_now - last_motion_tick_ms) / 1000.0;
            last_motion_tick_ms = motion_now;
            dt = std::clamp(dt, 0.001, 1.0 / 30.0);
            for (const auto& [id, motion] : motions) {
                const auto step = motion->Tick(dt);
                if (!step.moved)
                    continue;
                platform::Rect bounds{};
                if (!pets.BoundsOf(id, &bounds))
                    continue;
                const auto margin = motion_margins[id];
                bounds.x = static_cast<int>(std::lround(motion->x() * motion_scale)) - margin.first;
                bounds.y = static_cast<int>(std::lround(motion->y() * motion_scale)) - margin.second;
                pets.MoveWindow(id, bounds);
                if (const auto sleeper_it = sleepers.find(id); sleeper_it != sleepers.end()) {
                    (void)sleeper_it;
                }
                for (auto& [animation_id, animation] : animations) {
                    if (animation_id != id)
                        continue;
                    if (step.landed)
                        animation->PlayPool("idle");
                    break;
                }
            }
        }

        // 睡眠状态机：条件（有工作任务/拖拽/菜单/聊天窗）会阻止进睡；到点播睡眠动画。
        if (!sleepers.empty()) {
            const double sleep_now = static_cast<double>(::GetTickCount64());
            for (auto& [id, sleeper] : sleepers) {
                dsh::pet::behavior::SleepController::Conditions conditions;
                conditions.work_state = !applied_work_state.empty();
                if (const auto motion_it = motions.find(id); motion_it != motions.end()) {
                    conditions.dragging = motion_it->second->dragging();
                }
                if (const auto animation_it = animation_by_id.find(id);
                    animation_it != animation_by_id.end()) {
                    conditions.menu_open = animation_it->second->MenuOpen();
                }
                conditions.chat_open = false;
                sleeper->set_conditions(conditions);
                const auto outcome = sleeper->tick(sleep_now);
                if (outcome.action == dsh::pet::behavior::SleepController::Action::Sleep) {
                    if (const auto animation_it = animation_by_id.find(id);
                        animation_it != animation_by_id.end()) {
                        animation_it->second->PlaySleepClip();
                        DSH_LOG_INFO("pet {} entered sleep", id);
                    }
                }
            }
        }

        const double tick_end_us = probe.active ? QpcMicros() : 0.0;
        if (probe.active) {
            ++probe.ticks;
            const std::int64_t tick_end_ms = static_cast<std::int64_t>(::GetTickCount64());
            // 只有真正 Present 了新帧的那一拍才算“帧时间”：空闲拍（内容没变）不计入，
            // 否则 8ms 空转会被误当成帧耗时与帧率。
            if (presented_now > 0) {
                const double frame_ms = static_cast<double>(tick_end_ms - tick_start_ms);
                ++probe.frames;
                probe.total_frame_ms += frame_ms;
                if (frame_ms > probe.worst_frame_ms)
                    probe.worst_frame_ms = frame_ms;
            }
            if (probe.first_frame_ms < 0 && presented_now > 0) {
                probe.first_frame_ms = static_cast<double>(tick_end_ms - run_started_ms);
            }
            if (tick_end_ms - probe.started_ms >= static_cast<std::int64_t>(probe.seconds * 1000.0)) {
                FILETIME creation{}, exit_time{}, kernel{}, user{};
                ::GetProcessTimes(::GetCurrentProcess(), &creation, &exit_time, &kernel, &user);
                const std::uint64_t cpu_now =
                    (static_cast<std::uint64_t>(kernel.dwHighDateTime) << 32 | kernel.dwLowDateTime) +
                    (static_cast<std::uint64_t>(user.dwHighDateTime) << 32 | user.dwLowDateTime);
                const double wall_s = static_cast<double>(tick_end_ms - probe.started_ms) / 1000.0;
                const double cpu_pct =
                    wall_s > 0 ? (static_cast<double>(cpu_now - probe.cpu_start_100ns) / 10000.0) /
                                     (wall_s * 1000.0) * 100.0
                               : 0.0;
                PROCESS_MEMORY_COUNTERS_EX counters{};
                ::GetProcessMemoryInfo(::GetCurrentProcess(),
                                       reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                       sizeof(counters));
                const double rss_mib = static_cast<double>(counters.WorkingSetSize) / (1024.0 * 1024.0);
                const double private_mib = static_cast<double>(counters.PrivateUsage) / (1024.0 * 1024.0);
                const double avg_fps = wall_s > 0 ? static_cast<double>(probe.frames) / wall_s : 0.0;
                double produce_us = 0;
                double present_us = 0;
                pets.TakeFrameTimings(&produce_us, &present_us);
                DSH_LOG_INFO("perf split: produce ms/frame={:.2f} present ms/frame={:.2f}",
                             probe.frames > 0 ? produce_us / probe.frames / 1000.0 : 0.0,
                             probe.frames > 0 ? present_us / probe.frames / 1000.0 : 0.0);
                DSH_LOG_INFO(
                    "perf: seconds={:.1f} pets={} frames={} ticks={} avg_fps={:.1f} avg_frame_ms={:.2f} "
                    "worst_frame_ms={:.1f} first_frame_ms={:.0f} cpu_pct={:.2f} rss_mib={:.1f} "
                    "private_mib={:.1f} ms/loop msg={:.2f} poll={:.2f} tick={:.2f} wait={:.2f} total={:.2f}",
                    wall_s, pets.WindowCount(), probe.frames, probe.ticks, avg_fps,
                    probe.frames > 0 ? probe.total_frame_ms / probe.frames : 0.0, probe.worst_frame_ms,
                    probe.first_frame_ms < 0 ? 0.0 : probe.first_frame_ms, cpu_pct, rss_mib, private_mib,
                    probe.ticks > 0 ? probe.us_loop / probe.ticks / 1000.0 : 0.0,
                    probe.ticks > 0 ? probe.us_msg / probe.ticks / 1000.0 : 0.0,
                    probe.ticks > 0 ? probe.us_poll / probe.ticks / 1000.0 : 0.0,
                    probe.ticks > 0 ? probe.us_tick / probe.ticks / 1000.0 : 0.0,
                    probe.ticks > 0 ? probe.us_wait / probe.ticks / 1000.0 : 0.0,
                    probe.ticks > 0 ? probe.us_loop / probe.ticks / 1000.0 : 0.0);
                {
                    std::vector<std::pair<long long, UINT>> top;
                    for (const auto& [id, count] : probe.message_counts)
                        top.emplace_back(count, id);
                    std::sort(top.begin(), top.end(),
                              [](const auto& a, const auto& b) { return a.first > b.first; });
                    std::string summary;
                    for (std::size_t i = 0; i < top.size() && i < 6; ++i) {
                        if (!summary.empty())
                            summary += " ";
                        summary += "0x" + [&] {
                            char buffer[16]{};
                            std::snprintf(buffer, sizeof(buffer), "%04X", top[i].second);
                            return std::string(buffer);
                        }() + "=" + std::to_string(top[i].first);
                    }
                    DSH_LOG_INFO("perf messages: {}", summary);
                }
                DSH_LOG_INFO("perf probe finished; exiting");
                ::timeEndPeriod(1);
                running = false;
                break;
            }
        }
        // 等下一拍：默认 8ms；有动画时睡到“下一帧该出现”再醒，空闲（内容不变）不烧 CPU。
        DWORD wait_ms = 16;
        for (const auto& [id, animation] : animations) {
            const std::int64_t until_next = animation->MsUntilNextFrame();
            if (until_next <= 0)
                continue;
            wait_ms = static_cast<DWORD>(std::min<DWORD>(wait_ms, static_cast<DWORD>(until_next)));
        }
        arm_frame_timer(wait_ms);
        if (probe.active) {
            const double after_wait_us = QpcMicros();
            probe.us_msg += after_msg_us - loop_start_us;
            probe.us_poll += before_poll_us - after_msg_us;
            probe.us_tick += tick_end_us - tick_start_us;
            probe.us_loop += after_wait_us - loop_start_us;
        }
    }

#if DSH_HAVE_HOST
    tray_icon.Uninstall();
    g_tray_handler = nullptr;
    if (chat_window)
        chat_window->Close();
    settings_window.Close();
    if (tray_owner != nullptr)
        ::DestroyWindow(tray_owner);
#endif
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
