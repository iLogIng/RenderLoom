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
#include <utility>
#include <vector>

#include "renderloom/Handle.hpp"
#include "renderloom/Runtime.hpp"
#include "renderloom/Types.hpp"
#include "runtime/Engine.hpp"

namespace renderloom::detail {

// A fixed set of worker lanes, each owning one JavaScript engine. Jobs are
// distributed in submission order; a lane executes one job at a time.
class LanePool
{
public:
    struct Config {
        int lanes = 1;
        int maxQueue = 256;
        std::chrono::milliseconds readyTimeout{5000};
        std::function<std::unique_ptr<JsEngine>()> makeEngine;
        LogCallback log;
    };

    explicit LanePool(Config config);
    ~LanePool();

    LanePool(const LanePool&) = delete;
    LanePool& operator=(const LanePool&) = delete;

    void start();

    // Submits a render request to the lane queue.
    bool submit(JobHandle handle,
                RenderRequest request,
                std::chrono::steady_clock::time_point submittedAt,
                RuntimeCompletion completion);

    bool cancel(JobHandle handle);
    void cancelAll();

    // Cancels queued jobs and interrupts running ones; every accepted job is
    // completed before this returns.
    void shutdown();

    [[nodiscard]] std::size_t queuedCount() const;
    [[nodiscard]] RuntimeStats stats() const;

private:
    struct Job {
        JobHandle handle;
        RenderRequest request;
        std::chrono::steady_clock::time_point submittedAt;
        std::shared_ptr<std::atomic<bool>> cancel;
        RuntimeCompletion completion;
    };

    struct RunningJob {
        JsEngine* engine = nullptr;
        std::shared_ptr<std::atomic<bool>> cancel;
        RuntimeCompletion completion;
    };

    void laneMain();
    void deliver(RuntimeCompletion& completion, JobHandle handle, RuntimeResult result);

    Config config_;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    std::unordered_map<std::uint64_t, RunningJob> running_;
    bool stopping_ = false;

    std::vector<std::thread> threads_;

    std::mutex shutdownMutex_;
    std::condition_variable shutdownCv_;
    bool shutdownStarted_ = false;
    bool shutdownFinished_ = false;

    std::atomic<std::uint64_t> workerStarts_{0};
    std::atomic<std::uint64_t> workerRestarts_{0};
};

} // namespace renderloom::detail
