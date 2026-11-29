#include "pet_services.hpp"

#include <chrono>
#include <ctime>
#include <random>
#include <vector>

#include "jsonc.hpp"
#include "utf8.hpp"

namespace dsh::host {
namespace {

constexpr int kWhisperTimeoutMs = 30000;
constexpr int kChatTimeoutMs = 60000;
constexpr std::size_t kChatTextMax = 2000;

struct MemeEntry {
    std::string name;
    std::string desc;
};

// 池：只认磁盘上真实存在的图片；顺序 = 配置里写的顺序（chatImageLimit 的「前 N 张」靠它）
std::vector<MemeEntry> ReadMemePool(const Json& memes, const std::vector<std::filesystem::path>& dirs) {
    std::vector<MemeEntry> out;
    if (!memes.is_object() || dirs.empty())
        return out;
    for (auto it = memes.begin(); it != memes.end(); ++it) {
        if (!it.value().is_string())
            continue;
        const std::string name = it.key();
        const std::string desc = TrimAscii(it.value().get<std::string>());
        if (name.empty() || desc.empty())
            continue;
        bool exists = false;
        for (const std::filesystem::path& dir : dirs) {
            std::error_code ec;
            if (std::filesystem::exists(dir / PathFromUtf8(name + ".png"), ec)) {
                exists = true;
                break;
            }
        }
        if (!exists)
            continue;
        out.push_back({name, desc});
    }
    return out;
}

std::optional<MemeEntry> PickMeme(const std::vector<MemeEntry>& pool) {
    if (pool.empty())
        return std::nullopt;
    static std::mt19937 engine(std::random_device{}());
    std::uniform_int_distribution<std::size_t> dist(0, pool.size() - 1);
    return pool[dist(engine)];
}

std::optional<MemeEntry> MatchMeme(const std::vector<MemeEntry>& pool, const std::string& name) {
    const std::string key = TrimAscii(name);
    if (key.empty())
        return std::nullopt;
    for (const MemeEntry& entry : pool) {
        if (entry.name == key)
            return entry;
    }
    return std::nullopt;
}

std::vector<MemeEntry> LimitPool(const std::vector<MemeEntry>& pool, double limit) {
    if (!(limit > 0))
        return pool;  // 0 = 不限制
    const std::size_t count = static_cast<std::size_t>(limit);
    if (pool.size() <= count)
        return pool;
    return std::vector<MemeEntry>(pool.begin(), pool.begin() + static_cast<std::ptrdiff_t>(count));
}

std::string MemeCatalog(const std::vector<MemeEntry>& pool) {
    std::string out;
    for (const MemeEntry& entry : pool) {
        if (!out.empty())
            out += "\n";
        out += "- " + entry.name + "：" + entry.desc;
    }
    return out;
}

// 从模型回复里取配图标记 [图:名称]（容忍全角冒号与尾部空白）：命中池内才采纳，标记从正文剥离
std::pair<std::string, std::string> ExtractChatImage(const std::string& text,
                                                     const std::vector<MemeEntry>& pool) {
    const std::string trimmed = TrimAscii(text);
    const std::size_t close = trimmed.rfind(']');
    if (close == std::string::npos || close + 1 != trimmed.size())
        return {trimmed, std::string()};
    const std::size_t open = trimmed.rfind('[', close);
    if (open == std::string::npos)
        return {trimmed, std::string()};
    std::string inner = trimmed.substr(open + 1, close - open - 1);
    if (inner.rfind("图:", 0) == 0)
        inner = inner.substr(3);
    else if (inner.rfind("图：", 0) == 0)
        inner = inner.substr(3);
    else
        return {trimmed, std::string()};
    const std::optional<MemeEntry> hit = MatchMeme(pool, inner);
    const std::string body = TrimAscii(trimmed.substr(0, open));
    if (!hit.has_value() || body.empty())
        return {trimmed, std::string()};
    return {body, hit->name};
}

std::optional<ModelRef> ConfiguredModel(const Json& conf, const char* key) {
    const auto it = conf.find(key);
    if (it == conf.end() || !it->is_object())
        return std::nullopt;
    const auto provider = it->find("provider");
    const auto model = it->find("model");
    if (provider == it->end() || !provider->is_string())
        return std::nullopt;
    if (model == it->end() || !model->is_string())
        return std::nullopt;
    const std::string providerText = TrimAscii(provider->get<std::string>());
    const std::string modelText = TrimAscii(model->get<std::string>());
    if (providerText.empty() || modelText.empty())
        return std::nullopt;
    return ModelRef{providerText, modelText};
}

std::vector<ModelRef> ModelCandidates(AppSettings* settings, const std::optional<ModelRef>& preferred) {
    std::vector<ModelRef> out;
    const auto push = [&out](const ModelRef& ref) {
        if (ref.provider.empty() || ref.model.empty())
            return;
        for (const ModelRef& existing : out) {
            if (existing.provider == ref.provider && existing.model == ref.model)
                return;
        }
        out.push_back(ref);
    };
    if (preferred.has_value())
        push(*preferred);
    push(ModelRef{settings->Provider(), settings->Model()});
    return out;
}

const char* kWhisperUserText = "随便说一句日常碎碎念，一句就好，20 字以内。";

std::string WhisperUserTextWithMeme(const MemeEntry& meme) {
    return std::string("随便说一句日常碎碎念，一句就好，20 字以内。\n") +
           "这次会配一张表情包一起显示，图的内容是：" + meme.name + "（" + meme.desc + "）。\n" +
           "请让这句话和这张图的情绪/场景自然契合，像是配合画面说出来的；不要描述画面本身。";
}

std::string ImageInstruction(const std::vector<MemeEntry>& pool) {
    return std::string("\n\n[配图] 回复结尾可选附一张表情包给用户看，从下列清单里挑最贴合当前语境的：\n") +
           MemeCatalog(pool) +
           "\n挑中就在回复最后另起一行写 [图:名称]（名称原样照抄）；没有合适的就完全不要写这个标记。";
}

Json ConfOf(const Json& merged, const std::optional<FoundPet>& found) {
    if (found.has_value())
        return found->conf;
    const auto it = merged.find("main");
    return it != merged.end() ? *it : Json::object();
}

}  // namespace

std::string PetSystemPrompt(const std::string& petId, const Json& mergedConfig) {
    const std::optional<FoundPet> found = ConfigStore::FindPetInstance(mergedConfig, petId);
    const Json conf = ConfOf(mergedConfig, found);
    std::string prompt;
    const auto promptIt = conf.find("whisperPrompt");
    if (promptIt != conf.end() && promptIt->is_string())
        prompt = promptIt->get<std::string>();
    std::string name = petId;
    if (found.has_value()) {
        const auto nameIt = found->pet.find("name");
        const auto idIt = found->pet.find("id");
        if (nameIt != found->pet.end() && nameIt->is_string() && !nameIt->get<std::string>().empty()) {
            name = nameIt->get<std::string>();
        } else if (idIt != found->pet.end() && idIt->is_string() && !idIt->get<std::string>().empty()) {
            name = idIt->get<std::string>();
        }
    }
    const std::string nameLine = "你的名字是“" + name + "”。";
    return prompt.empty() ? nameLine : prompt + "\n" + nameLine;
}

std::string WithTimeContext(const std::string& text) {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    static const char* kWeekdays[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    char buffer[128] = {0};
    std::snprintf(buffer, sizeof(buffer), "【当下】现在是 %04d-%02d-%02d %02d:%02d（%s）。",
                  local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min,
                  kWeekdays[(local.tm_wday >= 0 && local.tm_wday < 7) ? local.tm_wday : 0]);
    return std::string(buffer) + "\n" + text;
}

PetServices::PetServices(ConfigStore* config, StateStore* state, MemoryStore* memory,
                         const AssetPaths* assets, AppSettings* settings, LogFn log)
    : config_(config),
      state_(state),
      memory_(memory),
      assets_(assets),
      settings_(settings),
      log_(std::move(log)) {}

bool PetServices::PublishWhisper(const std::string& petId) {
    if (config_ == nullptr || state_ == nullptr || settings_ == nullptr)
        return false;
    Json merged;
    try {
        merged = config_->MergeAll();
    } catch (const std::exception& error) {
        if (log_)
            log_(LogLevel::kWarn, std::string("dsh-petNG: 读配置失败，碎碎念跳过：") + error.what());
        return false;
    }
    const std::optional<FoundPet> found = ConfigStore::FindPetInstance(merged, petId);
    const Json conf = ConfOf(merged, found);
    const std::string entry = found.has_value() ? found->entry : std::string("main");
    const std::string system = PetSystemPrompt(petId, merged);

    std::optional<MemeEntry> meme;
    const auto imageSwitch = conf.find("whisperImageEnabled");
    if (imageSwitch != conf.end() && imageSwitch->is_boolean() && imageSwitch->get<bool>()) {
        const auto memesIt = conf.find("memes");
        const Json memes = memesIt != conf.end() ? *memesIt : Json::object();
        meme = PickMeme(ReadMemePool(memes, assets_->MemeDirsFor(entry)));
    }

    const std::vector<ModelRef> candidates =
        ModelCandidates(settings_, ConfiguredModel(conf, "whisperModel"));
    if (candidates.empty()) {
        if (log_)
            log_(LogLevel::kWarn, "dsh-petNG: 碎碎念生成失败 pet=" + petId + " reason=provider-missing");
        return false;
    }
    const std::string userText =
        WithTimeContext(meme.has_value() ? WhisperUserTextWithMeme(*meme) : std::string(kWhisperUserText));
    GenerateResult last;
    last.reason = "generate-error";
    for (const ModelRef& candidate : candidates) {
        GenerateResult result =
            settings_->Generate(candidate, system, {ChatMessage{"user", userText}}, kWhisperTimeoutMs);
        if (result.ok) {
            Json say = Json::object();
            say["text"] = result.text;
            if (meme.has_value())
                say["image"] = meme->name;
            state_->WritePet(petId, PetLeaf::kSay, std::move(say));
            return true;
        }
        last = result;
    }
    if (log_) {
        log_(LogLevel::kWarn, "dsh-petNG: 碎碎念生成失败 pet=" + petId + " reason=" + last.reason +
                                  (last.message.empty() ? "" : " " + last.message));
    }
    return false;
}

ChatOutcome PetServices::ChatWithPet(const std::string& petId, const std::string& text) {
    ChatOutcome outcome;
    if (config_ == nullptr || state_ == nullptr || memory_ == nullptr || settings_ == nullptr) {
        outcome.reason = "generate-error";
        outcome.message = "服务未就绪";
        return outcome;
    }
    const std::string trimmed = TrimAscii(text);
    if (trimmed.empty()) {
        outcome.reason = "bad-request";
        outcome.message = "消息为空";
        return outcome;
    }
    if (CodepointCount(trimmed) > kChatTextMax) {
        outcome.reason = "bad-request";
        outcome.message = "消息过长（限 2000 字）";
        return outcome;
    }

    std::unique_lock<std::mutex> lock = memory_->Lock();
    Json merged;
    try {
        merged = config_->MergeAll();
    } catch (const std::exception& error) {
        outcome.reason = "generate-error";
        outcome.message = error.what();
        return outcome;
    }
    const int rounds = MemoryStore::RoundsFor(petId, merged);
    const std::optional<FoundPet> found = ConfigStore::FindPetInstance(merged, petId);
    const Json conf = ConfOf(merged, found);
    const std::string entry = found.has_value() ? found->entry : std::string("main");
    const std::string system = PetSystemPrompt(petId, merged);

    std::vector<MemeEntry> pool;
    const auto chatSwitch = conf.find("chatImageEnabled");
    if (chatSwitch != conf.end() && chatSwitch->is_boolean() && chatSwitch->get<bool>()) {
        const auto memesIt = conf.find("memes");
        const Json memes = memesIt != conf.end() ? *memesIt : Json::object();
        double limit = 0;
        const auto limitIt = conf.find("chatImageLimit");
        if (limitIt != conf.end() && limitIt->is_number())
            limit = limitIt->get<double>();
        pool = LimitPool(ReadMemePool(memes, assets_->MemeDirsFor(entry)), limit);
    }

    Json book = memory_->Read();
    Json bucket = book.contains(entry) && book.at(entry).is_object() ? book.at(entry) : Json::object();
    Json entryMessages = Json::array();
    const auto bucketItem = bucket.find(petId);
    if (bucketItem != bucket.end() && bucketItem->is_object()) {
        const auto messages = bucketItem->find("messages");
        if (messages != bucketItem->end() && messages->is_array())
            entryMessages = *messages;
    }
    std::vector<Json> history;
    for (const Json& message : entryMessages)
        history.push_back(message);
    const std::vector<Json> window = ConfigStore::SliceMemoryRounds(history, rounds);

    std::string userText = WithTimeContext(trimmed);
    if (!pool.empty())
        userText += ImageInstruction(pool);

    std::vector<ChatMessage> messages;
    for (const Json& message : window) {
        if (!message.is_object())
            continue;
        const auto role = message.find("role");
        const auto content = message.find("content");
        if (role == message.end() || !role->is_string())
            continue;
        if (content == message.end() || !content->is_string())
            continue;
        messages.push_back(ChatMessage{role->get<std::string>(), content->get<std::string>()});
    }
    messages.push_back(ChatMessage{"user", userText});

    const std::vector<ModelRef> candidates = ModelCandidates(settings_, ConfiguredModel(conf, "chatModel"));
    if (candidates.empty()) {
        outcome.reason = "provider-missing";
        outcome.message = "当前对话未配置模型";
        return outcome;
    }
    GenerateResult generated;
    generated.reason = "generate-error";
    for (const ModelRef& candidate : candidates) {
        generated = settings_->Generate(candidate, system, messages, kChatTimeoutMs);
        if (generated.ok)
            break;
    }
    if (!generated.ok) {
        outcome.reason = generated.reason.empty() ? "generate-error" : generated.reason;
        outcome.message = generated.message;
        return outcome;
    }

    std::string replyText = generated.text;
    std::string image;
    if (!pool.empty()) {
        const std::pair<std::string, std::string> extracted = ExtractChatImage(replyText, pool);
        replyText = extracted.first;
        image = extracted.second;
    }
    if (replyText.empty()) {
        outcome.reason = "generate-error";
        outcome.message = "模型未返回文本";
        return outcome;
    }

    const std::int64_t now = NowMillis();
    Json updatedEntry = bucketItem != bucket.end() && bucketItem->is_object() ? *bucketItem : Json::object();
    Json updatedMessages = Json::array();
    for (const Json& message : entryMessages)
        updatedMessages.push_back(message);
    Json userMessage = Json::object();
    userMessage["role"] = "user";
    userMessage["content"] = trimmed;
    userMessage["ts"] = now;
    updatedMessages.push_back(std::move(userMessage));
    Json assistantMessage = Json::object();
    assistantMessage["role"] = "assistant";
    assistantMessage["content"] = replyText;
    assistantMessage["ts"] = now;
    updatedMessages.push_back(std::move(assistantMessage));
    updatedEntry["messages"] = std::move(updatedMessages);
    bucket[petId] = std::move(updatedEntry);
    book[entry] = std::move(bucket);
    memory_->Write(book);

    Json say = Json::object();
    say["text"] = replyText;
    if (!image.empty())
        say["image"] = image;
    say["reply"] = true;
    state_->WritePet(petId, PetLeaf::kSay, std::move(say));

    outcome.ok = true;
    return outcome;
}

}  // namespace dsh::host
