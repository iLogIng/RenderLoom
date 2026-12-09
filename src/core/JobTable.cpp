#include "core/JobTable.hpp"

#include <utility>

namespace renderloom::detail {

std::shared_ptr<JobTable::Slot> JobTable::create(Kind kind, RenderRequest request)
{
    const auto ref = slots_.createWith([kind, &request](JobHandle handle) {
        auto slot = std::make_shared<Slot>();
        slot->index = handle.index;
        slot->generation = handle.generation;
        slot->kind = kind;
        slot->request = std::move(request);
        slot->control = std::make_shared<JobControl>();
        slot->submittedAt = std::chrono::steady_clock::now();
        return slot;
    });
    return ref.value;
}

std::shared_ptr<JobTable::Slot> JobTable::lookup(JobHandle handle) const
{
    return slots_.lookup(handle);
}

void JobTable::release(JobHandle handle)
{
    slots_.release(handle);
}

std::vector<JobHandle> JobTable::aliveHandles() const
{
    return slots_.aliveHandles();
}

bool JobTable::contains(JobHandle handle) const
{
    return slots_.lookup(handle) != nullptr;
}

} // namespace renderloom::detail
