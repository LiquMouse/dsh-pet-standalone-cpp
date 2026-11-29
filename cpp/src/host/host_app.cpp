#include "host_app.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "app_settings.hpp"
#include "assets.hpp"
#include "balance_client.hpp"
#include "config_store.hpp"
#include "http_host.hpp"
#include "jsonc.hpp"
#include "log.hpp"
#include "memory_store.hpp"
#include "paths.hpp"
#include "pet_services.hpp"
#include "router.hpp"
#include "secret_store.hpp"
#include "state_store.hpp"
#include "utf8.hpp"
#include "work_status_publisher.hpp"

namespace dsh::host {
namespace {

struct HostRuntime {
    ConfigPaths configPaths;
    AssetPaths assets;
    std::unique_ptr<ConfigStore> config;
    std::unique_ptr<StateStore> state;
    std::unique_ptr<WorkStatusPublisher> publisher;
    std::unique_ptr<MemoryStore> memory;
    std::unique_ptr<SecretStore> secrets;
    std::unique_ptr<AppSettings> settings;
    std::unique_ptr<PetServices> services;
    std::unique_ptr<PetRouter> router;
    std::unique_ptr<HttpHost> http;
    std::string version;
    LogFn log = DefaultLogFn();
    std::chrono::steady_clock::time_point startedAt = std::chrono::steady_clock::now();

    // 启动时立即刷一次余额的同一个动作；周期任务也复用它（参数 = 是否用户手动触发）。
    std::function<void(bool)> refreshBalance;

    // 周期任务（余额 / 碎碎念）：一条调度线程 + 一条生成工作线程。
    // 碎碎念生成可能要几秒到几十秒，绝不能跑在调度拍上（旧版也是 void publishWhisper 不 await）。
    std::thread scheduler;
    std::mutex schedulerMutex;
    std::condition_variable schedulerCv;
    bool schedulerStopping = false;

