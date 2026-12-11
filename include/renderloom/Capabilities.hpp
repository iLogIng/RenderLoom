#pragma once

#include <string_view>

#include "renderloom/Export.hpp"

namespace renderloom {

enum class RuntimeIsolation {
    process,
    thread,
};

RENDERLOOM_API std::string_view toString(RuntimeIsolation isolation);

// What a runtime guarantees. The repository ships only the in-process thread
// runtime; hosts may provide their own RuntimeEnv (for example an IPC proxy) and
// report different capabilities.
struct RuntimeCapabilities {
    RuntimeIsolation isolation = RuntimeIsolation::thread;
    // True only when the runtime can terminate its execution host; the built-in
    // thread runtime can only interrupt JavaScript cooperatively.
    bool hardCancel = false;
    // True when the runtime enforces its memoryLimitBytes.
    bool memoryLimit = false;
    // Configured number of lanes.
    std::uint32_t maxConcurrentJobs = 1;
};

} // namespace renderloom
