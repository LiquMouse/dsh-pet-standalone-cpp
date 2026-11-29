#include "dsh/app/pet_runtime.h"
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <shellscalingapi.h>
#include <unordered_map>
#include <utility>

#include "dsh/app/pet_layout.h"
#include "dsh/common/log.h"
#include "dsh/common/paths.h"

#include "config_store.hpp"
#include "json_types.hpp"
#include "paths.hpp"

namespace dsh::app {
namespace {

std::string EntryErrorMessage(const std::exception& error) {
    return error.what();
}

std::vector<platform::MonitorDesc> EnumerateMonitors() {
    std::vector<platform::MonitorDesc> monitors;
    ::EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM context) -> BOOL {
            auto* list = reinterpret_cast<std::vector<platform::MonitorDesc>*>(context);
            MONITORINFO info{};
            info.cbSize = sizeof(info);
            if (!::GetMonitorInfoW(monitor, &info))
                return TRUE;
            platform::MonitorDesc desc;
            desc.bounds = platform::Rect{info.rcMonitor.left, info.rcMonitor.top,
                                         info.rcMonitor.right - info.rcMonitor.left,
                                         info.rcMonitor.bottom - info.rcMonitor.top};
            desc.work =
                platform::Rect{info.rcWork.left, info.rcWork.top, info.rcWork.right - info.rcWork.left,
                               info.rcWork.bottom - info.rcWork.top};
            desc.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
            UINT dpiX = 96;
            UINT dpiY = 96;
            if (SUCCEEDED(::GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiX > 0) {
                desc.dpi = dpiX;
            }
            list->push_back(desc);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&monitors));
    if (monitors.empty()) {
        platform::MonitorDesc fallback;
        fallback.bounds =
            platform::Rect{0, 0, ::GetSystemMetrics(SM_CXSCREEN), ::GetSystemMetrics(SM_CYSCREEN)};
        fallback.work = fallback.bounds;
        fallback.primary = true;
        monitors.push_back(fallback);
    }
    return monitors;
}

int PrimaryIndex(const std::vector<platform::MonitorDesc>& monitors) {
    for (std::size_t index = 0; index < monitors.size(); ++index) {
        if (monitors[index].primary)
            return static_cast<int>(index);
    }
    return 0;
}

double NumberOr(const dsh::host::Json& object, const char* key, double fallback) {
    if (!object.is_object())
        return fallback;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_number())
        return fallback;
    return it->get<double>();
}

std::string StringOr(const dsh::host::Json& object, const char* key, std::string fallback) {
    if (!object.is_object())
        return fallback;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_string())
        return fallback;
    return it->get<std::string>();
}

bool BoolOr(const dsh::host::Json& object, const char* key, bool fallback) {
    if (!object.is_object())
        return fallback;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_boolean())
        return fallback;
    return it->get<bool>();
}

struct PetView {
    std::string id;
    std::string name;
    std::string entry;
    int size = 462;
    std::string display = "both";
    Corner corner = Corner::kTopRight;
    double marginX = 24.0;
    double marginY = 100.0;
};

std::vector<PetView> CollectPets(const dsh::host::Json& merged) {
    std::vector<PetView> pets;
    if (!merged.is_object())
        return pets;
    for (auto entry_it = merged.begin(); entry_it != merged.end(); ++entry_it) {
        const std::string entry = entry_it.key();
        const dsh::host::Json& conf = entry_it.value();
        if (!conf.is_object())
            continue;
        const auto list_it = conf.find("pets");
        if (list_it == conf.end() || !list_it->is_array())
            continue;
        for (const dsh::host::Json& pet : *list_it) {
            PetView view;
            view.id = StringOr(pet, "id", "");
            if (view.id.empty())
                continue;
            view.name = StringOr(pet, "name", view.id);
            view.entry = entry;
            const double size = NumberOr(pet, "size", 462.0);
            view.size = static_cast<int>(std::lround(size > 0 ? size : 462.0));
            view.display = StringOr(pet, "display", "both");
            if (view.display == "none" || view.display == "web")
                continue;
            const auto position_it = pet.find("position");
            if (position_it != pet.end() && position_it->is_object()) {
                const auto corner = ParseCorner(StringOr(*position_it, "corner", "top-right"));
                if (corner.has_value())
                    view.corner = *corner;
                view.marginX = NumberOr(*position_it, "marginX", 24.0);
                view.marginY = NumberOr(*position_it, "marginY", 100.0);
            }
            pets.push_back(std::move(view));
        }
    }
    return pets;
}

}  // namespace

