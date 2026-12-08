// renderloom: command line front end for the renderer library.
//
//   renderloom render --kind math --source '$x^2$'
//   renderloom batch --input requests.jsonl
//   renderloom bench --kind mermaid --count 200 --workers 2
//
// See --help for the full option list.

#include "renderloom/raster.h"
#include "renderloom/renderer.h"
#include "renderloom/version.h"

#if defined(RENDERLOOM_CLI_HAS_LUNASVG)
#include "renderloom/raster_lunasvg.h"
#endif
#if defined(RENDERLOOM_CLI_HAS_QT)
#include "renderloom/raster_qt.h"
#endif

#include <nlohmann/json.hpp>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#if defined(RENDERLOOM_CLI_HAS_QT)
#include <QByteArray>
#include <QGuiApplication>
#include <QString>
#endif

namespace {

using renderloom::Color;
using renderloom::Kind;
using renderloom::RasterBackend;
using renderloom::RenderRequest;
using renderloom::RenderResult;
using renderloom::RendererOptions;
using renderloom::RuntimeKind;
using nlohmann::json;

constexpr int kExitOk = 0;
constexpr int kExitFailure = 1;
constexpr int kExitUsage = 2;

struct Options {
    std::string command;

    // request
    Kind kind = Kind::math;
    std::string source;
    std::string sourceFile;
    std::string kindName = "math";
    bool display = true;
    std::string theme = "default";
    std::map<std::string, std::string> themeVars;
    std::string foreground = "#000000";

    // runtime
    std::string runtime = "process";
    std::string qjsPath;
    std::string bundleDir;
    int mathWorkers = 1;
    int mermaidWorkers = 1;
    int timeoutMs = 0;
    std::size_t memoryMb = 192;

    // raster
    std::string raster; // empty: no bitmap
    std::string pngPath;
    std::string pngDir;
    double scale = 1.0;
    int width = 0;
    int height = 0;
    std::string background = "00000000";

    // batch / bench
    std::string input;
    std::string fixturesDir;
    int count = 0;
    int workers = 1;
    bool json = false;
    bool verbose = false;
};


#if defined(RENDERLOOM_CLI_HAS_QT)

namespace {

bool directoryIsWritable(const std::string& path)
{
    std::error_code error;
    std::filesystem::create_directories(path, error);
    if (error) {
        return false;
    }
    const std::string probe = path + "/.renderloom-write-probe";
    {
        std::ofstream stream(probe, std::ios::binary | std::ios::trunc);
        if (!stream) {
            return false;
        }
        stream << "probe";
        if (!stream.good()) {
            return false;
        }
    }
    std::filesystem::remove(probe, error);
    return true;
}

// The command line tool never needs a window system, and Qt platform themes
// (KDE plasma-integration in particular) read and write per-application config
// files even for offscreen use. Running under a restricted sandbox turns that
// write into a modal error dialog, so the CLI always selects the offscreen
// platform and falls back to a private config/cache root when the user paths
// are not writable.
void prepareHeadlessQtEnvironment()
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }

    // Keep one cache root per user so fontconfig and Qt font scans are reused
    // across invocations; fall back to a process-unique directory if the shared
    // one is not writable.
    std::error_code error;
    auto privateRoot = std::filesystem::temp_directory_path()
                       / ("renderloom-qt-" + std::to_string(static_cast<long long>(::getuid())));
    if (!directoryIsWritable(privateRoot.string())) {
        privateRoot = std::filesystem::temp_directory_path()
                      / ("renderloom-qt-"
                         + std::to_string(static_cast<long long>(::getuid())) + "-"
                         + std::to_string(static_cast<long long>(::getpid())));
        std::filesystem::create_directories(privateRoot, error);
    }
    std::filesystem::permissions(privateRoot,
                                 std::filesystem::perms::owner_all,
                                 std::filesystem::perm_options::replace, error);

    const char* configHome = std::getenv("XDG_CONFIG_HOME");
    const char* home = std::getenv("HOME");
    std::string configPath = configHome != nullptr && *configHome != '\0'
                                 ? std::string(configHome)
                                 : (home != nullptr ? std::string(home) + "/.config" : std::string());
    if (configPath.empty() || !directoryIsWritable(configPath)) {
        const std::string fallback = (privateRoot / "config").string();
        std::filesystem::create_directories(fallback, error);
        qputenv("XDG_CONFIG_HOME", QByteArray::fromStdString(fallback));
    }

