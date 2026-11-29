#include "dsh/app/pet_animation.h"

#include <algorithm>
#include <cstdlib>
#include <random>
#include <string_view>

#include "dsh/common/log.h"
#include "dsh/common/paths.h"
#include "dsh/pet/anim/anim_decoder.hpp"
#include "dsh/pet/anim/anim_playlist.hpp"
#include "dsh/pet/overlay/frame_composer.h"

#include "json_types.hpp"

namespace dsh::app {
namespace {

using dsh::host::Json;

std::vector<std::string> StringList(const Json* value) {
    std::vector<std::string> out;
    if (value == nullptr || !value->is_array())
        return out;
    for (const Json& item : *value) {
        if (item.is_string())
            out.push_back(item.get<std::string>());
    }
    return out;
}

dsh::pet::anim::EventSlot ParseSlot(const Json& value) {
    dsh::pet::anim::EventSlot slot;
    if (value.is_string()) {
        const std::string name = value.get<std::string>();
        if (!name.empty())
            slot.candidates.push_back(name);
    } else if (value.is_array()) {
        slot.candidates = StringList(&value);
    }
    return slot;
}

std::vector<dsh::pet::anim::EventSlot> ParsePool(const Json* value) {
    std::vector<dsh::pet::anim::EventSlot> pool;
    if (value == nullptr)
        return pool;
    if (value->is_array()) {
        for (const Json& slot : *value)
            pool.push_back(ParseSlot(slot));
    } else if (value->is_string()) {
        pool.push_back(ParseSlot(*value));
    }
    return pool;
}

const Json* Member(const Json& object, const char* key) {
    if (!object.is_object())
        return nullptr;
    const auto it = object.find(key);
    return it == object.end() ? nullptr : &*it;
}

bool ParseLibrary(const std::string& animationsJson, dsh::pet::anim::AnimationLibrary* library,
                  std::string* error) {
    Json root;
    if (animationsJson.empty()) {
        if (error != nullptr)
            *error = "animation pool is empty";
        return false;
    }
    try {
        root = Json::parse(animationsJson);
    } catch (const std::exception& exception) {
        if (error != nullptr)
            *error = std::string("bad animations json: ") + exception.what();
        return false;
    }
    library->idle = StringList(Member(root, "idle"));
    library->turn = StringList(Member(root, "turn"));
    library->drag = StringList(Member(root, "drag"));
    library->clicks = StringList(Member(root, "clicks"));
    if (const Json* moves = Member(root, "moves"); moves != nullptr) {
        if (const Json* actions = Member(*moves, "actions"); actions != nullptr && actions->is_array()) {
            for (const Json& action : *actions) {
                if (const Json* name = Member(action, "name"); name != nullptr && name->is_string()) {
                    library->moves.push_back({name->get<std::string>()});
                }
            }
        }
    }
    if (const Json* categories = Member(root, "categories");
        categories != nullptr && categories->is_array()) {
        for (const Json& item : *categories) {
            dsh::pet::anim::AnimationCategory category;
            if (const Json* id = Member(item, "id"); id != nullptr && id->is_string()) {
                category.id = id->get<std::string>();
            }
            if (const Json* weight = Member(item, "weight"); weight != nullptr && weight->is_number()) {
                category.weight = weight->get<int>();
            }
            if (const Json* noMirror = Member(item, "noMirror"); noMirror != nullptr) {
                category.noMirror = noMirror->is_boolean() && noMirror->get<bool>();
            }
            category.actions = StringList(Member(item, "actions"));
            library->categories.push_back(std::move(category));
        }
    }
    if (const Json* events = Member(root, "events"); events != nullptr) {
        library->events.balance = ParsePool(Member(*events, "balance"));
        library->events.whisper = ParsePool(Member(*events, "whisper"));
        library->events.sleep = ParsePool(Member(*events, "sleep"));
        library->events.wake = ParsePool(Member(*events, "wake"));
        library->events.workStatus = ParsePool(Member(*events, "workStatus"));
    }
    if (const Json* weights = Member(root, "animationWeights"); weights != nullptr) {
        if (const Json* idle = Member(*weights, "idle"); idle != nullptr && idle->is_number()) {
            library->weights.idle = idle->get<int>();
        }
        if (const Json* turn = Member(*weights, "turn"); turn != nullptr && turn->is_number()) {
            library->weights.turn = turn->get<int>();
        }
        if (const Json* move = Member(*weights, "move"); move != nullptr && move->is_number()) {
            library->weights.move = move->get<int>();
        }
    }
    if (library->idle.empty() && library->categories.empty()) {
        if (error != nullptr)
            *error = "animation pool has no idle clip and no categories";
        return false;
    }
    return true;
}

dsh::pet::overlay::FontConfig ParseFont(const std::string& fontJson) {
    dsh::pet::overlay::FontConfig font;
    if (fontJson.empty())
        return font;
    try {
        const Json root = Json::parse(fontJson);
        if (const Json* family = Member(root, "family"); family != nullptr && family->is_string()) {
            font.family = family->get<std::string>();
        }
        if (const Json* size = Member(root, "size"); size != nullptr && size->is_number()) {
            font.size = size->get<double>();
        }
        if (const Json* follow = Member(root, "followPet"); follow != nullptr && follow->is_boolean()) {
            font.followPet = follow->get<bool>();
        }
    } catch (const std::exception&) {
        // 配置坏了就用默认字体，不阻断宠物显示。
    }
    return font;
}

}  // namespace

struct PetAnimation::Impl {
    Options options;
    dsh::pet::anim::AnimDecoder decoder;
    dsh::pet::anim::Playlist playlist;
    std::unique_ptr<dsh::pet::overlay::FrameComposer> composer;
    std::string currentClip;
    int64_t clipStartedMs = 0;
    std::string bubbleText;
    std::vector<dsh::pet::overlay::MenuItem> menuItems;
    platform::Point menuAnchor{0, 0};
    bool menuOpen = false;
    bool menuWasOpen = false;
    std::string lastComposedBubble;
    int lastComposedFrame = -1;
    std::string workState;
    std::string appliedWorkState;
    bool hasAppliedWorkState = false;