    std::thread whisperWorker;
    std::mutex whisperMutex;
    std::condition_variable whisperCv;
    std::deque<std::string> whisperQueue;
    bool whisperStopping = false;
};

std::mutex gMutex;
// shared_ptr：进程内访问器（GetStateJson / ChatWithPet …）可能在 StopHost 收尾的同时被调用，
// 拿一份副本就能把「取指针」和「用指针」分开，既不必在 LLM 调用期间占着 gMutex，也不会悬空。
std::shared_ptr<HostRuntime> gRuntime;

std::filesystem::path ExecutableDir() {
#ifdef _WIN32
    wchar_t buffer[MAX_PATH] = {0};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length == 0)
        return std::filesystem::path();
    return std::filesystem::path(std::wstring(buffer, length)).parent_path();
#else
    return std::filesystem::path();
#endif
}

bool ContainsDefaultConfig(const std::filesystem::path& dir) {
    if (dir.empty())
        return false;
    std::error_code ec;
    return std::filesystem::is_regular_file(dir / L"assets" / L"config.jsonc", ec);
}

// 包根（assets/ 的上一级）：环境变量 → exe 目录 → 工作目录 → exe 上级 → exe 上上级
std::filesystem::path ResolvePackageRoot() {
    if (const char* env = std::getenv("DSH_PET_PACKAGE_ROOT"); env != nullptr && *env != '\0') {
        return PathFromUtf8(env);
    }
    const std::filesystem::path exeDir = ExecutableDir();
    std::vector<std::filesystem::path> candidates;
    if (!exeDir.empty()) {
        candidates.push_back(exeDir);
        candidates.push_back(exeDir / L"..");
        candidates.push_back(exeDir / L".." / L"..");
        candidates.push_back(exeDir / L".." / L".." / L"..");
    }
    std::error_code ec;
    candidates.push_back(std::filesystem::current_path(ec));
    for (const std::filesystem::path& candidate : candidates) {
        if (ContainsDefaultConfig(candidate))
            return candidate.lexically_normal();
    }
    return exeDir;
}

std::filesystem::path ResolveDataRoot(const std::filesystem::path& requested) {
    if (!requested.empty())
        return requested;
    if (const char* env = std::getenv("DSH_HOME"); env != nullptr && *env != '\0')
        return PathFromUtf8(env);
    return ResolveDshHome();
}

// 真实数据目录：<dataRoot>/dsh-pet-ng（若调用方直接给了 .../dsh-pet-ng 则照用）
std::filesystem::path ResolvePetDataDir(const std::filesystem::path& dataRoot) {
    if (PathToUtf8(dataRoot.filename()) == "dsh-pet-ng")
        return dataRoot;
    return PetDataDir(dataRoot);
}

// 注入 app 的日志器；不传时保持默认 stderr 行为。level 直接用 LogLevel 的整数值。
LogFn MakeLogFn(const HostStartOptions& options) {
    if (!options.log)
        return DefaultLogFn();
    const auto callback = options.log;
    return [callback](LogLevel level, const std::string& message) {
        callback(static_cast<int>(level), std::string_view(message));
    };
}

// ---- 周期任务（余额 / 碎碎念）----

constexpr std::int64_t kSchedulerTickMs = 1000;
constexpr std::int64_t kDefaultBalancePeriodSec = 1800;
constexpr std::int64_t kDefaultWhisperPeriodSec = 300;

// eventsRefreshSec.<key>：缺失/非法/<=0 一律回落默认值，最小 1s（旧版 arm(max(1000, sec*1000))）
std::int64_t PeriodSecFrom(const Json& conf, const char* key, std::int64_t fallback) {
    if (!conf.is_object())
        return fallback;
    const auto events = conf.find("eventsRefreshSec");
    if (events == conf.end() || !events->is_object())
        return fallback;
    const auto value = events->find(key);
    if (value == events->end() || !value->is_number())
        return fallback;
    const double sec = value->get<double>();
    if (!(sec > 0))
        return fallback;
    const auto whole = static_cast<std::int64_t>(sec);
    return whole < 1 ? 1 : whole;
}

void EnqueueWhisper(HostRuntime& runtime, const std::string& petId) {
    std::lock_guard<std::mutex> lock(runtime.whisperMutex);
    for (const std::string& queued : runtime.whisperQueue) {
        if (queued == petId)
            return;  // 同一只宠物已在队列里：生成慢时不重复排队
    }
    runtime.whisperQueue.push_back(petId);
    runtime.whisperCv.notify_one();
}

// 生成线程：串行执行排队的宠物，失败只记日志、绝不写 S（碎碎念契约）。
void WhisperWorkerLoop(HostRuntime& runtime) {
    std::unique_lock<std::mutex> lock(runtime.whisperMutex);
    while (!runtime.whisperStopping) {
        if (runtime.whisperQueue.empty()) {
            runtime.whisperCv.wait(
                lock, [&runtime] { return runtime.whisperStopping || !runtime.whisperQueue.empty(); });
            continue;
        }
        const std::string petId = runtime.whisperQueue.front();
        runtime.whisperQueue.pop_front();
        lock.unlock();
        if (runtime.services != nullptr) {
            try {
                runtime.services->PublishWhisper(petId);
            } catch (const std::exception& error) {
                if (runtime.log) {
                    runtime.log(LogLevel::kWarn, std::string("dsh-petNG: 碎碎念调度异常：") + error.what());
                }
            }
        }
        lock.lock();
    }
}

// 调度线程：每拍重新读配置（按 configVersion 缓存成品聚合），与旧版「每次 tick 重读配置」同一语义。
// 余额：有启用余额的宠物才查（启动那一拍已由 StartHost 立即写过一次）。
// 碎碎念：每只开启 whisperEnabled 的宠物按自己条目的事件周期排一次生成。
void SchedulerLoop(HostRuntime& runtime) {
    std::int64_t nextBalanceDue = 0;
    std::map<std::string, std::int64_t> lastWhisperAt;
    std::string cachedVersion;
    Json merged = Json::object();
    bool configErrorLogged = false;
    std::unique_lock<std::mutex> lock(runtime.schedulerMutex);
    while (!runtime.schedulerStopping) {
        lock.unlock();
        const std::int64_t now = NowMillis();
        try {
            const std::string version = runtime.config->ConfigVersion();
            if (version != cachedVersion || !merged.is_object()) {
                merged = runtime.config->MergeAll();
                cachedVersion = version;
            }
            configErrorLogged = false;
        } catch (const std::exception& error) {
            // 内置默认缺失/损坏：保持上一份可用配置继续调度，只记一次日志（别每秒刷屏）。
            if (!configErrorLogged && runtime.log) {
                runtime.log(LogLevel::kWarn,
                            std::string("dsh-petNG: 周期任务读配置失败，本拍跳过：") + error.what());
                configErrorLogged = true;
            }
        }
        const std::vector<Json> pets = ConfigStore::FlattenPetList(merged);

        const auto mainIt = merged.find("main");
        const std::int64_t balanceSec = PeriodSecFrom(mainIt != merged.end() ? *mainIt : Json::object(),
                                                      "balance", kDefaultBalancePeriodSec);
        if (nextBalanceDue == 0)
            nextBalanceDue = now + balanceSec * 1000;
        bool balanceEnabled = false;
        for (const Json& pet : pets) {
            const auto flag = pet.find("balanceEnabled");
            if (flag != pet.end() && flag->is_boolean() && flag->get<bool>()) {
                balanceEnabled = true;
                break;
            }
        }
        if (balanceEnabled && now >= nextBalanceDue) {
            if (runtime.refreshBalance)
                runtime.refreshBalance(false);
            nextBalanceDue = now + balanceSec * 1000;
        }

        for (const Json& pet : pets) {
            const auto idIt = pet.find("id");
            if (idIt == pet.end() || !idIt->is_string())
                continue;
            const std::string petId = idIt->get<std::string>();
            const auto enabled = pet.find("whisperEnabled");
            if (enabled == pet.end() || !enabled->is_boolean() || !enabled->get<bool>())
                continue;
            const std::optional<FoundPet> found = ConfigStore::FindPetInstance(merged, petId);
            const std::int64_t sec = found.has_value()
                                         ? PeriodSecFrom(found->conf, "whisper", kDefaultWhisperPeriodSec)
                                         : kDefaultWhisperPeriodSec;
            const auto last = lastWhisperAt.find(petId);
            const std::int64_t previous = last == lastWhisperAt.end() ? 0 : last->second;
            if (now - previous < sec * 1000)
                continue;
            lastWhisperAt[petId] = now;  // 先记账再入队：生成再慢也不会在同一周期里重复排队
            EnqueueWhisper(runtime, petId);
        }

        lock.lock();
        runtime.schedulerCv.wait_for(lock, std::chrono::milliseconds(kSchedulerTickMs));
    }
}

}  // namespace

