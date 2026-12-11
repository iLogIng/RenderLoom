#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "renderloom/Errors.hpp"

namespace renderloom::detail::svg {

struct Size {
    double width = 0.0;
    double height = 0.0;

    [[nodiscard]] bool valid() const { return width > 0.0 && height > 0.0; }
};

// Aggregate counters for the policy layer. They are internal diagnostics; the
// host sees at most one summarized log line per render.
struct SanitizeStats {
    std::size_t droppedElements = 0;
    std::size_t droppedAttributes = 0;
    std::size_t droppedUrls = 0;

    [[nodiscard]] bool empty() const
    {
        return droppedElements == 0 && droppedAttributes == 0 && droppedUrls == 0;
    }
};

struct Options {
    // Replaces `currentColor` inside attribute values. Empty disables it.
    std::string foreground = "#000000";
    // Applies the element/attribute/URL policy. Parsing and normalization still
    // run when this is false; the raw bytes are not preserved.
    bool sanitize = true;
    double maxDimension = 32768.0;
    std::size_t maxInputBytes = 16ull * 1024 * 1024;
    std::size_t maxDepth = 256;
    std::size_t maxNodes = 1000000;
    std::size_t maxAttributes = 1000000;
    std::size_t maxAttributeBytes = 1ull * 1024 * 1024;
};

struct Result {
    bool ok = false;
    std::string svg;
    Size size;
    SanitizeStats dropped;
    RenderErrorCode errorCode = RenderErrorCode::internal;
    std::string error;
};

// Normalizes renderer output into a self-contained SVG document:
//   - absolute pixel width/height derived from ex/em/px/pt or the viewBox,
//   - a viewBox is guaranteed,
//   - `currentColor` is resolved when a foreground colour is supplied,
//   - the renderer-output policy is applied (when enabled).
//
// Parsing is intentionally bounded and non-throwing. A malformed document or
// one that exceeds a structural limit returns svg_parse_failed; policy drops
// are reported through `dropped` and do not fail the render.
Result normalize(std::string_view svg, const Options& options);

} // namespace renderloom::detail::svg
