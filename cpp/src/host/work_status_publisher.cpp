#include "work_status_publisher.hpp"

#include <chrono>
#include <utility>

#include "jsonc.hpp"

namespace dsh::host {
namespace {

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

WorkStatusPublisher::~WorkStatusPublisher() { Dispose(); }

void WorkStatusPublisher::Publish() {
  const WorkStatusSnapshot snapshot = store_.Snapshot();
  const std::string key = SnapshotKey(snapshot);
  if (hasPublished_ && key == publishedKey_) return;
  publishedKey_ = key;
  hasPublished_ = true;
  if (writeSection_) writeSection_(SnapshotToJson(snapshot));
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
          : (store_.Has(sessionId) ? std::nullopt : std::optional<std::string>(FallbackSessionName(sessionId)));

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

  if (input.ttlSec > 0) ScheduleClear(sessionId, input.ttlSec);
}

void WorkStatusPublisher::CancelTimer(const std::string& sessionId) {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = generationBySession_.find(sessionId);
  if (it == generationBySession_.end()) return;
  tasks_.erase(it->second);
  generationBySession_.erase(it);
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
  if (!started_) {
    started_ = true;
    timerThread_ = std::thread([this] { TimerLoop(); });
  }
  cv_.notify_all();
}

void WorkStatusPublisher::ClearSession(const std::string& sessionId) {
  CancelTimer(sessionId);
  if (store_.Clear(sessionId)) Publish();
}

void WorkStatusPublisher::TimerLoop() {
  std::unique_lock<std::mutex> lock(mutex_);
  while (!stopping_) {
    if (tasks_.empty()) {
      cv_.wait(lock, [this] { return stopping_ || !tasks_.empty(); });
      continue;
    }
    // 找最早到期的一个
    auto earliest = tasks_.begin();
    for (auto it = tasks_.begin(); it != tasks_.end(); ++it) {
      if (it->second.due < earliest->second.due) earliest = it;
    }
    const std::int64_t due = earliest->second.due;
    const std::int64_t now = NowMillis();
    if (due > now) {
      // 这里必须用**不带谓词**的 wait_for：带谓词时 notify_all 只重查谓词，不会提前结束这一等，
      // 于是刚排进来的 1 秒任务会被更早排进的 600 秒任务一直拖住（契约 TTL 用例卡死的根因）。
      // 去掉谓词后任一 notify 都会唤醒，循环重算最早到期任务；spurious wakeup 也无害。
      cv_.wait_for(lock, std::chrono::milliseconds(due - now));
      if (stopping_) break;
      continue;
    }
    const std::string sessionId = earliest->second.sessionId;
    const std::uint64_t generation = earliest->first;
    tasks_.erase(earliest);
    const auto bySession = generationBySession_.find(sessionId);
    if (bySession != generationBySession_.end() && bySession->second == generation) {
      generationBySession_.erase(bySession);
    }
    lock.unlock();
    if (store_.Clear(sessionId)) Publish();
    lock.lock();
  }
}

void WorkStatusPublisher::Dispose() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) return;
    stopping_ = true;
    tasks_.clear();
    generationBySession_.clear();
  }
  cv_.notify_all();
  if (timerThread_.joinable()) timerThread_.join();
}

}  // namespace dsh::host