std::variant<HostHandle, std::string> StartHost(const HostStartOptions& options) {
    std::lock_guard<std::mutex> lock(gMutex);
    if (gRuntime != nullptr)
        return std::string("host already started");

    const LogFn log = MakeLogFn(options);
    const std::filesystem::path packageRoot = ResolvePackageRoot();
    const std::filesystem::path dataRoot = ResolveDataRoot(options.dataRoot);
    const std::filesystem::path petDataDir = ResolvePetDataDir(dataRoot);

    auto runtime = std::make_shared<HostRuntime>();
    runtime->version = options.version;
    runtime->log = log;
    runtime->startedAt = std::chrono::steady_clock::now();
    runtime->configPaths.defaultFile = packageRoot / L"assets" / L"config.jsonc";
    runtime->configPaths.userFile = petDataDir / L"main-config.jsonc";
    runtime->configPaths.legacyUserFile = petDataDir / L"main-config.json";
    runtime->configPaths.petDir = petDataDir / L"pet";
    runtime->assets = MakeAssetPaths(packageRoot, petDataDir, runtime->configPaths.petDir);

    runtime->config = std::make_unique<ConfigStore>(runtime->configPaths, log);
    // 内置默认缺失 = 安装损坏：立刻失败，而不是留一个半死的服务
    try {
        runtime->config->MergeAll();
    } catch (const std::exception& error) {
        return std::string(error.what());
    }
    runtime->config->MigrateUserConfig();

    runtime->state = std::make_unique<StateStore>();
    StateStore* state = runtime->state.get();
    runtime->publisher = std::make_unique<WorkStatusPublisher>(
        [state](const Json& data) { state->WriteSection(Section::kWorkStatus, data); });
    runtime->memory = std::make_unique<MemoryStore>(petDataDir, log);
    runtime->secrets = std::make_unique<SecretStore>(petDataDir, log);
    runtime->settings = std::make_unique<AppSettings>(petDataDir, runtime->secrets.get(), log, DefaultHttp);
    runtime->services = std::make_unique<PetServices>(runtime->config.get(), state, runtime->memory.get(),
                                                      &runtime->assets, runtime->settings.get(), log);

    PetRouterDeps deps;
    deps.packageRoot = packageRoot;
    deps.config = runtime->config.get();
    deps.userRoot = petDataDir;
    deps.userConfigPath = runtime->configPaths.userFile;
    deps.petConfigDir = runtime->configPaths.petDir;
    deps.assets = runtime->assets;
    deps.state = state;
    deps.workStatus = &runtime->publisher->store();
    deps.publisher = runtime->publisher.get();
    deps.memory = runtime->memory.get();
    deps.services = runtime->services.get();
    deps.settings = runtime->settings.get();
    deps.log = log;
    // 余额刷新：启动时立即写一次 + POST /balance 手动写一次，共用同一个动作。
    // 这里必须先留一份**可调用的局部副本**再 move 进 router——std::function 被 move 之后处于
    // 已移动状态，底下的「启动即刷新」那一次就会静默跳过，/state.sections.balance 永远停在 data:null。
    const std::function<void(bool)> refreshBalance = [runtimePtr = runtime.get()](bool manual) {
        std::string provider = runtimePtr->settings->BalanceProvider();
        if (provider.empty())
            provider = runtimePtr->settings->Provider();
        // 旧版在服务商为空时按默认服务商记录失败：provider 不能写成空串，否则桌面端与夹具都认不出
        // 「缺少凭证」这个形状（state-fresh 要求 provider == deepseek-official）。
        if (provider.empty())
            provider = "deepseek-official";
        const KeyResolver resolver = [runtimePtr](const std::string& ref) {
            return runtimePtr->secrets->Get(ref);
        };
        Json result = QueryBalance(provider, resolver, DefaultHttp);
        if (manual && result.is_object())
            result["manual"] = true;
        runtimePtr->state->WriteSection(Section::kBalance, std::move(result));
    };
    runtime->refreshBalance = refreshBalance;
    deps.refreshBalance = refreshBalance;
    deps.resolveActivePetId = [runtimePtr = runtime.get()] {
        try {
            const Json merged = runtimePtr->config->MergeAll();
            const std::vector<Json> pets = ConfigStore::FlattenPetList(merged);
            if (pets.empty())
                return std::string();
            const auto id = pets.front().find("id");
            return id != pets.front().end() && id->is_string() ? id->get<std::string>() : std::string();
        } catch (const std::exception&) {
            return std::string();
        }
    };
    deps.syncDesktop = [] {
        // M2 只管宿主；桌面窗口重建由 M3 的窗口层接管（保持不阻塞、不抛错）
    };
    runtime->router = std::make_unique<PetRouter>(std::move(deps));

    HttpHostOptions httpOptions;
    httpOptions.version = options.version;
    httpOptions.preferredPort = options.preferredPort;
    httpOptions.log = log;
    PetRouter* router = runtime->router.get();
    httpOptions.handleRoute = [router](const std::string& rawUrl, const std::string& method,
                                       const std::string& body) {
        return router->Handle(rawUrl, method, body);
    };
    // /shutdown 的收尾顺序：先停监听（释放端口、join 监听线程），再通知应用退出。
    // HttpHost 已经把 onShutdown 放到「响应之后 150ms」的独立线程，所以这里可以安全 join；
    // request_exit 允许从任意线程调用，app 用它 PostQuitMessage/PostThreadMessage(WM_QUIT)。
    const std::function<void()> requestExit = options.request_exit;
    // 用 weak_ptr 而不是裸指针：/shutdown 的收尾线程可能比宿主对象活得久（app 收到 request_exit
    // 后会立刻 StopHost 销毁 runtime）。锁不到就说明已经停过了，只补一次 request_exit 即可。
    const std::weak_ptr<HostRuntime> runtimeWeak = runtime;
    httpOptions.onShutdown = [runtimeWeak, requestExit] {
        // 优雅停机：只停监听，不销毁 store（处理线程可能仍在收尾）
        if (const std::shared_ptr<HostRuntime> runtimePtr = runtimeWeak.lock()) {
            if (runtimePtr->http)
                runtimePtr->http->Stop();
        }
        if (requestExit)
            requestExit();
    };
    // 端口与运行时长必须**在请求时**读取：StartHost 返回后局部变量都已失效，
    // 捕获局部指针会让 /health 永远回 port:0、uptimeSec:0（联调实测踩过）。
    httpOptions.healthPayload = [runtimePtr = runtime.get()]() {
        Json payload = Json::object();
        payload["name"] = "dsh-petNG";
        payload["version"] = runtimePtr->version;
        payload["port"] = runtimePtr->http != nullptr ? runtimePtr->http->port() : 0;
        // 与旧实现一致：Math.round(process.uptime())，四舍五入到秒
        const auto elapsed = std::chrono::steady_clock::now() - runtimePtr->startedAt;
        const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
        payload["uptimeSec"] = static_cast<std::int64_t>((millis + 500) / 1000);
        return payload;
    };
    runtime->http = std::make_unique<HttpHost>(std::move(httpOptions));

    // 启动即刷新一次余额：旧实现的周期定时器第一拍就是「启动时立即触发一次」，
    // 契约里的 state-fresh 要求 sections.balance.data 已是 {ok:false,reason:'credential-missing'}，
    // 不能留 data:null。无凭证时这一步不发起任何网络请求。
    refreshBalance(false);

    if (!runtime->http->Start()) {
        return runtime->http->error();
    }

    // 周期任务与 HTTP 服务同时开始：调度线程读配置缓存，碎碎念由独立工作线程串行生成。
    // 线程只持有 runtime 裸指针，StopHost 会先把它们 join 掉再销毁 runtime。
    runtime->scheduler = std::thread([runtimePtr = runtime.get()] { SchedulerLoop(*runtimePtr); });
    runtime->whisperWorker = std::thread([runtimePtr = runtime.get()] { WhisperWorkerLoop(*runtimePtr); });

    HostHandle handle;
    handle.port = runtime->http->port();
    gRuntime = std::move(runtime);
    return handle;
}

