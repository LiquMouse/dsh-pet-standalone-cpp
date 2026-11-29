// 宿主入口：把 /health、/shutdown 与 /dsh-pet-ng-7340 的全部端点立起来。
//
// 应用层（cpp/src/app）只依赖本文件，不依赖 host 内部类型：
//   1) 解析数据根与包根（本文件内完成），
//   2) StartHost 起服务并返回实际端口，
//   3) 退出时 StopHost，
//   4) 进程内访问器（GetStateJson / GetConfigJson / SaveConfigJson / ChatWithPet …）：
//      直接复用 HTTP 路由处理函数，返回体与对应 HTTP 响应逐字一致，供 app / UI / PetRuntime 使用。
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <variant>

namespace dsh::host {

struct HostStartOptions {
    int preferredPort = 7340;
    // 数据根（DSH_HOME 等价）。桌宠数据落在 <dataRoot>/dsh-pet-ng/；
    // 若 dataRoot 本身已以 dsh-pet-ng 结尾则直接使用；为空时回落 $DSH_HOME → <用户主目录>/.dsh。
    std::filesystem::path dataRoot;
    // /health 的 version 字段（由应用传入自己的版本串）
    std::string version;
    // 可选日志回调；不传时保持默认的 stderr 输出。level 与 host::LogLevel 同值：
    // 0 = debug，1 = info，2 = warn，3 = error。app 会把它接到 spdlog 文件。
    std::function<void(int level, std::string_view message)> log;
    // /shutdown 的响应发出之后调用（HttpHost 侧已异步延迟，允许本回调跨线程）。
    // app 把它接到 PostQuitMessage / PostThreadMessage(WM_QUIT)，让消息循环退出并跑完 ShutdownHooks；
    // 停监听与清 TTL 定时器仍由 StopHost 完成。
    std::function<void()> request_exit;
};

struct HostHandle {
    int port = 0;
};

// 成功返回 handle；失败返回错误信息（端口全占用 / 内置默认配置缺失等）
std::variant<HostHandle, std::string> StartHost(const HostStartOptions& options);

// 优雅停机：停监听、清 TTL 定时器。可重复调用；与进程内访问器并发安全。
void StopHost();

// ---- 进程内访问器（不走 HTTP；宿主未启动时返回空串 / false）----
// 返回体与对应 HTTP 响应逐字一致（含状态码对应的错误体），调用方自己按 JSON 解析。
std::string GetConfigJson();                          // GET  /dsh-pet-ng-7340/config
std::string GetConfigMetaJson();                      // GET  /dsh-pet-ng-7340/config/meta
std::string GetModelsJson();                          // GET  /dsh-pet-ng-7340/models
std::string GetStateJson();                           // GET  /dsh-pet-ng-7340/state
std::string GetMemoryJson(const std::string& petId);  // GET /dsh-pet-ng-7340/chat?pet=<id>

// PUT /dsh-pet-ng-7340/config（force = 带 ?force=1）。成功 true；失败时 *error 是 HTTP 响应体
// 原文（例如 409 的 {error,needConfirm,userFile} 形状），便于 UI 区分「需要确认」与其他失败。
bool SaveConfigJson(std::string_view body, bool force, std::string* error);
// POST /dsh-pet-ng-7340/config（把包内默认配置原文整份写回用户层）。失败口径同上。
bool SyncConfigFromDefault(std::string* error);
// POST /dsh-pet-ng-7340/chat?pet=<id>。生成失败（无凭证等）返回 false，*error 是响应体原文。
bool ChatWithPet(const std::string& petId, std::string_view text, std::string* error);
// POST /dsh-pet-ng-7340/anim?pet=<id>（动画名必须在配置的动画池内）。失败口径同上。
bool PlayAnimation(const std::string& petId, std::string_view name, std::string* error);
// POST /dsh-pet-ng-7340/reload（同步触发一次桌面重建后立刻返回；true = 已受理）。
bool ReloadDesktop(std::string* error);
// POST /dsh-pet-ng-7340/pet-display（display 必须是 web/desktop/both/none）。
bool SetPetDisplay(const std::string& petId, std::string_view display, std::string* error);

}  // namespace dsh::host
