#include "test_support.h"

#include "renderloom/Renderer.hpp"
#include "renderloom/Version.hpp"
#include "runtime_support.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#if defined(RENDERLOOM_TEST_HAS_THREAD_RUNTIME)
using namespace renderloom;
using namespace testsupport;

namespace {

constexpr bool kEnabled = true;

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

std::string goldenPath(const std::string& kind, const std::string& fixturePath)
{
    return std::string(RENDERLOOM_TEST_GOLDEN) + "/" + kind + "/"
           + std::filesystem::path(fixturePath).filename().string() + ".svg";
}

} // namespace

int main(int argc, char** argv)
{
    const bool update = argc > 1 && std::string(argv[1]) == "--update";

    if (!embeddedBundlesAvailable()) {
        return skipTest("test_golden", "embedded bundles are not built");
    }

    std::string error;
    auto renderer = makeThreadRenderer({}, nullptr, &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return testResult("test_golden");
    }

    int compared = 0;
    for (const bool math : {true, false}) {
        const std::string kind = math ? "math" : "mermaid";
        const std::string directory = fixture(kind);

        for (const std::string& path : fixturesIn(directory)) {
            RenderRequest request;
            request.kind = math ? Kind::math : Kind::mermaid;
            request.source = readFile(path);
            request.display = std::filesystem::path(path).filename().string().find("inline")
                              == std::string::npos;
            if (!math) {
                request.mermaidTheme.name = "default";
            }

            const auto result = renderer->renderSync(request);
            CHECK_MSG(result.ok, path + ": " + result.error.message);
            if (!result.ok) {
                continue;
            }
            CHECK_EQ(result.rendererVersion,
                     std::string(math ? kMathJaxVersion : kMermaidVersion));

            const std::string expectedPath = goldenPath(kind, path);
            if (update) {
                std::error_code fsError;
                std::filesystem::create_directories(
                    std::filesystem::path(expectedPath).parent_path(), fsError);
                std::ofstream output(expectedPath, std::ios::binary);
                output << result.svg;
                CHECK_MSG(output.good(), "cannot write " + expectedPath);
            } else {
                std::ifstream input(expectedPath, std::ios::binary);
                CHECK_MSG(input.good(), "missing golden: " + expectedPath
                                            + " (run test_golden --update)");
                if (!input.good()) {
                    continue;
                }
                const std::string expected((std::istreambuf_iterator<char>(input)),
                                           std::istreambuf_iterator<char>());
                if (expected != result.svg) {
                    std::fprintf(stderr, "%s: golden differs (%s)\n", path.c_str(),
                                 firstDifference(expected, result.svg).c_str());
                    ++g_testFailures;
                }
            }
            ++compared;
        }
    }

    std::printf("%s %d fixtures against thread golden\n", update ? "wrote" : "compared",
                compared);
    CHECK(compared >= 47);

    renderer->shutdown();
    return testResult("test_golden");
}

#else

int main()
{
    return skipTest("test_golden", "thread runtime component is not built");
}

#endif
