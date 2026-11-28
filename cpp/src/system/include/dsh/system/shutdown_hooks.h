#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace dsh::system {

// 退出清理钩子：后注册先执行（LIFO），确保 host 服务先停、窗口层后释放。
// 全部钩子只运行一次；单个钩子抛异常不会阻止其余钩子。
class ShutdownHooks {
public:
    using Hook = std::function<void()>;
    using Token = std::uint64_t;

    Token Register(std::string name, Hook hook);
    bool Unregister(Token token);
    // 逆序执行一次；重复调用无效果。
    void RunAll();
    void Clear();
    bool HasRun() const {
        return has_run_;
    }
    std::size_t size() const {
        return hooks_.size();
    }

private:
    struct Entry {
        Token token = 0;
        std::string name;
        Hook hook;
    };
    std::vector<Entry> hooks_;
    Token next_token_ = 1;
    bool has_run_ = false;
};

// RAII 版本：析构时自动 Unregister，便于在函数作用域里挂临时清理。
class ScopedShutdownHook {
public:
    ScopedShutdownHook(ShutdownHooks& hooks, std::string name, ShutdownHooks::Hook hook);
    ~ScopedShutdownHook();
    ScopedShutdownHook(const ScopedShutdownHook&) = delete;
    ScopedShutdownHook& operator=(const ScopedShutdownHook&) = delete;
    ScopedShutdownHook(ScopedShutdownHook&& other) noexcept;
    ScopedShutdownHook& operator=(ScopedShutdownHook&& other) noexcept;

private:
    ShutdownHooks* hooks_ = nullptr;
    ShutdownHooks::Token token_ = 0;
};

}  // namespace dsh::system
