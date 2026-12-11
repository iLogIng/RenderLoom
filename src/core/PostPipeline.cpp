#include "core/PostPipeline.hpp"

#include <algorithm>
#include <utility>

#include "core/SvgDocument.hpp"

namespace renderloom::detail {

namespace {

double elapsedMs(std::chrono::steady_clock::time_point since)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since)
        .count();
}

RenderResult makeErrorResult(RenderErrorCode code, std::string message)
{
    RenderResult result;
    result.ok = false;
    result.error = RenderError{code, std::move(message), false};
    return result;
}

} // namespace

PostPipeline::PostPipeline(Config config, Sink sink)
    : config_(std::move(config))
    , sink_(std::move(sink))
{
    if (config_.workers < 1) {
        config_.workers = 1;
    }
}

PostPipeline::~PostPipeline()
{
    shutdown();
}

void PostPipeline::start()
{
    workers_.reserve(static_cast<std::size_t>(config_.workers));
    for (int i = 0; i < config_.workers; ++i) {
        workers_.emplace_back([this]() { workerMain(); });
    }
}

bool PostPipeline::submit(JobHandle handle,
                          RenderRequest request,
                          RuntimeResult raw,
                          std::shared_ptr<JobControl> control,
                          std::chrono::steady_clock::time_point submittedAt)
{
    Task task;
    task.handle = handle;
    task.request = std::move(request);
    task.raw = std::move(raw);
    task.control = std::move(control);
    task.submittedAt = submittedAt;

    {
        std::lock_guard lock(mutex_);
        if (shuttingDown_) {
            return false;
        }
        queue_.push_back(std::move(task));
    }
    cv_.notify_one();
    return true;
}

void PostPipeline::shutdown()
{
    {
        std::unique_lock lock(shutdownMutex_);
        if (shutdownFinished_) {
            return;
        }
        if (shutdownStarted_) {
            shutdownCv_.wait(lock, [this]() { return shutdownFinished_; });
            return;
        }
        shutdownStarted_ = true;
    }

    std::deque<Task> queued;
    {
        std::lock_guard lock(mutex_);
        shuttingDown_ = true;
        queued.swap(queue_);
    }
    cv_.notify_all();

    for (auto& task : queued) {
        RenderResult result = makeErrorResult(RenderErrorCode::shutdown, "renderer shut down");
        result.timing.totalMs = elapsedMs(task.submittedAt);
        deliver(task.handle, std::move(result), {});
    }

    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    workers_.clear();

    std::lock_guard lock(shutdownMutex_);
    shutdownFinished_ = true;
    shutdownCv_.notify_all();
}

void PostPipeline::workerMain()
{
    std::unique_ptr<SvgRasterizer> rasterizer;
    if (config_.rasterizerFactory) {
        rasterizer = config_.rasterizerFactory();
    }

    while (true) {
        Task task;
        bool shuttingDown = false;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this]() { return shuttingDown_ || !queue_.empty(); });
            if (queue_.empty()) {
                break;
            }
            task = std::move(queue_.front());
            queue_.pop_front();
            shuttingDown = shuttingDown_;
        }

        svg::SanitizeStats stats;
        RenderResult result = finalize(task, shuttingDown, rasterizer.get(), &stats);
        deliver(task.handle, std::move(result), stats);
    }
}

RenderResult PostPipeline::finalize(Task& task,
                                     bool shuttingDown,
                                     SvgRasterizer* rasterizer,
                                     svg::SanitizeStats* stats)
{
    RenderResult result;
    *stats = {};
    result.rendererVersion = task.raw.rendererVersion;
    result.timing.queueMs = task.raw.queueMs;
    result.timing.renderMs = task.raw.renderMs;

    const auto finish = [&task, &result]() {
        result.timing.totalMs = elapsedMs(task.submittedAt);
        result.ok = result.error.ok();
        return std::move(result);
    };

    if (shuttingDown) {
        result.error = RenderError{RenderErrorCode::shutdown, "renderer shut down", false};
        return finish();
    }
    if (task.control && task.control->cancelRequested.load()) {
        result.error = RenderError{RenderErrorCode::cancelled, "request cancelled", false};
        return finish();
    }
    if (!task.raw.ok) {
        result.error = task.raw.error;
        return finish();
    }
    if (task.raw.svg.empty()) {
        result.error = RenderError{RenderErrorCode::render_failed,
                                   "renderer returned an empty SVG", false};
        return finish();
    }
    const std::size_t effectiveMaxOutput
        = task.request.limits.maxOutputBytes > 0
              ? std::min(config_.maxOutputBytes, task.request.limits.maxOutputBytes)
              : config_.maxOutputBytes;
    if (task.raw.svg.size() > effectiveMaxOutput) {
        result.error = RenderError{RenderErrorCode::result_too_large,
                                   "renderer output exceeds the size limit", false};
        return finish();
    }

    const auto postStarted = std::chrono::steady_clock::now();

    svg::Options svgOptions;
    svgOptions.foreground = task.request.theme.foreground;
    svgOptions.sanitize = config_.sanitize;
    svgOptions.maxInputBytes = effectiveMaxOutput;
    const svg::Result normalized = svg::normalize(task.raw.svg, svgOptions);
    *stats = normalized.dropped;
    if (!normalized.ok) {
        const RenderErrorCode code = normalized.errorCode == RenderErrorCode::none
                                         ? RenderErrorCode::internal
                                         : normalized.errorCode;
        result.error = RenderError{code, "cannot normalize renderer output: " + normalized.error,
                                   false};
        return finish();
    }
    result.svg = normalized.svg;

    if (task.request.raster.enabled) {
        if (rasterizer == nullptr) {
            result.error = RenderError{RenderErrorCode::raster_unavailable,
                                       "no raster backend is installed", false};
            return finish();
        }
        if (task.control && task.control->cancelRequested.load()) {
            result.error = RenderError{RenderErrorCode::cancelled, "request cancelled", false};
            return finish();
        }
        Bitmap bitmap;
        RenderError rasterError;
        if (!rasterizer->rasterize(result.svg, normalized.size.width, normalized.size.height,
                                    task.request.raster, &bitmap, &rasterError)) {
            result.error = rasterError;
            if (result.error.code == RenderErrorCode::none) {
                result.error.code = RenderErrorCode::raster_failed;
            }
            if (result.error.message.empty()) {
                result.error.message = "rasterization failed";
            }
            return finish();
        }
        result.bitmap = std::move(bitmap);
    }

    result.timing.postProcessMs
        = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - postStarted)
              .count();
    return finish();
}

void PostPipeline::deliver(JobHandle handle, RenderResult result, svg::SanitizeStats stats)
{
    if (sink_) {
        sink_(handle, std::move(result), stats);
    }
}

} // namespace renderloom::detail