    const char* cacheHome = std::getenv("XDG_CACHE_HOME");
    std::string cachePath = cacheHome != nullptr && *cacheHome != '\0'
                                ? std::string(cacheHome)
                                : (home != nullptr ? std::string(home) + "/.cache" : std::string());
    if (cachePath.empty() || !directoryIsWritable(cachePath)) {
        const std::string fallback = (privateRoot / "cache").string();
        std::filesystem::create_directories(fallback, error);
        qputenv("XDG_CACHE_HOME", QByteArray::fromStdString(fallback));
    }
}

} // namespace

#endif


namespace {

std::filesystem::path executableDirectory()
{
    std::error_code error;
    const auto path = std::filesystem::read_symlink("/proc/self/exe", error);
    if (error || path.empty()) {
        return std::filesystem::current_path(error);
    }
    return path.parent_path();
}

bool executableExists(const std::filesystem::path& path)
{
    std::error_code error;
    return std::filesystem::exists(path, error)
           && ::access(path.c_str(), X_OK) == 0;
}

std::string findInPath(const std::string& name)
{
    const char* pathVariable = std::getenv("PATH");
    if (pathVariable == nullptr) {
        return {};
    }
    std::string paths(pathVariable);
    std::size_t begin = 0;
    while (begin <= paths.size()) {
        const auto end = paths.find(':', begin);
        const std::string entry = paths.substr(begin, end == std::string::npos ? std::string::npos
                                                                              : end - begin);
        if (!entry.empty()) {
            const auto candidate = std::filesystem::path(entry) / name;
            if (executableExists(candidate)) {
                return candidate.string();
            }
        }
        if (end == std::string::npos) {
            break;
        }
        begin = end + 1;
    }
    return {};
}

// Runtime defaults, resolved from the environment and the executable location.
// No build-machine path is compiled into the binary.
std::string defaultQjsPath()
{
    if (const char* value = std::getenv("RENDERLOOM_QJS"); value != nullptr && *value != '\0') {
        return value;
    }
    const auto directory = executableDirectory();
    for (const auto& candidate : {directory / "qjs", directory / "third_party/quickjs-ng/qjs",
                                  directory / "../../third_party/quickjs-ng/qjs"}) {
        if (executableExists(candidate)) {
            return std::filesystem::weakly_canonical(candidate).string();
        }
    }
    return findInPath("qjs");
}

std::string defaultBundleDirectory()
{
    if (const char* value = std::getenv("RENDERLOOM_BUNDLE_DIR");
        value != nullptr && *value != '\0') {
        return value;
    }
    const auto directory = executableDirectory();
    for (const auto& candidate : {std::filesystem::current_path() / "resource/renderer/dist",
                                  directory / "../../resource/renderer/dist",
                                  directory / "../../../resource/renderer/dist"}) {
        std::error_code error;
        if (std::filesystem::is_directory(candidate, error)) {
            return std::filesystem::weakly_canonical(candidate).string();
        }
    }
    return {};
}

} // namespace

void usage()
{
    std::cout <<
        R"(renderloom — concurrent MathJax/Mermaid SVG renderer

Usage:
  renderloom render [options]
  renderloom batch  [options] --input FILE
  renderloom bench  [options] --kind math|mermaid --count N

Request:
  --kind math|mermaid          request kind (default: math)
  --source TEXT                source text (default: read stdin)
  --file PATH                  read source from a file
  --inline                     render display math as inline math

Runtime:
  --runtime process|thread     worker backend (default: process)
  --qjs PATH                   qjs executable (default: $RENDERLOOM_QJS, build tree, PATH)
  --bundle-dir DIR             renderer bundles (default: $RENDERLOOM_BUNDLE_DIR,
                               ./resource/renderer/dist, build tree)
  --math-workers N             MathJax lanes (default: 1)
  --mermaid-workers N          Mermaid lanes (default: 1)
  --timeout MS                 per-request timeout
  --memory-mb N                JS heap / address space limit (default: 192)

Appearance:
  --theme NAME                 mermaid theme (default, dark, forest, neutral, base)
  --theme-var KEY=VALUE        mermaid theme variable (repeatable)
  --foreground COLOR           colour substituted for currentColor

Raster:
  --raster BACKEND             lunasvg or qtsvg (default: none)
  --png FILE                   write a PNG bitmap to FILE (render command)
  --png-dir DIR                write PNG files per job (batch command)
  --scale N                    raster scale (default: 1)
  --width N --height N         explicit bitmap size
  --background RRGGBBAA        bitmap background (default: 00000000)

Batch and benchmark:
  --input FILE                 JSONL requests: {"id","kind","source",...}
  --fixtures DIR               fixture directory (default: tests/fixtures)
  --count N                    number of benchmark renders
  --workers N                  concurrent jobs (default: 1)
  --json                       print JSON metadata instead of raw SVG
  --verbose                    log worker diagnostics
  --help                       this help
)";
}

