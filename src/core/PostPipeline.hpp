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
#include "core/SvgDocument.hpp"
#include "renderloom/Raster.hpp"
#include "renderloom/Renderer.hpp"
#include "renderloom/Runtime.hpp"
#include "renderloom/Types.hpp"

namespace renderloom::detail {

// 后处理管线：svg归一化管线，并进行可选的光栅化输出
// Dedicated workers that normalize the renderer SVG and optionally rasterize it.
// Running this work on separate threads keeps rasterization parallel while
// the runtime lanes start the next job. One rasterizer instance per worker.
class PostPipeline
{
public:
    using Sink = std::function<void(JobHandle, RenderResult, svg::SanitizeStats)>;

    // 管线配置配置
    struct Config {
        int workers = 1;
        std::size_t maxOutputBytes = 16ull * 1024 * 1024;
        bool sanitize = true;
        std::function<std::unique_ptr<SvgRasterizer>()> rasterizerFactory;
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

    // Flushes queued tasks as shutdown results and joins every worker.
    // No sink call happens after this returns.
    void shutdown();

private:
    // 任务对象
    struct Task {
        JobHandle handle;
        RenderRequest request;
        RuntimeResult raw;
        std::shared_ptr<JobControl> control;
        std::chrono::steady_clock::time_point submittedAt;
    };

    // 主工作函数
    void workerMain();
    RenderResult finalize(Task& task, bool shuttingDown, SvgRasterizer* rasterizer,
                          svg::SanitizeStats* stats);
    void deliver(JobHandle handle, RenderResult result, svg::SanitizeStats stats);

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
