#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "core/JobTable.hpp"
#include "renderloom/Raster.hpp"
#include "renderloom/Renderer.hpp"
#include "renderloom/Runtime.hpp"
#include "renderloom/Types.hpp"

namespace renderloom::detail {

// Dedicated workers that normalize the renderer SVG and optionally rasterize
// it. Running this work on separate threads keeps rasterization parallel while
// the runtime lanes start the next job. One rasterizer instance per worker.
class PostPipeline
{
public:
    using Sink = std::function<void(JobHandle, RenderResult)>;

    struct Config {
        int workers = 1;
        std::size_t maxOutputBytes = 16ull * 1024 * 1024;
        bool sanitize = true;
        std::function<std::unique_ptr<SvgRasterizer>()> rasterizerFactory;
        LogCallback log;
    };

    PostPipeline(Config config, Sink sink);
    ~PostPipeline();

    PostPipeline(const PostPipeline&) = delete;
    PostPipeline& operator=(const PostPipeline&) = delete;

    void start();

    bool submit(JobHandle handle,
                const RenderRequest& request,
                RuntimeResult raw,
                std::shared_ptr<JobControl> control,
                std::chrono::steady_clock::time_point submittedAt);

    // Flushes queued tasks as shutdown results and joins every worker. No sink
    // call happens after this returns.
    void shutdown();

private:
    struct Task {
        JobHandle handle;
        RenderRequest request;
        RuntimeResult raw;
        std::shared_ptr<JobControl> control;
        std::chrono::steady_clock::time_point submittedAt;
    };

    void workerMain();
    RenderResult finalize(Task& task, bool shuttingDown, SvgRasterizer* rasterizer);
    void deliver(JobHandle handle, RenderResult result);

    Config config_;
    Sink sink_;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Task> queue_;
    bool shuttingDown_ = false;

    std::vector<std::thread> workers_;

    std::mutex shutdownMutex_;
    std::condition_variable shutdownCv_;
    bool shutdownStarted_ = false;
    bool shutdownFinished_ = false;
};

} // namespace renderloom::detail
