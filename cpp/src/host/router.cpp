#include "router.hpp"

#include <algorithm>
#include <cstdio>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "jsonc.hpp"
#include "paths.hpp"
#include "utf8.hpp"

namespace dsh::host {
namespace {

Json ErrorJson(const std::string& message) {
    Json out = Json::object();
    out["error"] = message;
    return out;
}

Json OkJson() {
    Json out = Json::object();
    out["ok"] = true;
    return out;
}

Json FailureJson(const std::string& reason, const std::string& message) {
    Json out = Json::object();
    out["ok"] = false;
    out["reason"] = reason;
    if (!message.empty())
        out["message"] = message;
    return out;
}

int HexValue(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

// 百分号解码（decodeURIComponent 语义：非法转义 → false；plusAsSpace 用于查询串）
bool DecodeComponent(const std::string& text, bool plusAsSpace, std::string* out) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '%') {
            if (i + 2 >= text.size())
                return false;
            const int high = HexValue(text[i + 1]);
            const int low = HexValue(text[i + 2]);
            if (high < 0 || low < 0)
                return false;
            result.push_back(static_cast<char>((high << 4) | low));
            i += 2;
            continue;
        }
        if (plusAsSpace && c == '+') {
            result.push_back(' ');
            continue;
        }
        result.push_back(c);
    }
    *out = std::move(result);
    return true;
}

std::map<std::string, std::string> ParseQuery(const std::string& query) {
    std::map<std::string, std::string> out;
    std::size_t start = 0;
    while (start <= query.size()) {
        const std::size_t amp = query.find('&', start);
        const std::string pair =
            amp == std::string::npos ? query.substr(start) : query.substr(start, amp - start);
        if (!pair.empty()) {
            const std::size_t eq = pair.find('=');
            std::string key;
            std::string value;
            if (eq == std::string::npos) {
                DecodeComponent(pair, true, &key);
            } else {
                DecodeComponent(pair.substr(0, eq), true, &key);
                DecodeComponent(pair.substr(eq + 1), true, &value);
            }
            if (!key.empty() && out.find(key) == out.end())
                out[key] = value;
        }
        if (amp == std::string::npos)
            break;
        start = amp + 1;
    }
    return out;
}

std::string QueryValue(const std::map<std::string, std::string>& query, const char* key) {
    const auto it = query.find(key);
    return it == query.end() ? std::string() : it->second;
}

std::vector<std::string> SplitPath(const std::string& path) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t slash = path.find('/', start);
        const std::string part =
            slash == std::string::npos ? path.substr(start) : path.substr(start, slash - start);
        parts.push_back(part);
        if (slash == std::string::npos)
            break;
        start = slash + 1;
    }
    return parts;
}

std::string JoinPath(const std::vector<std::string>& parts, std::size_t from) {
    std::string out;
    for (std::size_t i = from; i < parts.size(); ++i) {
        if (!out.empty())
            out += '/';
        out += parts[i];
    }
    return out;
}