std::optional<Options> parseArguments(int argc, char** argv, int* exitCode);

std::string readAll(std::istream& stream)
{
    std::string text;
    char buffer[8192];
    while (stream.read(buffer, sizeof(buffer)) || stream.gcount() > 0) {
        text.append(buffer, static_cast<std::size_t>(stream.gcount()));
    }
    return text;
}

std::string readFileText(const std::string& path, bool* ok)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        *ok = false;
        return {};
    }
    *ok = true;
    return readAll(stream);
}

bool parseKind(const std::string& text, Kind* kind)
{
    if (text == "math") {
        *kind = Kind::math;
        return true;
    }
    if (text == "mermaid") {
        *kind = Kind::mermaid;
        return true;
    }
    return false;
}

Color parseColor(const std::string& text, bool* ok)
{
    Color color;
    unsigned int value = 0;
    if (text.size() != 8 || std::sscanf(text.c_str(), "%8x", &value) != 1) {
        *ok = false;
        return color;
    }
    *ok = true;
    color.r = static_cast<std::uint8_t>((value >> 24) & 0xFF);
    color.g = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    color.b = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    color.a = static_cast<std::uint8_t>(value & 0xFF);
    return color;
}

bool writePng(const renderloom::Bitmap& bitmap, const std::string& path)
{
    if (bitmap.empty()) {
        return false;
    }
    std::filesystem::path target(path);
    if (target.has_parent_path()) {
        std::error_code error;
        std::filesystem::create_directories(target.parent_path(), error);
    }
    return stbi_write_png(path.c_str(), bitmap.width, bitmap.height, 4, bitmap.pixels.data(),
                          bitmap.stride)
           != 0;
}

json errorJson(const renderloom::RenderError& error)
{
    return json{{"code", std::string(renderloom::toString(error.code))},
                {"message", error.message},
                {"retryable", error.retryable}};
}

json resultJson(const std::string& id, const RenderRequest& request, const RenderResult& result)
{
    json output;
    output["id"] = id;
    output["kind"] = std::string(renderloom::toString(request.kind));
    output["ok"] = result.ok;
    if (result.ok) {
        output["rendererVersion"] = result.rendererVersion;
        output["svgBytes"] = result.svg.size();
        output["timingMs"] = json{{"queue", result.timing.queueMs},
                                  {"render", result.timing.renderMs},
                                  {"post", result.timing.postProcessMs},
                                  {"total", result.timing.totalMs}};
        if (result.bitmap) {
            output["bitmap"]
                = json{{"width", result.bitmap->width}, {"height", result.bitmap->height}};
        }
    } else {
        output["error"] = errorJson(result.error);
    }
    return output;
}

