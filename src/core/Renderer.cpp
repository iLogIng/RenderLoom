#include "renderloom/Renderer.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "core/JobTable.hpp"
#include "core/PostPipeline.hpp"
#include "core/SvgDocument.hpp"
#include "renderloom/Runtime.hpp"

namespace renderloom {

namespace svg = detail::svg;

namespace {

// 自since后已经过的毫秒时间
double elapsedMs(std::chrono::steady_clock::time_point since)
{
    return std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - since).count();
}

// 构造拒绝渲染回执
RenderResult makeRejectedResult(std::string message)
{
    RenderResult result;
    result.ok = false;
    result.error = RenderError{RenderErrorCode::internal, std::move(message), false};
    return result;
}

// 渲染器实现
class RendererImpl final : public Renderer
{
public:
    // 接收渲染器配置
    explicit RendererImpl(RendererConfig config)
        : config_(std::move(config))
    {
    }

    ~RendererImpl() override { shutdown(); }

    // 初始化
    bool initialize(std::string* errorMessage);

    // 提交渲染请求
    JobHandle submit(RenderRequest request, RenderCompletion callback) override;
    // 取消渲染流程
    bool cancel(JobHandle handle) override;
    // 取消所有渲染流程
    void cancelAll() override;
    // 停止渲染
    void shutdown() override;
    // 渲染器状态
    [[nodiscard]] RendererStats stats() const override;

private:
    // 注入应对math/mermaid任务的运行时环境
    [[nodiscard]] RuntimeEnv* runtimeFor(Kind kind) const;
    void onRuntimeResult(JobHandle handle, RuntimeResult raw);
    void onPostResult(JobHandle handle, RenderResult result, svg::SanitizeStats stats);
    void logSvgPolicy(const svg::SanitizeStats& stats) const;
    // 主调度函数
    void dispatcherMain();
    void log(std::string_view message) const;

    RendererConfig config_;
    std::unique_ptr<RuntimeEnv> mathRuntime_;
    std::unique_ptr<RuntimeEnv> mermaidRuntime_;
    detail::JobTable table_;
    std::unique_ptr<detail::PostPipeline> post_;

    std::atomic<bool> shuttingDown_{false};
    std::atomic<bool> shutdownStarted_{false};
    std::atomic<bool> shutdownComplete_{false};

    std::mutex completionMutex_;
    std::condition_variable completionCv_;
    struct CompletedItem {
        CompletedItem() = default;
        CompletedItem(JobHandle job, RenderResult&& renderResult, svg::SanitizeStats policyStats)
            : handle(job)
            , result(std::move(renderResult))
            , stats(policyStats)
        {
        }

        CompletedItem(const CompletedItem&) = delete;
        CompletedItem& operator=(const CompletedItem&) = delete;
        CompletedItem(CompletedItem&&) noexcept = default;
        CompletedItem& operator=(CompletedItem&&) noexcept = default;

        JobHandle handle;
        RenderResult result;
        svg::SanitizeStats stats;
    };
    std::deque<CompletedItem> completions_;
    bool stopDispatcher_ = false;
    std::thread dispatcher_;