// 扩展名（含点，小写）；没有点 → 空串
std::string ExtensionOf(const std::string& file) {
    const std::size_t dot = file.find_last_of('.');
    if (dot == std::string::npos)
        return std::string();
    std::string ext = file.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

// 该条目的 animations 配置 → 可点播的动画名（去重，保持首次出现顺序）
std::vector<std::string> AnimationNames(const Json& animations) {
    std::vector<std::string> out;
    const auto push = [&out](const std::vector<std::string>& names) {
        for (const std::string& name : names) {
            if (std::find(out.begin(), out.end(), name) == out.end())
                out.push_back(name);
        }
    };
    const auto strings = [](const Json* value) {
        std::vector<std::string> names;
        if (value == nullptr || !value->is_array())
            return names;
        for (const Json& item : *value) {
            if (item.is_string() && !item.get<std::string>().empty())
                names.push_back(item.get<std::string>());
        }
        return names;
    };
    if (!animations.is_object())
        return out;
    const auto member = [&animations](const char* key) -> const Json* {
        const auto it = animations.find(key);
        return it == animations.end() ? nullptr : &(*it);
    };
    push(strings(member("idle")));
    push(strings(member("turn")));
    push(strings(member("drag")));
    push(strings(member("clicks")));

    const Json* moves = member("moves");
    std::vector<std::string> moveNames;
    if (moves != nullptr && moves->is_object()) {
        const auto actions = moves->find("actions");
        if (actions != moves->end() && actions->is_array()) {
            for (const Json& action : *actions) {
                if (!action.is_object())
                    continue;
                const auto name = action.find("name");
                if (name != action.end() && name->is_string() && !name->get<std::string>().empty()) {
                    moveNames.push_back(name->get<std::string>());
                }
            }
        }
    }
    push(moveNames);

    const Json* categories = member("categories");
    if (categories != nullptr && categories->is_array()) {
        for (const Json& category : *categories) {
            if (!category.is_object())
                continue;
            const auto actions = category.find("actions");
            push(strings(actions == category.end() ? nullptr : &(*actions)));
        }
    }

    const Json* events = member("events");
    if (events != nullptr && events->is_object()) {
        for (auto it = events->begin(); it != events->end(); ++it) {
            if (!it.value().is_array())
                continue;
            std::vector<std::string> names;
            for (const Json& slot : it.value()) {
                if (slot.is_string()) {
                    names.push_back(slot.get<std::string>());
                } else if (slot.is_array()) {
                    for (const Json& name : slot) {
                        if (name.is_string() && !name.get<std::string>().empty())
                            names.push_back(name.get<std::string>());
                    }
                }
            }
            push(names);
        }
    }
    return out;
}

}  // namespace

RouteResult RouteResult::JsonResult(int status, Json obj, std::map<std::string, std::string> headers) {
    RouteResult result;
    result.kind = Kind::kJson;
    result.status = status;
    result.obj = std::move(obj);
    result.headers = std::move(headers);
    return result;
}

RouteResult RouteResult::TextResult(int status, std::string body) {
    RouteResult result;
    result.kind = Kind::kText;
    result.status = status;
    result.text = std::move(body);
    return result;
}

RouteResult RouteResult::FileResult(std::filesystem::path file, std::string contentType) {
    RouteResult result;
    result.kind = Kind::kFile;
    result.status = 200;
    result.file = std::move(file);
    result.contentType = std::move(contentType);
    return result;
}

PetRouter::PetRouter(PetRouterDeps deps) : deps_(std::move(deps)) {}

void PetRouter::EmitTurnStart() {
    if (deps_.publisher == nullptr)
        return;
    WorkStatusStore& store = deps_.publisher->store();
    const std::string session(kLocalChatSession);
    // 新建条目才用 id 前 8 码兜底显示名；已存在则保留真标题，绝不拿占位名把它刷掉。
    const std::optional<std::string> name =
        store.Has(session) ? std::nullopt : std::optional<std::string>(FallbackSessionName(session));
    // 新一轮开始先清掉上一轮的任务详情文案（旧版 turn/start 的同一处理）
    store.SetTask(session, std::nullopt);
    store.SetState(session, WorkState::kThinking, 0, name, std::nullopt);
    deps_.publisher->Publish();
}

void PetRouter::EmitTurnEnd(bool ok, const std::string& message) {
    if (deps_.publisher == nullptr)
        return;
    WorkStatusStore& store = deps_.publisher->store();
    const std::string session(kLocalChatSession);
    const std::optional<std::string> name =
        store.Has(session) ? std::nullopt : std::optional<std::string>(FallbackSessionName(session));
    store.SetTerminal(session, ok ? WorkState::kSuccess : WorkState::kError, 0, name, std::nullopt);
    deps_.publisher->Publish();
    if (deps_.state == nullptr)
        return;
    // 通知帧：与旧版 reduceNotifyFrame(turn/end) 逐字一致（单槽，后到覆盖先到）
    Json reason = Json::object();
    reason["kind"] = ok ? "completed" : "error";
    if (!ok) {
        Json error = Json::object();
        error["message"] = message.empty() ? std::string("生成失败") : message;
        reason["error"] = std::move(error);
    }
    Json data = Json::object();
    data["reason"] = std::move(reason);
    Json event = Json::object();
    event["type"] = "turn/end";
    event["data"] = std::move(data);
    Json frame = Json::object();
    frame["type"] = "session/event";
    frame["event"] = std::move(event);
    deps_.state->WriteSection(Section::kNotify, std::move(frame));
}

