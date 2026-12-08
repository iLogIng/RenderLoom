#include "test_support.h"

#include "renderloom/renderer.h"

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

using namespace renderloom;

#if defined(RENDERLOOM_TEST_QJS)
namespace {

bool bundlesAvailable()
{
    return fileExists(std::string(RENDERLOOM_TEST_DIST) + "/mathjax-worker.mjs")
           && fileExists(std::string(RENDERLOOM_TEST_DIST) + "/mermaid-worker.mjs");
}

RendererOptions optionsFor(RuntimeKind runtime, int workers)
{
    RendererOptions options;
    options.runtime = runtime;
    options.mathWorkers = workers;
    options.mermaidWorkers = workers;
    options.maxQueuePerKind = 128;
    if (runtime == RuntimeKind::process) {
#if defined(RENDERLOOM_TEST_QJS)
        options.qjsPath = RENDERLOOM_TEST_QJS;
#endif
        options.workerBundleDirectory = RENDERLOOM_TEST_DIST;
    } else {
        options.mathEmbeddedBundle
            = readFile(std::string(RENDERLOOM_TEST_DIST) + "/mathjax-embed.mjs");
        options.mermaidEmbeddedBundle
            = readFile(std::string(RENDERLOOM_TEST_DIST) + "/mermaid-embed.mjs");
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
        } else if (result.error.code == ErrorCode::cancelled) {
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

void testParallelWorkers(RuntimeKind runtime)
{
    std::string error;
    auto renderer = Renderer::create(optionsFor(runtime, 2), &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    // MathJax fixture with CJK text makes each render heavy enough that two
    // lanes genuinely run in parallel.
    const std::string source = readFile(std::string(RENDERLOOM_TEST_FIXTURES) + "/math/cjk.tex");
    Collector collector;
    constexpr int kJobs = 8;
    for (int i = 0; i < kJobs; ++i) {
        const JobId id = renderer->submit(mathRequest(source), [&collector, i](JobId, RenderResult r) {
            (void)i;
            collector.record(r);
        });
        CHECK(id != kInvalidJobId);
    }
    CHECK_MSG(collector.wait(kJobs), "jobs did not finish");
    CHECK_EQ(collector.finished, kJobs);
    CHECK_EQ(collector.succeeded, kJobs);
    const auto stats = renderer->stats();
    CHECK(stats.workerStarts >= 1u);
    CHECK(stats.workerStarts <= 2u);
    renderer->shutdown();
}

void testCancelAll(RuntimeKind runtime)
{
    std::string error;
    auto renderer = Renderer::create(optionsFor(runtime, 1), &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    const std::string source = readFile(std::string(RENDERLOOM_TEST_FIXTURES) + "/math/cjk.tex");
    Collector collector;
    constexpr int kJobs = 12;
    int accepted = 0;
    for (int i = 0; i < kJobs; ++i) {
        const JobId id = renderer->submit(mathRequest(source),
                                          [&collector](JobId, RenderResult r) {
                                              collector.record(r);
                                          });
        if (id != kInvalidJobId) {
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

void testQueueBound()
{
    const std::string directory = "renderloom-test-concurrency-hang";
    std::error_code errorCode;
    std::filesystem::create_directories(directory, errorCode);
    copyFile(std::string(RENDERLOOM_TEST_FIXTURES) + "/workers/worker_hang_mathjax.mjs",
             directory + "/mathjax-worker.mjs");
    copyFile(std::string(RENDERLOOM_TEST_DIST) + "/mermaid-worker.mjs",
             directory + "/mermaid-worker.mjs");

    RendererOptions options = optionsFor(RuntimeKind::process, 1);
    options.workerBundleDirectory = directory;
    options.maxQueuePerKind = 2;

    std::string error;
    auto renderer = Renderer::create(options, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    int accepted = 0;
    int rejected = 0;
    for (int i = 0; i < 6; ++i) {
        const JobId id = renderer->submit(mathRequest("x"), [](JobId, RenderResult) {});
        if (id == kInvalidJobId) {
            ++rejected;
        } else {
            ++accepted;
        }
    }
    CHECK_EQ(accepted + rejected, 6);
    CHECK(accepted >= 1);
    CHECK(rejected >= 1);
    renderer->shutdown();
}

void testShutdownWithRunningJob()
{
    const std::string directory = "renderloom-test-concurrency-hang";
    std::error_code errorCode;
    std::filesystem::create_directories(directory, errorCode);
    copyFile(std::string(RENDERLOOM_TEST_FIXTURES) + "/workers/worker_hang_mathjax.mjs",
             directory + "/mathjax-worker.mjs");
    copyFile(std::string(RENDERLOOM_TEST_DIST) + "/mermaid-worker.mjs",
             directory + "/mermaid-worker.mjs");

    RendererOptions options = optionsFor(RuntimeKind::process, 1);
    options.workerBundleDirectory = directory;

    std::string error;
    auto renderer = Renderer::create(options, &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }
    (void)renderer->submit(mathRequest("x"), [](JobId, RenderResult) {});
    std::this_thread::sleep_for(std::chrono::milliseconds(150));

    const auto start = std::chrono::steady_clock::now();
    renderer->shutdown();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - start)
                             .count();
    CHECK_MSG(elapsed < 5000, "shutdown took " + std::to_string(elapsed) + "ms");
}

} // namespace
#endif

int main()
{
#if !defined(RENDERLOOM_TEST_QJS)
    return skipTest("test_concurrency", "qjs executable target is not built");
#else
    if (!bundlesAvailable()) {
        return skipTest("test_concurrency", "renderer bundles are not built");
    }

    testParallelWorkers(RuntimeKind::process);
    if (isThreadRuntimeAvailable()) {
        testParallelWorkers(RuntimeKind::thread);
        testCancelAll(RuntimeKind::thread);
    }
    testCancelAll(RuntimeKind::process);
    testQueueBound();
    testShutdownWithRunningJob();
    return testResult("test_concurrency");
#endif
}
