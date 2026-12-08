#include "renderloom/renderer.h"

#include <atomic>
#include <cstdio>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "renderloom/raster.h"
#include "runtime/lane_pool.h"
#include "runtime/process/process_engine.h"
#include "runtime/thread/thread_engine.h"
#include "svg/svg_document.h"

namespace renderloom {

namespace {

constexpr std::size_t kDefaultMaxOutputBytes = 16u * 1024 * 1024;

RenderResult makeErrorResult(ErrorCode code, std::string message)
{
    RenderResult result;
    result.ok = false;
    result.error = RenderError{code, std::move(message), false};
    return result;
}

bool readFile(const std::string& path, std::string* contents, std::string* error)
{
    FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        *error = "cannot open " + path;
        return false;
    }
    std::string data;
    char buffer[65536];
    while (true) {
        const std::size_t size = std::fread(buffer, 1, sizeof(buffer), file);
        if (size > 0) {
            data.append(buffer, size);
        }
        if (size < sizeof(buffer)) {
            if (std::ferror(file) != 0) {
                std::fclose(file);
                *error = "cannot read " + path;
                return false;
            }
            break;
        }
    }
    std::fclose(file);
    *contents = std::move(data);
    return true;
}

std::string joinPath(std::string_view directory, std::string_view name)
{
    std::string path(directory);
    if (!path.empty() && path.back() != '/' && path.back() != '\\') {
        path += '/';
    }
    path += name;
    return path;
}

bool fileExists(const std::string& path)
{
    std::string ignored;
    std::string error;
    return readFile(path, &ignored, &error);
}

// Normalizes renderer output and, when requested, rasterizes it. One instance
// lives on each worker lane, so the rasterizer needs no locking.
class DefaultPostProcessor final : public detail::PostProcessor
{
public:
    DefaultPostProcessor(bool sanitize, RasterBackend backend, std::size_t maxOutputBytes)
        : sanitize_(sanitize)
        , backend_(backend)
        , maxOutputBytes_(maxOutputBytes)
    {
        if (backend_ != RasterBackend::none) {
            rasterizer_ = createRasterizer(backend_);
        }
    }

    RenderResult finish(const RenderRequest& request,
                        detail::RawRender raw,
                        double queueMs) override
    {
        RenderResult result;
        result.rendererVersion = raw.rendererVersion;
        result.timing.queueMs = queueMs;
        result.timing.renderMs = static_cast<double>(raw.elapsedMs);
        result.ok = raw.ok;
        result.error = raw.error;

        if (!raw.ok) {
            result.timing.totalMs = queueMs + result.timing.renderMs;
            return result;
        }

        if (raw.svg.empty()) {
            result.ok = false;
            result.error = RenderError{ErrorCode::render_failed,
                                       "renderer returned an empty SVG", false};
            result.timing.totalMs = queueMs + result.timing.renderMs;
            return result;
        }
        if (raw.svg.size() > maxOutputBytes_) {
            result.ok = false;
            result.error = RenderError{ErrorCode::result_too_large,
                                       "renderer output exceeds the size limit", false};
            result.timing.totalMs = queueMs + result.timing.renderMs;
            return result;
        }

        const auto postStarted = std::chrono::steady_clock::now();

        svg::Options svgOptions;
        svgOptions.foreground = request.theme.foreground;
        svgOptions.sanitize = sanitize_;
        const svg::Result normalized = svg::normalize(raw.svg, svgOptions);
        if (!normalized.ok) {
            result.ok = false;
            result.error = RenderError{ErrorCode::internal,
                                       "cannot normalize renderer output: " + normalized.error,
                                       false};
            result.timing.totalMs = queueMs + result.timing.renderMs;
            return result;
        }
        result.svg = normalized.svg;

        if (request.raster.enabled) {
            if (!rasterizer_) {
                result.ok = false;
                result.error = RenderError{ErrorCode::runtime_unavailable,
                                           "no raster backend is installed", false};
            } else {
                Bitmap bitmap;
                RenderError rasterError;
                if (!rasterizer_->rasterize(result.svg, normalized.size.width,
                                            normalized.size.height, request.raster, &bitmap,
                                            &rasterError)) {
                    result.ok = false;
                    result.error = rasterError;
                } else {
                    result.bitmap = std::move(bitmap);
                }
            }
        }

        result.timing.postProcessMs
            = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()
                                                        - postStarted)
                  .count();
        result.timing.totalMs = queueMs + result.timing.renderMs + result.timing.postProcessMs;
        return result;
    }

private:
    bool sanitize_ = true;
    RasterBackend backend_ = RasterBackend::none;
    std::size_t maxOutputBytes_ = kDefaultMaxOutputBytes;
    std::unique_ptr<SvgRasterizer> rasterizer_;
};

} // namespace

