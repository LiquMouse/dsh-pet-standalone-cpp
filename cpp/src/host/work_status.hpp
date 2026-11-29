// 工作状态联动（8 档 + 多会话聚合 + 外部状态灯校验）。
//
// 档位与 animations.events.workStatus 数组索引严格一致（顺序勿在中间插入）：
//   0 thinking / 1 working / 2 result / 3 waiting / 4 success / 5 error / 6 compacting / 7 subagent
//
// 展示优先级：waiting 100 > error 90 > compacting 80 > subagent 70 > working 60 >
//               thinking 50 > result 40 > success 30
// 同优先级先比 updatedAt，再比 seq。终态（success / error）排他：写终态前先清别处的终态。
#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "json_types.hpp"

namespace dsh::host {

enum class WorkState { kThinking, kWorking, kResult, kWaiting, kSuccess, kError, kCompacting, kSubagent };

// 外部状态灯默认会话 id（与对话会话分开，两者可同时活跃）
inline constexpr const char* kExternalStatusSession = "dsh-pet-ng-external";
// 本地对话（POST /chat）的合成会话 id（旧版 context.ts 的 LOCAL_SESSION_ID，改一处要改两处）
inline constexpr const char* kLocalChatSession = "dsh-pet-ng-local";
// 默认存活时间：15 分钟覆盖绝大多数单步任务
inline constexpr int kExternalDefaultTtlSec = 900;
// 上限：一天
inline constexpr int kExternalMaxTtlSec = 86400;
// 任务详情文案上限（码点）：气泡最大宽度只有 0.5×宠物宽
inline constexpr std::size_t kTaskTextMax = 40;
// 会话显示名上限（码点）
inline constexpr std::size_t kSessionNameMax = 80;
// sessionId 上限（码点）
inline constexpr std::size_t kSessionIdMax = 256;

std::optional<WorkState> ParseWorkState(std::string_view name);
std::string_view WorkStateName(WorkState state);
int WorkStatePriority(WorkState state);
bool IsTerminalState(WorkState state);

// 会话显示名兜底：取 id 前 8 个码点（旧版 fallbackSessionName；全空 → "unknown"）。
// 本地对话会话 dsh-pet-ng-local 因此显示为 "dsh-pet-"（契约夹具 chat-post 要求）。
std::string FallbackSessionName(const std::string& sessionId);

struct SessionWorkEntry {
    std::string sessionId;
    WorkState state = WorkState::kThinking;
    std::int64_t seq = 0;
    std::optional<std::string> task;
    std::optional<std::string> sessionName;
    std::optional<std::string> kind;
    std::int64_t updatedAt = 0;
};

struct WorkStatusSnapshot {
    std::optional<WorkState> state;
    std::optional<std::string> task;
    std::int64_t ts = 0;
    std::optional<std::string> sessionId;
    std::optional<std::string> sessionName;
    std::optional<std::string> kind;
};

// 快照 → /state 的 sections.workStatus.data（键顺序与旧实现一致）
Json SnapshotToJson(const WorkStatusSnapshot& snapshot);

class WorkStatusStore {
public:
    WorkStatusStore();

    bool Has(const std::string& sessionId) const;
    std::optional<WorkState> StateOf(const std::string& sessionId) const;

    // 写会话状态（保留已有 task/sessionName/kind，除非显式传入；sessionName 传 nullopt = 保持原值）
    bool SetState(const std::string& sessionId, WorkState state, std::int64_t seq = 0,
                  std::optional<std::string> sessionName = std::nullopt,
                  std::optional<std::string> kind = std::nullopt);

    // 更新会话显示名；会话不存在 → 忽略
    bool SetSessionName(const std::string& sessionId, std::optional<std::string> sessionName);

    // 写终态（success / error）：先扫掉别处遗留的终态，再写自己
    bool SetTerminal(const std::string& sessionId, WorkState terminalState, std::int64_t seq = 0,
                     std::optional<std::string> sessionName = std::nullopt,
                     std::optional<std::string> kind = std::nullopt);

    // 写该会话的任务详情（nullopt = 清空）；会话无活动条目 → 不动
    bool SetTask(const std::string& sessionId, std::optional<std::string> task);

    // 清掉所有终态条目（可排除一个会话）
    bool ClearTerminal(const std::optional<std::string>& exceptId = std::nullopt);

    // 清掉某会话 / 全部会话
    bool Clear(const std::string& sessionId);
    bool ClearAll();

    // 展示快照（副本）
    WorkStatusSnapshot Snapshot() const;

    // 当前展示条目（测试用）
    std::optional<SessionWorkEntry> Displayed() const;

    // 全部会话条目的副本（按插入顺序；终态清理扫描用）
    std::vector<SessionWorkEntry> Sessions() const;

private:
    void Refresh();

    mutable std::mutex mutex_;
    std::map<std::string, SessionWorkEntry> sessions_;
    std::vector<std::string> order_;

    WorkStatusSnapshot snap_;
};

// ---------- 外部状态灯（POST /work-status）----------

struct ExternalWorkStatusInput {
    std::optional<std::string> sessionId;    // nullopt = 兼容旧客户端，落 kExternalStatusSession
    std::optional<std::string> sessionName;  // nullopt = 已有条目保持原名；新建条目用 id 前 8 码兜底
    std::optional<WorkState> state;          // nullopt = 清空指定会话
    std::optional<std::string> text;         // nullopt = 用配置里的档位文案
    int ttlSec = kExternalDefaultTtlSec;
};

struct ExternalWorkStatusParse {
    bool ok = false;
    std::string message;
    ExternalWorkStatusInput value;
};

// 校验 POST /work-status 的请求体（逐字段对齐旧实现，失败信息原样回给调用方）
ExternalWorkStatusParse ParseExternalWorkStatus(const Json& body);

}  // namespace dsh::host
