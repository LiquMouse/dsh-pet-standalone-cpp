#pragma once

#include <windows.h>

#include <filesystem>
#include <functional>
#include <string>
#include <thread>

namespace dsh::app {

// 单实例：命名互斥量（Local\ = 当前登录会话作用域，不跨用户/会话冲突）。
//
// 名字里带数据目录 hash：同一台机器用不同 --data-dir 起两个实例（例如调试）
// 互不干扰；同名数据目录的第二次启动只唤醒已运行实例，然后自己退出。
// 唤醒通过命名事件完成；本类负责在线程里等待事件并回调。
class SingleInstance {
public:
    SingleInstance() = default;
    ~SingleInstance();

    SingleInstance(const SingleInstance&) = delete;
    SingleInstance& operator=(const SingleInstance&) = delete;

    // 成功拿到锁返回 true。返回 false 表示已有实例在运行（已尽力 SetEvent 唤醒它）。
    // error 在 false 或部分失败时给出诊断信息（UTF-8），成功时可能为空。
    bool Acquire(const std::filesystem::path& petDataDirectory, std::string* error);

    // 在后台线程等待唤醒事件；on_wake 会被复制，回调里不要做耗时操作。
    void StartWatching(std::function<void()> on_wake);
    void StopWatching();

    // 仅用于测试与诊断。
    static std::wstring MutexNameFor(const std::filesystem::path& petDataDirectory);

private:
    static std::wstring WakeEventNameFor(const std::filesystem::path& petDataDirectory);

    HANDLE mutex_ = nullptr;
    HANDLE wake_event_ = nullptr;
    HANDLE stop_event_ = nullptr;
    std::thread watch_thread_;
    std::function<void()> on_wake_;
};

}  // namespace dsh::app
