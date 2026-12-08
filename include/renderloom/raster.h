#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "renderloom/export.h"
#include "renderloom/types.h"

namespace renderloom {

enum class RasterBackend {
    none = 0,
    lunasvg,
    qtsvg,
};

RENDERLOOM_API std::string_view toString(RasterBackend backend);

// Backends compiled into this build. The order is the auto-selection order.
RENDERLOOM_API std::vector<RasterBackend> availableRasterBackends();

// Converts a normalized SVG document to a bitmap. Implementations are not
// required to be thread-safe; a renderer creates one instance per worker lane.
class RENDERLOOM_API SvgRasterizer
{
public:
    virtual ~SvgRasterizer();

    SvgRasterizer(const SvgRasterizer&) = delete;
    SvgRasterizer& operator=(const SvgRasterizer&) = delete;

    [[nodiscard]] virtual RasterBackend backend() const = 0;

    // `intrinsicWidth`/`intrinsicHeight` are the normalized SVG pixel size.
    virtual bool rasterize(std::string_view svg,
                           double intrinsicWidth,
                           double intrinsicHeight,
                           const RasterOptions& options,
                           Bitmap* bitmap,
                           RenderError* error) = 0;

protected:
    SvgRasterizer() = default;
};

// Returns nullptr when the backend is not compiled in.
RENDERLOOM_API std::unique_ptr<SvgRasterizer> createRasterizer(RasterBackend backend);

// Optional adapters (LunaSVG, QtSvg, host-provided) register a factory before
// a renderer is created. Registration is process-wide and thread-safe.
using RasterizerFactory = std::unique_ptr<SvgRasterizer> (*)();

RENDERLOOM_API void registerRasterizer(RasterBackend backend, RasterizerFactory factory);
RENDERLOOM_API void unregisterRasterizer(RasterBackend backend);

} // namespace renderloom
