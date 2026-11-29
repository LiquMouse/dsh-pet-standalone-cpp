#include <chrono>
#include <string>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#include "jsonc.hpp"
#include "utf8.hpp"
#include "work_status.hpp"
#include "work_status_publisher.hpp"

using dsh::host::ExternalWorkStatusParse;
using dsh::host::IsTerminalState;
using dsh::host::Json;
using dsh::host::kExternalStatusSession;
using dsh::host::ParseExternalWorkStatus;
using dsh::host::ParseWorkState;
using dsh::host::WorkState;
using dsh::host::WorkStateName;
using dsh::host::WorkStatePriority;
using dsh::host::WorkStatusPublisher;
using dsh::host::WorkStatusStore;

TEST_CASE("work_status_eight_levels_and_priority", "[work_status]") {
    // 8 档顺序与 animations.events.workStatus 索引严格一致
    const WorkState states[] = {WorkState::kThinking,   WorkState::kWorking, WorkState::kResult,
                                WorkState::kWaiting,    WorkState::kSuccess, WorkState::kError,
                                WorkState::kCompacting, WorkState::kSubagent};
    const int expected[] = {50, 60, 40, 100, 30, 90, 80, 70};
    const char* names[] = {"thinking", "working", "result",     "waiting",
                           "success",  "error",   "compacting", "subagent"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(std::string(WorkStateName(states[i])) == std::string(names[i]));
        REQUIRE(WorkStatePriority(states[i]) == expected[i]);
        REQUIRE(ParseWorkState(WorkStateName(states[i])).has_value());
    }
    REQUIRE(IsTerminalState(WorkState::kSuccess));
    REQUIRE(IsTerminalState(WorkState::kError));
    REQUIRE_FALSE(IsTerminalState(WorkState::kWaiting));
}

TEST_CASE("work_status_priority_matrix_picks_highest", "[work_status]") {
    // 任意两档同时活跃时，展示的必须是优先级更高那档
    const WorkState states[] = {WorkState::kThinking,   WorkState::kWorking, WorkState::kResult,
                                WorkState::kWaiting,    WorkState::kSuccess, WorkState::kError,
                                WorkState::kCompacting, WorkState::kSubagent};
    for (const WorkState left : states) {
        for (const WorkState right : states) {
            if (left == right)
                continue;
            WorkStatusStore store;
            store.SetState("left", left, 1);
            store.SetState("right", right, 2);
            const auto displayed = store.Displayed();
            REQUIRE(displayed.has_value());
            const int leftPriority = WorkStatePriority(left);
            const int rightPriority = WorkStatePriority(right);
            if (leftPriority > rightPriority) {
                REQUIRE(displayed->sessionId == "left");
            } else if (rightPriority > leftPriority) {
                REQUIRE(displayed->sessionId == "right");
            } else {
                // 同优先级取最近更新者：right 后写，updatedAt 不早于 left（同毫秒时靠 seq）
                REQUIRE(displayed->sessionId == "right");
            }
        }
    }
}

TEST_CASE("work_status_same_priority_uses_latest", "[work_status]") {
    WorkStatusStore store;
    store.SetState("a", WorkState::kWorking, 5);
    store.SetState("b", WorkState::kWorking, 9);
    REQUIRE(store.Displayed()->sessionId == "b");
    // seq 更大者胜（updatedAt 同毫秒时有效）
    store.SetState("a", WorkState::kWorking, 10);
    REQUIRE(store.Displayed()->sessionId == "a");
}

TEST_CASE("work_status_terminal_is_exclusive", "[work_status]") {
    WorkStatusStore store;
    store.SetTerminal("chat-a", WorkState::kSuccess, 1);
    REQUIRE(store.Has("chat-a"));
    // 另一处写终态：先扫掉别处遗留的终态，再写自己
    store.SetTerminal("chat-b", WorkState::kError, 2);
    REQUIRE_FALSE(store.Has("chat-a"));
    REQUIRE(store.Has("chat-b"));
    REQUIRE(store.Snapshot().state.has_value());
    REQUIRE(*store.Snapshot().state == WorkState::kError);
    // 进行中的档位不被「写终态」动作清掉；但 error(90) 的优先级仍压过 working(60)
    store.SetState("chat-c", WorkState::kWorking, 3);
    REQUIRE(store.Has("chat-c"));
    REQUIRE(*store.Snapshot().state == WorkState::kError);
    // 清掉遗留终态后，进行中的会话接管展示
    store.ClearTerminal();
    REQUIRE(*store.Snapshot().state == WorkState::kWorking);
    REQUIRE(store.Snapshot().sessionId.has_value());
    REQUIRE(*store.Snapshot().sessionId == "chat-c");
}

