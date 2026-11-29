// 动画选择与播放状态机单测（权重、fixedEnabled、事件档位、终态回落、确定性种子）。
// 用例名一律 ASCII。
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "dsh/pet/anim/anim_playlist.hpp"

using namespace dsh::pet::anim;

namespace {

AnimationLibrary MakeLibrary() {
    AnimationLibrary lib;
    lib.idle = {"idle_a", "idle_b"};
    lib.turn = {"turn_a"};
    lib.drag = {"drag_a"};
    lib.clicks = {"click_a", "click_b"};
    lib.moves = {{"move_a"}};
    lib.categories = {
        {"companion", 60, false, {"cat_a", "cat_b"}},
        {"play", 20, true, {"cat_play"}},
    };
    lib.events.balance = {{{"bal0"}}, {{"bal1"}}, {{"bal2"}}, {{"bal3"}}, {{"bal4"}}, {{"bal5"}}};
    lib.events.whisper = {{{"whisper_a", "whisper_b"}}};
    lib.events.sleep = {{{"sleep_a"}}};
    lib.events.wake = {{{"wake_a"}}};
    lib.events.workStatus = {{{"ws0"}}, {{"ws1a", "ws1b"}}, {{"ws2"}}, {{"ws3"}},
                             {{"ws4"}}, {{"ws5"}},          {{"ws6"}}, {{"ws7"}}};
    lib.weights = {10, 5, 5};  // 10+5+5+60+20 = 100
    return lib;
}

bool InPool(const std::string& name, const std::vector<std::string>& pool) {
    for (const auto& item : pool) {
        if (item == name)
            return true;
    }
    return false;
}

}  // namespace

TEST_CASE("roll kind boundaries match the legacy picker", "[anim][picker]") {
    const AnimationWeights weights{10, 5, 5};
    CHECK(RollKindFor(0.0, weights, false) == RollKind::Idle);
    CHECK(RollKindFor(0.099, weights, false) == RollKind::Idle);
    CHECK(RollKindFor(0.1, weights, false) == RollKind::Turn);
    CHECK(RollKindFor(0.149, weights, false) == RollKind::Turn);
    CHECK(RollKindFor(0.15, weights, false) == RollKind::Move);
    CHECK(RollKindFor(0.199, weights, false) == RollKind::Move);
    CHECK(RollKindFor(0.2, weights, false) == RollKind::Action);
    CHECK(RollKindFor(0.999, weights, false) == RollKind::Action);

    // fixedEnabled：turn/move 权重按 0 算，只剩 idle 与 action。
    CHECK(RollKindFor(0.099, weights, true) == RollKind::Idle);
    CHECK(RollKindFor(0.1, weights, true) == RollKind::Action);
    CHECK(RollKindFor(0.5, weights, true) == RollKind::Action);
    bool sawTurnOrMove = false;
    for (int i = 0; i < 1000; ++i) {
        const double roll = static_cast<double>(i) / 1000.0;
        const auto kind = RollKindFor(roll, weights, true);
        if (kind == RollKind::Turn || kind == RollKind::Move)
            sawTurnOrMove = true;
    }
    CHECK_FALSE(sawTurnOrMove);
}

TEST_CASE("pick avoids the current animation when possible", "[anim][picker]") {
    std::mt19937 rng(7);
    const std::vector<std::string> pool{"a", "b", "c"};
    bool sawA = false;
    bool sawOther = false;
    for (int i = 0; i < 200; ++i) {
        const std::string picked = PickOne(pool, "a", rng);
        CHECK(picked != "a");
        if (picked == "a")
            sawA = true;
        else
            sawOther = true;
    }
    CHECK_FALSE(sawA);
    CHECK(sawOther);

    // 单元素池 + 排除自己：退回原池，宁可重复也不返回空。
    const std::vector<std::string> single{"only"};
    CHECK(PickOne(single, "only", rng) == "only");
    CHECK(PickOne({}, "", rng).empty());
}

