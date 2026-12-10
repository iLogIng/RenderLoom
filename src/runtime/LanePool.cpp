#include "runtime/LanePool.hpp"

#include <algorithm>
#include <utility>

namespace renderloom::detail {

namespace {

std::uint64_t handleKey(JobHandle handle)
{
    return (static_cast<std::uint64_t>(handle.index) << 32)
           | static_cast<std::uint64_t>(handle.generation);
}

bool needsRestart(RenderErrorCode code)
{
    switch (code) {
    case RenderErrorCode::runtime_crashed:
    case RenderErrorCode::timeout:
    case RenderErrorCode::memory_limit:
    case RenderErrorCode::protocol_error:
    case RenderErrorCode::cancelled:
    case RenderErrorCode::shutdown:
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

RuntimeResult makeErrorResult(RenderErrorCode code, std::string message, double queueMs)
{
    RuntimeResult result;
    result.ok = false;
    result.error = RenderError{code, std::move(message), false};
    result.queueMs = queueMs;
    return result;
}

} // namespace

LanePool::LanePool(Config config)
    : config_(std::move(config))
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

bool LanePool::submit(JobHandle handle,
                      RenderRequest request,
                      std::chrono::steady_clock::time_point submittedAt,
                      RuntimeCompletion completion)
{
    Job job;
    job.handle = handle;
    job.request = std::move(request);
    job.submittedAt = submittedAt;
    job.cancel = std::make_shared<std::atomic<bool>>(false);
    job.completion = std::move(completion);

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

bool LanePool::cancel(JobHandle handle)
{
    Job queuedJob;
    bool foundQueued = false;
    JsEngine* runningEngine = nullptr;
    {
        std::lock_guard lock(mutex_);
        const auto it = std::find_if(queue_.begin(), queue_.end(),
                                     [&handle](const Job& job) { return job.handle == handle; });
        if (it != queue_.end()) {
            queuedJob = std::move(*it);
            queue_.erase(it);
            foundQueued = true;
        } else {
            const auto running = running_.find(handleKey(handle));
            if (running == running_.end()) {
                return false;
            }
            running->second.cancel->store(true);
            runningEngine = running->second.engine;
        }
    }

    if (foundQueued) {
        deliver(queuedJob.completion, handle,
                makeErrorResult(RenderErrorCode::cancelled, "request cancelled",
                                elapsedMs(queuedJob.submittedAt)));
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
    std::vector<JsEngine*> engines;
    {
        std::lock_guard lock(mutex_);
        cancelled.assign(std::make_move_iterator(queue_.begin()),
                         std::make_move_iterator(queue_.end()));
        queue_.clear();
        for (const auto& [key, running] : running_) {
            (void)key;
            running.cancel->store(true);
            engines.push_back(running.engine);
        }
    }
    for (auto* engine : engines) {
        engine->interrupt();
    }
    for (auto& job : cancelled) {
        deliver(job.completion, job.handle,
                makeErrorResult(RenderErrorCode::cancelled, "request cancelled",
                                elapsedMs(job.submittedAt)));
    }
    cv_.notify_all();
}

// Stops the lanes and completes every accepted job before returning.
void LanePool::shutdown()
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

    std::vector<Job> cancelled;
    std::vector<JsEngine*> engines;
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        cancelled.assign(std::make_move_iterator(queue_.begin()),
                         std::make_move_iterator(queue_.end()));
        queue_.clear();
        for (const auto& [key, running] : running_) {
            (void)key;
            running.cancel->store(true);
            engines.push_back(running.engine);
        }
    }
    for (auto* engine : engines) {
        engine->interrupt();
    }
    for (auto& job : cancelled) {
        deliver(job.completion, job.handle,
                makeErrorResult(RenderErrorCode::shutdown, "renderer shut down",
                                elapsedMs(job.submittedAt)));
    }
    cv_.notify_all();
    for (auto& thread : threads_) {
        if (thread.joinable()) {
            thread.join();
        }
    }
    threads_.clear();

    std::lock_guard lock(shutdownMutex_);
    shutdownFinished_ = true;
    shutdownCv_.notify_all();
}

std::size_t LanePool::queuedCount() const
{
    std::lock_guard lock(mutex_);
    return queue_.size();
}

RuntimeStats LanePool::stats() const
{
    RuntimeStats stats;
    stats.workerStarts = workerStarts_.load();
    stats.workerRestarts = workerRestarts_.load();
    return stats;
}

void LanePool::laneMain()
{
    std::unique_ptr<JsEngine> engine = config_.makeEngine();
    bool started = false;

    while (true) {
        Job job;
        bool cancelledBeforeStart = false;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                break;
            }
            job = std::move(queue_.front());
            queue_.pop_front();
            if (job.cancel->load()) {
                cancelledBeforeStart = true;
            } else {
                running_[handleKey(job.handle)]
                    = RunningJob{engine.get(), job.cancel, job.completion};
            }
        }

        if (cancelledBeforeStart) {
            deliver(job.completion, job.handle,
                    makeErrorResult(RenderErrorCode::cancelled, "request cancelled",
                                    elapsedMs(job.submittedAt)));
            continue;
        }

        const double queueMs = elapsedMs(job.submittedAt);
        RuntimeResult result;

        // 未启动
        if (!started) {
            RenderError startError;
            if (!engine->start(config_.readyTimeout, &startError)) {
                {
                    std::lock_guard lock(mutex_);
                    running_.erase(handleKey(job.handle));
                }
                const RenderErrorCode code =
                    startError.code == RenderErrorCode::none
                        ? RenderErrorCode::js_startup_failed
                        : startError.code;
                deliver(job.completion, job.handle,
                        makeErrorResult(
                            code,
                            startError.message.empty()
                                ? std::string("cannot start runtime")
                                : startError.message,
                            queueMs));
                continue;
            }
            started = true;
            workerStarts_.fetch_add(1);
        }

        // 引擎运行结果
        EngineResult engineResult;
        if (!job.cancel->load()) {
            engineResult = engine->render(job.request, *job.cancel);
        } else {
            engineResult.ok = false;
            engineResult.error
                = RenderError{RenderErrorCode::cancelled, "request cancelled", false};
        }

        const bool wasCancelled = job.cancel->load();
        // 任务被取消
        if (wasCancelled) {
            engineResult.ok = false;
            engineResult.error
                = RenderError{RenderErrorCode::cancelled, "request cancelled", false};
            engine->reset();
            started = false;
        } else if (!engineResult.ok && needsRestart(engineResult.error.code)) {
            // 引擎响应不正常且需要重启
            engine->reset();
            started = false;
            workerRestarts_.fetch_add(1);
        }

        // 结果
        result.svg = std::move(engineResult.svg);       // 接收的 svg 文本渲染结果
        result.queueMs = queueMs;                       // 队列等待时间
        result.renderMs = static_cast<double>(engineResult.elapsedMs);
        result.ok = engineResult.ok;
        result.error = std::move(engineResult.error);
        result.rendererVersion = std::move(engineResult.rendererVersion);

        {
            std::lock_guard lock(mutex_);
            // 按任务句柄清理任务
            running_.erase(handleKey(job.handle));
        }
        deliver(job.completion, job.handle, std::move(result));
    }
}

void LanePool::deliver(RuntimeCompletion& completion, JobHandle handle, RuntimeResult result)
{
    if (completion) {
        completion(handle, std::move(result));
    }
}

} // namespace renderloom::detail
