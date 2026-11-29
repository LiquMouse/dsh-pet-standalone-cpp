#include "work_status_publisher.hpp"

#include <algorithm>
#include <chrono>
#include <utility>
#include <vector>

#include "jsonc.hpp"

namespace dsh::host {
namespace {

// 终态清理的扫描粒度：空闲时最多每 1s 醒一次（终态条目只在这条线程里按 updatedAt 老化）
constexpr std::int64_t kTimerTickMs = 1000;

std::string SnapshotKey(const WorkStatusSnapshot& snapshot) {
    std::string key;
    key += snapshot.state.has_value() ? std::string(WorkStateName(*snapshot.state)) : std::string("null");
    key += '\x1f';

    key += snapshot.task.has_value() ? *snapshot.task : std::string();
    key += '\x1f';
    key += snapshot.sessionId.has_value() ? *snapshot.sessionId : std::string();
    key += '\x1f';
    key += snapshot.sessionName.has_value() ? *snapshot.sessionName : std::string();
    key += '\x1f';
    key += snapshot.kind.has_value() ? *snapshot.kind : std::string();
    return key;
}

}  // namespace

WorkStatusPublisher::WorkStatusPublisher(std::function<void(const Json&)> writeSection)
    : writeSection_(std::move(writeSection)) {}

WorkStatusPublisher::~WorkStatusPublisher() {
    Dispose();
}

void WorkStatusPublisher::Publish() {
    // 终态条目也要靠定时线程老化清理：即使从来没有 TTL 任务，第一次发布时也要把线程拉起来。
    EnsureTimerThread();
    // 唤醒定时线程：可能刚写入终态条目，需要安排 60s 清理（每次状态写入后都会走到这里）
    cv_.notify_all();
    const WorkStatusSnapshot snapshot = store_.Snapshot();
    const std::string key = SnapshotKey(snapshot);
    if (hasPublished_ && key == publishedKey_)
        return;
    publishedKey_ = key;
    hasPublished_ = true;
    if (writeSection_)
        writeSection_(SnapshotToJson(snapshot));
}

void WorkStatusPublisher::ApplyExternal(const ExternalWorkStatusInput& input) {
    const std::string sessionId =
        input.sessionId.has_value() ? *input.sessionId : std::string(kExternalStatusSession);
    // 调用方没带名字：条目已存在就交给 store 保留原值（nullopt），**不要**用 id 兜底编造占位名
    // （每次写入都会覆盖掉 bridge 报来的真标题）；条目是**新建**的才用 id 前 8 码兜底，
    // 保证第一拍就有名字（旧版 session/event 监听器同一规则；work-status-legacy 夹具要求 "dsh-pet-"）。
    const std::optional<std::string> sessionName =
        input.sessionName.has_value()
            ? input.sessionName
            : (store_.Has(sessionId) ? std::nullopt
                                     : std::optional<std::string>(FallbackSessionName(sessionId)));

    // 每次写入都重排该 session 的 TTL
    CancelTimer(sessionId);

    if (!input.state.has_value()) {
        ClearSession(sessionId);
        return;
    }

    // 终态排他：先扫掉别处遗留的终态（对话刚结束的成功/出错会挂 60s），否则它们按优先级/seq
    // 抢走展示——「灯点亮了，宠物还在演上一轮结果」。进行中的档位不动：那是真的在干活。
    if (IsTerminalState(*input.state)) {
        store_.SetTerminal(sessionId, *input.state, NowMillis(), sessionName, std::string("external"));
    } else {
        store_.ClearTerminal(sessionId);
        store_.SetState(sessionId, *input.state, NowMillis(), sessionName, std::string("external"));
    }
    store_.SetTask(sessionId, input.text);
    Publish();

    if (input.ttlSec > 0)
        ScheduleClear(sessionId, input.ttlSec);
}

void WorkStatusPublisher::CancelTimer(const std::string& sessionId) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = generationBySession_.find(sessionId);
    if (it == generationBySession_.end())
        return;
    tasks_.erase(it->second);
    generationBySession_.erase(it);
}

void WorkStatusPublisher::StartTimerThreadLocked() {
    if (started_ || stopping_)
        return;
    started_ = true;
    timerThread_ = std::thread([this] { TimerLoop(); });
}