RouteResult PetRouter::Handle(const std::string& rawUrl, const std::string& method, const std::string& body) {
    std::string rawPath = rawUrl;
    std::string queryText;
    const std::size_t question = rawPath.find('?');
    if (question != std::string::npos) {
        queryText = rawPath.substr(question + 1);
        rawPath = rawPath.substr(0, question);
    }

    if (deps_.config == nullptr || deps_.state == nullptr) {
        return RouteResult::JsonResult(500, ErrorJson("host not ready"));
    }

    const std::string prefix = deps_.routePrefix;
    if (rawPath.size() < prefix.size() || rawPath.compare(0, prefix.size(), prefix) != 0) {
        return RouteResult::TextResult(404, "dsh-petNG: 没有匹配的路由（已注册：" + prefix + "）");
    }

    std::string restRaw;
    if (rawPath.size() > prefix.size() + 1)
        restRaw = rawPath.substr(prefix.size() + 1);
    std::string rest;
    if (!DecodeComponent(restRaw, false, &rest)) {
        return RouteResult::JsonResult(500, ErrorJson("URI malformed"));
    }
    const std::map<std::string, std::string> query = ParseQuery(queryText);

    if (rest == "config")
        return HandleConfig(rest, method, body, query);
    if (rest == "pet-display")
        return HandlePetDisplay(method, body);
    if (rest == "reload") {
        if (method != "POST")
            return RouteResult::JsonResult(405, ErrorJson("method not allowed"));
        if (deps_.syncDesktop)
            deps_.syncDesktop();
        Json out = Json::object();
        out["reloading"] = true;
        return RouteResult::JsonResult(200, std::move(out));
    }
    if (rest == "config/meta") {
        Json out = Json::object();
        out["user"] = PathToUtf8(deps_.userConfigPath);
        out["default"] = PathToUtf8(deps_.packageRoot / L"assets" / L"config.jsonc");
        out["animations"] = PathToUtf8(deps_.assets.thumbUserRoot);
        out["memes"] = PathToUtf8(deps_.assets.memesUserRoot);
        return RouteResult::JsonResult(200, std::move(out));
    }
    if (rest == "models") {
        if (method != "GET")
            return RouteResult::JsonResult(405, ErrorJson("method not allowed"));
        if (deps_.settings == nullptr) {
            Json out = Json::object();
            out["providers"] = Json::array();
            return RouteResult::JsonResult(200, std::move(out));
        }
        try {
            return RouteResult::JsonResult(200, deps_.settings->ProvidersJson());
        } catch (const std::exception& error) {
            return RouteResult::JsonResult(500, ErrorJson(error.what()));
        }
    }
    if (rest == "state") {
        if (method != "GET")
            return RouteResult::JsonResult(405, ErrorJson("method not allowed"));
        Json out = deps_.state->Read();
        out["configVersion"] = deps_.config->ConfigVersion();
        return RouteResult::JsonResult(200, std::move(out), {{"cache-control", "no-cache, no-store"}});
    }
    if (rest == "balance") {
        if (method != "POST")
            return RouteResult::JsonResult(405, ErrorJson("method not allowed"));
        if (deps_.refreshBalance)
            deps_.refreshBalance(true);
        return RouteResult::JsonResult(200, OkJson());
    }
    if (rest == "work-status")
        return HandleWorkStatus(method, body);
    if (rest == "whisper") {
        if (method != "POST")
            return RouteResult::JsonResult(405, ErrorJson("method not allowed"));
        const std::string petId = QueryValue(query, "pet");
        try {
            const bool ok = deps_.services != nullptr && deps_.services->PublishWhisper(petId);
            return RouteResult::JsonResult(200, ok ? OkJson() : FailureJson("generate-error", std::string()));
        } catch (const std::exception& error) {
            return RouteResult::JsonResult(200, FailureJson("generate-error", error.what()));
        }
    }

    if (rest == "broadcast") {
        if (method != "POST")
            return RouteResult::JsonResult(405, ErrorJson("method not allowed"));
        const std::optional<Json> parsed = ParseJson(body);
        if (!parsed.has_value())
            return RouteResult::JsonResult(400, ErrorJson("invalid JSON body"));
        const Json& object = *parsed;
        const auto textIt = object.find("text");
        const std::string text = textIt != object.end() && textIt->is_string()
                                     ? TrimAscii(textIt->get<std::string>())
                                     : std::string();
        if (text.empty())
            return RouteResult::JsonResult(200, FailureJson("bad-request", "text 为空"));
        try {
            const Json merged = deps_.config->MergeAll();
            const std::string active = deps_.resolveActivePetId ? deps_.resolveActivePetId() : std::string();
            const std::string requested = QueryValue(query, "pet");
            std::string petId = !requested.empty() ? requested : (!active.empty() ? active : "main");
            const std::vector<Json> pets = ConfigStore::FlattenPetList(merged);
            bool exists = false;
            for (const Json& pet : pets) {
                const auto id = pet.find("id");
                if (id != pet.end() && id->is_string() && id->get<std::string>() == petId) {
                    exists = true;
                    break;
                }
            }
            if (!exists)
                return RouteResult::JsonResult(200, FailureJson("unknown-pet", "没有这只桌宠：" + petId));

            std::string image;
            const auto imageIt = object.find("image");
            const std::string rawImage = imageIt != object.end() && imageIt->is_string()
                                             ? TrimAscii(imageIt->get<std::string>())
                                             : std::string();
            if (!rawImage.empty()) {
                const std::optional<FoundPet> found = ConfigStore::FindPetInstance(merged, petId);
                const std::string entry = found.has_value() ? found->entry : std::string("main");
                const Json conf = found.has_value() ? found->conf : Json::object();
                std::vector<std::string> names;
                const auto memes = conf.find("memes");
                if (memes != conf.end() && memes->is_object()) {
                    for (auto it = memes->begin(); it != memes->end(); ++it) {
                        if (!it.value().is_string())
                            continue;
                        if (TrimAscii(it.value().get<std::string>()).empty())
                            continue;
                        bool present = false;
                        for (const std::filesystem::path& dir : deps_.assets.MemeDirsFor(entry)) {
                            std::error_code ec;
                            if (std::filesystem::exists(dir / PathFromUtf8(it.key() + ".png"), ec)) {
                                present = true;
                                break;
                            }
                        }
                        if (present)
                            names.push_back(it.key());
                    }
                }
                bool matched = false;
                for (const std::string& name : names) {
                    if (name == rawImage) {
                        matched = true;
                        image = name;
                        break;
                    }
                }
                if (!matched)
                    return RouteResult::JsonResult(
                        200, FailureJson("unknown-image", "配图不在表情包池内：" + rawImage));
            }

            Json say = Json::object();
            say["text"] = text;
            if (!image.empty())
                say["image"] = image;
            deps_.state->WritePet(petId, PetLeaf::kSay, std::move(say));
            return RouteResult::JsonResult(200, OkJson());
        } catch (const std::exception& error) {
            return RouteResult::JsonResult(200, FailureJson("generate-error", error.what()));
        }
    }

    if (rest == "anim") {
        if (method != "POST")
            return RouteResult::JsonResult(405, ErrorJson("method not allowed"));
        const std::optional<Json> parsed = ParseJson(body);
        if (!parsed.has_value())
            return RouteResult::JsonResult(400, ErrorJson("invalid JSON body"));
        const auto nameIt = parsed->find("name");
        const std::string name = nameIt != parsed->end() && nameIt->is_string()
                                     ? TrimAscii(nameIt->get<std::string>())
                                     : std::string();
        if (name.empty())
            return RouteResult::JsonResult(200, FailureJson("bad-request", "name 为空"));
        try {
            const Json merged = deps_.config->MergeAll();
            const std::string active = deps_.resolveActivePetId ? deps_.resolveActivePetId() : std::string();
            const std::string requested = QueryValue(query, "pet");
            const std::string petId = !requested.empty() ? requested : (!active.empty() ? active : "main");
            const std::vector<Json> pets = ConfigStore::FlattenPetList(merged);
            bool exists = false;
            for (const Json& pet : pets) {
                const auto id = pet.find("id");
                if (id != pet.end() && id->is_string() && id->get<std::string>() == petId) {
                    exists = true;
                    break;
                }
            }
            if (!exists)
                return RouteResult::JsonResult(200, FailureJson("unknown-pet", "没有这只桌宠：" + petId));
            const std::optional<FoundPet> found = ConfigStore::FindPetInstance(merged, petId);
            const Json conf = found.has_value() ? found->conf : Json::object();
            const auto animations = conf.find("animations");
            const std::vector<std::string> allowed =
                AnimationNames(animations != conf.end() ? *animations : Json::object());
            if (std::find(allowed.begin(), allowed.end(), name) == allowed.end()) {
                return RouteResult::JsonResult(200,
                                               FailureJson("unknown-animation", "没有这个动画：" + name));
            }
            Json anim = Json::object();
            anim["name"] = name;
            deps_.state->WritePet(petId, PetLeaf::kAnim, std::move(anim));
            return RouteResult::JsonResult(200, OkJson());
        } catch (const std::exception& error) {
            return RouteResult::JsonResult(200, FailureJson("generate-error", error.what()));
        }
    }

    if (rest == "chat")
        return HandleChat(method, body, query);

    // 其余全部按素材路由处理（font / pic / thumb；未知 scope 由它给 400）
    return HandleAssets(rest);
}

