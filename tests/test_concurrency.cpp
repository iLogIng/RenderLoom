#include "test_support.h"

#include "renderloom/ProcessRuntime.hpp"
#include "renderloom/Renderer.hpp"
#include "renderloom/ThreadRuntime.hpp"
#include "runtime_support.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

#if (defined(RENDERLOOM_TEST_HAS_PROCESS_RUNTIME) && defined(RENDERLOOM_TEST_QJS)) \
    || defined(RENDERLOOM_TEST_HAS_THREAD_RUNTIME)

using namespace renderloom;
using namespace testsupport;

namespace {

struct Collector {
    std::mutex mutex;
    std::condition_variable cv;
    int finished = 0;
    int succeeded = 0;
    int cancelled = 0;
    int failed = 0;

    void record(const RenderResult& result)
    {
        std::lock_guard lock(mutex);
        ++finished;
        if (result.ok) {
            ++succeeded;
        } else if (result.error.code == RenderErrorCode::cancelled) {
            ++cancelled;
        } else {
            ++failed;
        }
        cv.notify_one();
    }

    bool wait(int expected, std::chrono::seconds timeout = std::chrono::seconds(60))
    {
        std::unique_lock lock(mutex);
        return cv.wait_for(lock, timeout, [&]() { return finished == expected; });
    }
};

enum class Backend {
    process,
    thread,
};

std::unique_ptr<Renderer> makeRenderer(Backend backend,
                                       const RuntimeOptions& options,
                                       std::string* error)
{
    if (backend == Backend::thread) {
#if defined(RENDERLOOM_TEST_HAS_THREAD_RUNTIME)
        return makeThreadRenderer(options, nullptr, error);
#else
        (void)options;
        *error = "thread runtime is not built";
        return nullptr;
#endif
    }
#if defined(RENDERLOOM_TEST_HAS_PROCESS_RUNTIME) && defined(RENDERLOOM_TEST_QJS)
    return makeProcessRenderer(options, nullptr, error);
#else
    (void)options;
    *error = "process runtime is not built";
    return nullptr;
#endif
}

void testParallelWorkers(Backend backend)
{
    std::string error;
    RuntimeOptions options;
    options.lanes = 2;
    auto renderer = makeRenderer(backend, options, &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    const std::string source = readFile(fixture("math/cjk.tex"));
    Collector collector;
    constexpr int kJobs = 8;
    for (int i = 0; i < kJobs; ++i) {
        const JobHandle handle = renderer->submit(
            mathRequest(source), [&collector](JobHandle, RenderResult result) {
                collector.record(result);
            });
        CHECK(handle.valid());
    }
    CHECK_MSG(collector.wait(kJobs), "jobs did not finish");
    CHECK_EQ(collector.finished, kJobs);
    CHECK_EQ(collector.succeeded, kJobs);

    // Lanes start lazily, so a fast queue may be drained by one worker.
    const auto stats = renderer->stats();
    CHECK(stats.workerStarts >= 1u);
    CHECK(stats.workerStarts <= 2u);
    renderer->shutdown();
}

void testCancelAll(Backend backend)
{
    std::string error;
    RuntimeOptions options;
    options.lanes = 1;
    auto renderer = makeRenderer(backend, options, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    const std::string source = readFile(fixture("math/cjk.tex"));
    Collector collector;
    constexpr int kJobs = 12;
    int accepted = 0;
    for (int i = 0; i < kJobs; ++i) {
        const JobHandle handle = renderer->submit(
            mathRequest(source), [&collector](JobHandle, RenderResult result) {
                collector.record(result);
            });
        if (handle.valid()) {
            ++accepted;
        }
    }
    CHECK_EQ(accepted, kJobs);
    renderer->cancelAll();
    CHECK_MSG(collector.wait(accepted), "cancelled jobs did not report results");
    CHECK_EQ(collector.finished, accepted);
    CHECK_EQ(collector.succeeded + collector.cancelled + collector.failed, accepted);
    CHECK(collector.cancelled >= 1);
    renderer->shutdown();
}

#if defined(RENDERLOOM_TEST_HAS_PROCESS_RUNTIME) && defined(RENDERLOOM_TEST_QJS)
void testQueueBound()
{
    const std::string directory = makeWorkerDirectory("concurrency-hang", "worker_hang_mathjax.mjs");
    RuntimeOptions options;
    options.lanes = 1;
    options.maxQueue = 2;

    std::string error;
    auto renderer = makeProcessRendererWithScripts(directory, options, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    int accepted = 0;
    int rejected = 0;
    for (int i = 0; i < 6; ++i) {
        const JobHandle handle
            = renderer->submit(mathRequest("x"), [](JobHandle, RenderResult) {});
        if (handle.valid()) {
            ++accepted;
        } else {
            ++rejected;
        }
    }
    CHECK_EQ(accepted + rejected, 6);
    CHECK(accepted >= 1);
    CHECK(rejected >= 1);
    renderer->shutdown();
}

void testShutdownWithRunningJob()
{
    const std::string directory = makeWorkerDirectory("shutdown-hang", "worker_hang_mathjax.mjs");
    RuntimeOptions options;
    options.lanes = 1;

    std::string error;
    auto renderer = makeProcessRendererWithScripts(directory, options, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }
    CHECK(renderer->submit(mathRequest("x"), [](JobHandle, RenderResult) {}).valid());
    std::this_thread::sleep_for(std::chrono::milliseconds(150));

    const auto start = std::chrono::steady_clock::now();
    renderer->shutdown();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - start)
                             .count();
    CHECK_MSG(elapsed < 5000, "shutdown took " + std::to_string(elapsed) + "ms");
}

void testMismatchedRuntimeKinds()
{
    std::string error;
    auto mathServingMermaid = processRuntime(Kind::mermaid, {}, &error);
    auto mermaidServingMath = processRuntime(Kind::math, {}, &error);
    CHECK(mathServingMermaid != nullptr);
    CHECK(mermaidServingMath != nullptr);
    if (!mathServingMermaid || !mermaidServingMath) {
        return;
    }

    RendererConfig config;
    config.mathRuntime = std::move(mathServingMermaid);
    config.mermaidRuntime = std::move(mermaidServingMath);
    auto renderer = createRenderer(std::move(config), &error);
    CHECK(renderer == nullptr);
    CHECK(error.find("wrong renderer kind") != std::string::npos);
}

#endif // process runtime helpers

} // namespace

int main()
{
#if defined(RENDERLOOM_TEST_HAS_PROCESS_RUNTIME) && defined(RENDERLOOM_TEST_QJS)
    {
        if (!workerBundlesAvailable()) {
            return skipTest("test_concurrency", "renderer bundles are not built");
        }
        testParallelWorkers(Backend::process);
        testCancelAll(Backend::process);
        testQueueBound();
        testShutdownWithRunningJob();
        testMismatchedRuntimeKinds();
    }
#endif
#if defined(RENDERLOOM_TEST_HAS_THREAD_RUNTIME)
    {
        if (!embeddedBundlesAvailable()) {
            return skipTest("test_concurrency", "embedded bundles are not built");
        }
        testParallelWorkers(Backend::thread);
        testCancelAll(Backend::thread);
    }
#endif
    return testResult("test_concurrency");
}

#else

int main()
{
    return skipTest("test_concurrency", "no runtime component is built");
}

#endif
