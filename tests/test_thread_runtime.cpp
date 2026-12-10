#include "test_support.h"

#include "renderloom/Renderer.hpp"
#include "renderloom/ThreadRuntime.hpp"
#include "renderloom/Version.hpp"
#include "runtime_support.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

#if defined(RENDERLOOM_TEST_HAS_THREAD_RUNTIME)

using namespace renderloom;
using namespace testsupport;

namespace {

#if defined(RENDERLOOM_TEST_HAS_THREAD_RUNTIME)
constexpr bool kEnabled = true;
#else
constexpr bool kEnabled = false;
#endif

void testMathRender()
{
    std::string error;
    auto renderer = makeThreadRenderer({}, nullptr, &error);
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
    auto renderer = makeThreadRenderer({}, nullptr, &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    const auto result = renderer->renderSync(mermaidRequest("flowchart LR\n  A[Start] --> B[End]"));
    CHECK_MSG(result.ok, result.error.message);
    CHECK(result.svg.find("mermaid-flowchart") != std::string::npos);
    CHECK_EQ(result.rendererVersion, std::string(kMermaidVersion));
    renderer->shutdown();
}

void testCapabilities()
{
    RuntimeOptions options;
    options.lanes = 2;
    std::string error;
    auto runtime = threadRuntime(Kind::math, options, &error);
    CHECK_MSG(runtime != nullptr, error);
    if (!runtime) {
        return;
    }
    const auto capabilities = runtime->capabilities();
    CHECK(capabilities.isolation == RuntimeIsolation::thread);
    CHECK(!capabilities.hardCancel);
    CHECK(capabilities.memoryLimit);
    CHECK_EQ(capabilities.maxConcurrentJobs, 2u);
    CHECK_EQ(std::string(runtime->name()), std::string("thread"));
    CHECK(runtime->kind() == Kind::math);
    runtime->shutdown();
}

void testPerRequestOutputLimit()
{
    std::string error;
    auto renderer = makeThreadRenderer({}, nullptr, &error);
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
    auto renderer = makeThreadRenderer({}, nullptr, &error);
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

    RenderRequest comment = mathRequest("a = 1 \\\\ b = 2 % trailing");
    comment.wrapTopLevelLineBreaks = true;
    const auto commentResult = renderer->renderSync(comment);
    CHECK_MSG(commentResult.ok, commentResult.error.message);

    RenderRequest tagged = mathRequest("a = 1 \\\\ b = 2 \\tag{1}");
    tagged.wrapTopLevelLineBreaks = true;
    const auto taggedResult = renderer->renderSync(tagged);
    CHECK_MSG(taggedResult.ok, taggedResult.error.message);

    const auto inlinePlain = renderer->renderSync(
        mathRequest("a = 1 \\\\ b = 2", false));
    RenderRequest inlineWrapped = mathRequest("a = 1 \\\\ b = 2", false);
    inlineWrapped.wrapTopLevelLineBreaks = true;
    const auto inlineWrappedResult = renderer->renderSync(inlineWrapped);
    if (inlinePlain.ok && inlineWrappedResult.ok) {
        // SVG ids are allocated per conversion, so compare geometry rather than
        // bytes; the wrapper must not apply to inline math.
        CHECK(svgRootHeight(inlineWrappedResult.svg) == svgRootHeight(inlinePlain.svg));
    }
    renderer->shutdown();
}

struct DirectCompletion {
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    RuntimeResult result;
};

bool submitAndWait(RuntimeEnv& runtime, RenderRequest request, RuntimeResult* result)
{
    auto state = std::make_shared<DirectCompletion>();
    const JobHandle handle{0, 1};
    if (!runtime.submit(handle, std::move(request),
                        [state](JobHandle, RuntimeResult completion) {
                            std::lock_guard lock(state->mutex);
                            state->result = std::move(completion);
                            state->done = true;
                            state->cv.notify_one();
                        })) {
        return false;
    }

    std::unique_lock lock(state->mutex);
    if (!state->cv.wait_for(lock, std::chrono::seconds(30), [&]() { return state->done; })) {
        return false;
    }
    *result = state->result;
    return true;
}

std::unique_ptr<RuntimeEnv> makeBundleRuntime(std::string bundle, std::string* error)
{
    ThreadRuntimeConfig config;
    config.kind = Kind::math;
    config.lanes = 1;
    config.embeddedBundle = std::move(bundle);
    return createThreadRuntime(config, error);
}

void testBundleStartupFailure()
{
    std::string error;
    auto runtime = makeBundleRuntime("throw new Error('startup boom');", &error);
    CHECK_MSG(runtime != nullptr, error);
    if (!runtime) {
        return;
    }

    RuntimeResult result;
    CHECK(submitAndWait(*runtime, mathRequest("x"), &result));
    CHECK(!result.ok);
    CHECK(result.error.code == RenderErrorCode::js_startup_failed
          || result.error.code == RenderErrorCode::protocol_error);
    runtime->shutdown();
}

void testProtocolFailure()
{
    const std::string bundle = R"JS(
globalThis.__renderloomMeta = JSON.stringify({
  protocolVersion: 1,
  worker: 'mathjax',
  rendererVersion: 'test',
  capabilities: ['render'],
});
globalThis.__renderloomRequest = function () {
  globalThis.__renderloomEmit('not-json');
};
)JS";

    std::string error;
    auto runtime = makeBundleRuntime(bundle, &error);
    CHECK_MSG(runtime != nullptr, error);
    if (!runtime) {
        return;
    }

    RuntimeResult result;
    CHECK(submitAndWait(*runtime, mathRequest("x"), &result));
    CHECK(!result.ok);
    CHECK_EQ(static_cast<int>(result.error.code),
             static_cast<int>(RenderErrorCode::protocol_error));
    runtime->shutdown();
}

void testCancelRunning()
{
    const std::string bundle = R"JS(
globalThis.__renderloomMeta = JSON.stringify({
  protocolVersion: 1,
  worker: 'mathjax',
  rendererVersion: 'test',
  capabilities: ['render'],
});
globalThis.__renderloomRequest = function () {
  while (true) {}
};
)JS";

