#include "lane_pool.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace renderloom::detail {

namespace {

bool needsEngineReset(const RawRender& raw)
{
    switch (raw.error.code) {
    case ErrorCode::worker_crashed:
    case ErrorCode::timeout:
    case ErrorCode::resource_limit:
    case ErrorCode::protocol_error:
    case ErrorCode::cancelled:
        return true;
    default:
        return false;
    }
}

double elapsedMs(std::chrono::steady_clock::time_point since)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since)
        .count();
}

} // namespace

LanePool::LanePool(std::string kind, LanePoolConfig config, ResultSink sink)
    : kind_(std::move(kind))
    , config_(std::move(config))
    , sink_(std::move(sink))
{
    if (config_.lanes < 1) {
        config_.lanes = 1;
    }
    if (config_.maxQueue < 1) {
        config_.maxQueue = 1;
    }
}

LanePool::~LanePool()
{
    shutdown();
}

void LanePool::start()
{
    threads_.reserve(static_cast<std::size_t>(config_.lanes));
    for (int i = 0; i < config_.lanes; ++i) {
        threads_.emplace_back([this]() { laneMain(); });
    }
}

bool LanePool::submit(JobId id, RenderRequest request, std::shared_ptr<JobControl> control)
{
    Job job;
    job.id = id;
    job.request = std::move(request);
    job.control = std::move(control);
    job.submittedAt = std::chrono::steady_clock::now();

    {
        std::lock_guard lock(mutex_);
        if (stopping_) {
            return false;
        }
        if (static_cast<int>(queue_.size()) >= config_.maxQueue) {
            return false;
        }
        queue_.push_back(std::move(job));
    }
    cv_.notify_one();
    return true;
}

bool LanePool::cancel(JobId id)
{
    std::optional<Job> queuedJob;
    LaneEngine* runningEngine = nullptr;
    {
        std::lock_guard lock(mutex_);
        const auto queued = std::find_if(queue_.begin(), queue_.end(),
                                         [id](const Job& job) { return job.id == id; });
        if (queued != queue_.end()) {
            queued->control->cancelRequested.store(true);
            queued->control->phase.store(JobControl::Phase::finished);
            queuedJob = std::move(*queued);
            queue_.erase(queued);
        } else {
            const auto running = running_.find(id);
            if (running == running_.end()) {
                return false;
            }
            running->second.control->cancelRequested.store(true);
            runningEngine = running->second.engine;
        }
    }

    if (queuedJob) {
        deliver(id, makeErrorResult(ErrorCode::cancelled, "request cancelled",
                                    elapsedMs(queuedJob->submittedAt)));
        return true;
    }
    if (runningEngine != nullptr) {
        runningEngine->interrupt();
        return true;
    }
    return false;
}

void LanePool::cancelAll()
{
    std::vector<Job> cancelled;
    std::vector<LaneEngine*> engines;
    {
        std::lock_guard lock(mutex_);
        cancelled.assign(std::make_move_iterator(queue_.begin()),
                         std::make_move_iterator(queue_.end()));
        queue_.clear();
        for (auto& job : cancelled) {
            job.control->cancelRequested.store(true);
            job.control->phase.store(JobControl::Phase::finished);
        }
        for (const auto& [id, job] : running_) {
            job.control->cancelRequested.store(true);
            engines.push_back(job.engine);
        }
    }
    for (auto* engine : engines) {
        engine->interrupt();
    }
    for (const auto& job : cancelled) {
        deliver(job.id, makeErrorResult(ErrorCode::cancelled, "request cancelled",
                                        elapsedMs(job.submittedAt)));
    }
    cv_.notify_all();
}

