#include "dsh/app/single_instance.h"
#include <windows.h>

#include <cwctype>
#include <string>
#include <string_view>
#include <utility>

namespace dsh::app {
namespace {

std::wstring NormalizedKey(const std::filesystem::path& petDataDirectory) {
    std::wstring key = petDataDirectory.lexically_normal().wstring();
    for (wchar_t& character : key) {
        character = static_cast<wchar_t>(std::towlower(character));
    }
    return key;
}

std::uint64_t Fnv1a(std::wstring_view text) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const wchar_t character : text) {
        hash ^= static_cast<std::uint64_t>(character);
        hash *= 1099511628211ULL;
    }
    return hash;
}

std::wstring HashSuffix(const std::filesystem::path& petDataDirectory) {
    wchar_t buffer[17] = {};
    swprintf_s(buffer, L"%016llx", static_cast<unsigned long long>(Fnv1a(NormalizedKey(petDataDirectory))));
    return std::wstring(buffer);
}

constexpr wchar_t kMutexPrefix[] = L"Local\\dsh-pet-ng-";
constexpr wchar_t kWakeEventPrefix[] = L"Local\\dsh-pet-ng-wake-";

}  // namespace

std::wstring SingleInstance::MutexNameFor(const std::filesystem::path& petDataDirectory) {
    return std::wstring(kMutexPrefix) + HashSuffix(petDataDirectory);
}

std::wstring SingleInstance::WakeEventNameFor(const std::filesystem::path& petDataDirectory) {
    return std::wstring(kWakeEventPrefix) + HashSuffix(petDataDirectory);
}

SingleInstance::~SingleInstance() {
    StopWatching();
    if (wake_event_ != nullptr) {
        ::CloseHandle(wake_event_);
        wake_event_ = nullptr;
    }
    if (mutex_ != nullptr) {
        ::CloseHandle(mutex_);
        mutex_ = nullptr;
    }
}

bool SingleInstance::Acquire(const std::filesystem::path& petDataDirectory, std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    const std::wstring mutex_name = MutexNameFor(petDataDirectory);
    const std::wstring wake_name = WakeEventNameFor(petDataDirectory);

    const HANDLE mutex = ::CreateMutexW(nullptr, FALSE, mutex_name.c_str());
    if (mutex == nullptr) {
        if (error != nullptr) {
            *error = "CreateMutexW failed with error " + std::to_string(::GetLastError());
        }
        return false;
    }

    if (::GetLastError() == ERROR_ALREADY_EXISTS) {
        ::CloseHandle(mutex);
        const HANDLE wake_event = ::OpenEventW(EVENT_MODIFY_STATE, FALSE, wake_name.c_str());
        if (wake_event != nullptr) {
            ::SetEvent(wake_event);
            ::CloseHandle(wake_event);
        } else if (error != nullptr) {
            *error = "existing instance found but its wake event is unavailable (error " +
                     std::to_string(::GetLastError()) + ")";
        }
        return false;
    }

    mutex_ = mutex;
    wake_event_ = ::CreateEventW(nullptr, FALSE, FALSE, wake_name.c_str());
    if (wake_event_ == nullptr && error != nullptr) {
        *error = "CreateEventW failed with error " + std::to_string(::GetLastError());
    }
    return true;
}

void SingleInstance::StartWatching(std::function<void()> on_wake) {
    if (wake_event_ == nullptr || watch_thread_.joinable()) {
        return;
    }
    stop_event_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stop_event_ == nullptr) {
        return;
    }
    on_wake_ = std::move(on_wake);
    watch_thread_ = std::thread([this]() {
        HANDLE handles[2] = {wake_event_, stop_event_};
        for (;;) {
            const DWORD result = ::WaitForMultipleObjects(2, handles, FALSE, INFINITE);
            if (result == WAIT_OBJECT_0) {
                if (on_wake_) {
                    on_wake_();
                }
                continue;
            }
            break;
        }
    });
}

void SingleInstance::StopWatching() {
    if (stop_event_ != nullptr) {
        ::SetEvent(stop_event_);
    }
    if (watch_thread_.joinable()) {
        watch_thread_.join();
    }
    if (stop_event_ != nullptr) {
        ::CloseHandle(stop_event_);
        stop_event_ = nullptr;
    }
    on_wake_ = nullptr;
}

}  // namespace dsh::app
