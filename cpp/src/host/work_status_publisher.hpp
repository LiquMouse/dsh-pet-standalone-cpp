// 工作状态的发布与外部状态灯（含每会话独立 TTL）。
//
// 两件事：
//   1. 快照发布：把 WorkStatusStore 的聚合结果写进 S 的 workStatus 区，**只在内容真的变了时写**
//      ——每次写都会推进 counter，前端据此重播档位动画；无条件写会把动画刷成幻灯片。
//   2. 外部状态灯（POST /work-status）：每个 sessionId 独立 TTL；ttlSec=0 不装定时器；
//      每次写入重排该会话的 TTL（后一次写入代表任务还在继续）。
#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include "json_types.hpp"
#include "work_status.hpp"

namespace dsh::host {

class WorkStatusPublisher {
public:
    // writeSection：把快照写进状态仓（state.WriteSection(Section::kWorkStatus, data)）
    explicit WorkStatusPublisher(std::function<void(const Json&)> writeSection);
    ~WorkStatusPublisher();

    WorkStatusPublisher(const WorkStatusPublisher&) = delete;
    WorkStatusPublisher& operator=(const WorkStatusPublisher&) = delete;

    WorkStatusStore& store() {
        return store_;
    }

    // 把当前快照写进状态仓（内容没变则跳过）
    void Publish();

    // 外部状态灯：写入 / 清除
    void ApplyExternal(const ExternalWorkStatusInput& input);

    // 清掉 TTL 定时器与终态清理扫描（退出时调用）
    void Dispose();

    // 测试钩子：终态展示窗口（默认 60s，旧版 TERMINAL_KEEP_MS）
    void SetTerminalKeepMsForTest(std::int64_t keepMs);

private:
    struct TimerTask {
        std::int64_t due = 0;
        std::uint64_t generation = 0;
        std::string sessionId;
    };

    // 定时线程按需启动（TTL 或终态清理任一需要时）；调用方需持有 mutex_ / 公开包装见下
    void StartTimerThreadLocked();
    void EnsureTimerThread();
    void ScheduleClear(const std::string& sessionId, int ttlSec);
    void CancelTimer(const std::string& sessionId);
    void ClearSession(const std::string& sessionId);
    void TimerLoop();

    std::function<void(const Json&)> writeSection_;
    WorkStatusStore store_;
    std::string publishedKey_;
    bool hasPublished_ = false;

    std::mutex mutex_;
    std::condition_variable cv_;
    bool stopping_ = false;
    bool started_ = false;
    std::uint64_t nextGeneration_ = 1;
    std::map<std::string, std::uint64_t> generationBySession_;
    std::map<std::uint64_t, TimerTask> tasks_;
    std::thread timerThread_;
    // 终态展示窗口：success/error 条目保留约 60s 后自动清掉（旧版 TERMINAL_KEEP_MS）
    std::int64_t terminalKeepMs_ = 60 * 1000;
};

}  // namespace dsh::host
