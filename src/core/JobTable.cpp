#include "core/JobTable.hpp"

#include <utility>

namespace renderloom::detail {

JobTable::SlotRef JobTable::create(Kind kind, RenderRequest request)
{
    return slots_.createWith([kind, &request](JobHandle) {
        auto slot = std::make_shared<Slot>();
        slot->kind = kind;
        slot->request = std::move(request);
        slot->control = std::make_shared<JobControl>();
        slot->submittedAt = std::chrono::steady_clock::now();
        return slot;
    });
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
