#include "test_support.h"

#include "renderloom/renderer.h"
#include "renderloom/version.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

using namespace renderloom;

namespace {

bool bundlesAvailable()
{
    return fileExists(std::string(RENDERLOOM_TEST_DIST) + "/mathjax-worker.mjs")
           && fileExists(std::string(RENDERLOOM_TEST_DIST) + "/mermaid-worker.mjs")
           && fileExists(std::string(RENDERLOOM_TEST_DIST) + "/mathjax-embed.mjs")
           && fileExists(std::string(RENDERLOOM_TEST_DIST) + "/mermaid-embed.mjs");
}

RendererOptions processOptions()
{
    RendererOptions options;
    options.runtime = RuntimeKind::process;
#if defined(RENDERLOOM_TEST_QJS)
    options.qjsPath = RENDERLOOM_TEST_QJS;
#endif
    options.workerBundleDirectory = RENDERLOOM_TEST_DIST;
    return options;
}

RendererOptions threadOptions()
{
    RendererOptions options;
    options.runtime = RuntimeKind::thread;
    options.mathEmbeddedBundle = readFile(std::string(RENDERLOOM_TEST_DIST) + "/mathjax-embed.mjs");
    options.mermaidEmbeddedBundle
        = readFile(std::string(RENDERLOOM_TEST_DIST) + "/mermaid-embed.mjs");
    return options;
}

std::vector<std::string> fixturesIn(const std::string& directory)
{
    std::vector<std::string> files;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
        if (entry.is_regular_file()) {
            files.push_back(entry.path().string());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

std::string firstDifference(const std::string& left, const std::string& right)
{
    const std::size_t limit = std::min(left.size(), right.size());
    for (std::size_t i = 0; i < limit; ++i) {
        if (left[i] != right[i]) {
            const std::size_t begin = i > 40 ? i - 40 : 0;
            return "at " + std::to_string(i) + ": '"
                   + left.substr(begin, std::min<std::size_t>(80, left.size() - begin)) + "' vs '"
                   + right.substr(begin, std::min<std::size_t>(80, right.size() - begin)) + "'";
        }
    }
    return "length " + std::to_string(left.size()) + " vs " + std::to_string(right.size());
}

} // namespace

int main()
{
    if (!bundlesAvailable()) {
        return skipTest("test_parity", "renderer bundles are not built");
    }
    if (!isThreadRuntimeAvailable()) {
        return skipTest("test_parity", "no embedded QuickJS runtime in this build");
    }

    std::string error;
    auto process = Renderer::create(processOptions(), &error);
    CHECK_MSG(process != nullptr, error);
    auto thread = Renderer::create(threadOptions(), &error);
    CHECK_MSG(thread != nullptr, error);
    if (!process || !thread) {
        return testResult("test_parity");
    }

    int compared = 0;
    for (const bool math : {true, false}) {
        const std::string directory
            = std::string(RENDERLOOM_TEST_FIXTURES) + (math ? "/math" : "/mermaid");
        for (const auto& path : fixturesIn(directory)) {
            RenderRequest request;
            request.kind = math ? Kind::math : Kind::mermaid;
            request.source = readFile(path);
            request.display = std::filesystem::path(path).filename().string().find("inline")
                              == std::string::npos;
            if (!math) {
                request.mermaidTheme.name = "default";
            }

            const auto processResult = process->renderSync(request);
            const auto threadResult = thread->renderSync(request);
            CHECK_MSG(processResult.ok, path + ": " + processResult.error.message);
            CHECK_MSG(threadResult.ok, path + ": " + threadResult.error.message);
            if (!processResult.ok || !threadResult.ok) {
                continue;
            }
            ++compared;
            if (processResult.svg != threadResult.svg) {
                std::fprintf(stderr, "%s: SVG differs (%s)\n", path.c_str(),
                             firstDifference(processResult.svg, threadResult.svg).c_str());
                ++g_testFailures;
            }
        }
    }

    std::printf("compared %d fixtures across process and thread runtimes\n", compared);
    CHECK(compared >= 12);
    process->shutdown();
    thread->shutdown();
    return testResult("test_parity");
}
