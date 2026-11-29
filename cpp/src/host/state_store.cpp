#include "state_store.hpp"

#include <algorithm>
#include <utility>

#include "jsonc.hpp"

namespace dsh::host {
namespace {

Json EmptyLeaf() {
    Json leaf = Json::object();
    leaf["counter"] = 0;
    leaf["data"] = nullptr;
    return leaf;
}

const char* SectionName(Section section) {
    switch (section) {
        case Section::kBalance:
            return "balance";
        case Section::kWorkStatus:
            return "workStatus";
        case Section::kNotify:
            return "notify";
    }
    return "balance";
}

const char* LeafName(PetLeaf leaf) {
    return leaf == PetLeaf::kSay ? "say" : "anim";
}

}  // namespace

StateStore::StateStore() : clock_([] { return NowMillis(); }) {
    sections_ = Json::object();
    sections_["balance"] = EmptyLeaf();
    sections_["workStatus"] = EmptyLeaf();
    sections_["notify"] = EmptyLeaf();
    pets_ = Json::object();
}

void StateStore::SetClockForTest(std::function<std::int64_t()> clock) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (clock)
        clock_ = std::move(clock);
}

std::int64_t StateStore::Next() {
    const std::int64_t now = clock_();
    last_ = std::max(now, last_ + 1);
    return last_;
}

void StateStore::WriteSection(Section section, Json data) {
    std::lock_guard<std::mutex> lock(mutex_);
    Json leaf = Json::object();
    leaf["counter"] = static_cast<std::int64_t>(Next());
    leaf["data"] = std::move(data);
    sections_[SectionName(section)] = std::move(leaf);
}

void StateStore::WritePet(const std::string& petId, PetLeaf leaf, Json data) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!pets_.contains(petId)) {
        Json entry = Json::object();
        entry["say"] = EmptyLeaf();
        entry["anim"] = EmptyLeaf();
        pets_[petId] = std::move(entry);
        petOrder_.push_back(petId);
    }
    Json value = Json::object();
    value["counter"] = static_cast<std::int64_t>(Next());
    value["data"] = std::move(data);
    pets_[petId][LeafName(leaf)] = std::move(value);
}

Json StateStore::Read() const {
    std::lock_guard<std::mutex> lock(mutex_);
    Json out = Json::object();
    out["sections"] = sections_;
    Json pets = Json::object();
    for (const std::string& id : petOrder_) {
        if (pets_.contains(id))
            pets[id] = pets_[id];
    }
    out["pets"] = std::move(pets);
    return out;
}

}  // namespace dsh::host