void StopHost() {
    std::lock_guard<std::mutex> lock(gMutex);
    if (gRuntime == nullptr)
        return;
    if (gRuntime->http)
        gRuntime->http->Stop();
    // 周期任务先停：调度线程最多正在一次余额查询（无凭证立即返回），
    // 碎碎念工作线程可能正在生成（HTTP 超时上限 30s），停止时等它把手头这一句收尾。
    {
        std::lock_guard<std::mutex> schedulerLock(gRuntime->schedulerMutex);
        gRuntime->schedulerStopping = true;
    }
    gRuntime->schedulerCv.notify_all();
    if (gRuntime->scheduler.joinable())
        gRuntime->scheduler.join();
    {
        std::lock_guard<std::mutex> whisperLock(gRuntime->whisperMutex);
        gRuntime->whisperStopping = true;
    }
    gRuntime->whisperCv.notify_all();
    if (gRuntime->whisperWorker.joinable())
        gRuntime->whisperWorker.join();
    if (gRuntime->publisher)
        gRuntime->publisher->Dispose();
    gRuntime.reset();
}

namespace {

constexpr const char* kRoutePrefix = "/dsh-pet-ng-7340";

std::string HostUrl(const std::string& suffix) {
    return std::string(kRoutePrefix) + suffix;
}

// petId 要进查询串：只保留 RFC 3986 unreserved，其余按 UTF-8 字节百分号编码。
// 路由层 ParseQuery 会把 '+' 解成空格，所以空格必须编成 %20（不能直接写 '+'）。
std::string PercentEncodeQueryValue(std::string_view text) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
            c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

// 取一份 runtime 副本再调用：StopHost 并发 reset 也只是少一次引用，不会悬空。
std::shared_ptr<HostRuntime> AcquireRuntime() {
    std::lock_guard<std::mutex> lock(gMutex);
    return gRuntime;
}

RouteResult CallHost(const std::shared_ptr<HostRuntime>& runtime, const std::string& url,
                     const std::string& method = "GET", const std::string& body = std::string()) {
    if (runtime == nullptr || runtime->router == nullptr) {
        Json error = Json::object();
        error["error"] = "host is not running";
        return RouteResult::JsonResult(503, std::move(error));
    }
    return runtime->router->Handle(url, method, body);
}

// 与 HTTP 响应体逐字一致：JSON 结果 serialize 回原文，文本结果原样返回。
std::string ResponseText(const RouteResult& result) {
    if (result.kind == RouteResult::Kind::kJson)
        return result.obj.dump();
    if (result.kind == RouteResult::Kind::kText)
        return result.text;
    return std::string();
}

bool IsHttpOk(const RouteResult& result) {
    return result.kind == RouteResult::Kind::kJson && result.status == 200;
}

// 只读访问器：宿主未启动时返回空串（调用方按「暂时没有数据」处理）；
// 已启动时原样返回路由响应体，与 HTTP 逐字一致。
std::string GetRouteText(const std::string& url) {
    const std::shared_ptr<HostRuntime> runtime = AcquireRuntime();
    if (runtime == nullptr || runtime->router == nullptr)
        return std::string();
    return ResponseText(CallHost(runtime, url));
}

void AssignError(std::string* error, const std::string& text) {
    if (error != nullptr)
        *error = text;
}

}  // namespace

