#include "core/JobTable.hpp"

#include <algorithm>

namespace renderloom::detail {

std::shared_ptr<JobTable::Slot> JobTable::create(Kind kind, RenderRequest request)
{
    std::lock_guard lock(mutex_);

    std::uint32_t index = 0;
    if (!freeIndices_.empty()) {
        index = freeIndices_.back();
        freeIndices_.pop_back();
    } else {
        index = static_cast<std::uint32_t>(generations_.size());
        generations_.push_back(0);
    }

    std::uint32_t& generation = generations_[index];
    ++generation;
    if (generation == 0) {
        generation = 1;
    }

    auto slot = std::make_shared<Slot>();
    slot->index = index;
    slot->generation = generation;
    slot->alive = true;
    slot->kind = kind;
    slot->request = std::move(request);
    slot->control = std::make_shared<JobControl>();
    slot->submittedAt = std::chrono::steady_clock::now();
    slots_[index] = slot;
    return slot;
}

std::shared_ptr<JobTable::Slot> JobTable::lookup(JobHandle handle) const
{
    if (!handle.valid()) {
        return nullptr;
    }
    std::lock_guard lock(mutex_);
    const auto it = slots_.find(handle.index);
    if (it == slots_.end()) {
        return nullptr;
    }
    const auto& slot = it->second;
    if (!slot->alive || slot->generation != handle.generation) {
        return nullptr;
    }
    return slot;
}

void JobTable::release(JobHandle handle)
{
    std::lock_guard lock(mutex_);
    const auto it = slots_.find(handle.index);
    if (it == slots_.end()) {
        return;
    }
    const auto& slot = it->second;
    if (!slot->alive || slot->generation != handle.generation) {
        return;
    }
    slot->alive = false;
    slots_.erase(it);

    std::uint32_t& generation = generations_[handle.index];
    ++generation;
    if (generation == 0) {
        generation = 1;
    }
    freeIndices_.push_back(handle.index);
}

std::vector<JobHandle> JobTable::aliveHandles() const
{
    std::lock_guard lock(mutex_);
    std::vector<JobHandle> handles;
    handles.reserve(slots_.size());
    for (const auto& [index, slot] : slots_) {
        (void)index;
        if (slot->alive) {
            handles.push_back(JobHandle{slot->index, slot->generation});
        }
    }
    return handles;
}

bool JobTable::contains(JobHandle handle) const
{
    return lookup(handle) != nullptr;
}

} // namespace renderloom::detail