struct Renderer::Impl {
    struct JobRecord {
        Kind kind = Kind::math;
        std::shared_ptr<detail::JobControl> control;
    };

    struct SyncWaiter {
        std::mutex mutex;
        std::condition_variable cv;
        bool done = false;
        RenderResult result;
    };

    RendererOptions options;
    RasterBackend rasterBackend = RasterBackend::none;

    std::atomic<std::uint64_t> nextJobId{1};
    std::atomic<std::uint64_t> submitted{0};
    std::atomic<std::uint64_t> completed{0};
    std::atomic<std::uint64_t> failed{0};
    std::atomic<std::uint64_t> cancelled{0};
    std::atomic<bool> shuttingDown{false};
    std::atomic<bool> shutdownComplete{false};

    std::mutex jobsMutex;
    std::unordered_map<JobId, JobRecord> jobs;

    std::mutex callbacksMutex;
    std::unordered_map<JobId, CompletionCallback> callbacks;

    std::mutex completionMutex;
    std::condition_variable completionCv;
    std::deque<std::pair<JobId, RenderResult>> completions;
    bool stopDispatcher = false;

    std::unique_ptr<detail::LanePool> mathPool;
    std::unique_ptr<detail::LanePool> mermaidPool;
    std::thread dispatcher;

    std::string mathRendererVersion;
    std::string mermaidRendererVersion;

    void enqueueCompletion(JobId id, RenderResult result);
    void dispatcherMain();
    void deliver(JobId id, RenderResult result);
    std::unique_ptr<detail::LaneEngine> makeEngine(Kind kind);
    void log(std::string_view message) const;
};

void Renderer::Impl::log(std::string_view message) const
{
    if (options.log) {
        options.log(message);
    }
}

void Renderer::Impl::enqueueCompletion(JobId id, RenderResult result)
{
    {
        std::lock_guard lock(completionMutex);
        completions.emplace_back(id, std::move(result));
    }
    completionCv.notify_one();
}

void Renderer::Impl::dispatcherMain()
{
    while (true) {
        std::pair<JobId, RenderResult> item;
        {
            std::unique_lock lock(completionMutex);
            completionCv.wait(lock, [this]() { return stopDispatcher || !completions.empty(); });
            if (completions.empty()) {
                break;
            }
            item = std::move(completions.front());
            completions.pop_front();
        }
        deliver(item.first, std::move(item.second));
    }
}

void Renderer::Impl::deliver(JobId id, RenderResult result)
{
    CompletionCallback callback;
    {
        std::lock_guard lock(callbacksMutex);
        const auto it = callbacks.find(id);
        if (it != callbacks.end()) {
            callback = std::move(it->second);
            callbacks.erase(it);
        }
    }
    {
        std::lock_guard lock(jobsMutex);
        jobs.erase(id);
    }

    if (result.ok) {
        completed.fetch_add(1);
    } else if (result.error.code == ErrorCode::cancelled) {
        cancelled.fetch_add(1);
    } else {
        failed.fetch_add(1);
    }

    if (callback) {
        try {
            callback(id, std::move(result));
        } catch (...) {
            log("renderer completion callback threw an exception");
        }
    }
}

std::unique_ptr<detail::LaneEngine> Renderer::Impl::makeEngine(Kind kind)
{
    if (options.runtime == RuntimeKind::thread) {
        detail::ThreadEngineConfig config;
        config.bundleSource
            = kind == Kind::math ? options.mathEmbeddedBundle : options.mermaidEmbeddedBundle;
        config.workerName = kind == Kind::math ? "mathjax" : "mermaid-full";
        config.defaultTimeout = kind == Kind::math ? options.mathTimeout : options.mermaidTimeout;
        config.memoryLimitBytes = options.memoryLimitBytes;
        config.stackSizeBytes = options.stackSizeBytes;
        config.log = options.log;
        return detail::createThreadEngine(std::move(config));
    }

    detail::ProcessEngine::Config config;
    config.qjsPath = options.qjsPath;
    config.bundlePath
        = joinPath(options.workerBundleDirectory,
                   kind == Kind::math ? "mathjax-worker.mjs" : "mermaid-worker.mjs");
    config.workerName = kind == Kind::math ? "mathjax" : "mermaid-full";
    config.defaultTimeout = kind == Kind::math ? options.mathTimeout : options.mermaidTimeout;
    config.memoryLimitBytes = options.memoryLimitBytes;
    config.maxResponseBytes = options.maxOutputBytes;
    config.log = options.log;
    return std::make_unique<detail::ProcessEngine>(std::move(config));
}