RouteResult PetRouter::HandleConfig(const std::string& rest, const std::string& method,
                                    const std::string& body,
                                    const std::map<std::string, std::string>& query) {
    (void)rest;
    if (method == "GET") {
        try {
            return RouteResult::JsonResult(200, deps_.config->MergeAll(),
                                           {{"cache-control", "no-cache, no-store"}});
        } catch (const std::exception& error) {
            return RouteResult::JsonResult(500, ErrorJson(error.what()));
        }
    }
    if (method == "PUT") {
        const std::optional<Json> parsed = ParseJson(body);
        if (!parsed.has_value())
            return RouteResult::JsonResult(400, ErrorJson("invalid JSON body"));
        try {
            const std::optional<Json> existing = deps_.config->ReadUserConfig();
            const std::optional<Json> clean = ConfigStore::SaveUserLayer(*parsed, existing, deps_.log);
            if (!clean.has_value()) {
                return RouteResult::JsonResult(
                    400, ErrorJson("invalid pet config: expected { "
                                   "pets:[{name?,id,size,balanceEnabled,display,position:{corner,"
                                   "marginX,marginY}}] }（display 为 web/desktop/both/none 之一；可选顶层 "
                                   "whisperImageEnabled / "
                                   "chatImageEnabled 布尔；可选宠物布尔 whisperEnabled / workStatusEnabled / "
                                   "fixedEnabled）"));
            }
            if (QueryValue(query, "force") != "1" && deps_.config->UserConfigUnparsable()) {
                Json out = Json::object();
                out["error"] = "user config is unparsable";
                out["needConfirm"] = true;
                out["userFile"] = PathToUtf8(deps_.userConfigPath);
                return RouteResult::JsonResult(409, std::move(out));
            }
            if (!WriteTextFile(deps_.userConfigPath, DumpPretty(*clean))) {
                return RouteResult::JsonResult(500, ErrorJson("failed to write user config"));
            }
            if (deps_.syncDesktop)
                deps_.syncDesktop();
            return RouteResult::JsonResult(200, deps_.config->MergeAll());
        } catch (const std::exception&) {
            return RouteResult::JsonResult(400, ErrorJson("invalid JSON body"));
        }
    }
    if (method == "POST") {
        if (!deps_.config->SyncFromDefault()) {
            return RouteResult::JsonResult(500, ErrorJson("dsh-petNG: 内置默认配置缺失或用户目录不可写"));
        }
        if (deps_.syncDesktop)
            deps_.syncDesktop();
        try {
            return RouteResult::JsonResult(200, deps_.config->MergeAll());
        } catch (const std::exception& error) {
            return RouteResult::JsonResult(500, ErrorJson(error.what()));
        }
    }
    return RouteResult::JsonResult(405, ErrorJson("method not allowed"));
}

