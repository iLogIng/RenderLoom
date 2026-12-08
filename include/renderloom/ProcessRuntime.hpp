#pragma once

#include <cstddef>
#include <memory>
#include <string>

#include "renderloom/Export.hpp"
#include "renderloom/Runtime.hpp"

namespace renderloom {

struct ProcessRuntimeConfig : RuntimeConfig {
    // qjs executable used for the worker processes.
    std::string qjsPath;
    // Renderer worker script, e.g. js/dist/mathjax-worker.mjs.
    std::string workerScriptPath;

    std::size_t cpuLimitSeconds = 60;
    std::size_t maxStderrLineBytes = 4096;
};

// Creates a runtime that runs one qjs child process per lane and speaks the
// internal NDJSON v1 protocol. Returns nullptr and fills `errorMessage` on
// invalid configuration. POSIX only.
RENDERLOOM_API std::unique_ptr<RuntimeEnv> createProcessRuntime(
    const ProcessRuntimeConfig& config,
    std::string* errorMessage = nullptr);

} // namespace renderloom