    static dsh::pet::anim::WorkState MapWorkState(const std::string& name) {
        using dsh::pet::anim::WorkState;
        if (name == "thinking")
            return WorkState::Thinking;
        if (name == "working")
            return WorkState::Working;
        if (name == "result")
            return WorkState::Result;
        if (name == "waiting")
            return WorkState::Waiting;
        if (name == "success")
            return WorkState::Success;
        if (name == "error")
            return WorkState::Error;
        if (name == "compacting")
            return WorkState::Compacting;
        if (name == "subagent")
            return WorkState::Subagent;
        return WorkState::None;
    }

    Impl(Options value, dsh::pet::anim::AnimationLibrary library, std::uint32_t seed)
        : options(std::move(value)), playlist(std::move(library), seed) {}

    std::filesystem::path ResolveClip(const std::string& name) const {
        // 动画名是 UTF-8（配置里的中文名）：Windows 上 std::filesystem::path 的窄串构造走 ANSI，
        // 直接拼会变成乱码路径，必须显式转宽字符。
        const std::filesystem::path file_name = dsh::common::PathFromUtf8(name + ".webp");
        if (!options.assets.userAnimWebpDir.empty()) {
            const auto user = options.assets.userAnimWebpDir / file_name;
            std::error_code error;
            if (std::filesystem::is_regular_file(user, error) && !error)
                return user;
        }
        return options.assets.webpDir / file_name;
    }