RouteResult PetRouter::HandlePetDisplay(const std::string& method, const std::string& body) {
    if (method != "POST")
        return RouteResult::JsonResult(405, ErrorJson("method not allowed"));
    const std::optional<Json> parsed = ParseJson(body);
    if (!parsed.has_value())
        return RouteResult::JsonResult(400, ErrorJson("invalid JSON body"));
    const auto idIt = parsed->find("id");
    const std::string petId =
        idIt != parsed->end() && idIt->is_string() ? TrimAscii(idIt->get<std::string>()) : std::string();
    const auto displayIt = parsed->find("display");
    const std::string nextDisplay =
        displayIt != parsed->end() && displayIt->is_string()
            ? displayIt->get<std::string>()
            : (displayIt != parsed->end() && !displayIt->is_null() ? displayIt->dump() : std::string());
    if (petId.empty())
        return RouteResult::JsonResult(400, ErrorJson("missing pet id"));
    const std::set<std::string> displays = {"web", "desktop", "both", "none"};
    if (displays.count(nextDisplay) == 0)
        return RouteResult::JsonResult(400, ErrorJson("invalid display: " + nextDisplay));

    Json merged;
    try {
        merged = deps_.config->MergeAll();
    } catch (const std::exception& error) {
        return RouteResult::JsonResult(500, ErrorJson(error.what()));
    }
    const std::optional<FoundPet> hit = ConfigStore::FindPetInstance(merged, petId);
    if (!hit.has_value())
        return RouteResult::JsonResult(404, ErrorJson("pet not found: " + petId));

    std::filesystem::path layerPath;
    std::filesystem::path layerDir;
    std::optional<Json> existing;
    if (hit->entry == "main") {
        layerPath = deps_.userConfigPath;
        layerDir = deps_.userRoot;
        existing = deps_.config->ReadUserConfig();
    } else {
        const std::optional<PetFileEntry> file = deps_.config->FindPetFile(hit->entry);
        if (!file.has_value()) {
            return RouteResult::JsonResult(404, ErrorJson("pet config file not found: " + hit->entry));
        }
        layerPath = file->path;
        layerDir = deps_.petConfigDir;
        existing = ReadJsoncFile(file->path);
    }

    const auto layerPetsIt = hit->conf.find("pets");
    Json pets = Json::array();
    if (layerPetsIt != hit->conf.end() && layerPetsIt->is_array()) {
        for (const Json& pet : *layerPetsIt) {
            const auto id = pet.find("id");
            const bool target = id != pet.end() && id->is_string() && id->get<std::string>() == petId;
            Json next = pet;
            if (target)
                next["display"] = nextDisplay;
            pets.push_back(std::move(next));
        }
    }
    Json payload = Json::object();
    payload["pets"] = std::move(pets);
    const std::optional<Json> clean = ConfigStore::SaveUserLayer(payload, existing, deps_.log);
    if (!clean.has_value())
        return RouteResult::JsonResult(400, ErrorJson("invalid pet config"));
    if (!WriteTextFile(layerPath, DumpPretty(*clean))) {
        return RouteResult::JsonResult(500, ErrorJson("failed to write pet config"));
    }
    if (deps_.syncDesktop)
        deps_.syncDesktop();
    try {
        return RouteResult::JsonResult(200, deps_.config->MergeAll());
    } catch (const std::exception& error) {
        return RouteResult::JsonResult(500, ErrorJson(error.what()));
    }
}