struct PetRuntime::Impl {
    PetRuntimeOptions options;
    std::string configVersion;
    std::int64_t lastVersionCheckMs = 0;

    // 把 OverlayWindowEvents 的虚函数转给 app 的 std::function 回调。
    class EventAdapter : public platform::OverlayWindowEvents {
    public:
        static constexpr int kHitClient = 1;  // HTCLIENT
        PetPointerCallbacks callbacks;
        void OnMouseButton(int button, bool down, platform::Point screen) override {
            if (callbacks.button)
                callbacks.button(button, down, screen);
        }
        void OnMouseMove(platform::Point screen) override {
            if (callbacks.move)
                callbacks.move(screen);
        }
        int OnHitTest(platform::Point screen, int default_result) override {
            if (callbacks.hit_test && callbacks.hit_test(screen))
                return kHitClient;
            return default_result;
        }
    };

    struct Window {
        PetView view;
        platform::Rect bounds;
        platform::Rect pet_rect;
        int bottom_pad = 0;
        std::unique_ptr<platform::OverlayWindow> window;
        std::unique_ptr<EventAdapter> events;
        FrameProducer producer;
        std::vector<std::uint8_t> canvas;
    };

    std::vector<Window> windows;
    std::vector<platform::MonitorDesc> monitors;
    std::set<std::string> skip_present;
    double produce_us = 0;
    double present_us = 0;
};

PetRuntime::PetRuntime() : impl_(std::make_unique<Impl>()) {}
PetRuntime::~PetRuntime() = default;

bool PetRuntime::Reload(const PetRuntimeOptions& options, std::string* error) {
    // 重建时保留同 id 宠物的帧生产者，否则配置热重载后画面会变空白（动画停了但窗口还在）。
    std::unordered_map<std::string, FrameProducer> producers;
    for (const auto& window : impl_->windows) {
        if (window.producer)
            producers.emplace(window.view.id, window.producer);
    }
    std::vector<Impl::Window> next;
    try {
        dsh::host::ConfigStore store(dsh::host::MakeConfigPaths(options.packageRoot, options.dshHome));
        const dsh::host::Json merged = store.MergeAll();
        const std::vector<PetView> pets = CollectPets(merged);
        const std::vector<platform::MonitorDesc> monitors = EnumerateMonitors();
        impl_->monitors = monitors;
        int primary = PrimaryIndex(monitors);
        // 排障/验收：DSH_PET_MONITOR_INDEX=n 强制把宠物放到第 n 块屏（多屏/多适配器机器上用）。
        if (const auto override_index = dsh::common::EnvironmentVariableUtf8(L"DSH_PET_MONITOR_INDEX");
            override_index.has_value()) {
            try {
                const int index = std::stoi(*override_index);
                if (index >= 0 && index < static_cast<int>(monitors.size()))
                    primary = index;
            } catch (const std::exception&) {
            }
        }
        for (const PetView& pet : pets) {
            const platform::MonitorDesc& monitor = monitors[static_cast<std::size_t>(primary)];
            const double scale = platform::ScaleFromDpi(monitor.dpi);
            PlacementInput input;
            input.stage = ComputeStageMetrics(static_cast<double>(pet.size), 0.0);
            input.corner = pet.corner;
            input.marginX = pet.marginX;
            input.marginY = pet.marginY;
            input.dpiScale = scale;
            const PlacementResult placement = PlacePet(input, monitor);

            platform::OverlayWindow::Options window_options;
            window_options.bounds = placement.window;
            window_options.title = L"dsh-pet-ng " + dsh::host::PathFromUtf8(pet.id).wstring();
            window_options.windowClass = L"dsh.pet.overlay";
            window_options.topmost = true;
            window_options.enableClickThrough = options.clickThrough;
            platform::OverlayWindow::Status status = platform::OverlayWindow::Status::ok;
            std::wstring window_error;
            auto window = platform::OverlayWindow::Create(window_options, &status, &window_error);
            if (!window || !window->IsValid()) {
                if (error != nullptr) {
                    *error = "overlay window for pet '" + pet.id + "' failed (status " +
                             std::to_string(static_cast<int>(status)) + ")";
                }
                continue;
            }
            Impl::Window entry;
            entry.view = pet;
            entry.bounds = placement.window;
            entry.pet_rect = placement.pet;
            entry.bottom_pad = static_cast<int>(
                std::lround(static_cast<double>(placement.pet.h) * (kCanvasH - kFeetY) / kCanvasH));
            entry.window = std::move(window);
            entry.events = std::make_unique<Impl::EventAdapter>();
            entry.window->SetEvents(entry.events.get());
            if (const auto it = producers.find(pet.id); it != producers.end()) {
                entry.producer = it->second;
            }
            next.push_back(std::move(entry));
        }
    } catch (const std::exception& exception) {
        if (error != nullptr)
            *error = EntryErrorMessage(exception);
        return false;
    }

    impl_->windows = std::move(next);
    impl_->options = options;
    try {
        dsh::host::ConfigStore store(dsh::host::MakeConfigPaths(options.packageRoot, options.dshHome));
        impl_->configVersion = store.ConfigVersion();
    } catch (const std::exception&) {
        impl_->configVersion.clear();
    }
    impl_->lastVersionCheckMs = static_cast<std::int64_t>(::GetTickCount64());
    DSH_LOG_INFO(
        "pet config version: {} (user file: {})", impl_->configVersion,
        dsh::host::PathToUtf8(dsh::host::MakeConfigPaths(options.packageRoot, options.dshHome).userFile));
    return true;
}

