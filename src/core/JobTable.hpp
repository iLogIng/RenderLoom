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

// Job payload stored in a generational slot map. The facade builds a
// JobHandle from the slot identity fields; the slot map keeps the generation
// that validates the handle.
struct JobSlot {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;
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

    JobTable() = default;
    ~JobTable() = default;

    JobTable(const JobTable&) = delete;
    JobTable& operator=(const JobTable&) = delete;

    // Creates an accepted job slot and returns it with a valid handle identity.
    std::shared_ptr<Slot> create(Kind kind, RenderRequest request);

    // Returns nullptr when the handle is stale or the slot was released.
    std::shared_ptr<Slot> lookup(JobHandle handle) const;

    void release(JobHandle handle);

    [[nodiscard]] std::vector<JobHandle> aliveHandles() const;

    [[nodiscard]] bool contains(JobHandle handle) const;

private:
    SlotMap<Slot> slots_;
};

} // namespace renderloom::detail