    bool OpenClip(const std::string& name, std::string* error) {
        if (name.empty())
            return false;
        const auto path = ResolveClip(name);
        decoder.Close();
        if (!decoder.Open(path, error)) {
            DSH_LOG_WARN("animation clip open failed: {} ({})", name, error != nullptr ? *error : "?");
            return false;
        }
        currentClip = name;
        playlist.SetCurrent(name);
        clipStartedMs = dsh::pet::anim::AnimDecoder::SteadyNowMs();
        lastComposedFrame = -1;
        lastComposedBubble.clear();
        return true;
    }
};

PetAnimation::PetAnimation(const Options& options) : impl_(nullptr) {
    (void)options;
}
PetAnimation::~PetAnimation() = default;

std::unique_ptr<PetAnimation> PetAnimation::Create(const Options& options, std::string* error) {
    dsh::pet::anim::AnimationLibrary library;
    if (!ParseLibrary(options.animationsJson, &library, error))
        return nullptr;
    const std::uint32_t seed = options.seed != 0 ? options.seed : std::random_device{}();
    std::unique_ptr<PetAnimation> animation(new PetAnimation(options));
    animation->impl_ = std::make_unique<Impl>(options, std::move(library), seed);
    dsh::pet::overlay::FrameComposerOptions compose_options;
    compose_options.fontFileUtf8 =
        options.assets.fontFile.empty() ? std::string() : dsh::common::PathToUtf8(options.assets.fontFile);
    compose_options.memesDirUtf8 =
        options.assets.memesDir.empty() ? std::string() : dsh::common::PathToUtf8(options.assets.memesDir);
    std::string compose_error;
    animation->impl_->composer = dsh::pet::overlay::FrameComposer::Create(compose_options, &compose_error);
    if (!animation->impl_->composer) {
        if (error != nullptr)
            *error = "frame composer unavailable: " + compose_error;
        return nullptr;
    }
    std::string clip_error;
    const std::string first = animation->impl_->playlist.RollNext();
    if (!animation->impl_->OpenClip(first, &clip_error)) {
        // 随机链第一段打不开时退回 idle 池第一个，避免整只宠物不显示。
        const auto& idle = library.idle;
        if (idle.empty() || !animation->impl_->OpenClip(idle.front(), &clip_error)) {
            if (error != nullptr)
                *error = clip_error;
            return nullptr;
        }
    }
    return animation;
}

void PetAnimation::PlayNamed(std::string name) {
    if (impl_ == nullptr || name.empty())
        return;
    std::string error;
    impl_->OpenClip(name, &error);
}

std::string PetAnimation::SleepClipName() const {
    if (impl_ == nullptr)
        return {};
    const auto& pool = impl_->playlist.Library().events.sleep;
    if (pool.empty() || pool.front().candidates.empty())
        return {};
    return pool.front().candidates.front();
}

std::string PetAnimation::WakeClipName() const {
    if (impl_ == nullptr)
        return {};
    const auto& pool = impl_->playlist.Library().events.wake;
    if (pool.empty() || pool.front().candidates.empty())
        return {};
    return pool.front().candidates.front();
}

bool PetAnimation::PlaySleepClip() {
    if (impl_ == nullptr)
        return false;
    const std::string name = impl_->playlist.PlaySleep();
    if (name.empty())
        return false;
    std::string error;
    return impl_->OpenClip(name, &error);
}

bool PetAnimation::PlayWakeClip() {
    if (impl_ == nullptr)
        return false;
    const std::string name = impl_->playlist.PlayWake();
    if (name.empty())
        return false;
    std::string error;
    return impl_->OpenClip(name, &error);
}

void PetAnimation::PlayPool(std::string_view pool) {
    if (impl_ == nullptr)
        return;
    const auto& lib = impl_->playlist.Library();
    const std::vector<std::string>* clips = nullptr;
    if (pool == "drag")
        clips = &lib.drag;
    else if (pool == "clicks")
        clips = &lib.clicks;
    else if (pool == "turn")
        clips = &lib.turn;
    else if (pool == "idle")
        clips = &lib.idle;
    if (clips == nullptr || clips->empty())
        return;
    static std::mt19937 rng(std::random_device{}());
    const std::string name = dsh::pet::anim::PickOne(*clips, impl_->currentClip, rng);
    if (name.empty())
        return;
    std::string error;
    impl_->OpenClip(name, &error);
}

void PetAnimation::SetMenu(std::vector<dsh::pet::overlay::MenuItem> items, platform::Point anchor) {
    if (impl_ == nullptr)
        return;
    impl_->menuItems = std::move(items);
    impl_->menuAnchor = anchor;
    impl_->menuOpen = !impl_->menuItems.empty();
}

void PetAnimation::ClearMenu() {
    if (impl_ == nullptr)
        return;
    impl_->menuOpen = false;
    impl_->menuItems.clear();
}

int PetAnimation::HitTestMenu(platform::Point canvas_point) const {
    if (impl_ == nullptr || !impl_->menuOpen || !impl_->composer)
        return -1;
    return impl_->composer->HitTestMenu(canvas_point);
}

bool PetAnimation::MenuOpen() const {
    return impl_ != nullptr && impl_->menuOpen;
}

void PetAnimation::SetSayText(std::string text) {
    if (impl_ != nullptr)
        impl_->bubbleText = std::move(text);
}

void PetAnimation::SetWorkState(std::string state) {
    if (impl_ != nullptr)
        impl_->workState = std::move(state);
}

bool PetAnimation::Produce(std::vector<std::uint8_t>* bgra, int* width, int* height) {
    if (impl_ == nullptr || bgra == nullptr || width == nullptr || height == nullptr)
        return false;
    Impl& impl = *impl_;
    if (!impl.hasAppliedWorkState || impl.workState != impl.appliedWorkState) {
        impl.hasAppliedWorkState = true;
        impl.appliedWorkState = impl.workState;
        const auto state = Impl::MapWorkState(impl.workState);
        impl.playlist.SetWorkState(state);
        const std::string name = impl.workState.empty() ? std::string() : impl.playlist.PlayWorkStatus(state);
        if (!name.empty()) {
            std::string error;
            impl.OpenClip(name, &error);
        }
    }
    if (!impl.decoder.IsOpen())
        return false;

    const int64_t now = dsh::pet::anim::AnimDecoder::SteadyNowMs();
    const int64_t elapsed = impl.decoder.ElapsedMs(now);
    const int64_t duration = impl.decoder.Info().durationMs;
    if (duration > 0 && elapsed >= duration) {
        const std::string next = impl.playlist.OnEnded(impl.currentClip);
        std::string error;
        if (!next.empty() && next != impl.currentClip) {
            if (!impl.OpenClip(next, &error)) {
                impl.decoder.Rewind(now);
                impl.clipStartedMs = now;
            }
        } else if (!next.empty()) {
            impl.decoder.Rewind(now);
            impl.clipStartedMs = now;
        } else {
            // 没有后续动画（事件池为空等）：原地循环当前段。
            impl.decoder.Rewind(now);
            impl.clipStartedMs = now;
        }
    }

    dsh::pet::anim::AnimFrame frame;
    if (!impl.decoder.NextFrame(now, &frame) || frame.bgra == nullptr)
        return false;

    // 帧节拍：内容没变就不重新合成/Present。空闲时（24fps 素材）CPU 才能压到 1% 以下；
    // 否则 8ms 一拍会以 125fps 反复合成同一张画面。
    const int frame_index = impl.decoder.CurrentFrameIndex();
    const bool menu_dirty = impl.menuOpen != impl.menuWasOpen;
    if (frame_index == impl.lastComposedFrame && impl.bubbleText == impl.lastComposedBubble && !menu_dirty) {
        return false;
    }

    dsh::pet::overlay::ComposeInput input;
    input.pet.bgra = frame.bgra;
    input.pet.width = frame.width;
    input.pet.height = frame.height;
    input.pet.stride = frame.stride;
    input.pet.premultiplied = false;
    input.canvas = impl.options.canvas;
    input.petRect = impl.options.petRect;
    input.bottomPad = impl.options.bottomPadPx;
    input.bubble.text = impl.bubbleText;
    if (impl.menuOpen) {
        input.menu = impl.menuItems;
        input.menuAnchor = impl.menuAnchor;
    }
    input.font = ParseFont(impl.options.fontJson);
    input.dpiScale = impl.options.dpiScale;

    int canvas_width = 0;
    int canvas_height = 0;
    // 直接写调用方缓冲（PetRuntime 提供跨帧复用的 window.canvas）：合成器据此判断“同一指针 =
    // 复用”，只清/重绘脏区。若先写内部 vector 再 move 出去，下一帧必然重新分配+清零整幅画布。
    if (!impl.composer->Compose(input, bgra, &canvas_width, &canvas_height)) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            DSH_LOG_WARN("compose failed: canvas={}x{} petRect={},{} {}x{} frame={}x{}", input.canvas.w,
                         input.canvas.h, input.petRect.x, input.petRect.y, input.petRect.w, input.petRect.h,
                         frame.width, frame.height);
        }
        return false;
    }
    if (canvas_width <= 0 || canvas_height <= 0)
        return false;
    // 一次性诊断（DSH_PET_DEBUG_COMPOSE=1）：确认合成输入与输出的 alpha 分布，
    // 排查“窗口在但宠物看不见”这类问题（合成器返回成功但画布全透明）。
    static bool diagnosed = false;
    if (!diagnosed && std::getenv("DSH_PET_DEBUG_COMPOSE") != nullptr) {
        diagnosed = true;
        std::size_t opaque = 0;
        std::size_t partial = 0;
        for (std::size_t i = 3; i < bgra->size(); i += 4) {
            const auto alpha = (*bgra)[i];
            if (alpha == 255)
                ++opaque;
            else if (alpha != 0)
                ++partial;
        }
        DSH_LOG_INFO(
            "compose debug: canvas={}x{} petRect={},{} {}x{} bottomPad={} frame={}x{} alpha_opaque={} "
            "alpha_partial={} font={}",
            input.canvas.w, input.canvas.h, input.petRect.x, input.petRect.y, input.petRect.w,
            input.petRect.h, input.bottomPad, frame.width, frame.height, opaque, partial,
            impl.composer->FontFamily());
    }

    impl.lastComposedFrame = frame_index;
    impl.lastComposedBubble = impl.bubbleText;
    impl.menuWasOpen = impl.menuOpen;
    *width = canvas_width;
    *height = canvas_height;
    return true;
}