RouteResult PetRouter::HandleWorkStatus(const std::string& method, const std::string& body) {
    if (method != "POST")
        return RouteResult::JsonResult(405, ErrorJson("method not allowed"));
    const std::optional<Json> parsed = ParseJson(body);
    if (!parsed.has_value()) {
        Json out = Json::object();
        out["ok"] = false;
        out["error"] = "invalid JSON body";
        return RouteResult::JsonResult(400, std::move(out));
    }
    const ExternalWorkStatusParse parseResult = ParseExternalWorkStatus(*parsed);
    if (!parseResult.ok) {
        Json out = Json::object();
        out["ok"] = false;
        out["error"] = parseResult.message;
        return RouteResult::JsonResult(400, std::move(out));
    }
    if (deps_.publisher != nullptr)
        deps_.publisher->ApplyExternal(parseResult.value);
    Json out = Json::object();
    out["ok"] = true;
    const WorkStatusSnapshot snapshot =
        deps_.publisher != nullptr ? deps_.publisher->store().Snapshot() : WorkStatusSnapshot{};
    out["state"] =
        snapshot.state.has_value() ? Json(std::string(WorkStateName(*snapshot.state))) : Json(nullptr);
    return RouteResult::JsonResult(200, std::move(out));
}

RouteResult PetRouter::HandleChat(const std::string& method, const std::string& body,
                                  const std::map<std::string, std::string>& query) {
    const std::string petId = QueryValue(query, "pet");
    if (method == "GET") {
        try {
            const Json merged = deps_.config->MergeAll();
            const std::optional<FoundPet> found = ConfigStore::FindPetInstance(merged, petId);
            const std::string entry = found.has_value() ? found->entry : petId;
            Json book = deps_.memory != nullptr ? deps_.memory->Read() : Json::object();
            std::vector<Json> messages;
            const auto bucket = book.find(entry);
            if (bucket != book.end() && bucket->is_object()) {
                const auto pet = bucket->find(petId);
                if (pet != bucket->end() && pet->is_object()) {
                    const auto list = pet->find("messages");
                    if (list != pet->end() && list->is_array()) {
                        for (const Json& message : *list)
                            messages.push_back(message);
                    }
                }
            }
            const int rounds = MemoryStore::RoundsFor(petId, merged);
            const std::vector<Json> window = ConfigStore::SliceMemoryRounds(messages, rounds);
            Json out = Json::object();
            out["ok"] = true;
            Json jsonMessages = Json::array();
            for (const Json& message : window)
                jsonMessages.push_back(message);
            out["messages"] = std::move(jsonMessages);
            out["rounds"] = rounds;
            return RouteResult::JsonResult(200, std::move(out));
        } catch (const std::exception& error) {
            return RouteResult::JsonResult(200, FailureJson("generate-error", error.what()));
        }
    }
    if (method != "POST")
        return RouteResult::JsonResult(405, ErrorJson("method not allowed"));

    // 旧版把 turn/start → turn/end 包在整个 POST /chat 外面：空文本、服务未就绪、异常也要收尾，
    // 否则工作状态会永远停在 thinking，通知也缺一条失败帧（chat-post 夹具要求这条 turn/end 帧）。
    EmitTurnStart();
    try {
        const std::optional<Json> parsed = ParseJson(body);
        const Json object = parsed.has_value() && parsed->is_object() ? *parsed : Json::object();
        const auto textIt = object.find("text");
        const std::string text = textIt != object.end() && textIt->is_string()
                                     ? TrimAscii(textIt->get<std::string>())
                                     : std::string();
        if (text.empty()) {
            EmitTurnEnd(false, std::string("消息为空"));
            return RouteResult::JsonResult(200, FailureJson("bad-request", "消息为空"));
        }
        if (CodepointCount(text) > 2000) {
            const std::string message = "消息过长（限 2000 字）";
            EmitTurnEnd(false, message);
            return RouteResult::JsonResult(200, FailureJson("bad-request", message));
        }
        if (deps_.services == nullptr) {
            EmitTurnEnd(false, std::string("服务未就绪"));
            return RouteResult::JsonResult(200, FailureJson("generate-error", "服务未就绪"));
        }
        const ChatOutcome outcome = deps_.services->ChatWithPet(petId, text);
        Json out = Json::object();
        if (outcome.ok) {
            out["ok"] = true;
        } else {
            out["ok"] = false;
            out["reason"] = outcome.reason;
            if (!outcome.message.empty())
                out["message"] = outcome.message;
        }
        EmitTurnEnd(outcome.ok, outcome.message);
        return RouteResult::JsonResult(200, std::move(out));
    } catch (const std::exception& error) {
        EmitTurnEnd(false, error.what());
        return RouteResult::JsonResult(200, FailureJson("generate-error", error.what()));
    }
}

