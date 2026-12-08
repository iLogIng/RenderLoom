#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>

#include "runtime/lane_engine.h"

namespace renderloom::detail {

struct ThreadEngineConfig {
    std::string bundleSource; // embedded runtime module (no qjs:std)
    std::string workerName;   // "mathjax" or "mermaid-full"
    std::chrono::milliseconds defaultTimeout{10000};
    std::size_t memoryLimitBytes = 192ull * 1024 * 1024;
    std::size_t stackSizeBytes = 4ull * 1024 * 1024;
    std::function<void(std::string_view)> log;
};

// Creates a lane engine that embeds QuickJS-ng and evaluates the renderer module
// in a private JSRuntime/JSContext. Returns nullptr when built without the
// embedded runtime.
std::unique_ptr<LaneEngine> createThreadEngine(ThreadEngineConfig config);

} // namespace renderloom::detail
