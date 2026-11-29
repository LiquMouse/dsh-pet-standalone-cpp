// 轮询统一状态 S —— 前端 1 秒轮询的唯一数据源。
//
// 形状：{ sections: { balance, workStatus, notify }, pets: { <id>: { say, anim } } }，
// 每个叶子 = { counter, data }。counter 取 Date.now() 且**严格递增**（同毫秒连写 +1）：
// 用自增计数会在宿主重启后归零，而前端手里还存着旧值，比对就永久失效。0 = 从未写过。
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "json_types.hpp"

namespace dsh::host {

enum class Section { kBalance, kWorkStatus, kNotify };
enum class PetLeaf { kSay, kAnim };

class StateStore {
public:
    StateStore();

    // 当前 S（GET /state 的响应体，不含 configVersion —— 那由路由层附加）
    Json Read() const;

    // 写一个全局叶子
    void WriteSection(Section section, Json data);

    // 写一只宠物的叶子（条目不存在则自动建立，两个槽位一起建好，形状恒定）
    void WritePet(const std::string& petId, PetLeaf leaf, Json data);

    // 下一个 counter（测试可注入时钟）
    void SetClockForTest(std::function<std::int64_t()> clock);

private:
    std::int64_t Next();

    mutable std::mutex mutex_;
    std::int64_t last_ = 0;
    std::function<std::int64_t()> clock_;
    Json sections_;
    Json pets_;
    std::vector<std::string> petOrder_;
};

}  // namespace dsh::host