RendererOptions buildRendererOptions(const Options& options, std::string* error,
                                     RasterBackend backend)
{
    RendererOptions rendererOptions;
    rendererOptions.runtime
        = options.runtime == "thread" ? RuntimeKind::thread : RuntimeKind::process;
    rendererOptions.qjsPath = options.qjsPath;
    rendererOptions.workerBundleDirectory = options.bundleDir;
    rendererOptions.mathWorkers = options.mathWorkers;
    rendererOptions.mermaidWorkers = options.mermaidWorkers;
    rendererOptions.memoryLimitBytes = options.memoryMb * 1024 * 1024;
    rendererOptions.rasterBackend = backend;
    if (options.timeoutMs > 0) {
        rendererOptions.mathTimeout = std::chrono::milliseconds(options.timeoutMs);
        rendererOptions.mermaidTimeout = std::chrono::milliseconds(options.timeoutMs);
    }
    if (options.verbose) {
        rendererOptions.log = [](std::string_view line) { std::cerr << "[worker] " << line; };
    }

    if (rendererOptions.runtime == RuntimeKind::thread) {
        bool ok = false;
        const std::string mathPath
            = (std::filesystem::path(options.bundleDir) / "mathjax-embed.mjs").string();
        const std::string mermaidPath
            = (std::filesystem::path(options.bundleDir) / "mermaid-embed.mjs").string();
        rendererOptions.mathEmbeddedBundle = readFileText(mathPath, &ok);
        if (!ok) {
            *error = "cannot read " + mathPath;
            return rendererOptions;
        }
        rendererOptions.mermaidEmbeddedBundle = readFileText(mermaidPath, &ok);
        if (!ok) {
            *error = "cannot read " + mermaidPath;
            return rendererOptions;
        }
    }
    return rendererOptions;
}

RenderRequest buildRequest(const Options& options, std::string source, bool* ok)
{
    RenderRequest request;
    request.kind = options.kind;
    request.source = std::move(source);
    request.display = options.display;
    request.theme.foreground = options.foreground;
    if (options.timeoutMs > 0) {
        request.limits.timeout = std::chrono::milliseconds(options.timeoutMs);
    }
    if (options.kind == Kind::mermaid) {
        request.mermaidTheme.name = options.theme;
        request.mermaidTheme.variables = options.themeVars;
    }
    if (!options.raster.empty()) {
        bool colorOk = false;
        request.raster.enabled = true;
        request.raster.scale = options.scale;
        request.raster.width = options.width;
        request.raster.height = options.height;
        request.raster.background = parseColor(options.background, &colorOk);
        if (!colorOk) {
            *ok = false;
            return request;
        }
    }
    *ok = true;
    return request;
}

int runRender(const Options& options)
{
    std::string source = options.source;
    if (source.empty() && !options.sourceFile.empty()) {
        bool ok = false;
        source = readFileText(options.sourceFile, &ok);
        if (!ok) {
            std::cerr << "cannot read " << options.sourceFile << "\n";
            return kExitFailure;
        }
    }
    if (source.empty() && !isatty(fileno(stdin))) {
        source = readAll(std::cin);
    }
    if (source.empty()) {
        std::cerr << "no source given (use --source, --file or stdin)\n";
        return kExitUsage;
    }

    RasterBackend backend = RasterBackend::none;
    if (options.raster == "lunasvg") {
        backend = RasterBackend::lunasvg;
    } else if (options.raster == "qtsvg") {
        backend = RasterBackend::qtsvg;
    } else if (!options.raster.empty()) {
        std::cerr << "unknown raster backend: " << options.raster << "\n";
        return kExitUsage;
    }
    if (!options.raster.empty() && renderloom::createRasterizer(backend) == nullptr) {
        std::cerr << "raster backend is not available in this build: " << options.raster << "\n";
        return kExitFailure;
    }

    std::string error;
    const auto rendererOptions = buildRendererOptions(options, &error, backend);
    if (!error.empty()) {
        std::cerr << error << "\n";
        return kExitFailure;
    }
    auto renderer = renderloom::Renderer::create(rendererOptions, &error);
    if (!renderer) {
        std::cerr << "cannot create renderer: " << error << "\n";
        return kExitFailure;
    }

    bool requestOk = false;
    RenderRequest request = buildRequest(options, source, &requestOk);
    if (!requestOk) {
        std::cerr << "invalid --background value\n";
        return kExitUsage;
    }
    const RenderResult result = renderer->renderSync(request);
    renderer->shutdown();

    if (!result.ok) {
        std::cerr << "render failed: " << result.error.message << "\n";
        return kExitFailure;
    }

    if (!options.pngPath.empty()) {
        if (!result.bitmap || !writePng(*result.bitmap, options.pngPath)) {
            std::cerr << "cannot write PNG\n";
            return kExitFailure;
        }
    } else if (!options.raster.empty()) {
        // Raster requested without an output path: keep the SVG only.
    }

    if (options.json) {
        json output = resultJson("job", request, result);
        if (!options.pngPath.empty()) {
            output["png"] = options.pngPath;
        } else {
            output["svg"] = result.svg;
        }
        std::cout << output.dump() << "\n";
    } else if (!result.svg.empty() && options.pngPath.empty()) {
        std::cout << result.svg;
        if (result.svg.empty() || result.svg.back() != '\n') {
            std::cout << '\n';
        }
    }
    return kExitOk;
}

