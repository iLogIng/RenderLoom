#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "renderloom/export.h"
#include "renderloom/raster.h"
#include "renderloom/types.h"

namespace renderloom {

using JobId = std::uint64_t;
inline constexpr JobId kInvalidJobId = 0;

// Invoked exactly once per accepted job on the renderer's completion thread.
// Callbacks are serialized; a callback must not destroy the renderer.
using CompletionCallback = std::function<void(JobId, RenderResult)>;

enum class RuntimeKind {
    // One qjs child process per worker: desktop default, crash isolation.
    process,
    // Embedded QuickJS-ng per worker thread: no process spawn, mobile friendly.
    thread,
};

RENDERLOOM_API std::string_view toString(RuntimeKind kind);

struct RendererOptions {
    RuntimeKind runtime = RuntimeKind::process;

    // --- process runtime ---------------------------------------------------
    std::string qjsPath;
    // Directory containing mathjax-worker.mjs and mermaid-worker.mjs.
    std::string workerBundleDirectory;

    // --- thread runtime ----------------------------------------------------
    // Module source of the embedded bundles. The host supplies the text so the
    // library never has to know about files, assets or package layouts.
    std::string mathEmbeddedBundle;
    std::string mermaidEmbeddedBundle;

    // --- scheduling --------------------------------------------------------
    int mathWorkers = 1;
    int mermaidWorkers = 1;
    int maxQueuePerKind = 256;

    // Per-kind request defaults when Limits::timeout is unset.
    std::chrono::milliseconds mathTimeout{10000};
    std::chrono::milliseconds mermaidTimeout{15000};
    std::chrono::milliseconds readyTimeout{5000};
    std::chrono::milliseconds shutdownGrace{1000};

    // --- resources ---------------------------------------------------------
    // JS heap cap for the thread runtime, RLIMIT_AS for the process runtime.
    std::size_t memoryLimitBytes = 192ull * 1024 * 1024;
    std::size_t stackSizeBytes = 4ull * 1024 * 1024;
    std::size_t maxSourceBytes = 256ull * 1024;
    std::size_t maxOutputBytes = 16ull * 1024 * 1024;

    // --- raster ------------------------------------------------------------
    // Bitmap backends are opt-in adapters installed with install*Rasterizer().
    // RasterBackend::none selects the first installed backend; when none is
    // installed, raster requests fail with runtime_unavailable and SVG-only
    // requests keep working.
    RasterBackend rasterBackend = RasterBackend::none; // none = auto

    // Diagnostic log sink. May be called from any worker thread.
    std::function<void(std::string_view)> log;
};

// True when this build embeds QuickJS-ng and can run the thread runtime.
RENDERLOOM_API bool isThreadRuntimeAvailable();

struct RendererStats {
    std::uint64_t submitted = 0;
    std::uint64_t completed = 0;
    std::uint64_t failed = 0;
    std::uint64_t cancelled = 0;
    std::uint64_t workerStarts = 0;
    std::uint64_t workerRestarts = 0;
};

// A renderer owns two worker lanes (math, mermaid). Jobs are accepted
// asynchronously, executed with bounded concurrency, and results are delivered
// through a single completion thread. All methods are thread-safe except
// destruction.
class RENDERLOOM_API Renderer
{
public:
    // Returns nullptr and fills `errorMessage` when the configuration is
    // incomplete (for example a thread runtime without embedded bundles).
    static std::unique_ptr<Renderer> create(const RendererOptions& options,
                                            std::string* errorMessage);

    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // Returns kInvalidJobId when the request is rejected; `callback` is then
    // never invoked. Otherwise the callback runs exactly once.
    JobId submit(RenderRequest request, CompletionCallback callback);

    // Cancels a queued or running job. Returns false when the job is unknown or
    // already finished.
    bool cancel(JobId id);

    // Cancels every job currently known to the renderer.
    void cancelAll();

    // Blocks until the job completes. Bypasses the completion thread.
    RenderResult renderSync(RenderRequest request);

    // Cancels outstanding work, joins all worker threads and child processes.
    // Idempotent. No callback runs after this returns.
    void shutdown();

    [[nodiscard]] RendererStats stats() const;
    [[nodiscard]] RuntimeKind runtimeKind() const;
    [[nodiscard]] RasterBackend rasterBackend() const;

private:
    Renderer();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace renderloom
