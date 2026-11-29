#include "work_status.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "jsonc.hpp"
#include "utf8.hpp"

namespace dsh::host {
namespace {

constexpr const char* kStateNames[] = {"thinking", "working", "result",     "waiting",
                                       "success",  "error",   "compacting", "subagent"};

int PriorityOf(WorkState state) {
    switch (state) {
        case WorkState::kWaiting:
            return 100;
        case WorkState::kError:
            return 90;
        case WorkState::kCompacting:
            return 80;
        case WorkState::kSubagent:
            return 70;
        case WorkState::kWorking:
            return 60;
        case WorkState::kThinking:
            return 50;
        case WorkState::kResult:
            return 40;
        case WorkState::kSuccess:
            return 30;
    }
    return 0;
}

Json StringOrNull(const std::optional<std::string>& value) {
    return value.has_value() ? Json(*value) : Json(nullptr);
}

Json StateOrNull(const std::optional<WorkState>& state) {
    return state.has_value() ? Json(std::string(WorkStateName(*state))) : Json(nullptr);
}

// JS 的 Number() 强转（只覆盖 ttlSec 会遇到的形态：number / string / bool）
bool JsNumber(const Json& value, double* out) {
    if (value.is_number()) {
        *out = value.get<double>();
        return true;
    }
    if (value.is_boolean()) {
        *out = value.get<bool>() ? 1.0 : 0.0;
        return true;
    }
    if (value.is_string()) {
        const std::string text = TrimAscii(value.get<std::string>());
        if (text.empty()) {
            *out = 0.0;
            return true;
        }
        char* end = nullptr;
        const double parsed = std::strtod(text.c_str(), &end);
        if (end == nullptr || *end != '\0')
            return false;
        *out = parsed;
        return true;
    }
    return false;
}

std::string RawJsonText(const Json& value) {
    if (value.is_string())
        return "\"" + value.get<std::string>() + "\"";
    return value.dump();
}

}  // namespace

std::optional<WorkState> ParseWorkState(std::string_view name) {
    for (int i = 0; i < 8; ++i) {
        if (name == kStateNames[i])
            return static_cast<WorkState>(i);
    }
    return std::nullopt;
}

std::string_view WorkStateName(WorkState state) {
    return kStateNames[static_cast<int>(state)];
}

int WorkStatePriority(WorkState state) {
    return PriorityOf(state);
}

bool IsTerminalState(WorkState state) {
    return state == WorkState::kSuccess || state == WorkState::kError;
}

std::string FallbackSessionName(const std::string& sessionId) {
    const std::string id = TrimAscii(sessionId);
    if (id.empty())
        return "unknown";
    return TruncateCodepoints(id, 8);
}

Json SnapshotToJson(const WorkStatusSnapshot& snapshot) {
    Json out = Json::object();
    out["state"] = StateOrNull(snapshot.state);
    out["task"] = StringOrNull(snapshot.task);
    out["ts"] = snapshot.ts;
    out["sessionId"] = StringOrNull(snapshot.sessionId);
    out["sessionName"] = StringOrNull(snapshot.sessionName);
    out["kind"] = StringOrNull(snapshot.kind);
    return out;
}

WorkStatusStore::WorkStatusStore() = default;

bool WorkStatusStore::Has(const std::string& sessionId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return sessions_.find(sessionId) != sessions_.end();
}

std::optional<WorkState> WorkStatusStore::StateOf(const std::string& sessionId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = sessions_.find(sessionId);
    if (it == sessions_.end())
        return std::nullopt;
    return it->second.state;
}

bool WorkStatusStore::SetState(const std::string& sessionId, WorkState state, std::int64_t seq,
                               std::optional<std::string> sessionName, std::optional<std::string> kind) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = sessions_.find(sessionId);
    const SessionWorkEntry* prev = it == sessions_.end() ? nullptr : &it->second;
    const std::optional<std::string> nextName =
        sessionName.has_value() ? sessionName : (prev != nullptr ? prev->sessionName : std::nullopt);
    const std::optional<std::string> nextKind =
        kind.has_value() ? kind : (prev != nullptr ? prev->kind : std::nullopt);
    if (prev != nullptr && prev->state == state && prev->seq >= seq && prev->sessionName == nextName &&
        prev->kind == nextKind) {
        return false;
    }
    SessionWorkEntry next;
    next.sessionId = sessionId;
    next.state = state;
    next.seq = seq;
    next.task = prev != nullptr ? prev->task : std::nullopt;
    next.sessionName = nextName;
    next.kind = nextKind;
    next.updatedAt = NowMillis();
    if (prev == nullptr)
        order_.push_back(sessionId);
    sessions_[sessionId] = next;
    Refresh();
    return true;
}