Renderer::Renderer()
    : impl_(std::make_unique<Impl>())
{
}

Renderer::~Renderer()
{
    shutdown();
}

std::unique_ptr<Renderer> Renderer::create(const RendererOptions& options, std::string* errorMessage)
{
    errorMessage->clear();

    if (options.mathWorkers < 1 || options.mermaidWorkers < 1) {
        *errorMessage = "worker counts must be at least 1";
        return nullptr;
    }
    if (options.maxQueuePerKind < 1) {
        *errorMessage = "maxQueuePerKind must be at least 1";
        return nullptr;
    }

    if (options.runtime == RuntimeKind::process) {
        if (options.qjsPath.empty()) {
            *errorMessage = "process runtime requires RendererOptions::qjsPath";
            return nullptr;
        }
        if (options.workerBundleDirectory.empty()) {
            *errorMessage = "process runtime requires RendererOptions::workerBundleDirectory";
            return nullptr;
        }
        for (const char* name : {"mathjax-worker.mjs", "mermaid-worker.mjs"}) {
            const std::string path = joinPath(options.workerBundleDirectory, name);
            if (!fileExists(path)) {
                *errorMessage = "worker bundle not found: " + path;
                return nullptr;
            }
        }
    } else {
        if (!isThreadRuntimeAvailable()) {
            *errorMessage = "this build has no embedded QuickJS runtime";
            return nullptr;
        }
        if (options.mathEmbeddedBundle.empty()) {
            *errorMessage = "thread runtime requires RendererOptions::mathEmbeddedBundle";
            return nullptr;
        }
        if (options.mermaidEmbeddedBundle.empty()) {
            *errorMessage = "thread runtime requires RendererOptions::mermaidEmbeddedBundle";
            return nullptr;
        }
    }

    RasterBackend backend = options.rasterBackend;
    if (backend == RasterBackend::none) {
        const auto backends = availableRasterBackends();
        backend = backends.empty() ? RasterBackend::none : backends.front();
    } else if (createRasterizer(backend) == nullptr) {
        *errorMessage = "requested raster backend is not installed";
        return nullptr;
    }

    auto renderer = std::unique_ptr<Renderer>(new Renderer());
    Impl& impl = *renderer->impl_;
    impl.options = options;
    impl.rasterBackend = backend;

    const std::size_t maxOutputBytes = options.maxOutputBytes > 0
                                           ? options.maxOutputBytes
                                           : kDefaultMaxOutputBytes;

    for (Kind kind : {Kind::math, Kind::mermaid}) {
        detail::LanePoolConfig config;
        config.lanes = kind == Kind::math ? options.mathWorkers : options.mermaidWorkers;
        config.maxQueue = options.maxQueuePerKind;
        config.readyTimeout = options.readyTimeout;
        config.log = options.log;
        config.makeEngine = [&impl, kind]() { return impl.makeEngine(kind); };
        config.makePostProcessor = [backend, maxOutputBytes]() {
            return std::make_unique<DefaultPostProcessor>(true, backend, maxOutputBytes);
        };

        auto sink = [&impl](JobId id, RenderResult result) {
            impl.enqueueCompletion(id, std::move(result));
        };
        const std::string name = kind == Kind::math ? "math" : "mermaid";
        auto pool = std::make_unique<detail::LanePool>(name, std::move(config), std::move(sink));
        if (kind == Kind::math) {
            impl.mathPool = std::move(pool);
        } else {
            impl.mermaidPool = std::move(pool);
        }
    }

    impl.mathPool->start();
    impl.mermaidPool->start();
    impl.dispatcher = std::thread([&impl]() { impl.dispatcherMain(); });
    return renderer;
}

