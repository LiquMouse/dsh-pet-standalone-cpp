#pragma once

#include <functional>
#include <mutex>
#include <utility>

namespace dsh::system {

// 单实例唤醒的“要做的事”接口。app（cpp/src/app）持有命名互斥量与唤醒消息，
// 收到 wake 后调用 WakeRouter::RequestWake()；具体实现（打开设置窗、置顶宠物）
// 由 UI 层通过 SetHandler 注入，系统模块不直接依赖 ui/platform。
class WakeRouter {
public:
    using Handler = std::function<void()>;

    void SetHandler(Handler handler) {
        std::lock_guard<std::mutex> lock(mutex_);
        handler_ = std::move(handler);
    }

    bool HasHandler() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return static_cast<bool>(handler_);
    }

    // 在 app 的消息循环线程上调用；handler 为空时安全地忽略。
    void RequestWake() {
        Handler handler;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            handler = handler_;
        }
        if (handler) {
            handler();
        }
    }

private:
    mutable std::mutex mutex_;
    Handler handler_;
};

}  // namespace dsh::system
