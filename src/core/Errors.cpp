#include "renderloom/Errors.hpp"

namespace renderloom {

std::string_view toString(RenderErrorCode code)
{
    switch (code) {
    case RenderErrorCode::none:
        return "none";
    case RenderErrorCode::invalid_request:
        return "invalid_request";
    case RenderErrorCode::unsupported_kind:
        return "unsupported_kind";
    case RenderErrorCode::source_too_large:
        return "source_too_large";
    case RenderErrorCode::result_too_large:
        return "result_too_large";
    case RenderErrorCode::js_startup_failed:
        return "js_startup_failed";
    case RenderErrorCode::render_failed:
        return "render_failed";
    case RenderErrorCode::timeout:
        return "timeout";
    case RenderErrorCode::cancelled:
        return "cancelled";
    case RenderErrorCode::shutdown:
        return "shutdown";
    case RenderErrorCode::memory_limit:
        return "memory_limit";
    case RenderErrorCode::runtime_crashed:
        return "runtime_crashed";
    case RenderErrorCode::protocol_error:
        return "protocol_error";
    case RenderErrorCode::raster_failed:
        return "raster_failed";
    case RenderErrorCode::raster_unavailable:
        return "raster_unavailable";
    case RenderErrorCode::internal:
        return "internal";
    case RenderErrorCode::svg_parse_failed:
        return "svg_parse_failed";
    }
    return "internal";
}

} // namespace renderloom
