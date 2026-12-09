#pragma once

#include <string>
#include <string_view>

namespace renderloom::detail::svg {

struct Size {
    double width = 0.0;
    double height = 0.0;

    [[nodiscard]] bool valid() const { return width > 0.0 && height > 0.0; }
};

struct Options {
    // Replaces `currentColor` inside attribute values. Empty disables it.
    std::string foreground = "#000000";
    // Removes scripts, event handler attributes and javascript: hrefs.
    // This is a compatibility filter for embedding, not a security boundary.
    bool sanitize = true;
    double maxDimension = 32768.0;
};

struct Result {
    bool ok = false;
    std::string svg;
    Size size;
    std::string error;
};

// Normalizes renderer output into a self-contained SVG document:
//   - absolute pixel width/height derived from ex/em/px/pt or the viewBox,
//   - a viewBox is guaranteed,
//   - `currentColor` is resolved when a foreground colour is supplied,
//   - active content is stripped.
// The document is otherwise preserved byte for byte.
Result normalize(std::string_view svg, const Options& options);

} // namespace renderloom::detail::svg