TEST_CASE("weighted category honours noMirror", "[anim][picker]") {
    std::mt19937 rng(11);
    const std::vector<AnimationCategory> categories = {
        {"companion", 60, false, {"cat_a"}},
        {"play", 20, true, {"cat_play"}},
    };
    bool sawPlay = false;
    for (int i = 0; i < 300; ++i) {
        const AnimationCategory* category = PickWeightedCategory(categories, Facing::Left, rng);
        REQUIRE(category != nullptr);
        if (category->id == "play")
            sawPlay = true;
    }
    CHECK(sawPlay);  // 朝左时 play 可抽

    for (int i = 0; i < 300; ++i) {
        const AnimationCategory* category = PickWeightedCategory(categories, Facing::Right, rng);
        REQUIRE(category != nullptr);
        CHECK(category->id != "play");  // 朝右（镜像）时被排除
    }
}

TEST_CASE("event tier mapping matches the contract", "[anim][picker]") {
    CHECK(WorkStatusTier(WorkState::Thinking) == 0);
    CHECK(WorkStatusTier(WorkState::Working) == 1);
    CHECK(WorkStatusTier(WorkState::Result) == 2);
    CHECK(WorkStatusTier(WorkState::Waiting) == 3);
    CHECK(WorkStatusTier(WorkState::Success) == 4);
    CHECK(WorkStatusTier(WorkState::Error) == 5);
    CHECK(WorkStatusTier(WorkState::Compacting) == 6);
    CHECK(WorkStatusTier(WorkState::Subagent) == 7);
    CHECK(WorkStatusTier(WorkState::None) == -1);

    CHECK(IsTerminalWorkState(WorkState::Success));
    CHECK(IsTerminalWorkState(WorkState::Error));
    CHECK_FALSE(IsTerminalWorkState(WorkState::Working));

    // 余额分档：p === 100 单独一档，其余 floor(p/20)。
    CHECK(BalanceTier(0) == 0);
    CHECK(BalanceTier(19) == 0);
    CHECK(BalanceTier(20) == 1);
    CHECK(BalanceTier(59) == 2);
    CHECK(BalanceTier(80) == 4);
    CHECK(BalanceTier(99) == 4);
    CHECK(BalanceTier(100) == 5);
}

TEST_CASE("playlist maps work status to tier animations", "[anim][playlist]") {
    Playlist playlist(MakeLibrary(), 3);
    CHECK(playlist.PlayWorkStatus(WorkState::Thinking) == "ws0");
    CHECK(playlist.PlayWorkStatus(WorkState::Working) == "ws1a");  // 单候选以外仍可能抽到 a
    CHECK(playlist.PlayWorkStatus(WorkState::Result) == "ws2");
    CHECK(playlist.PlayWorkStatus(WorkState::Waiting) == "ws3");
    CHECK(playlist.PlayWorkStatus(WorkState::Success) == "ws4");
    CHECK(playlist.PlayWorkStatus(WorkState::Error) == "ws5");
    CHECK(playlist.PlayWorkStatus(WorkState::Compacting) == "ws6");
    CHECK(playlist.PlayWorkStatus(WorkState::Subagent) == "ws7");

    CHECK(playlist.PlayBalance(0) == "bal0");
    CHECK(playlist.PlayBalance(45) == "bal2");
    CHECK(playlist.PlayBalance(100) == "bal5");
}

TEST_CASE("work status multi-candidate tier rotates on end", "[anim][playlist]") {
    Playlist playlist(MakeLibrary(), 5);
    playlist.SetWorkState(WorkState::Working);
    const std::string first = playlist.PlayWorkStatus(WorkState::Working);
    CHECK((first == "ws1a" || first == "ws1b"));
    const std::string next = playlist.OnEnded(first);
    CHECK(next != first);  // 档内轮换，避开当前段
    CHECK((next == "ws1a" || next == "ws1b"));

    // 终态播完不回档位循环：落到 idle 池。
    playlist.SetWorkState(WorkState::Success);
    playlist.SetCurrent("ws4");
    const std::string afterTerminal = playlist.OnEnded("ws4");
    CHECK(InPool(afterTerminal, playlist.Library().idle));
}

