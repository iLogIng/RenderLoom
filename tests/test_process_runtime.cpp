#include "test_support.h"

#include "renderloom/ProcessRuntime.hpp"
#include "renderloom/Renderer.hpp"
#include "renderloom/Version.hpp"
#include "runtime_support.h"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

#if defined(RENDERLOOM_TEST_HAS_PROCESS_RUNTIME) && defined(RENDERLOOM_TEST_QJS)

using namespace renderloom;
using namespace testsupport;

namespace {

#if defined(RENDERLOOM_TEST_HAS_PROCESS_RUNTIME) && defined(RENDERLOOM_TEST_QJS)
constexpr bool kEnabled = true;
#else
constexpr bool kEnabled = false;
#endif

void testMathRender()
{
    std::string error;
    auto renderer = makeProcessRenderer({}, nullptr, &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    const auto result = renderer->renderSync(mathRequest(readFile(fixture("math/quadratic.tex"))));
    CHECK_MSG(result.ok, result.error.message);
    CHECK(result.svg.find("<svg") == 0);
    CHECK(result.svg.find("width=\"") != std::string::npos);
    CHECK(result.svg.find("currentColor") == std::string::npos);
    CHECK_EQ(result.rendererVersion, std::string(kMathJaxVersion));
    CHECK(result.timing.renderMs >= 0.0);
    renderer->shutdown();

    const auto stats = renderer->stats();
    CHECK_EQ(stats.submitted, 1u);
    CHECK_EQ(stats.completed, 1u);
    CHECK_EQ(stats.workerStarts, 1u);
}

void testMermaidRender()
{
    std::string error;
    auto renderer = makeProcessRenderer({}, nullptr, &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    const auto result = renderer->renderSync(
        mermaidRequest(readFile(fixture("mermaid/flowchart.mmd"))));
    CHECK_MSG(result.ok, result.error.message);
    CHECK(result.svg.find("mermaid-flowchart") != std::string::npos);
    CHECK(result.svg.find("width=\"100%\"") == std::string::npos);
    CHECK_EQ(result.rendererVersion, std::string(kMermaidVersion));

    const auto dark = renderer->renderSync(
        mermaidRequest(readFile(fixture("mermaid/flowchart.mmd")), "dark"));
    CHECK_MSG(dark.ok, dark.error.message);
    CHECK(dark.svg != result.svg);
    renderer->shutdown();
}

void testInvalidRequests()
{
    std::string error;
    auto renderer = makeProcessRenderer({}, nullptr, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    const auto empty = renderer->renderSync(mathRequest(""));
    CHECK(!empty.ok);
    CHECK_EQ(static_cast<int>(empty.error.code), static_cast<int>(RenderErrorCode::invalid_request));

    const auto badTheme = renderer->renderSync(mermaidRequest("flowchart LR\nA-->B", "bogus"));
    CHECK(!badTheme.ok);
    CHECK_EQ(static_cast<int>(badTheme.error.code),
             static_cast<int>(RenderErrorCode::invalid_request));

    RenderRequest oversized = mathRequest("0123456789");
    oversized.limits.maxSourceBytes = 4;
    const auto tooLarge = renderer->renderSync(std::move(oversized));
    CHECK(!tooLarge.ok);
    CHECK_EQ(static_cast<int>(tooLarge.error.code),
             static_cast<int>(RenderErrorCode::source_too_large));

    CHECK_EQ(renderer->submit(mathRequest(""), [](JobHandle, RenderResult) {}), JobHandle{});
    renderer->shutdown();
}

void testPerRequestOutputLimit()
{
    std::string error;
    auto renderer = makeProcessRenderer({}, nullptr, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    RenderRequest request = mathRequest("x^2 + y^2");
    request.limits.maxOutputBytes = 32;
    const auto result = renderer->renderSync(std::move(request));
    CHECK(!result.ok);
    CHECK_EQ(static_cast<int>(result.error.code),
             static_cast<int>(RenderErrorCode::result_too_large));
    renderer->shutdown();
}

void testWrapTopLevelLineBreaks()
{
    std::string error;
    auto renderer = makeProcessRenderer({}, nullptr, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    RenderRequest plain = mathRequest("a = 1 \\\\ b = 2");
    const auto plainResult = renderer->renderSync(plain);
    CHECK_MSG(plainResult.ok, plainResult.error.message);

    RenderRequest wrapped = plain;
    wrapped.wrapTopLevelLineBreaks = true;
    const auto wrappedResult = renderer->renderSync(wrapped);
    CHECK_MSG(wrappedResult.ok, wrappedResult.error.message);

    if (plainResult.ok && wrappedResult.ok) {
        CHECK(wrappedResult.svg != plainResult.svg);
        CHECK(svgRootHeight(wrappedResult.svg) > svgRootHeight(plainResult.svg) * 1.5);
    }
    renderer->shutdown();
}

void testAsyncSubmit()
{
    std::string error;
    auto renderer = makeProcessRenderer({}, nullptr, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    RenderResult received;
    JobHandle receivedHandle;

    const JobHandle handle = renderer->submit(
        mathRequest("x^2 + y^2 = z^2"), [&](JobHandle job, RenderResult result) {
            std::lock_guard lock(mutex);
            receivedHandle = job;
            received = std::move(result);
            done = true;
            cv.notify_one();
        });
    CHECK(handle.valid());

    {
        std::unique_lock lock(mutex);
        CHECK(cv.wait_for(lock, std::chrono::seconds(30), [&]() { return done; }));
    }
    CHECK(received.ok);
    CHECK(received.svg.find("<svg") == 0);
    CHECK(receivedHandle == handle);
    CHECK(!renderer->cancel(handle)); // delivered handles are stale
    renderer->shutdown();
}

void testTimeout()
{
    const std::string directory = makeWorkerDirectory("hang", "worker_hang_mathjax.mjs");
    std::string error;
    auto renderer = makeProcessRendererWithScripts(directory, RuntimeOptions{1, 64, 300, 0}, &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    const auto start = std::chrono::steady_clock::now();
    const auto result = renderer->renderSync(mathRequest("x"));
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - start)
                             .count();
    CHECK(!result.ok);
    CHECK_EQ(static_cast<int>(result.error.code), static_cast<int>(RenderErrorCode::timeout));
    CHECK(elapsed < 5000);

    // The worker is restarted after a timeout, so the next job times out again
    // instead of waiting on a wedged process.
    const auto second = renderer->renderSync(mathRequest("x"));
    CHECK(!second.ok);
    CHECK_EQ(static_cast<int>(second.error.code), static_cast<int>(RenderErrorCode::timeout));
    CHECK(renderer->stats().workerRestarts >= 1u);
    renderer->shutdown();
}

void testCrash()
{
    const std::string directory = makeWorkerDirectory("crash", "worker_crash_mathjax.mjs");
    std::string error;
    auto renderer = makeProcessRendererWithScripts(directory, RuntimeOptions{}, &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    const auto result = renderer->renderSync(mathRequest("x"));
    CHECK(!result.ok);
    CHECK_EQ(static_cast<int>(result.error.code),
             static_cast<int>(RenderErrorCode::runtime_crashed));
    CHECK(result.error.message.find("exited") != std::string::npos);
    renderer->shutdown();
}

void testProtocolMismatch()
{
    const std::string directory = makeWorkerDirectory("badready", "worker_bad_ready.mjs");
    std::string error;
    auto renderer = makeProcessRendererWithScripts(directory, RuntimeOptions{}, &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    const auto result = renderer->renderSync(mathRequest("x"));
    CHECK(!result.ok);
    CHECK_EQ(static_cast<int>(result.error.code),
             static_cast<int>(RenderErrorCode::protocol_error));
    renderer->shutdown();
}

void testMissingConfiguration()
{
    std::string error;
    RendererConfig config;
    auto renderer = createRenderer(std::move(config), &error);
    CHECK(renderer == nullptr);
    CHECK(!error.empty());

    ProcessRuntimeConfig bad;
    bad.kind = Kind::math;
    bad.qjsPath = "/bin/true";
    bad.workerScriptPath = "/nonexistent-worker.mjs";
    CHECK(createProcessRuntime(bad, &error) == nullptr);
    CHECK(error.find("not readable") != std::string::npos);
}

} // namespace

int main()
{
    if (!kEnabled) {
        return skipTest("test_process_runtime",
                        "process runtime component or qjs executable is not built");
    }
    if (!workerBundlesAvailable()) {
        return skipTest("test_process_runtime", "renderer bundles are not built");
    }

    testMathRender();
    testMermaidRender();
    testInvalidRequests();
    testAsyncSubmit();
    testWrapTopLevelLineBreaks();
    testPerRequestOutputLimit();
    testTimeout();
    testCrash();
    testProtocolMismatch();
    testMissingConfiguration();
    return testResult("test_process_runtime");
}
#else

int main()
{
    return skipTest("test_process_runtime", "process runtime component or qjs is not built");
}

#endif