RouteResult PetRouter::HandleAssets(const std::string& rest) {
    const std::vector<std::string> parts = SplitPath(rest);
    const std::string scope = parts.empty() ? std::string() : parts[0];

    const std::string expected = "dsh-petNG: expected " + deps_.routePrefix + "/thumb/<petId>/<file>";

    if (scope == "font") {
        std::filesystem::path fontFile;
        const std::string relative = JoinPath(parts, 1);
        if (!ResolveExisting(deps_.packageRoot / L"assets" / L"fonts", relative, &fontFile)) {
            return RouteResult::TextResult(404, "dsh-petNG: font not found");
        }
        return RouteResult::FileResult(fontFile, MimeOf(PathToUtf8(fontFile)));
    }

    if (scope == "pic") {
        if (parts.size() > 1 && parts[1] == "memes") {
            const std::vector<std::string> segments(parts.begin() + 2, parts.end());
            const bool scoped = segments.size() >= 2;
            std::string assetRoot = scoped ? segments[0] : "main";
            if (scoped && (assetRoot.size() > 64 || ConfigStore::IdForbidden(assetRoot))) {
                return RouteResult::TextResult(400, "dsh-petNG: invalid asset root");
            }
            std::vector<std::string> relParts;
            if (scoped) {
                relParts.assign(segments.begin() + 1, segments.end());
            } else {
                relParts = segments;
            }
            const std::string relative = JoinPath(relParts, 0);
            for (const std::filesystem::path& dir : deps_.assets.MemeDirsFor(assetRoot)) {
                std::filesystem::path picFile;
                if (ResolveExisting(dir, relative, &picFile)) {
                    return RouteResult::FileResult(picFile, MimeOf(PathToUtf8(picFile)));
                }
            }
            return RouteResult::TextResult(404, "dsh-petNG: pic not found");
        }
        std::filesystem::path picFile;
        const std::string relative = JoinPath(parts, 1);
        if (!ResolveExisting(deps_.packageRoot / L"assets" / L"pic", relative, &picFile)) {
            return RouteResult::TextResult(404, "dsh-petNG: pic not found");
        }
        return RouteResult::FileResult(picFile, MimeOf(PathToUtf8(picFile)));
    }

    if (scope != "thumb")
        return RouteResult::TextResult(400, expected);

    if (parts.size() < 3)
        return RouteResult::TextResult(400, expected);
    const std::string petId = parts[1];
    if (petId.empty())
        return RouteResult::TextResult(400, expected);
    if (ConfigStore::IdForbidden(petId))
        return RouteResult::TextResult(400, "dsh-petNG: invalid pet id");
    const std::string fileName = JoinPath(parts, 2);
    const std::string ext = ExtensionOf(fileName);
    // 扩展名白名单：旧契约只认 .webm/.mov；本构建额外接受 .webp（运行时已改用动态 WebP），
    // .webm/.mov 的 404/400 行为与旧实现逐字一致（错误文案也保持原文）。
    if (ext != ".webm" && ext != ".mov" && ext != ".webp") {
        return RouteResult::TextResult(400,
                                       "dsh-petNG: unsupported animation format (expected .webm or .mov)");
    }

    std::filesystem::path extraAnimDir;
    const bool hasPack = ResolveAsset(deps_.petConfigDir, petId + "-animation", &extraAnimDir) &&
                         std::filesystem::exists(extraAnimDir);
    std::filesystem::path file;
    if (hasPack) {
        if (!ResolveExisting(extraAnimDir, fileName, &file)) {
            return RouteResult::TextResult(404, "dsh-petNG: asset not found");
        }
    } else {
        std::filesystem::path candidate;
        if (ResolveExisting(deps_.assets.UserRootFor(ext), fileName, &candidate)) {
            file = candidate;
        } else if (ResolveExisting(deps_.assets.AssetRootFor(ext), fileName, &candidate)) {
            file = candidate;
        } else {
            return RouteResult::TextResult(404, "dsh-petNG: asset not found");
        }
    }
    return RouteResult::FileResult(file, MimeOf(PathToUtf8(file)));
}

}  // namespace dsh::host