bool WorkStatusStore::SetSessionName(const std::string& sessionId, std::optional<std::string> sessionName) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = sessions_.find(sessionId);
    if (it == sessions_.end())
        return false;
    if (it->second.sessionName == sessionName)
        return false;
    it->second.sessionName = sessionName;
    it->second.updatedAt = NowMillis();
    Refresh();
    return true;
}

bool WorkStatusStore::SetTerminal(const std::string& sessionId, WorkState terminalState, std::int64_t seq,
                                  std::optional<std::string> sessionName, std::optional<std::string> kind) {
    const bool cleared = ClearTerminal(sessionId);
    const bool changed = SetState(sessionId, terminalState, seq, sessionName, kind);
    return cleared || changed;
}

bool WorkStatusStore::SetTask(const std::string& sessionId, std::optional<std::string> task) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = sessions_.find(sessionId);
    if (it == sessions_.end())
        return false;
    if (it->second.task == task)
        return false;
    it->second.task = task;
    it->second.updatedAt = NowMillis();
    Refresh();
    return true;
}

bool WorkStatusStore::ClearTerminal(const std::optional<std::string>& exceptId) {
    std::lock_guard<std::mutex> lock(mutex_);
    bool changed = false;
    std::vector<std::string> removed;
    for (const auto& [id, entry] : sessions_) {
        if (exceptId.has_value() && id == *exceptId)
            continue;
        if (!IsTerminalState(entry.state))
            continue;
        removed.push_back(id);
    }
    for (const std::string& id : removed) {
        sessions_.erase(id);
        order_.erase(std::remove(order_.begin(), order_.end(), id), order_.end());
        changed = true;
    }
    if (changed)
        Refresh();
    return changed;
}

bool WorkStatusStore::Clear(const std::string& sessionId) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (sessions_.erase(sessionId) == 0)
        return false;
    order_.erase(std::remove(order_.begin(), order_.end(), sessionId), order_.end());
    Refresh();
    return true;
}

bool WorkStatusStore::ClearAll() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (sessions_.empty())
        return false;
    sessions_.clear();
    order_.clear();
    Refresh();
    return true;
}

WorkStatusSnapshot WorkStatusStore::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return snap_;
}

std::optional<SessionWorkEntry> WorkStatusStore::Displayed() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!snap_.sessionId.has_value())
        return std::nullopt;
    const auto it = sessions_.find(*snap_.sessionId);
    if (it == sessions_.end())
        return std::nullopt;
    return it->second;
}

std::vector<SessionWorkEntry> WorkStatusStore::Sessions() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<SessionWorkEntry> out;
    out.reserve(order_.size());
    for (const std::string& id : order_) {
        const auto it = sessions_.find(id);
        if (it != sessions_.end())
            out.push_back(it->second);
    }
    return out;
}

void WorkStatusStore::Refresh() {
    // 展示选择：优先级最高者；同优先级取 updatedAt 更新者，再以 seq 决胜（再相同则保持先插入的）
    const SessionWorkEntry* best = nullptr;
    for (const std::string& id : order_) {
        const auto it = sessions_.find(id);
        if (it == sessions_.end())
            continue;
        const SessionWorkEntry& entry = it->second;
        if (best == nullptr) {
            best = &entry;
            continue;
        }
        const int priority = PriorityOf(entry.state);
        const int bestPriority = PriorityOf(best->state);
        if (priority > bestPriority) {
            best = &entry;
            continue;
        }
        if (priority != bestPriority)
            continue;
        if (entry.updatedAt > best->updatedAt ||
            (entry.updatedAt == best->updatedAt && entry.seq > best->seq)) {
            best = &entry;
        }
    }
    const std::optional<WorkState> nextState =
        best != nullptr ? std::optional<WorkState>(best->state) : std::nullopt;
    const std::optional<std::string> nextTask = best != nullptr ? best->task : std::nullopt;
    const std::optional<std::string> nextSessionId =
        best != nullptr ? std::optional<std::string>(best->sessionId) : std::nullopt;
    const std::optional<std::string> nextSessionName = best != nullptr ? best->sessionName : std::nullopt;
    const std::optional<std::string> nextKind = best != nullptr ? best->kind : std::nullopt;
    if (nextState == snap_.state && nextTask == snap_.task && nextSessionId == snap_.sessionId &&
        nextSessionName == snap_.sessionName && nextKind == snap_.kind) {
        return;
    }
    snap_.state = nextState;
    snap_.task = nextTask;
    snap_.sessionId = nextSessionId;
    snap_.sessionName = nextSessionName;
    snap_.kind = nextKind;
    snap_.ts = NowMillis();
}

