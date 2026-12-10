#include "renderloom/ProcessRuntime.hpp"

#include <fstream>
#include <memory>
#include <string>
#include <utility>

#include "runtime/LanePool.hpp"
#include "runtime/process/ProcessEngine.hpp"

namespace renderloom {

namespace {

// Process-backed RuntimeEnv. Planned for removal with the thread-only change.
class ProcessRuntime final : public RuntimeEnv
{
public:
    explicit ProcessRuntime(ProcessRuntimeConfig config)
        : config_(std::move(config))
    {
        detail::LanePool::Config laneConfig;
        laneConfig.lanes = config_.lanes;
        laneConfig.maxQueue = config_.maxQueue;
        laneConfig.readyTimeout = config_.readyTimeout;
        laneConfig.log = config_.log;
        // Build one child-process engine per lane.
        laneConfig.makeEngine = [this]() -> std::unique_ptr<detail::JsEngine> {
            detail::ProcessEngine::Config engineConfig;
            engineConfig.qjsPath = config_.qjsPath;
            engineConfig.bundlePath = config_.workerScriptPath;
            engineConfig.workerName = std::string(workerName(config_.kind));
            engineConfig.expectedRendererVersion = config_.expectedRendererVersion;
            engineConfig.defaultTimeout = config_.requestTimeout;
            engineConfig.memoryLimitBytes = config_.memoryLimitBytes;
            engineConfig.cpuLimitSeconds = config_.cpuLimitSeconds;
            engineConfig.maxResponseBytes = config_.maxOutputBytes;
            engineConfig.maxStderrLineBytes = config_.maxStderrLineBytes;
            engineConfig.log = config_.log;
            // Each lane owns its own qjs child process.
            return std::make_unique<detail::ProcessEngine>(std::move(engineConfig));
        };
        pool_ = std::make_unique<detail::LanePool>(std::move(laneConfig));
        // Starts the lane threads.
        pool_->start();
    }

    ~ProcessRuntime() override { shutdown(); }

    [[nodiscard]] std::string_view name() const override { return "process"; }

    [[nodiscard]] Kind kind() const override { return config_.kind; }

    [[nodiscard]] RuntimeCapabilities capabilities() const override
    {
        RuntimeCapabilities capabilities;
        capabilities.isolation = RuntimeIsolation::process;
        capabilities.hardCancel = true;
        capabilities.memoryLimit = true;
        capabilities.maxConcurrentJobs = static_cast<std::uint32_t>(config_.lanes);
        return capabilities;
    }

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
    ProcessRuntimeConfig config_;
    std::unique_ptr<detail::LanePool> pool_;
};

bool validKind(Kind kind)
{
    return kind == Kind::math || kind == Kind::mermaid;
}

bool readableFile(const std::string& path)
{
    if (path.empty()) {
        return false;
    }
    std::ifstream stream(path, std::ios::binary);
    return stream.good();
}

} // namespace

std::unique_ptr<RuntimeEnv> createProcessRuntime(const ProcessRuntimeConfig& config,
                                                 std::string* errorMessage)
{
    if (errorMessage != nullptr) {
        errorMessage->clear();
    }
    const auto fail = [errorMessage](std::string message) {
        if (errorMessage != nullptr) {
            *errorMessage = std::move(message);
        }
        return std::unique_ptr<RuntimeEnv>{};
    };

    if (!validKind(config.kind)) {
        return fail("process runtime: invalid renderer kind");
    }
    if (config.lanes < 1) {
        return fail("process runtime: lanes must be at least 1");
    }
    if (config.maxQueue < 1) {
        return fail("process runtime: maxQueue must be at least 1");
    }
    if (config.qjsPath.empty()) {
        return fail("process runtime: qjsPath is empty");
    }
    if (!readableFile(config.workerScriptPath)) {
        return fail("process runtime: worker script is not readable: " + config.workerScriptPath);
    }
    return std::make_unique<ProcessRuntime>(config);
}

} // namespace renderloom