int runBatch(const Options& options)
{
    if (options.input.empty()) {
        std::cerr << "batch requires --input FILE\n";
        return kExitUsage;
    }
    std::ifstream stream(options.input);
    if (!stream) {
        std::cerr << "cannot open " << options.input << "\n";
        return kExitFailure;
    }

    struct Entry {
        std::string id;
        RenderRequest request;
    };
    std::vector<Entry> entries;
    std::string line;
    int lineNumber = 0;
    while (std::getline(stream, line)) {
        ++lineNumber;
        if (line.empty()) {
            continue;
        }
        json message = json::parse(line, nullptr, false);
        if (message.is_discarded()) {
            std::cerr << "invalid JSON on line " << lineNumber << "\n";
            return kExitFailure;
        }
        Entry entry;
        entry.id = message.value("id", "line-" + std::to_string(lineNumber));
        const std::string kind = message.value("kind", "math");
        if (!parseKind(kind, &entry.request.kind)) {
            std::cerr << "unknown kind on line " << lineNumber << "\n";
            return kExitFailure;
        }
        entry.request.source = message.value("source", "");
        entry.request.display = message.value("display", true);
        entry.request.theme.foreground
            = message.value("foreground", std::string("#000000"));
        if (message.contains("theme")) {
            entry.request.mermaidTheme.name = message.value("theme", std::string("default"));
        }
        if (message.contains("themeVariables") && message["themeVariables"].is_object()) {
            for (const auto& [key, value] : message["themeVariables"].items()) {
                if (value.is_string()) {
                    entry.request.mermaidTheme.variables[key] = value.get<std::string>();
                }
            }
        }
        if (options.timeoutMs > 0) {
            entry.request.limits.timeout = std::chrono::milliseconds(options.timeoutMs);
        }
        if (!options.raster.empty()) {
            bool colorOk = false;
            entry.request.raster.enabled = true;
            entry.request.raster.scale = options.scale;
            entry.request.raster.background = parseColor(options.background, &colorOk);
            if (!colorOk) {
                std::cerr << "invalid --background value\n";
                return kExitUsage;
            }
        }
        entries.push_back(std::move(entry));
    }

    RasterBackend backend = RasterBackend::none;
    if (options.raster == "lunasvg") {
        backend = RasterBackend::lunasvg;
    } else if (options.raster == "qtsvg") {
        backend = RasterBackend::qtsvg;
    } else if (!options.raster.empty()) {
        std::cerr << "unknown raster backend: " << options.raster << "\n";
        return kExitUsage;
    }

    std::string error;
    const auto rendererOptions = buildRendererOptions(options, &error, backend);
    if (!error.empty()) {
        std::cerr << error << "\n";
        return kExitFailure;
    }
    auto renderer = renderloom::Renderer::create(rendererOptions, &error);
    if (!renderer) {
        std::cerr << "cannot create renderer: " << error << "\n";
        return kExitFailure;
    }

    std::mutex outputMutex;
    std::atomic<int> failures{0};
    std::atomic<int> completed{0};
    std::mutex doneMutex;
    std::condition_variable doneCv;
    const auto expected = static_cast<int>(entries.size());

    for (auto& entry : entries) {
        RenderRequest request = entry.request;
        const std::string id = entry.id;
        const std::string pngPath
            = options.pngDir.empty() ? std::string()
                                     : (std::filesystem::path(options.pngDir) / (id + ".png")).string();
        const bool wantPng = !pngPath.empty();
        const Kind kind = entry.request.kind;
        renderer->submit(std::move(request),
                         [&, id, kind, pngPath, wantPng](renderloom::JobId, RenderResult result) {
                             json output;
                             {
                                 std::lock_guard lock(outputMutex);
                                 output["id"] = id;
                                 output["kind"] = std::string(renderloom::toString(kind));
                                 output["ok"] = result.ok;
                                 if (result.ok) {
                                     output["rendererVersion"] = result.rendererVersion;
                                     output["svgBytes"] = result.svg.size();
                                     output["timingMs"]
                                         = json{{"queue", result.timing.queueMs},
                                                {"render", result.timing.renderMs},
                                                {"post", result.timing.postProcessMs},
                                                {"total", result.timing.totalMs}};
                                     if (result.bitmap) {
                                         output["bitmap"] = json{{"width", result.bitmap->width},
                                                                 {"height", result.bitmap->height}};
                                     }
                                 } else {
                                     output["error"] = errorJson(result.error);
                                 }
                                 if (result.ok && wantPng && result.bitmap) {
                                     output["png"] = pngPath;
                                     if (!writePng(*result.bitmap, pngPath)) {
                                         output["ok"] = false;
                                         output["error"] = errorJson(renderloom::RenderError{
                                             renderloom::ErrorCode::internal,
                                             "cannot write PNG", false});
                                     }
                                 }
                                 std::cout << output.dump() << "\n";
                                 std::cout.flush();
                             }
                             if (!result.ok) {
                                 failures.fetch_add(1);
                             }
                             if (completed.fetch_add(1) + 1 == expected) {
                                 doneCv.notify_one();
                             }
                         });
    }

    {
        std::unique_lock lock(doneMutex);
        doneCv.wait(lock, [&]() { return completed.load() == expected; });
    }
    renderer->shutdown();
    return failures.load() == 0 ? kExitOk : kExitFailure;
}

