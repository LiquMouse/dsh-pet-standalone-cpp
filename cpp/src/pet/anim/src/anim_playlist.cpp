#include "dsh/pet/anim/anim_playlist.hpp"

#include <algorithm>
#include <utility>

namespace dsh::pet::anim {
namespace {

bool ContainsName(const std::vector<std::string>& pool, const std::string& name) {
    return std::find(pool.begin(), pool.end(), name) != pool.end();
}

}  // namespace

// ===================== 档位映射 =====================

int WorkStatusTier(WorkState state) {
    switch (state) {
        case WorkState::Thinking:
            return 0;
        case WorkState::Working:
            return 1;
        case WorkState::Result:
            return 2;
        case WorkState::Waiting:
            return 3;
        case WorkState::Success:
            return 4;
        case WorkState::Error:
            return 5;
        case WorkState::Compacting:
            return 6;
        case WorkState::Subagent:
            return 7;
        case WorkState::None:
            break;
    }
    return -1;
}

bool IsTerminalWorkState(WorkState state) {
    return state == WorkState::Success || state == WorkState::Error;
}

int BalanceTier(int percent) {
    if (percent <= 0)
        return 0;
    if (percent >= 100)
        return 5;
    const int tier = percent / 20;
    return std::clamp(tier, 0, 5);
}

// ===================== 纯选择函数 =====================

double RandomUnit(std::mt19937& rng) {
    // 显式换算（不用 uniform_real_distribution），保证跨平台/跨标准库序列一致。
    return static_cast<double>(rng()) / (static_cast<double>(std::mt19937::max()) + 1.0);
}

std::size_t RandomIndex(std::mt19937& rng, std::size_t n) {
    if (n == 0)
        return 0;
    return static_cast<std::size_t>(rng() % n);
}

RollKind RollKindFor(double roll, const AnimationWeights& w, bool fixed) {
    const int turn = fixed ? 0 : w.turn;
    const int move = fixed ? 0 : w.move;
    const double idleEnd = static_cast<double>(w.idle) / 100.0;
    const double turnEnd = static_cast<double>(w.idle + turn) / 100.0;
    const double topEnd = static_cast<double>(w.idle + turn + move) / 100.0;
    if (roll < idleEnd)
        return RollKind::Idle;
    if (roll < turnEnd)
        return RollKind::Turn;
    if (roll < topEnd)
        return RollKind::Move;
    return RollKind::Action;
}

std::string PickOne(const std::vector<std::string>& pool, const std::string& exclude, std::mt19937& rng) {
    if (pool.empty())
        return {};
    const std::size_t n = pool.size();
    std::size_t idx = RandomIndex(rng, n);
    if (!exclude.empty() && n > 1) {
        std::size_t excludedIndex = n;
        for (std::size_t i = 0; i < n; ++i) {
            if (pool[i] == exclude) {
                excludedIndex = i;
                break;
            }
        }
        if (excludedIndex < n) {
            std::size_t k = RandomIndex(rng, n - 1);
            if (k >= excludedIndex)
                ++k;
            idx = k;
        }
    }
    return pool[idx];
}

std::string PickSlot(const EventSlot& slot, const std::string& exclude, std::mt19937& rng) {
    if (slot.candidates.empty())
        return {};
    if (slot.candidates.size() == 1)
        return slot.candidates.front();
    return PickOne(slot.candidates, exclude, rng);
}

std::string PickSlotFromPool(const std::vector<EventSlot>& pool, const std::string& exclude,
                             std::mt19937& rng) {
    if (pool.empty())
        return {};
    const std::size_t idx = RandomIndex(rng, pool.size());
    return PickSlot(pool[idx], exclude, rng);
}

const AnimationCategory* PickWeightedCategory(const std::vector<AnimationCategory>& categories, Facing facing,
                                              std::mt19937& rng) {
    if (categories.empty())
        return nullptr;
    std::vector<const AnimationCategory*> eligible;
    eligible.reserve(categories.size());
    for (const auto& category : categories) {
        if (category.actions.empty())
            continue;
        if (category.noMirror && facing == Facing::Right)
            continue;
        eligible.push_back(&category);
    }
    if (eligible.empty()) {
        // 全部被 noMirror 过滤掉时退回完整池（与旧版 filtered.length ? filtered : cats 一致）。
        for (const auto& category : categories) {
            if (!category.actions.empty())
                eligible.push_back(&category);
        }
    }
    if (eligible.empty())
        return nullptr;

    int totalWeight = 0;
    for (const auto* category : eligible)
        totalWeight += std::max(0, category->weight);
    if (totalWeight <= 0)
        return eligible.front();

    double t = RandomUnit(rng) * static_cast<double>(totalWeight);
    for (const auto* category : eligible) {
        t -= static_cast<double>(std::max(0, category->weight));
        if (t <= 0.0)
            return category;
    }
    return eligible.back();
}

std::string PickCategoryAction(const std::vector<AnimationCategory>& categories,
                               const std::vector<std::string>& idlePool, Facing facing,
                               const std::string& current, std::mt19937& rng, std::string* categoryId) {
    const AnimationCategory* category = PickWeightedCategory(categories, facing, rng);
    if (category == nullptr) {
        if (categoryId != nullptr)
            *categoryId = "FALLBACK";
        return PickOne(idlePool, current, rng);
    }
    if (categoryId != nullptr)
        *categoryId = category->id;
    return PickOne(category->actions, current, rng);
}

std::string NextWorkStatusAnim(const std::vector<EventSlot>& workStatus, const std::string& current,
                               std::mt19937& rng) {
    for (const auto& slot : workStatus) {
        if (!ContainsName(slot.candidates, current))
            continue;
        if (slot.candidates.size() <= 1)
            return {};
        return PickSlot(slot, current, rng);
    }
    return {};
}

bool PoolIncludes(const std::vector<EventSlot>& pool, const std::string& name) {
    if (name.empty())
        return false;
    for (const auto& slot : pool) {
        if (ContainsName(slot.candidates, name))
            return true;
    }
    return false;
}

bool IsEventAnim(const AnimationEvents& events, const std::string& name) {
    if (name.empty())
        return false;
    return PoolIncludes(events.balance, name) || PoolIncludes(events.whisper, name) ||
           PoolIncludes(events.sleep, name) || PoolIncludes(events.wake, name) ||
           PoolIncludes(events.workStatus, name);
}

// ===================== 播放状态机 =====================

Playlist::Playlist(AnimationLibrary library, uint32_t seed) : lib_(std::move(library)), rng_(seed) {}

std::string Playlist::SetCurrentValue(const std::string& name) {
    current_ = name;
    return current_;
}

std::string Playlist::RollNext() {
    const RollKind kind = RollKindFor(RandomUnit(rng_), lib_.weights, lib_.fixedEnabled);
    switch (kind) {
        case RollKind::Idle:
            if (!lib_.idle.empty())
                return SetCurrentValue(PickOne(lib_.idle, current_, rng_));
            break;
        case RollKind::Turn:
            if (!lib_.turn.empty())
                return SetCurrentValue(PickOne(lib_.turn, current_, rng_));
            break;
        case RollKind::Move:
            if (!lib_.moves.empty()) {
                const std::size_t n = lib_.moves.size();
                std::size_t idx = RandomIndex(rng_, n);
                if (n > 1 && lib_.moves[idx].name == current_) {
                    idx = (idx + 1) % n;
                }
                return SetCurrentValue(lib_.moves[idx].name);
            }
            break;
        case RollKind::Action:
            break;
    }
    // action（也承接 idle/turn/move 池为空的退化配置）：分类抽动作，无分类则回落 idle 池。
    std::string categoryId;
    const std::string name =
        PickCategoryAction(lib_.categories, lib_.idle, facing_, current_, rng_, &categoryId);
    if (name.empty())
        return {};
    return SetCurrentValue(name);
}

std::string Playlist::OnEnded(const std::string& endedName) {
    // 1) 被吵醒播完：接回睡眠期间收到的最新工作动画。
    if (waking_ && PoolIncludes(lib_.events.wake, endedName)) {
        waking_ = false;
        if (hasPendingWork_) {
            hasPendingWork_ = false;
            const WorkState pending = pendingWorkState_;
            pendingWorkName_.clear();
            const std::string next = PlayWorkStatus(pending);
            if (!next.empty())
                return next;
        }
    }

    // 2) 事件动画播完：终态不轮换；非终态档位在档内轮换；否则恢复工作状态或回 idle。
    if (IsEventAnim(lib_.events, endedName)) {
        const bool nonTerminal = workState_ != WorkState::None && !IsTerminalWorkState(workState_);
        if (nonTerminal) {
            const std::string rotated = NextWorkStatusAnim(lib_.events.workStatus, endedName, rng_);
            if (!rotated.empty())
                return SetCurrentValue(rotated);
        }
        const std::string resumed = ResumeWorkStatus();
        if (!resumed.empty())
            return resumed;
        if (!lib_.idle.empty())
            return SetCurrentValue(PickOne(lib_.idle, endedName, rng_));
        return {};
    }

    // 3) 转向动画播完 → 翻转朝向（镜像过滤随之后生效）。
    if (ContainsName(lib_.turn, endedName)) {
        facing_ = facing_ == Facing::Left ? Facing::Right : Facing::Left;
    }

    // 4) 拖拽 / 点击回应播完：睡眠中回睡眠，否则恢复工作状态或回 idle。
    if (ContainsName(lib_.drag, endedName) || ContainsName(lib_.clicks, endedName)) {
        if (sleeping_) {
            const std::string sleepAnim = PlaySleep();
            if (!sleepAnim.empty())
                return sleepAnim;
        }
        const std::string resumed = ResumeWorkStatus();
        if (!resumed.empty())
            return resumed;
        if (!lib_.idle.empty())
            return SetCurrentValue(PickOne(lib_.idle, endedName, rng_));
        return {};
    }

    // 5) 其余（随机链动作）→ 继续掷骰。
    return RollNext();
}

std::string Playlist::PlayBalance(int percent) {
    const int tier = BalanceTier(percent);
    return PickFromTier(lib_.events.balance, tier);
}

std::string Playlist::PlayWorkStatus(WorkState state) {
    workState_ = state;
    if (state == WorkState::None)
        return {};
    return PlayWorkStatusTier(WorkStatusTier(state));
}

std::string Playlist::PlayWorkStatusTier(int tier) {
    return PickFromTier(lib_.events.workStatus, tier);
}

std::string Playlist::PlayWhisper() {
    const std::string name = PickSlotFromPool(lib_.events.whisper, current_, rng_);
    if (name.empty())
        return {};
    return SetCurrentValue(name);
}

std::string Playlist::PlaySleep() {
    // 旧版只用第 0 槽（sprite.js 的 events?.sleep?.[0]）。
    if (lib_.events.sleep.empty())
        return {};
    const std::string name = PickSlot(lib_.events.sleep.front(), current_, rng_);
    if (name.empty())
        return {};
    return SetCurrentValue(name);
}

std::string Playlist::PlayWake() {
    if (lib_.events.wake.empty())
        return {};
    const std::string name = PickSlot(lib_.events.wake.front(), current_, rng_);
    if (name.empty())
        return {};
    waking_ = true;
    return SetCurrentValue(name);
}

std::string Playlist::ResumeWorkStatus() {
    if (workState_ == WorkState::None || IsTerminalWorkState(workState_))
        return {};
    if (lib_.events.workStatus.empty())
        return {};
    const int tier = WorkStatusTier(workState_);
    if (tier < 0)
        return {};
    // 旧版兼容：短配置（旧 6 档）用 working 槽位（index 1）承接新档位，再退到第 0 槽。
    std::size_t index = static_cast<std::size_t>(tier);
    if (index >= lib_.events.workStatus.size()) {
        index = lib_.events.workStatus.size() > 1 ? 1 : 0;
    }
    const std::string name = PickSlot(lib_.events.workStatus[index], current_, rng_);
    if (name.empty())
        return {};
    return SetCurrentValue(name);
}

void Playlist::SetPendingWork(WorkState state, const std::string& name) {
    hasPendingWork_ = true;
    pendingWorkState_ = state;
    pendingWorkName_ = name;
}

std::string Playlist::PickFromTier(const std::vector<EventSlot>& pool, int tier) {
    if (pool.empty() || tier < 0)
        return {};
    std::size_t index = static_cast<std::size_t>(tier);
    if (index >= pool.size()) {
        index = pool.size() > 1 ? 1 : 0;
    }
    const std::string name = PickSlot(pool[index], current_, rng_);
    if (name.empty())
        return {};
    return SetCurrentValue(name);
}

bool Playlist::ValidateWeights(std::string* error) const {
    int total = lib_.weights.idle + lib_.weights.turn + lib_.weights.move;
    for (const auto& category : lib_.categories)
        total += category.weight;
    if (total != 100) {
        if (error != nullptr) {
            *error = "animationWeights + categories 合计应为 100，实际 " + std::to_string(total);
        }
        return false;
    }
    if (lib_.weights.idle < 0 || lib_.weights.turn < 0 || lib_.weights.move < 0) {
        if (error != nullptr)
            *error = "animationWeights 不能为负";
        return false;
    }
    return true;
}

}  // namespace dsh::pet::anim