TEST_CASE("work_status_clear_terminal_except", "[work_status]") {
    WorkStatusStore store;
    store.SetTerminal("a", WorkState::kSuccess, 1);
    store.SetState("b", WorkState::kWorking, 2);
    // 排除 b：只清掉 a 的终态，b 的进行中档位不受影响
    REQUIRE(store.ClearTerminal("b"));
    REQUIRE_FALSE(store.Has("a"));
    REQUIRE(store.Has("b"));
    REQUIRE(*store.Snapshot().state == WorkState::kWorking);
}

TEST_CASE("work_status_task_and_name_belong_to_same_session", "[work_status]") {
    WorkStatusStore store;
    store.SetState("a", WorkState::kWorking, 1, std::string("会话A"));
    store.SetTask("a", std::string("跑测试"));
    store.SetState("b", WorkState::kWaiting, 2, std::string("会话B"));
    store.SetTask("b", std::string("等确认"));
    const auto snapshot = store.Snapshot();
    REQUIRE(snapshot.sessionId.has_value());
    REQUIRE(*snapshot.sessionId == "b");
    REQUIRE(snapshot.sessionName.has_value());
    REQUIRE(*snapshot.sessionName == "会话B");
    REQUIRE(snapshot.task.has_value());
    REQUIRE(*snapshot.task == "等确认");
}

TEST_CASE("work_status_set_task_ignored_for_absent_session", "[work_status]") {
    WorkStatusStore store;
    REQUIRE_FALSE(store.SetTask("ghost", std::string("幽灵文案")));
    REQUIRE_FALSE(store.Has("ghost"));
    REQUIRE_FALSE(store.Snapshot().state.has_value());
}

TEST_CASE("work_status_external_parse_validation", "[work_status][external]") {
    SECTION("body_must_be_object") {
        const ExternalWorkStatusParse parsed = ParseExternalWorkStatus(Json::array());
        REQUIRE_FALSE(parsed.ok);
        REQUIRE(parsed.message.find("JSON 对象") != std::string::npos);
    }
    SECTION("state_is_required") {
        const ExternalWorkStatusParse parsed = ParseExternalWorkStatus(Json::object());
        REQUIRE_FALSE(parsed.ok);
        REQUIRE(parsed.message.find("state 必填") != std::string::npos);
    }
    SECTION("state_enum") {
        Json body = Json::object();
        body["state"] = "busy";
        const ExternalWorkStatusParse parsed = ParseExternalWorkStatus(body);
        REQUIRE_FALSE(parsed.ok);
        REQUIRE(parsed.message.find("state 只能是") != std::string::npos);
        REQUIRE(parsed.message.find("busy") != std::string::npos);
    }
    SECTION("state_null_means_clear") {
        Json body = Json::object();
        body["state"] = nullptr;
        const ExternalWorkStatusParse parsed = ParseExternalWorkStatus(body);
        REQUIRE(parsed.ok);
        REQUIRE_FALSE(parsed.value.state.has_value());
        REQUIRE(parsed.value.ttlSec == 900);
    }
    SECTION("ttl_bounds") {
        Json negative = Json::object();
        negative["state"] = "working";
        negative["ttlSec"] = -1;
        REQUIRE_FALSE(ParseExternalWorkStatus(negative).ok);
        Json tooLarge = Json::object();
        tooLarge["state"] = "working";
        tooLarge["ttlSec"] = 86401;
        REQUIRE_FALSE(ParseExternalWorkStatus(tooLarge).ok);
        Json zero = Json::object();
        zero["state"] = "working";
        zero["ttlSec"] = 0;
        const ExternalWorkStatusParse parsed = ParseExternalWorkStatus(zero);
        REQUIRE(parsed.ok);
        REQUIRE(parsed.value.ttlSec == 0);
    }
    SECTION("session_id_limit") {
        Json body = Json::object();
        body["state"] = "working";
        body["sessionId"] = std::string(257, 'x');
        const ExternalWorkStatusParse parsed = ParseExternalWorkStatus(body);
        REQUIRE_FALSE(parsed.ok);
        REQUIRE(parsed.message.find("256") != std::string::npos);
    }
    SECTION("text_truncated_by_codepoints") {
        Json body = Json::object();
        body["state"] = "working";
        body["text"] = std::string(50, 'a');
        const ExternalWorkStatusParse parsed = ParseExternalWorkStatus(body);
        REQUIRE(parsed.ok);
        REQUIRE(parsed.value.text.has_value());
        REQUIRE(dsh::host::CodepointCount(*parsed.value.text) == 41);  // 40 码点 + 省略号
    }
    SECTION("session_name_truncated_by_codepoints") {
        Json body = Json::object();
        body["state"] = "working";
        body["sessionName"] = std::string(100, 'n');
        const ExternalWorkStatusParse parsed = ParseExternalWorkStatus(body);
        REQUIRE(parsed.ok);
        REQUIRE(parsed.value.sessionName.has_value());
        REQUIRE(dsh::host::CodepointCount(*parsed.value.sessionName) == 81);
    }
    SECTION("empty_strings_become_null") {
        Json body = Json::object();
        body["state"] = "working";
        body["sessionId"] = "   ";
        body["sessionName"] = "";
        body["text"] = "   ";
        const ExternalWorkStatusParse parsed = ParseExternalWorkStatus(body);
        REQUIRE(parsed.ok);
        REQUIRE_FALSE(parsed.value.sessionId.has_value());
        REQUIRE_FALSE(parsed.value.sessionName.has_value());
        REQUIRE_FALSE(parsed.value.text.has_value());
    }
}

