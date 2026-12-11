#pragma once

// Assembly helpers shared by the runtime tests. Every helper mirrors how a host
// wires the library: explicit runtimes per kind, explicit raster factory.

#include "test_support.h"

#include "renderloom/LunaSvgRaster.hpp"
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

inline bool embeddedBundlesAvailable()
{
    return fileExists(distDirectory() + "/mathjax-embed.mjs")
           && fileExists(distDirectory() + "/mermaid-embed.mjs");
}

inline std::string bundleName(Kind kind)
{
    return kind == Kind::math ? "mathjax" : "mermaid";
}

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


} // namespace testsupport
