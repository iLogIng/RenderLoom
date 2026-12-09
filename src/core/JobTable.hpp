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
        queued = 0,         // 排队中
        rendering = 1,      // 渲染中
        postProcessing = 2, // 后处理
        delivered = 3,      // 已交付
    };

    std::atomic<Phase> phase{Phase::queued};
    std::atomic<bool> cancelRequested{false};
};

// Generational slot table owned by the renderer facade.
// Handles are validated on every operation,
// so a stale handle can never cancel a newer job that
// reused the same slot index.
// 每个操作都需要进行一次句柄验证，
// 以确保过时的句柄永远无法取消一个较新的重用了相同槽索引的作业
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
        // 工作状态控制
        std::shared_ptr<JobControl> control;
        // 工作提交时间点
        std::chrono::steady_clock::time_point submittedAt;
    };

    JobTable() = default;
    ~JobTable() = default;

    JobTable(const JobTable&) = delete;
    JobTable& operator=(const JobTable&) = delete;

    // 创建一个作业项
    std::shared_ptr<Slot> create(Kind kind, RenderRequest request);

    // 检查句柄状态
    // 当句柄过时或已经被释放时，返回nullptr
    std::shared_ptr<Slot> lookup(JobHandle handle) const;

    // 释放作业句柄
    void release(JobHandle handle);

    // 活动的句柄列表
    std::vector<JobHandle> aliveHandles() const;

    // 作业句柄是否存在
    [[nodiscard]] bool contains(JobHandle handle) const;

private:
    // 线程安全的SlotMap
    mutable std::mutex mutex_;
    std::unordered_map<std::uint32_t, std::shared_ptr<Slot>> slots_;
    std::vector<std::uint32_t> generations_;
    std::vector<std::uint32_t> freeIndices_;
};

} // namespace renderloom::detail