std::vector<std::string> loadFixtures(const std::string& directory)
{
    std::vector<std::string> sources;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        bool ok = false;
        std::string text = readFileText(entry.path().string(), &ok);
        if (ok && !text.empty()) {
            sources.push_back(std::move(text));
        }
    }
    std::sort(sources.begin(), sources.end());
    return sources;
}

double percentile(std::vector<double> values, double fraction)
{
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const std::size_t index = static_cast<std::size_t>(
        std::llround(fraction * static_cast<double>(values.size() - 1)));
    return values[std::min(index, values.size() - 1)];
}

int runBench(const Options& options)
{
    std::string fixtures = options.fixturesDir;
    if (fixtures.empty()) {
        fixtures = "tests/fixtures/" + std::string(options.kindName == "math" ? "math" : "mermaid");
    }
    auto sources = loadFixtures(fixtures);
    if (sources.empty()) {
        std::cerr << "no fixtures found in " << fixtures << "\n";
        return kExitFailure;
    }
    const int count = options.count > 0 ? options.count : static_cast<int>(sources.size());

    RasterBackend backend = RasterBackend::none;
    if (options.raster == "lunasvg") {
        backend = RasterBackend::lunasvg;
    } else if (options.raster == "qtsvg") {
        backend = RasterBackend::qtsvg;
    }

    std::string error;
    RendererOptions rendererOptions = buildRendererOptions(options, &error, backend);
    if (!error.empty()) {
        std::cerr << error << "\n";
        return kExitFailure;
    }
    rendererOptions.mathWorkers = options.workers;
    rendererOptions.mermaidWorkers = options.workers;
    rendererOptions.maxQueuePerKind = std::max(1024, count + 1);
    auto renderer = renderloom::Renderer::create(rendererOptions, &error);
    if (!renderer) {
        std::cerr << "cannot create renderer: " << error << "\n";
        return kExitFailure;
    }

    std::mutex mutex;
    std::condition_variable cv;
    std::vector<double> latencies;
    std::vector<double> serviceTimes;
    std::vector<double> renderTimes;
    int completed = 0;
    int failures = 0;
    const auto wallStart = std::chrono::steady_clock::now();

    for (int i = 0; i < count; ++i) {
        RenderRequest request;
        request.kind = options.kind;
        request.source = sources[static_cast<std::size_t>(i) % sources.size()];
        request.display = options.display;
        request.theme.foreground = options.foreground;
        if (options.kind == Kind::mermaid) {
            request.mermaidTheme.name = options.theme;
            request.mermaidTheme.variables = options.themeVars;
        }
        if (options.timeoutMs > 0) {
            request.limits.timeout = std::chrono::milliseconds(options.timeoutMs);
        }
        if (!options.raster.empty()) {
            bool colorOk = false;
            request.raster.enabled = true;
            request.raster.scale = options.scale;
            request.raster.background = parseColor(options.background, &colorOk);
        }
        const auto submittedAt = std::chrono::steady_clock::now();
        const bool accepted = renderer->submit(
            std::move(request), [&](renderloom::JobId, RenderResult result) {
                const double elapsed
                    = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()
                                                                - submittedAt)
                          .count();
                {
                    std::lock_guard lock(mutex);
                    latencies.push_back(elapsed);
                    serviceTimes.push_back(result.timing.renderMs + result.timing.postProcessMs);
                    renderTimes.push_back(result.timing.renderMs);
                    if (!result.ok) {
                        ++failures;
                    }
                    ++completed;
                }
                cv.notify_one();
            })
            != renderloom::kInvalidJobId;
        if (!accepted) {
            std::cerr << "renderer rejected a benchmark job\n";
            renderer->shutdown();
            return kExitFailure;
        }
    }

    {
        std::unique_lock lock(mutex);
        cv.wait(lock, [&]() { return completed == count; });
    }
    const double wallMs = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - wallStart)
                              .count();
    const auto stats = renderer->stats();
    renderer->shutdown();

    const double mean = latencies.empty()
                            ? 0.0
                            : std::accumulate(latencies.begin(), latencies.end(), 0.0)
                                  / static_cast<double>(latencies.size());
    const json output{
        {"ok", failures == 0},
        {"runtime", options.runtime},
        {"workers", options.workers},
        {"count", count},
        {"failures", failures},
        {"wallMs", wallMs},
        {"throughputPerSecond", wallMs > 0.0 ? count * 1000.0 / wallMs : 0.0},
        {"latencyMs",
         {{"mean", mean},
          {"p50", percentile(latencies, 0.50)},
          {"p90", percentile(latencies, 0.90)},
          {"p99", percentile(latencies, 0.99)},
          {"max", percentile(latencies, 1.0)}}},
        {"serviceMs",
         {{"p50", percentile(serviceTimes, 0.50)},
          {"p90", percentile(serviceTimes, 0.90)},
          {"p99", percentile(serviceTimes, 0.99)}}},
        {"renderJsMs",
         {{"p50", percentile(renderTimes, 0.50)},
          {"p90", percentile(renderTimes, 0.90)},
          {"p99", percentile(renderTimes, 0.99)}}},
        {"workerStarts", stats.workerStarts},
        {"workerRestarts", stats.workerRestarts},
        {"rasterBackend", std::string(renderloom::toString(rendererOptions.rasterBackend))},
    };
    std::cout << output.dump(2) << "\n";
    return failures == 0 ? kExitOk : kExitFailure;
}