void PetRuntime::Stop() {
    impl_->windows.clear();
}

std::vector<std::string> PetRuntime::PetIds() const {
    std::vector<std::string> ids;
    ids.reserve(impl_->windows.size());
    for (const auto& window : impl_->windows)
        ids.push_back(window.view.id);
    return ids;
}

std::size_t PetRuntime::WindowCount() const {
    return impl_->windows.size();
}

std::string PetRuntime::EntryConfigJson(const std::string& entry) const {
    if (entry.empty() || impl_->options.dshHome.empty())
        return {};
    try {
        dsh::host::ConfigStore store(
            dsh::host::MakeConfigPaths(impl_->options.packageRoot, impl_->options.dshHome));
        const dsh::host::Json merged = store.MergeAll();
        const auto it = merged.find(entry);
        if (it == merged.end())
            return {};
        return it->dump();
    } catch (const std::exception&) {
        return {};
    }
}

std::vector<PetWindowInfo> PetRuntime::Windows() const {
    std::vector<PetWindowInfo> out;
    out.reserve(impl_->windows.size());
    for (const auto& window : impl_->windows) {
        PetWindowInfo info;
        info.id = window.view.id;
        info.name = window.view.name;
        info.entry = window.view.entry;
        info.bounds = window.bounds;
        info.petRect = window.pet_rect;
        info.bottomPad = window.bottom_pad;
        info.configSize = window.view.size;
        out.push_back(std::move(info));
    }
    return out;
}

void PetRuntime::SetFrameProducer(const std::string& petId, FrameProducer producer) {
    for (auto& window : impl_->windows) {
        if (window.view.id == petId) {
            window.producer = std::move(producer);
            return;
        }
    }
}

