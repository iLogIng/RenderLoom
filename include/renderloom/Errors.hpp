#pragma once

#include <string>
#include <string_view>

#include "renderloom/Export.hpp"

namespace renderloom {

// Stable error taxonomy shared by the renderer facade, the runtime backends and
// the raster adapters. C++ exceptions never cross the library boundary.
enum class RenderErrorCode {
    none = 0,
    invalid_request,
    unsupported_kind,
    source_too_large,
    result_too_large,
    js_startup_failed,
    render_failed,
    timeout,
    cancelled,
    shutdown,
    memory_limit,
    runtime_crashed,
    protocol_error,
    raster_failed,
    raster_unavailable,
    internal,
    // The renderer produced XML/SVG that cannot be parsed or violates a
    // structural limit. This is a producer/bundle contract failure, not a
    // user-input error and not retryable.
    svg_parse_failed,
};

RENDERLOOM_API std::string_view toString(RenderErrorCode code);

struct RenderError {
    RenderErrorCode code = RenderErrorCode::none;
    std::string message;
    bool retryable = false;

    [[nodiscard]] bool ok() const { return code == RenderErrorCode::none; }
    explicit operator bool() const { return !ok(); }
};

} // namespace renderloom