void WorkStatusPublisher::EnsureTimerThread() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        StartTimerThreadLocked();
    }
    cv_.notify_all();
}

void WorkStatusPublisher::ScheduleClear(const std::string& sessionId, int ttlSec) {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::uint64_t generation = nextGeneration_++;
    generationBySession_[sessionId] = generation;
    TimerTask task;
    task.due = NowMillis() + static_cast<std::int64_t>(ttlSec) * 1000;
    task.generation = generation;
    task.sessionId = sessionId;
    tasks_[generation] = std::move(task);
    StartTimerThreadLocked();
    cv_.notify_all();
}

void WorkStatusPublisher::ClearSession(const std::string& sessionId) {
    CancelTimer(sessionId);
    if (store_.Clear(sessionId))
        Publish();
}

void WorkStatusPublisher::TimerLoop() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stopping_) {
        const std::int64_t now = NowMillis();

        // 1) 到期的 TTL：一次收集完，解锁后再写状态仓（别在持 publisher 锁时进 store/state 锁）
        std::vector<std::string> dueSessions;
        for (auto it = tasks_.begin(); it != tasks_.end();) {
            if (it->second.due <= now) {
                dueSessions.push_back(it->second.sessionId);
                const auto bySession = generationBySession_.find(it->second.sessionId);
                if (bySession != generationBySession_.end() && bySession->second == it->first) {
                    generationBySession_.erase(bySession);
                }
                it = tasks_.erase(it);
            } else {
                ++it;
            }
        }

        // 2) 终态清理：success/error 条目展示满窗口（默认 60s，旧版 TERMINAL_KEEP_MS）后自动清掉，
        //    否则陈旧完成态会一直浮在展示位上（旧版 notify-pipeline 的 scheduleTerminalCleanup）。
        std::vector<std::string> terminalSessions;
        bool hasTerminal = false;
        std::int64_t nextWake = now + kTimerTickMs;
        for (const SessionWorkEntry& entry : store_.Sessions()) {
            if (!IsTerminalState(entry.state))
                continue;
            hasTerminal = true;
            const std::int64_t dueAt = entry.updatedAt + terminalKeepMs_;
            if (dueAt <= now) {
                terminalSessions.push_back(entry.sessionId);
            } else {
                nextWake = std::min(nextWake, dueAt);
            }
        }

        if (dueSessions.empty() && terminalSessions.empty()) {
            if (tasks_.empty() && !hasTerminal) {
                // 空闲：等 ScheduleClear / Publish 唤醒（终态写入后 Publish 会 notify）
                cv_.wait(lock);
                continue;
            }
            // 有 TTL 任务或终态条目：等到最近到期的时刻（终态到期时刻参与比较，清理不会拖过 keep 窗口）
            for (const auto& [generation, task] : tasks_)
                nextWake = std::min(nextWake, task.due);
            // 必须用不带谓词的 wait_for：带谓词时 notify_all 只重查谓词、不会提前结束这一等，
            // 刚排进来的 1 秒任务会被更早排进的 600 秒任务拖住（契约 TTL 用例卡死的根因）。
            cv_.wait_for(lock, std::chrono::milliseconds(std::max<std::int64_t>(1, nextWake - now)));
            if (stopping_)
                break;
            continue;
        }

        lock.unlock();
        bool changed = false;
        for (const std::string& sessionId : dueSessions)
            changed = store_.Clear(sessionId) || changed;
        for (const std::string& sessionId : terminalSessions)
            changed = store_.Clear(sessionId) || changed;
        if (changed)
            Publish();
        lock.lock();
    }
}

void WorkStatusPublisher::SetTerminalKeepMsForTest(std::int64_t keepMs) {
    std::lock_guard<std::mutex> lock(mutex_);
    terminalKeepMs_ = std::max<std::int64_t>(1, keepMs);
    cv_.notify_all();
}

void WorkStatusPublisher::Dispose() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_)
            return;
        stopping_ = true;
        tasks_.clear();
        generationBySession_.clear();
    }
    cv_.notify_all();
    if (timerThread_.joinable())
        timerThread_.join();
}

}  // namespace dsh::host