int PetRuntime::Tick() {
    static const double qpc_frequency = [] {
        LARGE_INTEGER value{};
        ::QueryPerformanceFrequency(&value);
        return value.QuadPart > 0 ? static_cast<double>(value.QuadPart) : 1.0;
    }();
    const auto qpc_us = [&] {
        LARGE_INTEGER counter{};
        ::QueryPerformanceCounter(&counter);
        return static_cast<double>(counter.QuadPart) * 1000000.0 / qpc_frequency;
    };
    impl_->skip_present.clear();
    const std::int64_t now = static_cast<std::int64_t>(::GetTickCount64());
    static std::int64_t last_heartbeat_ms = 0;
    if (last_heartbeat_ms == 0)
        last_heartbeat_ms = now;
    if (now - last_heartbeat_ms >= 3000) {
        last_heartbeat_ms = now;
        DSH_LOG_INFO("pet runtime heartbeat: {} window(s), config version {}", impl_->windows.size(),
                     impl_->configVersion);
    }
    if (!impl_->options.dshHome.empty() && now - impl_->lastVersionCheckMs >= 1000) {
        impl_->lastVersionCheckMs = now;
        try {
            dsh::host::ConfigStore store(
                dsh::host::MakeConfigPaths(impl_->options.packageRoot, impl_->options.dshHome));
            const std::string version = store.ConfigVersion();
            if (version != impl_->configVersion) {
                // 配置变了：按最新配置重建窗口（生产者的注入由调用方在下次 Reload 后重设）。
                const std::string previous = impl_->configVersion;
                PetRuntimeOptions options = impl_->options;
                std::string error;
                if (Reload(options, &error)) {
                    DSH_LOG_INFO("config changed ({} -> {}), rebuilt {} pet window(s)", previous, version,
                                 impl_->windows.size());
                } else {
                    DSH_LOG_WARN("config changed but reload failed: {}", error);
                }
            }
        } catch (const std::exception&) {
            // 配置暂时不可读（正在写盘）：下一拍再试。
        }
    }

    int presented = 0;
    for (auto& window : impl_->windows) {
        if (impl_->skip_present.count(window.view.id) != 0)
            continue;
        if (!window.producer || !window.window)
            continue;
        // 生产者允许两种用法：自己填尺寸，或沿用窗口尺寸（默认给窗口尺寸，方便“整窗画布”的合成器）。
        int width = window.bounds.w;
        int height = window.bounds.h;
        const double produce_start = qpc_us();
        const bool produced = window.producer(&window.canvas, &width, &height);
        impl_->produce_us += qpc_us() - produce_start;
        if (!produced)
            continue;
        if (width <= 0 || height <= 0)
            continue;
        platform::FrameView frame;
        frame.bgra = window.canvas.data();
        frame.width = width;
        frame.height = height;
        frame.stride = width * 4;
        const double present_start = qpc_us();
        const bool ok = window.window->Present(frame);
        impl_->present_us += qpc_us() - present_start;
        if (ok)
            ++presented;
    }
    return presented;
}

void PetRuntime::SkipNextPresent(const std::string& petId) {
    impl_->skip_present.insert(petId);
}

void PetRuntime::TakeFrameTimings(double* produce_us, double* present_us) {
    if (produce_us != nullptr)
        *produce_us = impl_->produce_us;
    if (present_us != nullptr)
        *present_us = impl_->present_us;
    impl_->produce_us = 0;
    impl_->present_us = 0;
}

int PetRuntime::PresentAll() {
    return Tick();
}

const std::string* PetRuntime::HitPet(platform::Point screenPoint) const {
    for (const auto& window : impl_->windows) {
        if (!window.window)
            continue;
        if (window.window->HitTest(screenPoint) == HTCLIENT)
            return &window.view.id;
    }
    return nullptr;
}

bool PetRuntime::BoundsOf(const std::string& petId, platform::Rect* bounds) const {
    for (const auto& window : impl_->windows) {
        if (window.view.id != petId)
            continue;
        if (bounds != nullptr)
            *bounds = window.bounds;
        return true;
    }
    return false;
}

void PetRuntime::SetPointerCallbacks(const std::string& petId, PetPointerCallbacks callbacks) {
    for (auto& window : impl_->windows) {
        if (window.view.id == petId && window.events) {
            window.events->callbacks = std::move(callbacks);
            return;
        }
    }
}

bool PetRuntime::MoveWindow(const std::string& petId, platform::Rect bounds) {
    for (auto& window : impl_->windows) {
        if (window.view.id != petId || !window.window)
            continue;
        const int dx = bounds.x - window.bounds.x;
        const int dy = bounds.y - window.bounds.y;
        window.bounds = bounds;
        window.pet_rect.x += dx;
        window.pet_rect.y += dy;
        window.window->SetBounds(bounds);
        return true;
    }
    return false;
}

namespace {
// 缓存区域 = 宠物盒（画布坐标）。气泡/菜单出现时调用方不走缓存路径。
platform::Rect PetRegionOf(const platform::Rect& bounds, const platform::Rect& pet_rect) {
    return platform::Rect{pet_rect.x - bounds.x, pet_rect.y - bounds.y, pet_rect.w,
                          static_cast<int>(pet_rect.h * 13.0 / 12.0)};
}
}  // namespace

bool PetRuntime::PresentCachedFrame(const std::string& petId, int frameKey) {
    for (auto& window : impl_->windows) {
        if (window.view.id != petId || !window.window)
            continue;
        const platform::Rect dest = PetRegionOf(window.bounds, window.pet_rect);
        return window.window->PresentCached(frameKey, dest);
    }
    return false;
}

bool PetRuntime::CacheComposedFrame(const std::string& petId, int frameKey) {
    for (auto& window : impl_->windows) {
        if (window.view.id != petId || !window.window)
            continue;
        if (window.canvas.empty())
            return false;
        const platform::Rect region = PetRegionOf(window.bounds, window.pet_rect);
        platform::FrameView frame;
        frame.bgra = window.canvas.data();
        frame.width = window.bounds.w;
        frame.height = window.bounds.h;
        frame.stride = window.bounds.w * 4;
        return window.window->CacheFrame(frameKey, frame, region);
    }
    return false;
}