std::optional<Options> parseArguments(int argc, char** argv, int* exitCode)
{
    Options options;
    if (argc < 2) {
        usage();
        *exitCode = kExitUsage;
        return std::nullopt;
    }
    options.command = argv[1];
    if (options.command == "--help" || options.command == "-h" || options.command == "help") {
        usage();
        *exitCode = kExitOk;
        return std::nullopt;
    }
    if (options.command != "render" && options.command != "batch" && options.command != "bench") {
        std::cerr << "unknown command: " << options.command << "\n";
        usage();
        *exitCode = kExitUsage;
        return std::nullopt;
    }

    for (int i = 2; i < argc; ++i) {
        const std::string argument = argv[i];
        auto next = [&](const char* name) -> std::string {
            if (i + 1 >= argc) {
                std::cerr << name << " requires a value\n";
                std::exit(kExitUsage);
            }
            return argv[++i];
        };
        if (argument == "--kind") {
            options.kindName = next("--kind");
            if (!parseKind(options.kindName, &options.kind)) {
                std::cerr << "unknown kind: " << options.kindName << "\n";
                *exitCode = kExitUsage;
                return std::nullopt;
            }
        } else if (argument == "--source") {
            options.source = next("--source");
        } else if (argument == "--file") {
            options.sourceFile = next("--file");
        } else if (argument == "--inline") {
            options.display = false;
        } else if (argument == "--runtime") {
            options.runtime = next("--runtime");
        } else if (argument == "--qjs") {
            options.qjsPath = next("--qjs");
        } else if (argument == "--bundle-dir") {
            options.bundleDir = next("--bundle-dir");
        } else if (argument == "--math-workers") {
            options.mathWorkers = std::stoi(next("--math-workers"));
        } else if (argument == "--mermaid-workers") {
            options.mermaidWorkers = std::stoi(next("--mermaid-workers"));
        } else if (argument == "--timeout") {
            options.timeoutMs = std::stoi(next("--timeout"));
        } else if (argument == "--memory-mb") {
            options.memoryMb = static_cast<std::size_t>(std::stoi(next("--memory-mb")));
        } else if (argument == "--theme") {
            options.theme = next("--theme");
        } else if (argument == "--theme-var") {
            const std::string pair = next("--theme-var");
            const auto separator = pair.find('=');
            if (separator == std::string::npos) {
                std::cerr << "--theme-var expects KEY=VALUE\n";
                *exitCode = kExitUsage;
                return std::nullopt;
            }
            options.themeVars[pair.substr(0, separator)] = pair.substr(separator + 1);
        } else if (argument == "--foreground") {
            options.foreground = next("--foreground");
        } else if (argument == "--raster") {
            options.raster = next("--raster");
        } else if (argument == "--png") {
            options.pngPath = next("--png");
        } else if (argument == "--png-dir") {
            options.pngDir = next("--png-dir");
        } else if (argument == "--scale") {
            options.scale = std::stod(next("--scale"));
        } else if (argument == "--width") {
            options.width = std::stoi(next("--width"));
        } else if (argument == "--height") {
            options.height = std::stoi(next("--height"));
        } else if (argument == "--background") {
            options.background = next("--background");
        } else if (argument == "--input") {
            options.input = next("--input");
        } else if (argument == "--fixtures") {
            options.fixturesDir = next("--fixtures");
        } else if (argument == "--count") {
            options.count = std::stoi(next("--count"));
        } else if (argument == "--workers") {
            options.workers = std::stoi(next("--workers"));
        } else if (argument == "--json") {
            options.json = true;
        } else if (argument == "--verbose") {
            options.verbose = true;
        } else if (argument == "--help" || argument == "-h") {
            usage();
            *exitCode = kExitOk;
            return std::nullopt;
        } else {
            std::cerr << "unknown option: " << argument << "\n";
            *exitCode = kExitUsage;
            return std::nullopt;
        }
    }

    if (options.bundleDir.empty()) {
        options.bundleDir = defaultBundleDirectory();
    }
    if (options.qjsPath.empty()) {
        options.qjsPath = defaultQjsPath();
    }
    return options;
}

