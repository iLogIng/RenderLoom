#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "renderloom/export.h"

namespace renderloom {

// ---------------------------------------------------------------------------
// Request
// ---------------------------------------------------------------------------

enum class Kind {
    math,
    mermaid,
};

RENDERLOOM_API std::string_view toString(Kind kind);

enum class ErrorCode {
    none = 0,
    invalid_request,
    source_too_large,
    render_failed,
    result_too_large,
    timeout,
    cancelled,
    worker_crashed,
    resource_limit,
    protocol_error,
    runtime_unavailable,
    internal,
};

RENDERLOOM_API std::string_view toString(ErrorCode code);

struct RenderError {
    ErrorCode code = ErrorCode::none;
    std::string message;
    bool retryable = false;

    [[nodiscard]] bool ok() const { return code == ErrorCode::none; }
    explicit operator bool() const { return !ok(); }
};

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
    // Replaces `currentColor` (MathJax emits it for every glyph and rule) and
    // the default text colour hint. Empty disables substitution.
    std::string foreground = "#000000";
    bool dark = false;
};

struct Limits {
    // Zero means "use the runtime default for this kind".
    std::chrono::milliseconds timeout{0};
    // Zero means "use the renderer default".
    std::size_t maxSourceBytes = 0;
    // Zero means "use the protocol maximum".
    std::size_t maxOutputBytes = 0;
    // Zero means "use the renderer option".
    std::size_t memoryBytes = 0;
};

struct Color {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 0;
};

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

struct RenderRequest {
    Kind kind = Kind::math;
    std::string source;
    // Display vs inline math. Ignored for Mermaid.
    bool display = true;
    MermaidTheme mermaidTheme;
    Theme theme;
    Limits limits;
    RasterOptions raster;
};

// Validates a request against the library contract (kind, source size, theme
// names, raster bounds). Returns true when the request can be submitted.
RENDERLOOM_API bool validateRequest(const RenderRequest& request, RenderError* error);

// ---------------------------------------------------------------------------
// Result
// ---------------------------------------------------------------------------

struct Bitmap {
    int width = 0;
    int height = 0;
    int stride = 0;
    // Non-premultiplied RGBA8, top-down, `stride` bytes per row.
    std::vector<std::uint8_t> pixels;

    [[nodiscard]] bool empty() const { return width <= 0 || height <= 0 || pixels.empty(); }
};

struct Timing {
    double queueMs = 0.0;
    double renderMs = 0.0;
    double postProcessMs = 0.0;
    double totalMs = 0.0;
};

struct RenderResult {
    bool ok = false;
    // Normalized, self-contained SVG: absolute pixel dimensions, viewBox
    // preserved, basic active-content removal applied.
    std::string svg;
    std::optional<Bitmap> bitmap;
    RenderError error;
    Timing timing;
    // Version reported by the renderer bundle, e.g. "3.2.2".
    std::string rendererVersion;
    bool fromCache = false;
};

} // namespace renderloom