bool PetRuntime::CaptureFrame(const std::string& petId, std::vector<std::uint8_t>* pixels, int* width,
                              int* height) {
    for (auto& window : impl_->windows) {
        if (window.view.id != petId || !window.window)
            continue;
        const auto present_current = [&window]() {
            if (!window.producer)
                return;
            int w = window.bounds.w;
            int h = window.bounds.h;
            window.producer(&window.canvas, &w, &h);
            if (window.canvas.empty())
                return;
            platform::FrameView frame;
            frame.bgra = window.canvas.data();
            frame.width = w;
            frame.height = h;
            frame.stride = w * 4;
            window.window->Present(frame);
        };
        present_current();
        const bool requesting = (window.window->RequestCapture(), true);
        (void)requesting;
        present_current();
        const bool ok = window.window->TakeCapture(pixels, width, height);
        DSH_LOG_INFO("capture diag: canvas={} bytes, capture_ok={}", window.canvas.size(), ok);
        if (!ok && pixels != nullptr && !window.canvas.empty()) {
            // 窗口层读回不可用时，退回“合成画布本身”作为像素证据（至少能区分合成 vs 呈现）。
            *pixels = window.canvas;
            if (width != nullptr)
                *width = window.bounds.w;
            if (height != nullptr)
                *height = window.bounds.h;
            return true;
        }
        return ok;
    }
    return false;
}

unsigned PetRuntime::WindowDpiOf(const std::string& petId) const {
    for (const auto& window : impl_->windows) {
        if (window.view.id == petId && window.window)
            return window.window->WindowDpi();
    }
    return 96;
}

const std::vector<platform::MonitorDesc>& PetRuntime::Monitors() const {
    static const std::vector<platform::MonitorDesc> empty;
    return impl_ ? impl_->monitors : empty;
}

std::wstring PetRuntime::FirstAdapterName() const {
    for (const auto& window : impl_->windows) {
        if (window.window)
            return window.window->AdapterName();
    }
    return {};
}

std::string PetRuntime::DescribeWindows() const {
    std::string text;
    for (const auto& window : impl_->windows) {
        if (!text.empty())
            text += "; ";
        text += window.view.id + "[" + std::to_string(window.bounds.x) + "," +
                std::to_string(window.bounds.y) + " " + std::to_string(window.bounds.w) + "x" +
                std::to_string(window.bounds.h) + "]";
    }
    return text;
}

FrameProducer MakeTestPatternProducer() {
    return [](std::vector<std::uint8_t>* bgra, int* width, int* height) {
        if (bgra == nullptr || width == nullptr || height == nullptr)
            return false;
        if (*width <= 0 || *height <= 0)
            return false;
        const int w = *width;
        const int h = *height;
        const std::size_t needed = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4U;
        if (bgra->size() < needed)
            bgra->assign(needed, 0);
        std::fill(bgra->begin(), bgra->end(), static_cast<std::uint8_t>(0));
        const double cx = w * 0.5;
        const double cy = h * 0.55;
        const double radius = std::min(w, h) * 0.28;
        const double feather = 2.0;
        for (int y = 0; y < h; ++y) {
            const double dy = static_cast<double>(y) + 0.5 - cy;
            auto* row = bgra->data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4U;
            for (int x = 0; x < w; ++x) {
                const double dx = static_cast<double>(x) + 0.5 - cx;
                const double distance = std::sqrt(dx * dx + dy * dy);
                double alpha = (radius - distance) / feather + 0.5;
                alpha = std::clamp(alpha, 0.0, 1.0);
                if (alpha <= 0.0)
                    continue;
                const double a = alpha;
                auto* pixel = row + static_cast<std::size_t>(x) * 4U;
                pixel[0] = static_cast<std::uint8_t>(std::lround(80.0 * a));   // B
                pixel[1] = static_cast<std::uint8_t>(std::lround(200.0 * a));  // G
                pixel[2] = static_cast<std::uint8_t>(std::lround(240.0 * a));  // R
                pixel[3] = static_cast<std::uint8_t>(std::lround(255.0 * a));  // A（预乘）
            }
        }
        return true;
    };
}

}  // namespace dsh::app