#include "dsh/system/shutdown_hooks.h"

#include <utility>

namespace dsh::system {

ShutdownHooks::Token ShutdownHooks::Register(std::string name, Hook hook) {
    if (!hook) {
        return 0;
    }
    Entry entry;
    entry.token = next_token_++;
    entry.name = std::move(name);
    entry.hook = std::move(hook);
    const Token token = entry.token;
    hooks_.push_back(std::move(entry));
    return token;
}

bool ShutdownHooks::Unregister(Token token) {
    for (auto it = hooks_.begin(); it != hooks_.end(); ++it) {
        if (it->token == token) {
            hooks_.erase(it);
            return true;
        }
    }
    return false;
}

void ShutdownHooks::RunAll() {
    if (has_run_) {
        return;
    }
    has_run_ = true;
    while (!hooks_.empty()) {
        Entry entry = std::move(hooks_.back());
        hooks_.pop_back();
        try {
            if (entry.hook) {
                entry.hook();
            }
        } catch (...) {
            // 清理阶段不能让一个钩子把其它资源释放也吞掉。
        }
    }
}

void ShutdownHooks::Clear() {
    hooks_.clear();
}

ScopedShutdownHook::ScopedShutdownHook(ShutdownHooks& hooks, std::string name, ShutdownHooks::Hook hook)
    : hooks_(&hooks), token_(hooks.Register(std::move(name), std::move(hook))) {}

ScopedShutdownHook::~ScopedShutdownHook() {
    if (hooks_ != nullptr && token_ != 0) {
        hooks_->Unregister(token_);
    }
}

ScopedShutdownHook::ScopedShutdownHook(ScopedShutdownHook&& other) noexcept
    : hooks_(other.hooks_), token_(other.token_) {
    other.hooks_ = nullptr;
    other.token_ = 0;
}

ScopedShutdownHook& ScopedShutdownHook::operator=(ScopedShutdownHook&& other) noexcept {
    if (this != &other) {
        if (hooks_ != nullptr && token_ != 0) {
            hooks_->Unregister(token_);
        }
        hooks_ = other.hooks_;
        token_ = other.token_;
        other.hooks_ = nullptr;
        other.token_ = 0;
    }
    return *this;
}

}  // namespace dsh::system