int PetAnimation::FrameKey() const {
    if (impl_ == nullptr || !impl_->decoder.IsOpen())
        return -1;
    return impl_->decoder.CurrentFrameIndex();
}

bool PetAnimation::Cacheable() const {
    if (impl_ == nullptr)
        return false;
    return !impl_->menuOpen && impl_->bubbleText.empty();
}

std::int64_t PetAnimation::MsUntilNextFrame() const {
    if (impl_ == nullptr || !impl_->decoder.IsOpen())
        return -1;
    return impl_->decoder.MsUntilNextFrame(dsh::pet::anim::AnimDecoder::SteadyNowMs());
}

const std::string& PetAnimation::CurrentClip() const {
    return impl_->currentClip;
}

std::string PetAnimation::DescribeFont() const {
    if (impl_ == nullptr || !impl_->composer)
        return "unavailable";
    return impl_->composer->FontFamily() + (impl_->composer->UsingBundledFont() ? " (bundled)" : " (system)");
}

FrameProducer MakeAnimationProducer(std::shared_ptr<PetAnimation> animation) {
    return [animation](std::vector<std::uint8_t>* bgra, int* width, int* height) {
        if (!animation)
            return false;
        return animation->Produce(bgra, width, height);
    };
}

}  // namespace dsh::app