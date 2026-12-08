#include "test_support.h"

#include "renderloom/renderer.h"
#include "renderloom/version.h"

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

using namespace renderloom;

namespace {

#if !defined(RENDERLOOM_TEST_QJS)
constexpr bool kHasQjs = false;
#else
constexpr bool kHasQjs = true;
#endif

bool bundlesAvailable()
{
    return fileExists(std::string(RENDERLOOM_TEST_DIST) + "/mathjax-worker.mjs")
           && fileExists(std::string(RENDERLOOM_TEST_DIST) + "/mermaid-worker.mjs");
}

RendererOptions baseOptions(int workers = 1, int timeoutMs = 0)
{
    RendererOptions options;
    options.runtime = RuntimeKind::process;
#if defined(RENDERLOOM_TEST_QJS)
    options.qjsPath = RENDERLOOM_TEST_QJS;
#endif
    options.workerBundleDirectory = RENDERLOOM_TEST_DIST;
    options.mathWorkers = workers;
    options.mermaidWorkers = workers;
    options.maxQueuePerKind = 64;
    if (timeoutMs > 0) {
        options.mathTimeout = std::chrono::milliseconds(timeoutMs);
        options.mermaidTimeout = std::chrono::milliseconds(timeoutMs);
    }
    return options;
}

RenderRequest mathRequest(std::string source, bool display = true)
{
    RenderRequest request;
    request.kind = Kind::math;
    request.source = std::move(source);
    request.display = display;
    return request;
}

RenderRequest mermaidRequest(std::string source, std::string theme = "default")
{
    RenderRequest request;
    request.kind = Kind::mermaid;
    request.source = std::move(source);
    request.mermaidTheme.name = std::move(theme);
    return request;
}

std::string fixture(const std::string& relative)
{
    return std::string(RENDERLOOM_TEST_FIXTURES) + "/" + relative;
}

std::string makeCrashBundleDirectory()
{
    const auto directory
        = std::filesystem::path("renderloom-test-crash-bundles").string();
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    copyFile(fixture("workers/worker_crash_mathjax.mjs"), directory + "/mathjax-worker.mjs");
    copyFile(std::string(RENDERLOOM_TEST_DIST) + "/mermaid-worker.mjs",
             directory + "/mermaid-worker.mjs");
    return directory;
}

std::string makeHangBundleDirectory()
{
    const auto directory = std::filesystem::path("renderloom-test-hang-bundles").string();
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    copyFile(fixture("workers/worker_hang_mathjax.mjs"), directory + "/mathjax-worker.mjs");
    copyFile(std::string(RENDERLOOM_TEST_DIST) + "/mermaid-worker.mjs",
             directory + "/mermaid-worker.mjs");
    return directory;
}

std::string makeBadReadyBundleDirectory()
{
    const auto directory = std::filesystem::path("renderloom-test-badready-bundles").string();
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    copyFile(fixture("workers/worker_bad_ready.mjs"), directory + "/mathjax-worker.mjs");
    copyFile(std::string(RENDERLOOM_TEST_DIST) + "/mermaid-worker.mjs",
             directory + "/mermaid-worker.mjs");
    return directory;
}

void testMathRender()
{
    std::string error;
    auto renderer = Renderer::create(baseOptions(), &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    const auto result = renderer->renderSync(
        mathRequest(readFile(fixture("math/quadratic.tex"))));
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
    auto renderer = Renderer::create(baseOptions(), &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    RenderRequest request = mermaidRequest(readFile(fixture("mermaid/flowchart.mmd")));
    request.raster.enabled = false;
    const auto result = renderer->renderSync(std::move(request));
    CHECK_MSG(result.ok, result.error.message);
    CHECK(result.svg.find("mermaid-flowchart") != std::string::npos);
    CHECK(result.svg.find("width=\"100%\"") == std::string::npos);
    CHECK_EQ(result.rendererVersion, std::string(kMermaidVersion));

    RenderRequest dark = mermaidRequest(readFile(fixture("mermaid/flowchart.mmd")), "dark");
    const auto darkResult = renderer->renderSync(std::move(dark));
    CHECK_MSG(darkResult.ok, darkResult.error.message);
    CHECK(darkResult.svg != result.svg);
    renderer->shutdown();
}

void testInvalidRequests()
{
    std::string error;
    auto renderer = Renderer::create(baseOptions(), &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    const auto empty = renderer->renderSync(mathRequest(""));
    CHECK(!empty.ok);
    CHECK_EQ(static_cast<int>(empty.error.code), static_cast<int>(ErrorCode::invalid_request));

    RenderRequest badTheme = mermaidRequest("flowchart LR\nA-->B", "bogus");
    const auto rejected = renderer->renderSync(std::move(badTheme));
    CHECK(!rejected.ok);
    CHECK_EQ(static_cast<int>(rejected.error.code),
             static_cast<int>(ErrorCode::invalid_request));

    RenderRequest oversized = mathRequest("x");
    oversized.limits.maxSourceBytes = 4;
    oversized.source = "0123456789";
    const auto tooLarge = renderer->renderSync(std::move(oversized));
    CHECK(!tooLarge.ok);
    CHECK_EQ(static_cast<int>(tooLarge.error.code),
             static_cast<int>(ErrorCode::source_too_large));

    const JobId id = renderer->submit(mathRequest(""), [](JobId, RenderResult) {});
    CHECK_EQ(id, kInvalidJobId);
    renderer->shutdown();
}

void testAsyncSubmit()
{
    std::string error;
    auto renderer = Renderer::create(baseOptions(), &error);
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }

    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    RenderResult received;
    const JobId id = renderer->submit(
        mathRequest("x^2 + y^2 = z^2"), [&](JobId job, RenderResult result) {
            CHECK_EQ(job, id);
            std::lock_guard lock(mutex);
            received = std::move(result);
            done = true;
            cv.notify_one();
        });
    CHECK(id != kInvalidJobId);

    std::unique_lock lock(mutex);
    CHECK(cv.wait_for(lock, std::chrono::seconds(30), [&]() { return done; }));
    CHECK(received.ok);
    CHECK(received.svg.find("<svg") == 0);
    renderer->shutdown();
}

void testTimeout()
{
    const std::string directory = makeHangBundleDirectory();
    RendererOptions options = baseOptions(1, 300);
    options.workerBundleDirectory = directory;
    options.readyTimeout = std::chrono::milliseconds(2000);

    std::string error;
    auto renderer = Renderer::create(options, &error);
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
    CHECK_EQ(static_cast<int>(result.error.code), static_cast<int>(ErrorCode::timeout));
    CHECK(elapsed < 5000);

    // The lane restarts the worker after a timeout, so the next job times out
    // again instead of reusing a wedged process.
    const auto second = renderer->renderSync(mathRequest("x"));
    CHECK(!second.ok);
    CHECK_EQ(static_cast<int>(second.error.code), static_cast<int>(ErrorCode::timeout));
    CHECK(renderer->stats().workerRestarts >= 1u);
    renderer->shutdown();
}

void testCrash()
{
    const std::string directory = makeCrashBundleDirectory();
    RendererOptions options = baseOptions();
    options.workerBundleDirectory = directory;

    std::string error;
    auto renderer = Renderer::create(options, &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    const auto result = renderer->renderSync(mathRequest("x"));
    CHECK(!result.ok);
    CHECK_EQ(static_cast<int>(result.error.code), static_cast<int>(ErrorCode::worker_crashed));
    CHECK(result.error.message.find("exited") != std::string::npos);
    renderer->shutdown();
}

void testProtocolMismatch()
{
    const std::string directory = makeBadReadyBundleDirectory();
    RendererOptions options = baseOptions();
    options.workerBundleDirectory = directory;

    std::string error;
    auto renderer = Renderer::create(options, &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    const auto result = renderer->renderSync(mathRequest("x"));
    CHECK(!result.ok);
    CHECK_EQ(static_cast<int>(result.error.code), static_cast<int>(ErrorCode::protocol_error));
    renderer->shutdown();
}

void testMissingConfiguration()
{
    std::string error;
    RendererOptions options;
    options.runtime = RuntimeKind::process;
    auto renderer = Renderer::create(options, &error);
    CHECK(renderer == nullptr);
    CHECK(!error.empty());

    options.qjsPath = "/bin/true";
    options.workerBundleDirectory = "/nonexistent-bundles";
    renderer = Renderer::create(options, &error);
    CHECK(renderer == nullptr);
    CHECK(error.find("worker bundle not found") != std::string::npos);
}

} // namespace

int main()
{
    if (!kHasQjs) {
        return skipTest("test_process_runtime", "qjs executable target is not built");
    }
    if (!bundlesAvailable()) {
        return skipTest("test_process_runtime", "renderer bundles are not built");
    }

    testMathRender();
    testMermaidRender();
    testInvalidRequests();
    testAsyncSubmit();
    testTimeout();
    testCrash();
    testProtocolMismatch();
    testMissingConfiguration();
    return testResult("test_process_runtime");
}
