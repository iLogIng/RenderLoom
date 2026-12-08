#pragma once

#include <atomic>
#include <chrono>
#include <string>

#include "renderloom/types.h"

namespace renderloom::detail {

// Result of one renderer invocation, before host-side normalization.
struct RawRender {
    bool ok = false;
    std::string svg;
    RenderError error;
    std::string rendererVersion;
    long long elapsedMs = 0;
};

// One JavaScript execution host. A lane owns exactly one engine and runs one
// job at a time, so implementations do not need internal locking apart from
// interrupt(), which is called from another thread.
class LaneEngine
{
public:
    virtual ~LaneEngine() = default;

    [[nodiscard]] virtual const char* name() const = 0;

    // Prepares the execution host. Called lazily by the lane before the first
    // job and again after reset().
    virtual bool start(const std::chrono::milliseconds& readyTimeout, RenderError* error) = 0;

    // Renders one request. Must not throw. `cancel` is set by the host thread.
    virtual RawRender render(const RenderRequest& request, const std::atomic<bool>& cancel) = 0;

    // Aborts the job in flight. May be called from any thread. Idempotent.
    virtual void interrupt() = 0;

    // Releases the execution host after a crash, timeout or cancel. The lane
    // calls start() again before the next job.
    virtual void reset() = 0;

    virtual void shutdown() = 0;
};

} // namespace renderloom::detail
