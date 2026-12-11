#pragma once

#include <memory>
#include <string>

#include "renderloom/Export.hpp"
#include "renderloom/Raster.hpp"
#include "renderloom/Runtime.hpp"

namespace renderloom {

// 渲染器状态
struct RendererStats {
    std::uint64_t submitted = 0;
    std::uint64_t completed = 0;
    std::uint64_t failed = 0;
    std::uint64_t cancelled = 0;
    std::uint64_t workerStarts = 0;
    std::uint64_t workerRestarts = 0;
};

using RenderCompletion = std::function<void(JobHandle, RenderResult)>;

// Assembly record: the host injects one runtime per renderer kind and an
// optional rasterizer factory. No global registry or service locator is
// involved; every dependency is explicit.
struct RendererConfig {
    std::unique_ptr<RuntimeEnv> mathRuntime;
    std::unique_ptr<RuntimeEnv> mermaidRuntime;

    // Called once per post-processing worker. May be empty, in which case
    // bitmap requests fail with RenderErrorCode::raster_unavailable and SVG
    // requests keep working.
    std::function<std::unique_ptr<SvgRasterizer>()> rasterizerFactory;

    // Dedicated workers for SVG normalization and rasterization. Zero derives
    // the count from the runtime capabilities.
    int postProcessWorkers = 0;

    std::size_t maxOutputBytes = 16ull * 1024 * 1024;
    // Applies the renderer-output SVG policy. Parsing and normalization still
    // run when false; raw bytes are not preserved.
    bool sanitizeSvg = true;

    // Policy summaries are emitted on the completion thread as one aggregate
    // line per render; no SVG content is included.
    LogCallback log;
};

// Host-facing facade. Owns both runtimes and every worker thread.
//
// Threading contract:
//   - submit()/cancel()/cancelAll()/stats() are thread-safe;
//   - completion callbacks run on a single completion thread, never during
//     submit() and never concurrently with each other;
//   - renderSync() blocks the caller and must not be called from a completion
//     callback;
//   - shutdown() blocks until workers and child processes are gone, may be
//     called more than once, and must not be called from a completion callback.
class RENDERLOOM_API Renderer
{
public:
    virtual ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // Returns an invalid handle when the request is rejected; `callback` is
    // then never invoked. An accepted job invokes its callback exactly once.
    virtual JobHandle submit(RenderRequest request, RenderCompletion callback) = 0;

    // Returns false for unknown, stale or already delivered handles.
    virtual bool cancel(JobHandle handle) = 0;

    virtual void cancelAll() = 0;

    virtual void shutdown() = 0;

    [[nodiscard]] virtual RendererStats stats() const = 0;

    // Blocking convenience wrapper around submit(). Defined by the facade;
    // implemented on top of the virtual interface.
    RenderResult renderSync(RenderRequest request);

protected:
    Renderer() = default;
};

// Returns nullptr and fills `errorMessage` when the configuration is
// incomplete (for example a missing runtime or a null bundle).
RENDERLOOM_API std::unique_ptr<Renderer> createRenderer(RendererConfig config,
                                                        std::string* errorMessage = nullptr);

} // namespace renderloom
