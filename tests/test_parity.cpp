#include "test_support.h"

#include "renderloom/Renderer.hpp"
#include "runtime_support.h"

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#if defined(RENDERLOOM_TEST_HAS_PROCESS_RUNTIME) && defined(RENDERLOOM_TEST_HAS_THREAD_RUNTIME) \
    && defined(RENDERLOOM_TEST_QJS)

using namespace renderloom;
using namespace testsupport;

namespace {

#if defined(RENDERLOOM_TEST_HAS_PROCESS_RUNTIME) && defined(RENDERLOOM_TEST_HAS_THREAD_RUNTIME) \
    && defined(RENDERLOOM_TEST_QJS)
constexpr bool kEnabled = true;
#else
constexpr bool kEnabled = false;
#endif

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
    if (!kEnabled) {
        return skipTest("test_parity", "both runtime components and qjs are required");
    }
    if (!workerBundlesAvailable() || !embeddedBundlesAvailable()) {
        return skipTest("test_parity", "renderer bundles are not built");
    }

    std::string error;
    auto process = makeProcessRenderer({}, nullptr, &error);
    CHECK_MSG(process != nullptr, error);
    auto thread = makeThreadRenderer({}, nullptr, &error);
    CHECK_MSG(thread != nullptr, error);
    if (!process || !thread) {
        return testResult("test_parity");
    }

    int compared = 0;
    for (const bool math : {true, false}) {
        const std::string directory
            = fixture(math ? "math" : "mermaid") ;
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
#else

int main()
{
    return skipTest("test_parity", "both runtime components and qjs are required");
}

#endif