void LanePool::shutdown()
{
    std::vector<Job> cancelled;
    std::vector<LaneEngine*> engines;
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        cancelled.assign(std::make_move_iterator(queue_.begin()),
                         std::make_move_iterator(queue_.end()));
        queue_.clear();
        for (auto& job : cancelled) {
            job.control->cancelRequested.store(true);
            job.control->phase.store(JobControl::Phase::finished);
        }
        for (const auto& [id, job] : running_) {
            job.control->cancelRequested.store(true);
            engines.push_back(job.engine);
        }
    }
    for (auto* engine : engines) {
        engine->interrupt();
    }
    for (const auto& job : cancelled) {
        deliver(job.id, makeErrorResult(ErrorCode::cancelled, "renderer shut down",
                                        elapsedMs(job.submittedAt)));
    }
    cv_.notify_all();
    for (auto& thread : threads_) {
        if (thread.joinable()) {
            thread.join();
        }
    }
    threads_.clear();
}

std::size_t LanePool::queuedCount() const
{
    std::lock_guard lock(mutex_);
    return queue_.size();
}

void LanePool::laneMain()
{
    std::unique_ptr<LaneEngine> engine = config_.makeEngine();
    std::unique_ptr<PostProcessor> post;
    if (config_.makePostProcessor) {
        post = config_.makePostProcessor();
    }
    bool started = false;

    while (true) {
        Job job;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                break;
            }
            job = std::move(queue_.front());
            queue_.pop_front();
            if (job.control->cancelRequested.load()) {
                job.control->phase.store(JobControl::Phase::finished);
                // Delivered after the lock is released.
            } else {
                job.control->phase.store(JobControl::Phase::running);
                running_[job.id] = RunningJob{engine.get(), job.control};
            }
        }

        if (job.control->cancelRequested.load()) {
            deliver(job.id,
                    makeErrorResult(ErrorCode::cancelled, "request cancelled",
                                    elapsedMs(job.submittedAt)));
            continue;
        }

        const double queueMs = elapsedMs(job.submittedAt);
        RawRender raw;

        if (!started) {
            RenderError startError;
            if (!engine->start(config_.readyTimeout, &startError)) {
                {
                    std::lock_guard lock(mutex_);
                    running_.erase(job.id);
                }
                job.control->phase.store(JobControl::Phase::finished);
                const ErrorCode code = startError.code == ErrorCode::none
                                           ? ErrorCode::runtime_unavailable
                                           : startError.code;
                deliver(job.id,
                        makeErrorResult(code,
                                        startError.message.empty() ? std::string("cannot start runtime")
                                                                   : startError.message,
                                        queueMs));
                continue;
            }
            started = true;
            workerStarts_.fetch_add(1);
        }

        if (!job.control->cancelRequested.load()) {
            raw = engine->render(job.request, job.control->cancelRequested);
        } else {
            raw.ok = false;
            raw.error = RenderError{ErrorCode::cancelled, "request cancelled", false};
        }

        const bool wasCancelled = job.control->cancelRequested.load();
        if (wasCancelled) {
            raw.ok = false;
            raw.error = RenderError{ErrorCode::cancelled, "request cancelled", false};
        } else if (!raw.ok && needsEngineReset(raw)) {
            engine->reset();
            started = false;
            workerRestarts_.fetch_add(1);
        }

        RenderResult result;
        if (post) {
            result = post->finish(job.request, std::move(raw), queueMs);
        } else {
            result.ok = raw.ok;
            result.svg = std::move(raw.svg);
            result.error = raw.error;
            result.rendererVersion = std::move(raw.rendererVersion);
            result.timing.queueMs = queueMs;
            result.timing.renderMs = static_cast<double>(raw.elapsedMs);
            result.timing.totalMs = queueMs + result.timing.renderMs;
        }

        {
            std::lock_guard lock(mutex_);
            running_.erase(job.id);
        }
        job.control->phase.store(JobControl::Phase::finished);
        deliver(job.id, std::move(result));
    }
}

void LanePool::deliver(JobId id, RenderResult result)
{
    if (sink_) {
        sink_(id, std::move(result));
    }
}

RenderResult LanePool::makeErrorResult(ErrorCode code, std::string message, double queueMs)
{
    RenderResult result;
    result.ok = false;
    result.error = RenderError{code, std::move(message), false};
    result.timing.queueMs = queueMs;
    result.timing.totalMs = queueMs;
    return result;
}

} // namespace renderloom::detail