ExternalWorkStatusParse ParseExternalWorkStatus(const Json& body) {
    ExternalWorkStatusParse result;
    if (!body.is_object()) {
        result.message = "请求体必须是 JSON 对象，例如 {\"state\":\"working\",\"text\":\"跑测试\"}";
        return result;
    }
    if (!body.contains("state")) {
        result.message =
            "state 必填：thinking / working / result / waiting / success / error / compacting / subagent / "
            "null（清空）";
        return result;
    }
    const Json& rawState = body.at("state");
    std::optional<WorkState> state;
    if (rawState.is_null()) {
        state = std::nullopt;
    } else if (rawState.is_string()) {
        state = ParseWorkState(rawState.get<std::string>());
        if (!state.has_value()) {
            result.message =
                "state 只能是 thinking / working / result / waiting / success / error / compacting / "
                "subagent 或 null，收到 " +
                RawJsonText(rawState);
            return result;
        }
    } else {
        result.message =
            "state 只能是 thinking / working / result / waiting / success / error / compacting / subagent 或 "
            "null，收到 " +
            RawJsonText(rawState);
        return result;
    }

    std::optional<std::string> sessionId;
    if (body.contains("sessionId") && !body.at("sessionId").is_null()) {
        const Json& raw = body.at("sessionId");
        if (!raw.is_string()) {
            result.message = "sessionId 必须是字符串或 null";
            return result;
        }
        const std::string id = TrimAscii(raw.get<std::string>());
        if (CodepointCount(id) > kSessionIdMax) {
            result.message = "sessionId 长度不能超过 " + std::to_string(kSessionIdMax);
            return result;
        }
        if (!id.empty())
            sessionId = id;
    }

    std::optional<std::string> sessionName;
    if (body.contains("sessionName") && !body.at("sessionName").is_null()) {
        const Json& raw = body.at("sessionName");
        if (!raw.is_string()) {
            result.message = "sessionName 必须是字符串或 null";
            return result;
        }
        const std::string name = TruncateCollapsed(raw.get<std::string>(), kSessionNameMax);
        if (!name.empty())
            sessionName = name;
    }

    std::optional<std::string> text;
    if (body.contains("text") && !body.at("text").is_null()) {
        const Json& raw = body.at("text");
        if (!raw.is_string()) {
            result.message = "text 必须是字符串";
            return result;
        }
        const std::string value = TruncateCollapsed(raw.get<std::string>(), kTaskTextMax);
        if (!value.empty())
            text = value;
    }

    int ttlSec = kExternalDefaultTtlSec;
    if (body.contains("ttlSec") && !body.at("ttlSec").is_null()) {
        double number = 0.0;
        if (!JsNumber(body.at("ttlSec"), &number) || number < 0) {
            result.message = "ttlSec 必须是 >= 0 的数字（0 = 不自动清）";
            return result;
        }
        if (number > static_cast<double>(kExternalMaxTtlSec)) {
            result.message = "ttlSec 上限 " + std::to_string(kExternalMaxTtlSec) + " 秒（一天）";
            return result;
        }
        ttlSec = static_cast<int>(number);
    }

    result.ok = true;
    result.value.sessionId = sessionId;
    result.value.sessionName = sessionName;
    result.value.state = state;
    result.value.text = text;
    result.value.ttlSec = ttlSec;
    return result;
}

}  // namespace dsh::host
