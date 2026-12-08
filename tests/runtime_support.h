#pragma once

// Assembly helpers shared by the runtime tests. Every helper mirrors how a host
// wires the library: explicit runtimes per kind, explicit raster factory.

#include "test_support.h"

#include "renderloom/LunaSvgRaster.hpp"
#include "renderloom/ProcessRuntime.hpp"
#include "renderloom/Renderer.hpp"
#include "renderloom/Raster.hpp"
#include "renderloom/ThreadRuntime.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace testsupport {

using renderloom::JobHandle;
using renderloom::Kind;
using renderloom::ProcessRuntimeConfig;
using renderloom::RenderRequest;
using renderloom::RenderResult;
using renderloom::createRenderer;
using renderloom::Renderer;
using renderloom::RendererConfig;
using renderloom::RuntimeEnv;
using renderloom::SvgRasterizer;
using renderloom::ThreadRuntimeConfig;

struct RuntimeOptions {
    int lanes = 1;
    int maxQueue = 64;
    int timeoutMs = 0;
    std::size_t memoryBytes = 0;
};

inline std::string distDirectory()
{
    return RENDERLOOM_TEST_DIST;
}

inline std::string fixture(const std::string& relative)
{
    return std::string(RENDERLOOM_TEST_FIXTURES) + "/" + relative;
}

inline bool workerBundlesAvailable()
{
    return fileExists(distDirectory() + "/mathjax-worker.mjs")
           && fileExists(distDirectory() + "/mermaid-worker.mjs");
}

inline bool embeddedBundlesAvailable()
{
    return fileExists(distDirectory() + "/mathjax-embed.mjs")
           && fileExists(distDirectory() + "/mermaid-embed.mjs");
}

inline std::string bundleName(Kind kind)
{
    return kind == Kind::math ? "mathjax" : "mermaid";
}

#if defined(RENDERLOOM_TEST_HAS_PROCESS_RUNTIME) && defined(RENDERLOOM_TEST_QJS)
inline std::unique_ptr<RuntimeEnv> processRuntime(Kind kind,
                                                  const RuntimeOptions& options,
                                                  std::string* error)
{
    ProcessRuntimeConfig config;
    config.kind = kind;
    config.lanes = options.lanes;
    config.maxQueue = options.maxQueue;
    config.qjsPath = RENDERLOOM_TEST_QJS;
    config.workerScriptPath
        = distDirectory() + "/" + bundleName(kind) + "-worker.mjs";
    if (options.timeoutMs > 0) {
        config.requestTimeout = std::chrono::milliseconds(options.timeoutMs);
    }
    if (options.memoryBytes > 0) {
        config.memoryLimitBytes = options.memoryBytes;
    }
    return createProcessRuntime(config, error);
}
#endif

#if defined(RENDERLOOM_TEST_HAS_THREAD_RUNTIME)
inline std::unique_ptr<RuntimeEnv> threadRuntime(Kind kind,
                                                 const RuntimeOptions& options,
                                                 std::string* error)
{
    ThreadRuntimeConfig config;
    config.kind = kind;
    config.lanes = options.lanes;
    config.maxQueue = options.maxQueue;
    config.embeddedBundle
        = readFile(distDirectory() + "/" + bundleName(kind) + "-embed.mjs");
    if (options.timeoutMs > 0) {
        config.requestTimeout = std::chrono::milliseconds(options.timeoutMs);
    }
    if (options.memoryBytes > 0) {
        config.memoryLimitBytes = options.memoryBytes;
    }
    return createThreadRuntime(config, error);
}
#endif


inline std::unique_ptr<Renderer> makeRenderer(
    std::unique_ptr<RuntimeEnv> math,
    std::unique_ptr<RuntimeEnv> mermaid,
    std::function<std::unique_ptr<SvgRasterizer>()> rasterizerFactory,
    std::string* error)
{
    RendererConfig config;
    config.mathRuntime = std::move(math);
    config.mermaidRuntime = std::move(mermaid);
    config.rasterizerFactory = std::move(rasterizerFactory);
    return createRenderer(std::move(config), error);
}

