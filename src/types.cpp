#include "renderloom/types.h"

#include <algorithm>
#include <cstddef>

#include "renderloom/renderer.h"
#include "renderloom/version.h"

namespace renderloom {

namespace {

constexpr std::size_t kDefaultMaxSourceBytes = 256u * 1024u;
constexpr std::size_t kMaxThemeValueBytes = 128;
constexpr double kMaxRasterScale = 8.0;
constexpr int kMaxRasterDimension = 16384;

const std::vector<std::string>& themeNamesStorage()
{
    static const std::vector<std::string> names{"default", "dark", "forest", "neutral", "base"};
    return names;
}

const std::vector<std::string>& themeVariablesStorage()
{
    static const std::vector<std::string> names{
        "primaryColor",     "lineColor",  "textColor",       "mainBkg",
        "nodeBorder",       "nodeTextColor", "arrowheadColor", "edgeLabelBackground",
    };
    return names;
}

bool contains(const std::vector<std::string>& values, std::string_view value)
{
    return std::find(values.begin(), values.end(), value) != values.end();
}

RenderError fail(ErrorCode code, std::string message)
{
    return RenderError{code, std::move(message), false};
}

} // namespace

std::string_view toString(Kind kind)
{
    return kind == Kind::math ? "math" : "mermaid";
}

std::string_view toString(ErrorCode code)
{
    switch (code) {
    case ErrorCode::none:
        return "none";
    case ErrorCode::invalid_request:
        return "invalid_request";
    case ErrorCode::source_too_large:
        return "source_too_large";
    case ErrorCode::render_failed:
        return "render_failed";
    case ErrorCode::result_too_large:
        return "result_too_large";
    case ErrorCode::timeout:
        return "timeout";
    case ErrorCode::cancelled:
        return "cancelled";
    case ErrorCode::worker_crashed:
        return "worker_crashed";
    case ErrorCode::resource_limit:
        return "resource_limit";
    case ErrorCode::protocol_error:
        return "protocol_error";
    case ErrorCode::runtime_unavailable:
        return "runtime_unavailable";
    case ErrorCode::internal:
        return "internal";
    }
    return "internal";
}

std::string_view toString(RuntimeKind kind)
{
    return kind == RuntimeKind::thread ? "thread" : "process";
}

std::vector<std::string> mermaidThemeNames()
{
    return themeNamesStorage();
}

std::vector<std::string> mermaidThemeVariableNames()
{
    return themeVariablesStorage();
}

std::string MermaidTheme::cacheKey() const
{
    if (variables.empty()) {
        return name;
    }
    std::vector<std::string> entries;
    entries.reserve(variables.size());
    for (const auto& [key, value] : variables) {
        entries.push_back(key + "=" + value);
    }
    std::sort(entries.begin(), entries.end());
    std::string key = name;
    key += '|';
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (i > 0) {
            key += ';';
        }
        key += entries[i];
    }
    return key;
}

bool validateRequest(const RenderRequest& request, RenderError* error)
{
    if (request.source.empty()) {
        *error = fail(ErrorCode::invalid_request, "request source is empty");
        return false;
    }

    const std::size_t maxSource
        = request.limits.maxSourceBytes > 0 ? request.limits.maxSourceBytes : kDefaultMaxSourceBytes;
    if (request.source.size() > maxSource) {
        *error = fail(ErrorCode::source_too_large,
                      "source exceeds " + std::to_string(maxSource) + " bytes");
        return false;
    }

    if (request.kind == Kind::mermaid) {
        if (request.mermaidTheme.name.empty()
            || !contains(themeNamesStorage(), request.mermaidTheme.name)) {
            *error = fail(ErrorCode::invalid_request,
                          "unknown mermaid theme: " + request.mermaidTheme.name);
            return false;
        }
        for (const auto& [name, value] : request.mermaidTheme.variables) {
            if (!contains(themeVariablesStorage(), name)) {
                *error = fail(ErrorCode::invalid_request, "unknown mermaid theme variable: " + name);
                return false;
            }
            if (value.size() > kMaxThemeValueBytes) {
                *error = fail(ErrorCode::invalid_request,
                              "mermaid theme variable is too long: " + name);
                return false;
            }
        }
    }

    if (request.raster.enabled) {
        if (!(request.raster.scale > 0.0) || request.raster.scale > kMaxRasterScale) {
            *error = fail(ErrorCode::invalid_request, "raster scale must be in (0, 8]");
            return false;
        }
        if (request.raster.width < 0 || request.raster.height < 0
            || request.raster.width > kMaxRasterDimension
            || request.raster.height > kMaxRasterDimension) {
            *error = fail(ErrorCode::invalid_request, "raster dimension is out of range");
            return false;
        }
    }

    return true;
}

} // namespace renderloom
