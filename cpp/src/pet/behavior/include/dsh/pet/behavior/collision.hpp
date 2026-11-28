// 多宠物互相碰撞站场（进程内直调，无 IPC）：每只宠物注册一个 PetBody，飞行方每帧问一次。
//
// 旧版由 Electron 主进程做 broker（各窗口通过 IPC 上报飞行状态、转发被撞速度）。
// C++ 版所有宠物在同一个进程里，broker 直接读写同一份状态，不需要上报/广播。
//
// 语义照旧：仅处理「飞行中撞到被撞方」；质量 ∝ size^2；法向按一维动量公式重分配
// （恢复系数 kPetBounceE=0.995），切向分量各自保留；一帧只处理一次碰撞（避免连锁抖动）。
#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "dsh/pet/behavior/geometry.hpp"
#include "dsh/pet/behavior/physics.hpp"

namespace dsh::pet::behavior {

/** 一只宠物在站场里的实时状态（宿主持有，broker 只读位置/速度；被撞时写回速度） */
struct PetBody {
    /** 宠物 id（程序定位用，站场内唯一） */
    std::string id;
    /** 包围盒宽（px，质量 ∝ size^2）；0 = 未挂载，跳过 */
    double size = 0.0;
    /** 舞台脚底垫高（bodyPixelBox 命中框需要） */
    double bottom_pad = 0.0;
    /** 包围盒左上角 x */
    double x = 0.0;
    /** 包围盒左上角 y */
    double y = 0.0;
    /** 当前水平速度（px/s）；非飞行中 = 0 */
    double vx = 0.0;
    /** 当前竖直速度（px/s） */
    double vy = 0.0;
};

/** 一次碰撞的结果：飞行方与被撞方的新速度 */
struct CollisionEvent {
    std::string target_id;
    double fvx = 0.0;
    double fvy = 0.0;
    double hvx = 0.0;
    double hvy = 0.0;
};

/** 多宠共享碰撞站场（旧版桌面 host 的 petCollision broker 的进程内版本） */
class CollisionBroker {
public:
    /** 注册一只宠物（body 的生命周期由宿主持有，broker 不拷贝位置状态） */
    void add(PetBody* body);

    /** 注销（宠物关闭/销毁）；不存在时静默忽略 */
    void remove(std::string_view id);

    void clear();

    std::size_t size() const {
        return entries_.size();
    }

    /** 被撞回调：宿主用它给被撞方起抛掷（旧版由 broker 转发 IPC，现直接调用） */
    void set_on_hit(std::string_view id, std::function<void(double, double)> cb);

    /** 飞行方每帧（积分 + 应用自身速度后）调用一次。
     *  命中第一个重叠的宠物就写回它的速度、触发它的 on_hit，并返回事件；
     *  返回 nullopt = 本帧没有碰撞（无重叠 / 中心重合 / 正在分离）。
     *  petCollision 开关由调用方判断（关掉时根本不该调到这里）。 */
    std::optional<CollisionEvent> resolve(const PetBody& flyer);

private:
    struct Entry {
        PetBody* body = nullptr;
        std::function<void(double, double)> on_hit;
    };

    std::vector<Entry> entries_;
};

}  // namespace dsh::pet::behavior
