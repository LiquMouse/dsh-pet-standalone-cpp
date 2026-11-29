// 动画选择与播放状态机（M4b）。
//
// 纯逻辑：不碰 HWND / D3D / 文件系统，宿主把合并好的配置填进 AnimationLibrary 即可。
// 语义逐条对照旧版 src/shared/pickers.ts 与 src/desktop/sprite.js 的 playIdle/handleEnded，
// 便于与 Electron 版行为对齐（见 docs/legacy/AGENTS-electron-1.0.2.md）。
#pragma once

#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace dsh::pet::anim {

enum class Facing { Left, Right };

// ===================== 配置模型（对应 config.jsonc 的 animations 段） =====================

struct AnimationCategory {
    std::string id;
    int weight = 0;
    bool noMirror = false;  // 带文字、镜像会颠倒：宠物朝右（被镜像）时不抽
    std::vector<std::string> actions;
};

// 事件档位：单名 = 固定播；多名 = 档内随机（尽量避开当前段）。
struct EventSlot {
    std::vector<std::string> candidates;
};

struct AnimationEvents {
    std::vector<EventSlot> balance;  // 6 档：[0,20) [20,40) [40,60) [60,80) [80,100) + 100
    std::vector<EventSlot> whisper;  // 槽位池：先等概率抽槽，再槽内抽名（避开当前段）
    std::vector<EventSlot> sleep;    // 槽位池：旧版只用第 0 槽（sleep?.[0]）
    std::vector<EventSlot> wake;     // 槽位池：旧版只用第 0 槽（wake?.[0]）
    std::vector<EventSlot>
        workStatus;  // 8 档：thinking/working/result/waiting/success/error/compacting/subagent
};

struct AnimationWeights {
    int idle = 0;
    int turn = 0;
    int move = 0;
};

struct MoveAction {
    std::string name;
};

struct AnimationLibrary {
    std::vector<std::string> idle;
    std::vector<std::string> turn;
    std::vector<std::string> drag;
    std::vector<std::string> clicks;
    std::vector<MoveAction> moves;
    std::vector<AnimationCategory> categories;
    AnimationEvents events;
    AnimationWeights weights;
    bool fixedEnabled = false;
};

// ===================== 工作状态 / 档位映射 =====================

enum class WorkState {
    None,
    Thinking,
    Working,
    Result,
    Waiting,
    Success,
    Error,
    Compacting,
    Subagent,
};

// 工作状态 → events.workStatus 索引（0..7）；None 返回 -1。
int WorkStatusTier(WorkState state);
// success / error 是终态：播一遍即结束，不做档内轮换。
bool IsTerminalWorkState(WorkState state);
// 余额分档：p === 100 时 5，否则 floor(p/20)，并夹到 [0,5]。
int BalanceTier(int percent);

// ===================== 纯选择函数（可单测） =====================

enum class RollKind { Idle, Turn, Move, Action };

// 掷骰：roll ∈ [0,1)，fixed 时 turn/move 权重按 0 算（份额自然归入 action）。
RollKind RollKindFor(double roll, const AnimationWeights& w, bool fixed);

// 统一随机源：单测用固定种子保证可复现。
double RandomUnit(std::mt19937& rng);
std::size_t RandomIndex(std::mt19937& rng, std::size_t n);

// 等概率抽一个，尽量避开 exclude；池里只剩 exclude 时退回原池（宁可重复也不返回空）。
std::string PickOne(const std::vector<std::string>& pool, const std::string& exclude, std::mt19937& rng);
std::string PickSlot(const EventSlot& slot, const std::string& exclude, std::mt19937& rng);
// 从槽位池里等概率抽一个槽（旧版 pick(pool, current) 对数组槽不构成排除），再槽内抽名。
std::string PickSlotFromPool(const std::vector<EventSlot>& pool, const std::string& exclude,
                             std::mt19937& rng);

// 按权重抽分类；noMirror 分类在 facing == Right 时被排除，剩余权重归一化。
const AnimationCategory* PickWeightedCategory(const std::vector<AnimationCategory>& categories, Facing facing,
                                              std::mt19937& rng);

// 分类内抽动作；无可用分类时回落 idle 池，categoryId 为 "FALLBACK"。
std::string PickCategoryAction(const std::vector<AnimationCategory>& categories,
                               const std::vector<std::string>& idlePool, Facing facing,
                               const std::string& current, std::mt19937& rng, std::string* categoryId);

// workStatus 档内轮换：当前动画属于某多候选档位时返回档内下一候选（避开当前），否则空串。
std::string NextWorkStatusAnim(const std::vector<EventSlot>& workStatus, const std::string& current,
                               std::mt19937& rng);

bool PoolIncludes(const std::vector<EventSlot>& pool, const std::string& name);
bool IsEventAnim(const AnimationEvents& events, const std::string& name);

// ===================== 播放状态机 =====================

class Playlist {
public:
    explicit Playlist(AnimationLibrary library, uint32_t seed = 0);

    const AnimationLibrary& Library() const {
        return lib_;
    }

    void SetFixedEnabled(bool fixed) {
        lib_.fixedEnabled = fixed;
    }
    bool fixedEnabled() const {
        return lib_.fixedEnabled;
    }
    void SetFacing(Facing facing) {
        facing_ = facing;
    }
    Facing facing() const {
        return facing_;
    }
    void SetWorkState(WorkState state) {
        workState_ = state;
    }
    WorkState workState() const {
        return workState_;
    }
    void SetSleeping(bool sleeping) {
        sleeping_ = sleeping;
    }
    bool sleeping() const {
        return sleeping_;
    }

    const std::string& Current() const {
        return current_;
    }
    void SetCurrent(const std::string& name) {
        current_ = name;
    }

    // playIdle：掷骰抽下一段随机链动画，写入并返回 current()。
    std::string RollNext();

    // handleEnded：当前动画播完后的下一段（空串 = 没有可播的，调用方保持现状）。
    // wake 播完接回挂起的工作动画；事件动画播完按档位轮换/恢复/回 idle；
    // turn 播完翻转朝向；drag/clicks 在睡眠中回睡眠；其余回随机链。
    std::string OnEnded(const std::string& endedName);

    // 事件触发。
    std::string PlayBalance(int percent);
    std::string PlayWorkStatus(WorkState state);
    std::string PlayWorkStatusTier(int tier);
    std::string PlayWhisper();
    std::string PlaySleep();
    std::string PlayWake();
    // 恢复当前非终态工作状态对应的档位动画（避开当前段）；终态/空闲返回空串。
    std::string ResumeWorkStatus();

    // 被吵醒期间收到新的工作动画：记下来，wake 播完接回去。
    void SetPendingWork(WorkState state, const std::string& name);

    // 校验权重：idle + turn + move + Σ分类权重 应当等于 100。
    bool ValidateWeights(std::string* error) const;

private:
    std::string SetCurrentValue(const std::string& name);
    std::string PickFromTier(const std::vector<EventSlot>& pool, int tier);

    AnimationLibrary lib_;
    std::mt19937 rng_;
    std::string current_;
    Facing facing_ = Facing::Left;
    WorkState workState_ = WorkState::None;
    bool sleeping_ = false;
    bool waking_ = false;
    bool hasPendingWork_ = false;
    WorkState pendingWorkState_ = WorkState::None;
    std::string pendingWorkName_;
};

}  // namespace dsh::pet::anim