std::string GetConfigJson() {
    return GetRouteText(HostUrl("/config"));
}

std::string GetConfigMetaJson() {
    return GetRouteText(HostUrl("/config/meta"));
}

std::string GetModelsJson() {
    return GetRouteText(HostUrl("/models"));
}

std::string GetStateJson() {
    return GetRouteText(HostUrl("/state"));
}

std::string GetMemoryJson(const std::string& petId) {
    return GetRouteText(HostUrl("/chat?pet=" + PercentEncodeQueryValue(petId)));
}

bool SaveConfigJson(std::string_view body, bool force, std::string* error) {
    const std::shared_ptr<HostRuntime> runtime = AcquireRuntime();
    const std::string url = HostUrl(force ? "/config?force=1" : "/config");
    const RouteResult result = CallHost(runtime, url, "PUT", std::string(body));
    if (IsHttpOk(result)) {
        AssignError(error, std::string());
        return true;
    }
    AssignError(error, ResponseText(result));
    return false;
}

bool SyncConfigFromDefault(std::string* error) {
    const std::shared_ptr<HostRuntime> runtime = AcquireRuntime();
    const RouteResult result = CallHost(runtime, HostUrl("/config"), "POST");
    if (IsHttpOk(result)) {
        AssignError(error, std::string());
        return true;
    }
    AssignError(error, ResponseText(result));
    return false;
}