    std::string error;
    auto runtime = makeBundleRuntime(bundle, &error);
    CHECK_MSG(runtime != nullptr, error);
    if (!runtime) {
        return;
    }

    auto state = std::make_shared<DirectCompletion>();
    const JobHandle handle{0, 1};
    CHECK(runtime->submit(handle, mathRequest("x"),
                          [state](JobHandle, RuntimeResult completion) {
                              std::lock_guard lock(state->mutex);
                              state->result = std::move(completion);
                              state->done = true;
                              state->cv.notify_one();
                          }));

    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK(runtime->cancel(handle));

    std::unique_lock lock(state->mutex);
    CHECK(state->cv.wait_for(lock, std::chrono::seconds(30), [&]() { return state->done; }));
    if (state->done) {
        CHECK_EQ(static_cast<int>(state->result.error.code),
                 static_cast<int>(RenderErrorCode::cancelled));
    }
    runtime->shutdown();
}

void testShutdownWithPendingJobs()
{
    std::string error;
    auto renderer = makeThreadRenderer({}, nullptr, &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    std::atomic<int> completed{0};
    int accepted = 0;
    for (int i = 0; i < 20; ++i) {
        if (renderer->submit(mathRequest("x^2 + " + std::to_string(i)),
                             [&completed](JobHandle, RenderResult) { completed.fetch_add(1); })
            .valid()) {
            ++accepted;
        }
    }
    CHECK(accepted > 0);

    renderer->shutdown();
    CHECK_EQ(completed.load(), accepted);
}

void testTimeoutAndRecovery()
{
    std::string error;
    auto renderer = makeThreadRenderer({}, nullptr, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    RenderRequest slow = mathRequest("x^2 + y^2");
    slow.limits.timeout = std::chrono::milliseconds(1);
    const auto timedOut = renderer->renderSync(std::move(slow));
    CHECK(!timedOut.ok);
    CHECK_EQ(static_cast<int>(timedOut.error.code), static_cast<int>(RenderErrorCode::timeout));

    // The interrupted context is discarded; the next request gets a fresh one.
    const auto recovered = renderer->renderSync(mathRequest("y = x"));
    CHECK_MSG(recovered.ok, recovered.error.message);
    CHECK(recovered.svg.find("<svg") == 0);
    CHECK(renderer->stats().workerRestarts >= 1u);
    renderer->shutdown();
}

void testMemoryLimit()
{
    RuntimeOptions options;
    options.memoryBytes = 2ull * 1024 * 1024;

    std::string error;
    auto renderer = makeThreadRenderer(options, nullptr, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    const auto result = renderer->renderSync(mathRequest("x"));
    CHECK(!result.ok);
    const auto code = result.error.code;
    CHECK_MSG(code == RenderErrorCode::js_startup_failed || code == RenderErrorCode::memory_limit,
              std::string(toString(code)) + ": " + result.error.message);
    renderer->shutdown();

    auto healthy = makeThreadRenderer({}, nullptr, &error);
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
    auto renderer = makeThreadRenderer(RuntimeOptions{1, 64, 0, 0}, nullptr, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    std::mutex mutex;
    std::condition_variable cv;
    int finished = 0;
    int cancelled = 0;
    int succeeded = 0;

    auto callback = [&](JobHandle, RenderResult result) {
        std::lock_guard lock(mutex);
        ++finished;
        if (result.error.code == RenderErrorCode::cancelled) {
            ++cancelled;
        } else if (result.ok) {
            ++succeeded;
        }
        cv.notify_one();
    };

    const JobHandle first = renderer->submit(mathRequest("a^2"), callback);
    const JobHandle second = renderer->submit(mathRequest("b^2"), callback);
    CHECK(first.valid());
    CHECK(second.valid());
    CHECK(renderer->cancel(second));

    {
        std::unique_lock lock(mutex);
        cv.wait_for(lock, std::chrono::seconds(30), [&]() { return finished == 2; });
    }
    CHECK_EQ(finished, 2);
    CHECK_EQ(cancelled, 1);
    CHECK_EQ(succeeded, 1);
    renderer->shutdown();
}

void testHandleGeneration()
{
    std::string error;
    auto renderer = makeThreadRenderer({}, nullptr, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    // Capture the handle of an accepted job and wait for its completion.
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    JobHandle delivered;
    const JobHandle submitted = renderer->submit(
        mathRequest("x"), [&](JobHandle handle, RenderResult result) {
            std::lock_guard lock(mutex);
            CHECK(result.ok);
            delivered = handle;
            done = true;
            cv.notify_one();
        });
    CHECK(submitted.valid());
    {
        std::unique_lock lock(mutex);
        CHECK(cv.wait_for(lock, std::chrono::seconds(30), [&]() { return done; }));
    }

    // Delivered handles are stale: completion bumped the slot generation.
    CHECK(!renderer->cancel(submitted));
    CHECK(!renderer->cancel(delivered));

    // Reuse the same slots with new jobs; the old handle must stay harmless.
    for (int i = 0; i < 5; ++i) {
        const auto result = renderer->renderSync(mathRequest("y"));
        CHECK(result.ok);
    }
    CHECK(!renderer->cancel(delivered));
    renderer->shutdown();
}

} // namespace

int main()
{
    if (!kEnabled) {
        return skipTest("test_thread_runtime", "thread runtime component is not built");
    }
    if (!embeddedBundlesAvailable()) {
        return skipTest("test_thread_runtime", "embedded bundles are not built");
    }

    testMathRender();
    testMermaidRender();
    testCapabilities();
    testWrapTopLevelLineBreaks();
    testPerRequestOutputLimit();
    testBundleStartupFailure();
    testProtocolFailure();
    testCancelRunning();
    testShutdownWithPendingJobs();
    testTimeoutAndRecovery();
    testMemoryLimit();
    testCancel();
    testHandleGeneration();
    return testResult("test_thread_runtime");
}
#else

int main()
{
    return skipTest("test_thread_runtime", "thread runtime component is not built");
}

#endif
