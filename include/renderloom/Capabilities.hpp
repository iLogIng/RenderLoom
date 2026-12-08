#pragma once

#include <string_view>

#include "renderloom/Export.hpp"

namespace renderloom {

enum class RuntimeIsolation {
    process,
    thread,
};

RENDERLOOM_API std::string_view toString(RuntimeIsolation isolation);

// What a runtime guarantees. The two shipped backends are not interchangeable,
// and hosts must be able to see that instead of assuming parity.
struct RuntimeCapabilities {
    RuntimeIsolation isolation = RuntimeIsolation::thread;
    // Process runtimes can kill the execution host; thread runtimes can only
    // interrupt JavaScript cooperatively.
    bool hardCancel = false;
    // JavaScript heap limit (thread) or address-space limit (process).
    bool memoryLimit = false;
    // Configured number of lanes.
    std::uint32_t maxConcurrentJobs = 1;
};

} // namespace renderloom
