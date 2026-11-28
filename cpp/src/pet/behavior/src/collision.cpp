// 多宠碰撞站场实现（进程内直调）。
#include "dsh/pet/behavior/collision.hpp"

#include <algorithm>

namespace dsh::pet::behavior {

void CollisionBroker::add(PetBody* body) {
    if (body == nullptr)
        return;
    for (Entry& e : entries_) {
        if (e.body->id == body->id) {
            e.body = body;  // 同一 id 重新挂载：换指针，保留回调
            return;
        }
    }
    entries_.push_back(Entry{body, nullptr});
}

void CollisionBroker::remove(std::string_view id) {
    entries_.erase(
        std::remove_if(entries_.begin(), entries_.end(), [id](const Entry& e) { return e.body->id == id; }),
        entries_.end());
}

void CollisionBroker::clear() {
    entries_.clear();
}

void CollisionBroker::set_on_hit(std::string_view id, std::function<void(double, double)> cb) {
    for (Entry& e : entries_) {
        if (e.body->id == id) {
            e.on_hit = std::move(cb);
            return;
        }
    }
}

std::optional<CollisionEvent> CollisionBroker::resolve(const PetBody& flyer) {
    const BodyBox my_box = body_pixel_box(flyer.x, flyer.y, flyer.size, flyer.bottom_pad);
    for (Entry& e : entries_) {
        PetBody* other = e.body;
        if (other == nullptr || other->id == flyer.id)
            continue;
        if (other->size <= 0.0)
            continue;  // 未挂载：跳过
        const BodyBox other_box = body_pixel_box(other->x, other->y, other->size, other->bottom_pad);
        if (!rects_overlap(my_box, other_box))
            continue;
        const PetCollider fly{flyer.x, flyer.y, flyer.vx, flyer.vy, flyer.size};
        const PetCollider hit{other->x, other->y, other->vx, other->vy, other->size};
        const std::optional<CollideResult> res = collide_pet(fly, hit);
        if (!res)
            continue;
        // 被撞方：直接写回速度（旧版经主进程转发给目标窗口的 startThrow）
        other->vx = res->hvx;
        other->vy = res->hvy;
        if (e.on_hit)
            e.on_hit(res->hvx, res->hvy);
        CollisionEvent ev;
        ev.target_id = other->id;
        ev.fvx = res->fvx;
        ev.fvy = res->fvy;
        ev.hvx = res->hvx;
        ev.hvy = res->hvy;
        // 一帧只处理一次碰撞（避免连锁触发抖动）
        return ev;
    }
    return std::nullopt;
}

}  // namespace dsh::pet::behavior
