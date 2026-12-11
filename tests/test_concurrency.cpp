#include "test_support.h"

#include "renderloom/Renderer.hpp"
#include "renderloom/ThreadRuntime.hpp"
#include "runtime_support.h"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>

#if defined(RENDERLOOM_TEST_HAS_THREAD_RUNTIME)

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

void testParallelWorkers()
{
    std::string error;
    RuntimeOptions options;
    options.lanes = 2;
    auto renderer = makeThreadRenderer(options, nullptr, &error);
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

void testCancelAll()
{
    std::string error;
    RuntimeOptions options;
    options.lanes = 1;
    auto renderer = makeThreadRenderer(options, nullptr, &error);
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

void testMismatchedRuntimeKinds()
{
    std::string error;
    auto mathServingMermaid = threadRuntime(Kind::mermaid, {}, &error);
    auto mermaidServingMath = threadRuntime(Kind::math, {}, &error);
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

} // namespace

int main()
{
    if (!embeddedBundlesAvailable()) {
        return skipTest("test_concurrency", "embedded bundles are not built");
    }

    testParallelWorkers();
    testCancelAll();
    testMismatchedRuntimeKinds();
    return testResult("test_concurrency");
}

#else

int main()
{
    return skipTest("test_concurrency", "thread runtime component is not built");
}

#endif
