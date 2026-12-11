#include "renderloom/ThreadRuntime.hpp"

#include <atomic>
#include <memory>
#include <string>
#include <utility>

#include "runtime/LanePool.hpp"
#include "runtime/thread/QuickJsEngine.hpp"

namespace renderloom {

namespace {

// Thread-backed RuntimeEnv using embedded QuickJS-ng.
class ThreadRuntime final : public RuntimeEnv
{
public:
    explicit ThreadRuntime(ThreadRuntimeConfig config)
        : config_(std::move(config))
    {
        detail::LanePool::Config laneConfig;
        laneConfig.lanes = config_.lanes;
        laneConfig.maxQueue = config_.maxQueue;
        laneConfig.readyTimeout = config_.readyTimeout;
        laneConfig.log = config_.log;
        // The bundle is large and read-only; every lane shares one copy.
        auto bundle = std::make_shared<const std::string>(std::move(config_.embeddedBundle));
        // Build one embedded engine per lane.
        laneConfig.makeEngine = [this, bundle]() -> std::unique_ptr<detail::JsEngine> {
            detail::QuickJsEngineConfig engineConfig;
            engineConfig.bundleSource = bundle;
            engineConfig.workerName = std::string(workerName(config_.kind));
            engineConfig.expectedRendererVersion = config_.expectedRendererVersion;
            engineConfig.defaultTimeout = config_.requestTimeout;
            engineConfig.memoryLimitBytes = config_.memoryLimitBytes;
            engineConfig.stackSizeBytes = config_.stackSizeBytes;
            engineConfig.log = config_.log;
            // Each lane owns its own QuickJS engine.
            return std::make_unique<detail::QuickJsEngine>(std::move(engineConfig));
        };
        pool_ = std::make_unique<detail::LanePool>(std::move(laneConfig));
        // Starts the lane threads.
        pool_->start();
    }

    ~ThreadRuntime() override { shutdown(); }

    [[nodiscard]] std::string_view name() const override { return "thread"; }

    [[nodiscard]] Kind kind() const override { return config_.kind; }

    [[nodiscard]] RuntimeCapabilities capabilities() const override
    {
        RuntimeCapabilities capabilities;
        capabilities.isolation = RuntimeIsolation::thread;
        capabilities.hardCancel = false;
        capabilities.memoryLimit = true;
        capabilities.maxConcurrentJobs = static_cast<std::uint32_t>(config_.lanes);
        return capabilities;
    }

    // Submits a render request to the lane pool.
    bool submit(JobHandle handle,
                const RenderRequest& request,
                RuntimeCompletion completion) override
    {
        if (request.kind != config_.kind) {
            return false;
        }
        return pool_->submit(handle, request, std::chrono::steady_clock::now(),
                             std::move(completion));
    }

    bool cancel(JobHandle handle) override { return pool_->cancel(handle); }

    void cancelAll() override { pool_->cancelAll(); }

    void shutdown() override { pool_->shutdown(); }

    [[nodiscard]] RuntimeStats stats() const override { return pool_->stats(); }

private:
    ThreadRuntimeConfig config_;
    std::unique_ptr<detail::LanePool> pool_;
};

// Only math and mermaid requests are valid for this runtime.
bool validKind(Kind kind)
{
    return kind == Kind::math || kind == Kind::mermaid;
}

} // namespace

// Creates a thread runtime backed by QuickJS-ng.
std::unique_ptr<RuntimeEnv> createThreadRuntime(const ThreadRuntimeConfig& config,
                                                std::string* errorMessage)
{
    if (errorMessage != nullptr) {
        errorMessage->clear();
    }
    // Returns nullptr and fills errorMessage on invalid configuration.
    const auto fail = [errorMessage](std::string message) {
        if (errorMessage != nullptr) {
            *errorMessage = std::move(message);
        }
        return std::unique_ptr<RuntimeEnv>{};
    };

    if (!validKind(config.kind)) {
        return fail("thread runtime: invalid renderer kind");
    }
    if (config.lanes < 1) {
        return fail("thread runtime: lanes must be at least 1");
    }
    if (config.maxQueue < 1) {
        return fail("thread runtime: maxQueue must be at least 1");
    }
    if (config.embeddedBundle.empty()) {
        return fail("thread runtime: embeddedBundle is empty");
    }
#if !defined(RENDERLOOM_HAS_QUICKJS)
    return fail("thread runtime: this build has no embedded QuickJS runtime");
#else
    return std::make_unique<ThreadRuntime>(config);
#endif
}

} // namespace renderloom
