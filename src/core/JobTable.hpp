#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "core/SlotMap.hpp"
#include "renderloom/Handle.hpp"
#include "renderloom/Types.hpp"

namespace renderloom::detail {

// Per-job cancellation/phase state shared by the facade, the runtime completion
// and the post-processing pipeline.
struct JobControl {
    enum class Phase {
        queued = 0,         // 排队中
        rendering = 1,      // 渲染中
        postProcessing = 2, // 后处理
        delivered = 3,      // 已交付
    };

    std::atomic<Phase> phase{Phase::queued};
    std::atomic<bool> cancelRequested{false};
};

// Job payload stored in a generational slot map. Slot identity (index and
// generation) is owned by SlotMap; the facade receives it through SlotRef so the
// payload never keeps a second, potentially divergent copy.
struct JobSlot {
    Kind kind = Kind::math;
    RenderRequest request;
    std::function<void(JobHandle, RenderResult)> completion;
    std::shared_ptr<JobControl> control;
    std::chrono::steady_clock::time_point submittedAt;
};

// Thread-safe job table owned by the renderer facade. A stale handle can never
// cancel a newer job that reused the same slot index.
class JobTable
{
public:
    using Slot = JobSlot;
    using SlotRef = SlotMap<Slot>::SlotRef;

    JobTable() = default;
    ~JobTable() = default;

    JobTable(const JobTable&) = delete;
    JobTable& operator=(const JobTable&) = delete;

    // Creates an accepted job slot. The returned handle is the only identity;
    // SlotRef::value is the fully initialized payload.
    SlotRef create(Kind kind, RenderRequest request);

    // Returns nullptr when the handle is stale or the slot was released.
    std::shared_ptr<Slot> lookup(JobHandle handle) const;

    void release(JobHandle handle);

    [[nodiscard]] std::vector<JobHandle> aliveHandles() const;

    [[nodiscard]] bool contains(JobHandle handle) const;

private:
    SlotMap<Slot> slots_;
};

} // namespace renderloom::detail