TEST_CASE("work_status_external_legacy_client_compat", "[work_status][external]") {
    WorkStatusPublisher publisher([](const Json&) {});
    Json body = Json::object();
    body["state"] = "waiting";
    body["text"] = "等你确认";
    const ExternalWorkStatusParse parsed = ParseExternalWorkStatus(body);
    REQUIRE(parsed.ok);
    publisher.ApplyExternal(parsed.value);
    // 旧客户端不传 sessionId → 落到固定兼容会话
    REQUIRE(publisher.store().Has(kExternalStatusSession));
    const auto snapshot = publisher.store().Snapshot();
    REQUIRE(snapshot.state.has_value());
    REQUIRE(*snapshot.state == WorkState::kWaiting);
    REQUIRE(snapshot.sessionId.has_value());
    REQUIRE(*snapshot.sessionId == kExternalStatusSession);
    // 新建条目没给 sessionName → id 前 8 码兜底（旧版 fallbackSessionName；work-status-legacy 夹具要求
    // "dsh-pet-"）
    REQUIRE(snapshot.sessionName.has_value());
    REQUIRE(*snapshot.sessionName == "dsh-pet-");
    REQUIRE(snapshot.kind.has_value());
    REQUIRE(*snapshot.kind == "external");
    REQUIRE(snapshot.task.has_value());
    REQUIRE(*snapshot.task == "等你确认");
    publisher.Dispose();
}

TEST_CASE("work_status_state_null_clears_only_target_session", "[work_status][external]") {
    WorkStatusPublisher publisher([](const Json&) {});
    dsh::host::ExternalWorkStatusInput first;
    first.sessionId = std::string("a");
    first.sessionName = std::string("会话A");
    first.state = WorkState::kWorking;
    first.ttlSec = 0;
    publisher.ApplyExternal(first);

    dsh::host::ExternalWorkStatusInput second;
    second.sessionId = std::string("b");
    second.state = WorkState::kWaiting;
    second.ttlSec = 0;
    publisher.ApplyExternal(second);
    REQUIRE(publisher.store().Has("a"));
    REQUIRE(publisher.store().Has("b"));

    dsh::host::ExternalWorkStatusInput clear;
    clear.sessionId = std::string("b");
    clear.state = std::nullopt;
    publisher.ApplyExternal(clear);
    REQUIRE(publisher.store().Has("a"));
    REQUIRE_FALSE(publisher.store().Has("b"));
    REQUIRE(*publisher.store().Snapshot().state == WorkState::kWorking);
    publisher.Dispose();
}

