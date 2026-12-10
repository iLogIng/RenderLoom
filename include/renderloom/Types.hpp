#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "renderloom/Errors.hpp"
#include "renderloom/Export.hpp"

namespace renderloom {

// Diagnostic sink. May be called from any worker thread and must be cheap.
using LogCallback = std::function<void(std::string_view)>;

// 后端类型
enum class Kind {
    math,
    mermaid,
};

RENDERLOOM_API std::string_view toString(Kind kind);

// Worker identity used on the wire and in bundle metadata.
RENDERLOOM_API std::string_view workerName(Kind kind);

// Mermaid theme selection. Unknown names and unknown variables are rejected by
// the library rather than silently forwarded to the renderer.
struct MermaidTheme {
    std::string name = "default";
    std::map<std::string, std::string> variables;

    // Stable, order-independent key fragment suitable for host-side caching.
    [[nodiscard]] std::string cacheKey() const;
};

RENDERLOOM_API std::vector<std::string> mermaidThemeNames();
RENDERLOOM_API std::vector<std::string> mermaidThemeVariableNames();

// Document theme used when normalizing renderer output.
struct Theme {
    // Replaces `currentColor` inside attribute values. Empty disables it.
    std::string foreground = "#000000";
    bool dark = false;
};

// 运行时限制规约
struct Limits {
    // Zero(0) means "use the runtime default for this kind".
    std::chrono::milliseconds timeout{0};
    // Zero(0) means "use the renderer default".
    std::size_t maxSourceBytes = 0;
    // Zero(0) means "use RendererConfig::maxOutputBytes".
    // A non-zero value can only tighten that global limit.
    std::size_t maxOutputBytes = 0;
    // Reserved.
    // The effective limit is RuntimeConfig::memoryLimitBytes,
    // fixed when the execution host starts;
    // a non-zero request value is not applied.
    std::size_t memoryBytes = 0;
};

struct Color {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 0;
};

// 光栅化选项 svg => png
struct RasterOptions {
    // A raster request without a bitmap is a pure SVG request.
    bool enabled = false;
    // 1.0 renders at the intrinsic CSS pixel size.
    double scale = 1.0;
    // Explicit target size in pixels; 0 derives from the SVG and the other axis.
    int width = 0;
    int height = 0;
    Color background{};
};

// 光栅化请求
struct RenderRequest {
    Kind kind = Kind::math;
    std::string source;
    // Display vs inline math. Ignored for Mermaid.
    bool display = true;
    MermaidTheme mermaidTheme;
    Theme theme;
    Limits limits;
    RasterOptions raster;
    // Opt-in TeX tolerance: when true, display math with a top-level `\\` or
    // `\newline` is wrapped in gathered/aligned so MathJax emits line breaks.
    // Inline math and sources that already use an environment are unchanged.
    // Ignored for Mermaid.
    bool wrapTopLevelLineBreaks = false;
};

// Validates a request against the library contract (kind, source size, theme
// names, raster bounds). Returns false and fills `error` when it cannot be
// submitted.
RENDERLOOM_API bool validateRequest(const RenderRequest& request, RenderError* error);

// 位图 对齐当前lunasvg中的位图结构
struct Bitmap {
    int width = 0;
    int height = 0;
    int stride = 0;
    // Non-premultiplied RGBA8, top-down, `stride` bytes per row.
    std::vector<std::uint8_t> pixels;

    [[nodiscard]] bool empty() const { return width <= 0 || height <= 0 || pixels.empty(); }
};

// 时间记录
struct Timing {
    double queueMs = 0.0;
    double renderMs = 0.0;
    double postProcessMs = 0.0;
    double totalMs = 0.0;
};

// math/mermaid => svg 渲染结果
struct RenderResult {
    bool ok = false;
    // Normalized, self-contained SVG: absolute pixel dimensions, viewBox
    // preserved, active content removed.
    std::string svg;
    std::optional<Bitmap> bitmap;
    RenderError error;
    Timing timing;
    // Version reported by the renderer bundle, e.g. "3.2.2".
    std::string rendererVersion;
};

} // namespace renderloom