    std::atomic<std::uint64_t> submitted_{0};
    std::atomic<std::uint64_t> completed_{0};
    std::atomic<std::uint64_t> failed_{0};
    std::atomic<std::uint64_t> cancelled_{0};
};

bool RendererImpl::initialize(std::string* errorMessage)
{
    if (!config_.mathRuntime || !config_.mermaidRuntime) {
        *errorMessage = "renderer config requires a math runtime and a mermaid runtime";
        return false;
    }
    if (config_.mathRuntime->kind() != Kind::math) {
        *errorMessage = "the math runtime instance serves the wrong renderer kind";
        return false;
    }
    if (config_.mermaidRuntime->kind() != Kind::mermaid) {
        *errorMessage = "the mermaid runtime instance serves the wrong renderer kind";
        return false;
    }

    mathRuntime_ = std::move(config_.mathRuntime);
    mermaidRuntime_ = std::move(config_.mermaidRuntime);

    int workers = config_.postProcessWorkers;
    if (workers <= 0) {
        const auto mathCapabilities = mathRuntime_->capabilities();
        const auto mermaidCapabilities = mermaidRuntime_->capabilities();
        workers = static_cast<int>(mathCapabilities.maxConcurrentJobs)
                  + static_cast<int>(mermaidCapabilities.maxConcurrentJobs);
    }
    if (workers < 1) {
        workers = 1;
    }
    if (workers > 32) {
        workers = 32;
    }

    detail::PostPipeline::Config postConfig;
    postConfig.workers = workers;
    postConfig.maxOutputBytes = config_.maxOutputBytes;
    postConfig.sanitize = config_.sanitizeSvg;
    postConfig.rasterizerFactory = config_.rasterizerFactory;

    post_ = std::make_unique<detail::PostPipeline>(
        std::move(postConfig),
        [this](JobHandle handle, RenderResult result, svg::SanitizeStats stats) {
            onPostResult(handle, std::move(result), stats);
        });
    post_->start();
    dispatcher_ = std::thread([this]() { dispatcherMain(); });
    return true;
}

RuntimeEnv* RendererImpl::runtimeFor(Kind kind) const
{
    return kind == Kind::math ? mathRuntime_.get() : mermaidRuntime_.get();
}

JobHandle RendererImpl::submit(RenderRequest request, RenderCompletion callback)
{
    if (shuttingDown_.load()) {
        return {};
    }

    RenderError validationError;
    if (!validateRequest(request, &validationError)) {
        log("rejected request: " + validationError.message);
        return {};
    }

    const Kind kind = request.kind;
    auto created = table_.create(kind, std::move(request));
    if (!created.handle.valid() || !created.value) {
        return {};
    }
    const JobHandle handle = created.handle;
    auto slot = std::move(created.value);
    slot->completion = std::move(callback);

    RuntimeEnv* runtime = runtimeFor(slot->kind);
    if (runtime == nullptr) {
        table_.release(handle);
        return {};
    }

    const bool accepted = runtime->submit(
        handle, slot->request,
        [this](JobHandle finished, RuntimeResult raw) {
            onRuntimeResult(finished, std::move(raw));
        });
    if (!accepted) {
        table_.release(handle);
        return {};
    }
    submitted_.fetch_add(1);
    return handle;
}

bool RendererImpl::cancel(JobHandle handle)
{
    auto slot = table_.lookup(handle);
    if (!slot) {
        return false;
    }
    if (slot->control->phase.load() == detail::JobControl::Phase::delivered) {
        return false;
    }
    slot->control->cancelRequested.store(true);
    if (RuntimeEnv* runtime = runtimeFor(slot->kind); runtime != nullptr) {
        runtime->cancel(handle);
    }
    return true;
}

void RendererImpl::cancelAll()
{
    for (const JobHandle handle : table_.aliveHandles()) {
        cancel(handle);
    }
}

void RendererImpl::onRuntimeResult(JobHandle handle, RuntimeResult raw)
{
    auto slot = table_.lookup(handle);
    if (!slot) {
        return;
    }
    slot->control->phase.store(detail::JobControl::Phase::postProcessing);

    if (!post_->submit(handle, std::move(slot->request), std::move(raw), slot->control,
                       slot->submittedAt)) {
        RenderResult result;
        result.ok = false;
        result.error = RenderError{RenderErrorCode::shutdown, "renderer shut down", false};
        result.timing.totalMs = elapsedMs(slot->submittedAt);
        onPostResult(handle, std::move(result), {});
    }
}

void RendererImpl::onPostResult(JobHandle handle,
                                 RenderResult result,
                                 svg::SanitizeStats stats)
{
    {
        std::lock_guard lock(completionMutex_);
        completions_.emplace_back(handle, std::move(result), stats);
    }
    completionCv_.notify_one();
}

// 主调度函数
void RendererImpl::dispatcherMain()
{
    while (true) {
        CompletedItem item;
        {
            std::unique_lock lock(completionMutex_);
            completionCv_.wait(lock, [this]() {
                return stopDispatcher_ || !completions_.empty();
            });
            if (completions_.empty()) {
                break;
            }
            item = std::move(completions_.front());
            completions_.pop_front();
        }

        auto slot = table_.lookup(item.handle);
        if (!slot) {
            continue;
        }

        logSvgPolicy(item.stats);
        RenderResult result = std::move(item.result);
        if (slot->control->cancelRequested.load() && result.error.ok()) {
            result.svg.clear();
            result.bitmap.reset();
            result.ok = false;
            result.error = RenderError{RenderErrorCode::cancelled, "request cancelled", false};
        }

        if (result.ok) {
            completed_.fetch_add(1);
        } else if (result.error.code == RenderErrorCode::cancelled) {
            cancelled_.fetch_add(1);
        } else {
            failed_.fetch_add(1);
        }

        slot->control->phase.store(detail::JobControl::Phase::delivered);
        RenderCompletion completion = std::move(slot->completion);
        table_.release(item.handle);

        if (completion) {
            try {
                completion(item.handle, std::move(result));
            } catch (...) {
                log("renderer completion callback threw an exception");
            }
        }
    }
}

void RendererImpl::shutdown()
{
    if (shutdownComplete_.load()) {
        return;
    }
    if (shutdownStarted_.exchange(true)) {
        while (!shutdownComplete_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return;
    }

    shuttingDown_.store(true);
    if (mathRuntime_) {
        mathRuntime_->shutdown();
    }
    if (mermaidRuntime_) {
        mermaidRuntime_->shutdown();
    }
    if (post_) {
        post_->shutdown();
    }

    {
        std::lock_guard lock(completionMutex_);
        stopDispatcher_ = true;
    }
    completionCv_.notify_all();
    if (dispatcher_.joinable()) {
        dispatcher_.join();
    }

    for (const JobHandle handle : table_.aliveHandles()) {
        log("releasing an accepted job without a result");
        table_.release(handle);
    }

    shutdownComplete_.store(true);
}

RendererStats RendererImpl::stats() const
{
    RendererStats stats;
    stats.submitted = submitted_.load();
    stats.completed = completed_.load();
    stats.failed = failed_.load();
    stats.cancelled = cancelled_.load();
    if (mathRuntime_) {
        const auto runtimeStats = mathRuntime_->stats();
        stats.workerStarts += runtimeStats.workerStarts;
        stats.workerRestarts += runtimeStats.workerRestarts;
    }
    if (mermaidRuntime_) {
        const auto runtimeStats = mermaidRuntime_->stats();
        stats.workerStarts += runtimeStats.workerStarts;
        stats.workerRestarts += runtimeStats.workerRestarts;
    }
    return stats;
}

void RendererImpl::log(std::string_view message) const
{
    if (config_.log && !message.empty()) {
        config_.log(message);
    }
}

void RendererImpl::logSvgPolicy(const svg::SanitizeStats& stats) const
{
    if (stats.empty()) {
        return;
    }
    const auto plural = [](std::size_t count, std::string_view singular, std::string_view many) {
        return std::to_string(count) + ' ' + (count == 1 ? singular : many).data();
    };
    std::string message = "svg policy: dropped " + plural(stats.droppedElements, "element", "elements")
                          + ", " + plural(stats.droppedAttributes, "attribute", "attributes")
                          + ", " + plural(stats.droppedUrls, "unsafe URL", "unsafe URLs");
    log(message);
}

} // namespace

Renderer::~Renderer() = default;

RenderResult Renderer::renderSync(RenderRequest request)
{
    RenderError validationError;
    if (!validateRequest(request, &validationError)) {
        RenderResult result;
        result.ok = false;
        result.error = validationError;
        return result;
    }

    struct Waiter {
        std::mutex mutex;
        std::condition_variable cv;
        bool done = false;
        RenderResult result;
    };
    auto waiter = std::make_shared<Waiter>();

    const JobHandle handle = submit(
        std::move(request), [waiter](JobHandle, RenderResult result) {
            std::lock_guard lock(waiter->mutex);
            waiter->result = std::move(result);
            waiter->done = true;
            waiter->cv.notify_one();
        });
    if (!handle.valid()) {
        return makeRejectedResult("renderer rejected the request (queue full or shutting down)");
    }

    std::unique_lock lock(waiter->mutex);
    waiter->cv.wait(lock, [&waiter]() { return waiter->done; });
    return waiter->result;
}

std::unique_ptr<Renderer> createRenderer(RendererConfig config, std::string* errorMessage)
{
    if (errorMessage != nullptr) {
        errorMessage->clear();
    }
    auto renderer = std::unique_ptr<RendererImpl>(new RendererImpl(std::move(config)));
    std::string error;
    if (!static_cast<RendererImpl*>(renderer.get())->initialize(&error)) {
        if (errorMessage != nullptr) {
            *errorMessage = error;
        }
        return nullptr;
    }
    return renderer;
}

} // namespace renderloom