TEST_CASE("turn animation flips facing on end", "[anim][playlist]") {
    Playlist playlist(MakeLibrary(), 9);
    CHECK(playlist.facing() == Facing::Left);
    playlist.SetCurrent("turn_a");
    (void)playlist.OnEnded("turn_a");
    CHECK(playlist.facing() == Facing::Right);
    playlist.SetCurrent("turn_a");
    (void)playlist.OnEnded("turn_a");
    CHECK(playlist.facing() == Facing::Left);
}

TEST_CASE("drag during sleep returns to sleep", "[anim][playlist]") {
    Playlist playlist(MakeLibrary(), 13);
    playlist.SetSleeping(true);
    playlist.SetCurrent("drag_a");
    CHECK(playlist.OnEnded("drag_a") == "sleep_a");
}

TEST_CASE("click returns to idle when awake", "[anim][playlist]") {
    Playlist playlist(MakeLibrary(), 17);
    playlist.SetCurrent("click_a");
    const std::string next = playlist.OnEnded("click_a");
    CHECK(InPool(next, playlist.Library().idle));
}

TEST_CASE("fixedEnabled never picks turn or move", "[anim][playlist]") {
    Playlist playlist(MakeLibrary(), 21);
    playlist.SetFixedEnabled(true);
    for (int i = 0; i < 500; ++i) {
        const std::string next = playlist.RollNext();
        REQUIRE_FALSE(next.empty());
        CHECK(next != "turn_a");
        CHECK(next != "move_a");
    }
}

TEST_CASE("random chain is deterministic for a fixed seed", "[anim][playlist]") {
    Playlist first(MakeLibrary(), 1234);
    Playlist second(MakeLibrary(), 1234);
    for (int i = 0; i < 50; ++i) {
        CHECK(first.RollNext() == second.RollNext());
    }

    Playlist different(MakeLibrary(), 9876);
    bool anyDifference = false;
    Playlist reference(MakeLibrary(), 1234);
    for (int i = 0; i < 50; ++i) {
        if (different.RollNext() != reference.RollNext())
            anyDifference = true;
    }
    CHECK(anyDifference);
}

TEST_CASE("random chain only returns names from configured pools", "[anim][playlist]") {
    Playlist playlist(MakeLibrary(), 31);
    const auto& lib = playlist.Library();
    for (int i = 0; i < 200; ++i) {
        const std::string next = playlist.RollNext();
        const bool known = InPool(next, lib.idle) || InPool(next, lib.turn) ||
                           (!lib.moves.empty() && next == lib.moves.front().name) ||
                           InPool(next, lib.categories[0].actions) || InPool(next, lib.categories[1].actions);
        CHECK(known);
    }
}

TEST_CASE("weight validation catches a non-100 total", "[anim][playlist]") {
    Playlist playlist(MakeLibrary(), 41);
    std::string error;
    CHECK(playlist.ValidateWeights(&error));
    CHECK(error.empty());

    AnimationLibrary bad = MakeLibrary();
    bad.weights.turn = 6;  // 101
    Playlist broken(bad, 41);
    CHECK_FALSE(broken.ValidateWeights(&error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("whisper and wake use their event pools", "[anim][playlist]") {
    Playlist playlist(MakeLibrary(), 43);
    const std::string whisper = playlist.PlayWhisper();
    CHECK((whisper == "whisper_a" || whisper == "whisper_b"));

    playlist.SetWorkState(WorkState::Working);
    const std::string wake = playlist.PlayWake();
    CHECK(wake == "wake_a");
    // 吵醒期间收到工作动画：wake 播完接回档位动画（working → ws1a/ws1b）。
    playlist.SetPendingWork(WorkState::Working, "ws1a");
    const std::string resumed = playlist.OnEnded("wake_a");
    CHECK((resumed == "ws1a" || resumed == "ws1b"));
}