bool ChatWithPet(const std::string& petId, std::string_view text, std::string* error) {
    const std::shared_ptr<HostRuntime> runtime = AcquireRuntime();
    Json payload = Json::object();
    payload["text"] = std::string(text);
    const RouteResult result =
        CallHost(runtime, HostUrl("/chat?pet=" + PercentEncodeQueryValue(petId)), "POST", payload.dump());
    bool ok = false;
    if (IsHttpOk(result) && result.obj.is_object()) {
        const auto it = result.obj.find("ok");
        ok = it != result.obj.end() && it->is_boolean() && it->get<bool>();
    }
    AssignError(error, ok ? std::string() : ResponseText(result));
    return ok;
}

bool PlayAnimation(const std::string& petId, std::string_view name, std::string* error) {
    const std::shared_ptr<HostRuntime> runtime = AcquireRuntime();
    Json payload = Json::object();
    payload["name"] = std::string(name);
    const RouteResult result =
        CallHost(runtime, HostUrl("/anim?pet=" + PercentEncodeQueryValue(petId)), "POST", payload.dump());
    bool ok = false;
    if (IsHttpOk(result) && result.obj.is_object()) {
        const auto it = result.obj.find("ok");
        ok = it != result.obj.end() && it->is_boolean() && it->get<bool>();
    }
    AssignError(error, ok ? std::string() : ResponseText(result));
    return ok;
}

bool ReloadDesktop(std::string* error) {
    const std::shared_ptr<HostRuntime> runtime = AcquireRuntime();
    const RouteResult result = CallHost(runtime, HostUrl("/reload"), "POST");
    bool ok = false;
    if (IsHttpOk(result) && result.obj.is_object()) {
        const auto it = result.obj.find("reloading");
        ok = it != result.obj.end() && it->is_boolean() && it->get<bool>();
    }
    AssignError(error, ok ? std::string() : ResponseText(result));
    return ok;
}

bool SetPetDisplay(const std::string& petId, std::string_view display, std::string* error) {
    const std::shared_ptr<HostRuntime> runtime = AcquireRuntime();
    Json payload = Json::object();
    payload["id"] = petId;
    payload["display"] = std::string(display);
    const RouteResult result = CallHost(runtime, HostUrl("/pet-display"), "POST", payload.dump());
    // 成功响应是保存后的成品聚合（200 + JSON 对象）；400/404 的 {"error":...} 原样进 *error。
    const bool ok = IsHttpOk(result) && result.obj.is_object();
    AssignError(error, ok ? std::string() : ResponseText(result));
    return ok;
}

}  // namespace dsh::host