JobId Renderer::submit(RenderRequest request, CompletionCallback callback)
{
    Impl& impl = *impl_;
    if (impl.shuttingDown.load()) {
        return kInvalidJobId;
    }

    RenderError validationError;
    if (!validateRequest(request, &validationError)) {
        if (impl.options.log) {
            impl.options.log("rejected request: " + validationError.message);
        }
        return kInvalidJobId;
    }

    auto control = std::make_shared<detail::JobControl>();
    const JobId id = impl.nextJobId.fetch_add(1);
    {
        std::lock_guard lock(impl.callbacksMutex);
        impl.callbacks.emplace(id, std::move(callback));
    }
    {
        std::lock_guard lock(impl.jobsMutex);
        impl.jobs.emplace(id, Impl::JobRecord{request.kind, control});
    }

    detail::LanePool* pool = request.kind == Kind::math ? impl.mathPool.get()
                                                        : impl.mermaidPool.get();
    const bool accepted = pool->submit(id, std::move(request), control);
    if (!accepted) {
        std::lock_guard lock(impl.callbacksMutex);
        impl.callbacks.erase(id);
        std::lock_guard jobsLock(impl.jobsMutex);
        impl.jobs.erase(id);
        return kInvalidJobId;
    }
    impl.submitted.fetch_add(1);
    return id;
}

bool Renderer::cancel(JobId id)
{
    Impl& impl = *impl_;
    std::shared_ptr<detail::JobControl> control;
    Kind kind = Kind::math;
    {
        std::lock_guard lock(impl.jobsMutex);
        const auto it = impl.jobs.find(id);
        if (it == impl.jobs.end()) {
            return false;
        }
        control = it->second.control;
        kind = it->second.kind;
    }
    control->cancelRequested.store(true);
    detail::LanePool* pool = kind == Kind::math ? impl.mathPool.get() : impl.mermaidPool.get();
    return pool->cancel(id);
}

void Renderer::cancelAll()
{
    Impl& impl = *impl_;
    std::vector<JobId> ids;
    {
        std::lock_guard lock(impl.jobsMutex);
        ids.reserve(impl.jobs.size());
        for (const auto& [id, record] : impl.jobs) {
            (void)record;
            ids.push_back(id);
        }
    }
    for (const JobId id : ids) {
        cancel(id);
    }
}

RenderResult Renderer::renderSync(RenderRequest request)
{
    RenderError validationError;
    if (!validateRequest(request, &validationError)) {
        RenderResult result;
        result.ok = false;
        result.error = validationError;
        return result;
    }

    auto waiter = std::make_shared<Impl::SyncWaiter>();
    const JobId id = submit(std::move(request), [waiter](JobId, RenderResult result) {
        std::lock_guard lock(waiter->mutex);
        waiter->result = std::move(result);
        waiter->done = true;
        waiter->cv.notify_one();
    });
    if (id == kInvalidJobId) {
        return makeErrorResult(ErrorCode::runtime_unavailable,
                               "renderer rejected the request (shutting down or queue full)");
    }

    std::unique_lock lock(waiter->mutex);
    waiter->cv.wait(lock, [&waiter]() { return waiter->done; });
    return waiter->result;
}

void Renderer::shutdown()
{
    Impl& impl = *impl_;
    if (impl.shutdownComplete.load()) {
        return;
    }
    if (impl.shuttingDown.exchange(true)) {
        // Another thread is shutting down; wait for it to finish.
        while (!impl.shutdownComplete.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return;
    }

    if (impl.mathPool) {
        impl.mathPool->shutdown();
    }
    if (impl.mermaidPool) {
        impl.mermaidPool->shutdown();
    }

    {
        std::lock_guard lock(impl.completionMutex);
        impl.stopDispatcher = true;
    }
    impl.completionCv.notify_all();
    if (impl.dispatcher.joinable()) {
        impl.dispatcher.join();
    }

    {
        std::lock_guard lock(impl.callbacksMutex);
        impl.callbacks.clear();
    }
    {
        std::lock_guard lock(impl.jobsMutex);
        impl.jobs.clear();
    }
    impl.shutdownComplete.store(true);
}

RendererStats Renderer::stats() const
{
    const Impl& impl = *impl_;
    RendererStats stats;
    stats.submitted = impl.submitted.load();
    stats.completed = impl.completed.load();
    stats.failed = impl.failed.load();
    stats.cancelled = impl.cancelled.load();
    stats.workerStarts = (impl.mathPool ? impl.mathPool->workerStarts() : 0)
                         + (impl.mermaidPool ? impl.mermaidPool->workerStarts() : 0);
    stats.workerRestarts = (impl.mathPool ? impl.mathPool->workerRestarts() : 0)
                           + (impl.mermaidPool ? impl.mermaidPool->workerRestarts() : 0);
    return stats;
}

RuntimeKind Renderer::runtimeKind() const
{
    return impl_->options.runtime;
}

RasterBackend Renderer::rasterBackend() const
{
    return impl_->rasterBackend;
}

bool isThreadRuntimeAvailable()
{
#if defined(RENDERLOOM_HAS_QUICKJS)
    return true;
#else
    return false;
#endif
}

} // namespace renderloom