TEST_CASE("work_status_external_ttl_only_clears_its_session", "[work_status][external]") {
    WorkStatusPublisher publisher([](const Json&) {});
    dsh::host::ExternalWorkStatusInput withTtl;
    withTtl.sessionId = std::string("short");
    withTtl.state = WorkState::kWaiting;
    withTtl.ttlSec = 1;
    publisher.ApplyExternal(withTtl);

    dsh::host::ExternalWorkStatusInput noTtl;
    noTtl.sessionId = std::string("sticky");
    noTtl.state = WorkState::kWorking;
    noTtl.ttlSec = 0;
    publisher.ApplyExternal(noTtl);

    REQUIRE(publisher.store().Has("short"));
    REQUIRE(publisher.store().Has("sticky"));
    std::this_thread::sleep_for(std::chrono::milliseconds(1300));
    REQUIRE_FALSE(publisher.store().Has("short"));
    REQUIRE(publisher.store().Has("sticky"));
    REQUIRE(*publisher.store().Snapshot().state == WorkState::kWorking);
    publisher.Dispose();
}

TEST_CASE("work_status_external_short_ttl_not_delayed_by_long_task", "[work_status][external]") {
    // 回归：定时线程若用带谓词的 wait_for，600s 的长任务会把后到的 1s 任务拖住 600s
    // （契约 work-status-ttl 在跑过前面一批长 TTL 用例后卡死的根因）。
    WorkStatusPublisher publisher([](const Json&) {});
    dsh::host::ExternalWorkStatusInput longTask;
    longTask.sessionId = std::string("long");
    longTask.state = WorkState::kWorking;
    longTask.ttlSec = 600;
    publisher.ApplyExternal(longTask);

    dsh::host::ExternalWorkStatusInput shortTask;
    shortTask.sessionId = std::string("short");
    shortTask.state = WorkState::kWaiting;
    shortTask.ttlSec = 1;
    publisher.ApplyExternal(shortTask);

    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    REQUIRE_FALSE(publisher.store().Has("short"));
    REQUIRE(publisher.store().Has("long"));
    REQUIRE(*publisher.store().Snapshot().state == WorkState::kWorking);
    publisher.Dispose();
}

TEST_CASE("work_status_terminal_cleanup_after_keep_window", "[work_status][external]") {
    // 终态（success/error）展示约 60s 后自动清掉该会话；活跃会话不受影响（旧版 TERMINAL_KEEP_MS）
    WorkStatusPublisher publisher([](const Json&) {});
    publisher.SetTerminalKeepMsForTest(150);

    dsh::host::ExternalWorkStatusInput active;
    active.sessionId = std::string("active");
    active.state = WorkState::kWorking;
    active.ttlSec = 0;
    publisher.ApplyExternal(active);

    dsh::host::ExternalWorkStatusInput terminal;
    terminal.sessionId = std::string("terminal");
    terminal.state = WorkState::kSuccess;
    terminal.ttlSec = 0;
    publisher.ApplyExternal(terminal);
    REQUIRE(publisher.store().Has("terminal"));

    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    REQUIRE_FALSE(publisher.store().Has("terminal"));
    REQUIRE(publisher.store().Has("active"));
    REQUIRE(*publisher.store().Snapshot().state == WorkState::kWorking);
    publisher.Dispose();
}

TEST_CASE("work_status_external_heartbeat_reschedules_ttl", "[work_status][external]") {
    WorkStatusPublisher publisher([](const Json&) {});
    dsh::host::ExternalWorkStatusInput beat;
    beat.sessionId = std::string("beat");
    beat.state = WorkState::kWorking;
    beat.ttlSec = 1;
    publisher.ApplyExternal(beat);
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    publisher.ApplyExternal(beat);  // 心跳：重排该会话 TTL
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    REQUIRE(publisher.store().Has("beat"));
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    REQUIRE_FALSE(publisher.store().Has("beat"));
    publisher.Dispose();
}