#if defined(RENDERLOOM_TEST_HAS_PROCESS_RUNTIME) && defined(RENDERLOOM_TEST_QJS)
inline std::unique_ptr<Renderer> makeProcessRenderer(
    const RuntimeOptions& options,
    std::function<std::unique_ptr<SvgRasterizer>()> rasterizerFactory,
    std::string* error)
{
    auto math = processRuntime(Kind::math, options, error);
    if (!math) {
        return nullptr;
    }
    auto mermaid = processRuntime(Kind::mermaid, options, error);
    if (!mermaid) {
        return nullptr;
    }
    return makeRenderer(std::move(math), std::move(mermaid), std::move(rasterizerFactory), error);
}
#endif

#if defined(RENDERLOOM_TEST_HAS_THREAD_RUNTIME)
inline std::unique_ptr<Renderer> makeThreadRenderer(
    const RuntimeOptions& options,
    std::function<std::unique_ptr<SvgRasterizer>()> rasterizerFactory,
    std::string* error)
{
    auto math = threadRuntime(Kind::math, options, error);
    if (!math) {
        return nullptr;
    }
    auto mermaid = threadRuntime(Kind::mermaid, options, error);
    if (!mermaid) {
        return nullptr;
    }
    return makeRenderer(std::move(math), std::move(mermaid), std::move(rasterizerFactory), error);
}
#endif

inline RenderRequest mathRequest(std::string source, bool display = true)
{
    RenderRequest request;
    request.kind = Kind::math;
    request.source = std::move(source);
    request.display = display;
    return request;
}

inline RenderRequest mermaidRequest(std::string source, std::string theme = "default")
{
    RenderRequest request;
    request.kind = Kind::mermaid;
    request.source = std::move(source);
    request.mermaidTheme.name = std::move(theme);
    return request;
}

#if defined(RENDERLOOM_TEST_HAS_PROCESS_RUNTIME) && defined(RENDERLOOM_TEST_QJS)
// Copies a test worker fixture over the mathjax worker slot and keeps the real
// mermaid worker, so a renderer can be assembled against faulty workers.
inline std::string makeWorkerDirectory(const std::string& name,
                                       const std::string& mathjaxWorkerFixture)
{
    const std::string directory = "renderloom-test-" + name;
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    copyFile(fixture("workers/" + mathjaxWorkerFixture), directory + "/mathjax-worker.mjs");
    copyFile(distDirectory() + "/mermaid-worker.mjs", directory + "/mermaid-worker.mjs");
    return directory;
}

inline std::unique_ptr<Renderer> makeProcessRendererWithScripts(
    const std::string& directory,
    const RuntimeOptions& options,
    std::string* error)
{
    ProcessRuntimeConfig math;
    math.kind = Kind::math;
    math.lanes = options.lanes;
    math.maxQueue = options.maxQueue;
    math.qjsPath = RENDERLOOM_TEST_QJS;
    math.workerScriptPath = directory + "/mathjax-worker.mjs";
    if (options.timeoutMs > 0) {
        math.requestTimeout = std::chrono::milliseconds(options.timeoutMs);
    }

    ProcessRuntimeConfig mermaid;
    mermaid.kind = Kind::mermaid;
    mermaid.lanes = options.lanes;
    mermaid.maxQueue = options.maxQueue;
    mermaid.qjsPath = RENDERLOOM_TEST_QJS;
    mermaid.workerScriptPath = directory + "/mermaid-worker.mjs";

    auto mathRuntime = createProcessRuntime(math, error);
    if (!mathRuntime) {
        return nullptr;
    }
    auto mermaidRuntime = createProcessRuntime(mermaid, error);
    if (!mermaidRuntime) {
        return nullptr;
    }
    return makeRenderer(std::move(mathRuntime), std::move(mermaidRuntime), nullptr, error);
}
#endif

} // namespace testsupport
