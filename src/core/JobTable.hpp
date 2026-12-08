#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "renderloom/Handle.hpp"
#include "renderloom/Types.hpp"

namespace renderloom::detail {

// Per-job cancellation/phase state shared by the facade, the runtime completion
// and the post-processing pipeline.
struct JobControl {
    enum class Phase {
        queued = 0,
        rendering = 1,
        postProcessing = 2,
        delivered = 3,
    };

    std::atomic<Phase> phase{Phase::queued};
    std::atomic<bool> cancelRequested{false};
};

// Generational slot table owned by the renderer facade. Handles are validated
// on every operation, so a stale handle can never cancel a newer job that
// reused the same slot index.
class JobTable
{
public:
    struct Slot {
        std::uint32_t index = 0;
        std::uint32_t generation = 0;
        bool alive = false;
        Kind kind = Kind::math;
        RenderRequest request;
        std::function<void(JobHandle, RenderResult)> completion;
        std::shared_ptr<JobControl> control;
        std::chrono::steady_clock::time_point submittedAt;
    };

    JobTable() = default;
    ~JobTable() = default;

    JobTable(const JobTable&) = delete;
    JobTable& operator=(const JobTable&) = delete;

    std::shared_ptr<Slot> create(Kind kind, RenderRequest request);

    // Returns nullptr when the handle is stale or already released.
    std::shared_ptr<Slot> lookup(JobHandle handle) const;

    void release(JobHandle handle);

    std::vector<JobHandle> aliveHandles() const;

    [[nodiscard]] bool contains(JobHandle handle) const;

private:
    mutable std::mutex mutex_;
    std::unordered_map<std::uint32_t, std::shared_ptr<Slot>> slots_;
    std::vector<std::uint32_t> generations_;
    std::vector<std::uint32_t> freeIndices_;
};

} // namespace renderloom::detail