void installRasterizers()
{
#if defined(RENDERLOOM_CLI_HAS_LUNASVG)
    renderloom::installLunaSvgRasterizer();
#endif
#if defined(RENDERLOOM_CLI_HAS_QT)
    renderloom::installQtSvgRasterizer();
#endif
}

} // namespace

int main(int argc, char** argv)
{
    int exitCode = kExitUsage;
    std::optional<Options> options;
    try {
        options = parseArguments(argc, argv, &exitCode);
    } catch (const std::exception& error) {
        std::cerr << "invalid argument: " << error.what() << "\n";
        return kExitUsage;
    }
    if (!options) {
        return exitCode;
    }

#if defined(RENDERLOOM_CLI_HAS_QT)
    std::unique_ptr<QGuiApplication> qtApplication;
    if (options->raster == "qtsvg") {
        prepareHeadlessQtEnvironment();
        qtApplication = std::make_unique<QGuiApplication>(argc, argv);
    }
#endif
    installRasterizers();

    try {
        if (options->command == "render") {
            return runRender(*options);
        }
        if (options->command == "batch") {
            return runBatch(*options);
        }
        return runBench(*options);
    } catch (const std::exception& error) {
        std::cerr << "renderloom failed: " << error.what() << "\n";
        return kExitFailure;
    }
}
