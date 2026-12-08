#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "renderloom/renderer.h"
#include "runtime/lane_engine.h"

namespace renderloom::detail {

// Shared between the renderer (cancel) and the lane (execution).
struct JobControl {
    enum class Phase : int { queued = 0, running = 1, finished = 2 };

    std::atomic<Phase> phase{Phase::queued};
    std::atomic<bool> cancelRequested{false};
};

// Converts a raw JavaScript renderer result into the host-facing result.
// Implementations run on the lane thread and may own per-lane state such as a
// rasterizer instance.
class PostProcessor
{
public:
    virtual ~PostProcessor() = default;

    virtual RenderResult finish(const RenderRequest& request,
                                RawRender raw,
                                double queueMs) = 0;
};

struct LanePoolConfig {
    int lanes = 1;
    int maxQueue = 256;
    std::chrono::milliseconds readyTimeout{5000};
    std::function<std::unique_ptr<LaneEngine>()> makeEngine;
    // Optional. Without it, results are returned without normalization.
    std::function<std::unique_ptr<PostProcessor>()> makePostProcessor;
    std::function<void(std::string_view)> log;
};

// A fixed set of worker lanes, each owning one engine and one post-processor.
// Jobs from the same kind are distributed in submission order.
class LanePool
{
public:
    using ResultSink = std::function<void(JobId, RenderResult)>;

    LanePool(std::string kind, LanePoolConfig config, ResultSink sink);
    ~LanePool();

    LanePool(const LanePool&) = delete;
    LanePool& operator=(const LanePool&) = delete;

    void start();

    // Returns false when the queue for this kind is full.
    bool submit(JobId id,
                RenderRequest request,
                std::shared_ptr<JobControl> control);

    // Removes a queued job or interrupts a running one. The job still reports a
    // cancelled result through the sink.
    bool cancel(JobId id);

    void cancelAll();

    // Stops accepting work, cancels queued jobs and interrupts running ones,
    // then joins every lane thread.
    void shutdown();

    [[nodiscard]] std::size_t queuedCount() const;
    [[nodiscard]] std::uint64_t workerStarts() const { return workerStarts_.load(); }
    [[nodiscard]] std::uint64_t workerRestarts() const { return workerRestarts_.load(); }

private:
    struct Job {
        JobId id = kInvalidJobId;
        RenderRequest request;
        std::shared_ptr<JobControl> control;
        std::chrono::steady_clock::time_point submittedAt;
    };

    void laneMain();
    void deliver(JobId id, RenderResult result);
    static RenderResult makeErrorResult(ErrorCode code, std::string message, double queueMs);

    std::string kind_;
    LanePoolConfig config_;
    ResultSink sink_;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    struct RunningJob {
        LaneEngine* engine = nullptr;
        std::shared_ptr<JobControl> control;
    };
    std::unordered_map<JobId, RunningJob> running_;
    bool stopping_ = false;

    std::vector<std::thread> threads_;

    std::atomic<std::uint64_t> workerStarts_{0};
    std::atomic<std::uint64_t> workerRestarts_{0};
};

} // namespace renderloom::detail
