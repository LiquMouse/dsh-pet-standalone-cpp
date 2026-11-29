#include "memory_store.hpp"

#include <cmath>

#include "config_store.hpp"
#include "jsonc.hpp"

namespace dsh::host {

MemoryStore::MemoryStore(std::filesystem::path rootDir, LogFn log)
    : rootDir_(std::move(rootDir)), file_(MemoryFile(rootDir_)), log_(std::move(log)) {}

std::unique_lock<std::mutex> MemoryStore::Lock() {
    return std::unique_lock<std::mutex>(mutex_);
}

Json MemoryStore::Read() {
    std::string raw;
    if (!ReadTextFile(file_, &raw))
        return Json::object();  // 文件不存在 = 尚无记忆
    const std::optional<Json> parsed = ParseJson(raw);
    if (!parsed.has_value() || !parsed->is_object()) {
        if (log_) {
            log_(LogLevel::kWarn, "dsh-petNG: 记忆文件损坏已备份（对话将从头开始）：" + PathToUtf8(file_));
        }
        std::error_code ec;
        std::filesystem::create_directories(rootDir_, ec);
        WriteTextFile(PathToUtf8(file_) + ".bak-" + std::to_string(NowMillis()), raw);
        return Json::object();
    }
    return *parsed;
}

bool MemoryStore::Write(const Json& book) {
    std::error_code ec;
    std::filesystem::create_directories(rootDir_, ec);
    return WriteTextFile(file_, DumpPretty(book));
}

int MemoryStore::RoundsFor(const std::string& petId, const Json& mergedConfig) {
    const std::optional<FoundPet> found = ConfigStore::FindPetInstance(mergedConfig, petId);
    const Json* source = nullptr;
    if (found.has_value()) {
        const auto it = found->conf.find("chatMemoryRounds");
        if (it != found->conf.end())
            source = &(*it);
    }
    if (source == nullptr) {
        const auto mainIt = mergedConfig.find("main");
        if (mainIt != mergedConfig.end()) {
            const auto it = mainIt->find("chatMemoryRounds");
            if (it != mainIt->end())
                source = &(*it);
        }
    }
    if (source != nullptr && source->is_number()) {
        const double value = source->get<double>();
        if (std::isfinite(value) && value >= 0)
            return static_cast<int>(std::floor(value));
    }
    return 5;
}

}  // namespace dsh::host
