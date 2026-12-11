#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "renderloom/Capabilities.hpp"
#include "renderloom/Export.hpp"
#include "renderloom/Handle.hpp"
#include "renderloom/Types.hpp"

namespace renderloom {

struct RuntimeStats {
    std::uint64_t workerStarts = 0;
    std::uint64_t workerRestarts = 0;
};

struct RuntimeConfig {
    Kind kind = Kind::math;

    // Lanes owned by this runtime. One lane executes one job at a time.
    int lanes = 1;
    int maxQueue = 256;

    std::chrono::milliseconds readyTimeout{5000};
    // Applied when RenderRequest::limits.timeout is zero.
    std::chrono::milliseconds requestTimeout{10000};

    std::size_t memoryLimitBytes = 192ull * 1024 * 1024;
    std::size_t stackSizeBytes = 4ull * 1024 * 1024;
    std::size_t maxOutputBytes = 16ull * 1024 * 1024;

    // Optional: reject a worker whose ready message reports another version.
    std::string expectedRendererVersion;

    LogCallback log;
};

// Un-normalized output of one JavaScript renderer invocation. Only the renderer
// facade turns this into a RenderResult.
struct RuntimeResult {
    bool ok = false;
    std::string svg;
    RenderError error;
    std::string rendererVersion;
    double queueMs = 0.0;
    double renderMs = 0.0;
};

using RuntimeCompletion = std::function<void(JobHandle, RuntimeResult)>;

// One JavaScript execution environment for a single renderer kind.
//
// Ownership: the host creates a runtime and hands it to createRenderer(), which
// owns it from then on. Implementations guarantee that every accepted job (one
// for which submit() returned true) produces exactly one completion before
// shutdown() returns.
class RENDERLOOM_API RuntimeEnv
{
public:
    virtual ~RuntimeEnv();

    RuntimeEnv(const RuntimeEnv&) = delete;
    RuntimeEnv& operator=(const RuntimeEnv&) = delete;

    // Short diagnostic name. The built-in runtime reports "thread"; host-provided
    // runtimes may report their own name.
    [[nodiscard]] virtual std::string_view name() const = 0;

    // The renderer kind this runtime executes. The facade rejects a request
    // whose kind does not match.
    [[nodiscard]] virtual Kind kind() const = 0;

    [[nodiscard]] virtual RuntimeCapabilities capabilities() const = 0;

    // Returns false when the job is not accepted (queue full, shutting down);
    // no completion is delivered in that case.
    virtual bool submit(JobHandle handle,
                        const RenderRequest& request,
                        RuntimeCompletion completion) = 0;

    // Cancels a queued or running job. The completion still runs exactly once
    // and reports RenderErrorCode::cancelled.
    virtual bool cancel(JobHandle handle) = 0;

    virtual void cancelAll() = 0;

    // Cancels outstanding work and joins every worker. After it
    // returns no completion is invoked. Idempotent.
    virtual void shutdown() = 0;

    [[nodiscard]] virtual RuntimeStats stats() const = 0;

protected:
    RuntimeEnv() = default;
};

} // namespace renderloom
