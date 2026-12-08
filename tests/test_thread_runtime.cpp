#include "test_support.h"

#include "renderloom/renderer.h"
#include "renderloom/version.h"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>

using namespace renderloom;

namespace {

bool bundlesAvailable()
{
    return fileExists(std::string(RENDERLOOM_TEST_DIST) + "/mathjax-embed.mjs")
           && fileExists(std::string(RENDERLOOM_TEST_DIST) + "/mermaid-embed.mjs");
}

RendererOptions baseOptions(int workers = 1, int timeoutMs = 0)
{
    RendererOptions options;
    options.runtime = RuntimeKind::thread;
    options.mathEmbeddedBundle = readFile(std::string(RENDERLOOM_TEST_DIST) + "/mathjax-embed.mjs");
    options.mermaidEmbeddedBundle
        = readFile(std::string(RENDERLOOM_TEST_DIST) + "/mermaid-embed.mjs");
    options.mathWorkers = workers;
    options.mermaidWorkers = workers;
    options.maxQueuePerKind = 64;
    if (timeoutMs > 0) {
        options.mathTimeout = std::chrono::milliseconds(timeoutMs);
        options.mermaidTimeout = std::chrono::milliseconds(timeoutMs);
    }
    return options;
}

RenderRequest mathRequest(std::string source)
{
    RenderRequest request;
    request.kind = Kind::math;
    request.source = std::move(source);
    return request;
}

RenderRequest mermaidRequest(std::string source)
{
    RenderRequest request;
    request.kind = Kind::mermaid;
    request.source = std::move(source);
    request.mermaidTheme.name = "default";
    return request;
}

void testMathRender()
{
    std::string error;
    auto renderer = Renderer::create(baseOptions(), &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    const auto result = renderer->renderSync(mathRequest("\\frac{a}{b} + \\sqrt{c}"));
    CHECK_MSG(result.ok, result.error.message);
    CHECK(result.svg.find("<svg") == 0);
    CHECK(result.svg.find("currentColor") == std::string::npos);
    CHECK_EQ(result.rendererVersion, std::string(kMathJaxVersion));
    renderer->shutdown();
}

void testMermaidRender()
{
    std::string error;
    auto renderer = Renderer::create(baseOptions(), &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    const auto result = renderer->renderSync(
        mermaidRequest("flowchart LR\n  A[Start] --> B[End]"));
    CHECK_MSG(result.ok, result.error.message);
    CHECK(result.svg.find("mermaid-flowchart") != std::string::npos);
    CHECK_EQ(result.rendererVersion, std::string(kMermaidVersion));
    renderer->shutdown();
}

void testTimeoutAndRecovery()
{
    std::string error;
    auto renderer = Renderer::create(baseOptions(), &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    RenderRequest slow = mathRequest("x^2 + y^2");
    slow.limits.timeout = std::chrono::milliseconds(1);
    const auto timedOut = renderer->renderSync(std::move(slow));
    CHECK(!timedOut.ok);
    CHECK_EQ(static_cast<int>(timedOut.error.code), static_cast<int>(ErrorCode::timeout));

    // The interrupted context is discarded; the next request gets a fresh one.
    const auto recovered = renderer->renderSync(mathRequest("y = x"));
    CHECK_MSG(recovered.ok, recovered.error.message);
    CHECK(recovered.svg.find("<svg") == 0);
    CHECK(renderer->stats().workerRestarts >= 1u);
    renderer->shutdown();
}

void testMemoryLimit()
{
    RendererOptions options = baseOptions();
    options.memoryLimitBytes = 2ull * 1024 * 1024;
    std::string error;
    auto renderer = Renderer::create(options, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    const auto result = renderer->renderSync(mathRequest("x"));
    CHECK(!result.ok);
    const auto code = result.error.code;
    CHECK_MSG(code == ErrorCode::runtime_unavailable || code == ErrorCode::resource_limit,
              std::string(toString(code)) + ": " + result.error.message);
    renderer->shutdown();

    // A renderer with the default limit is unaffected: limits are per runtime.
    auto healthy = Renderer::create(baseOptions(), &error);
    CHECK(healthy != nullptr);
    if (healthy) {
        const auto ok = healthy->renderSync(mathRequest("x"));
        CHECK(ok.ok);
        healthy->shutdown();
    }
}

void testCancel()
{
    std::string error;
    auto renderer = Renderer::create(baseOptions(1), &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    std::mutex mutex;
    std::condition_variable cv;
    int finished = 0;
    int cancelled = 0;
    int succeeded = 0;

    auto callback = [&](JobId, RenderResult result) {
        std::lock_guard lock(mutex);
        ++finished;
        if (result.error.code == ErrorCode::cancelled) {
            ++cancelled;
        } else if (result.ok) {
            ++succeeded;
        }
        cv.notify_one();
    };

    const JobId first = renderer->submit(mathRequest("a^2"), callback);
    const JobId second = renderer->submit(mathRequest("b^2"), callback);
    CHECK(first != kInvalidJobId);
    CHECK(second != kInvalidJobId);
    renderer->cancel(second);

    {
        std::unique_lock lock(mutex);
        cv.wait_for(lock, std::chrono::seconds(30), [&]() { return finished == 2; });
    }
    CHECK_EQ(finished, 2);
    CHECK_EQ(cancelled, 1);
    CHECK_EQ(succeeded, 1);
    renderer->shutdown();
}

} // namespace

int main()
{
    if (!isThreadRuntimeAvailable()) {
        return skipTest("test_thread_runtime", "no embedded QuickJS runtime in this build");
    }
    if (!bundlesAvailable()) {
        return skipTest("test_thread_runtime", "embedded bundles are not built");
    }

    testMathRender();
    testMermaidRender();
    testTimeoutAndRecovery();
    testMemoryLimit();
    testCancel();
    return testResult("test_thread_runtime");
}
