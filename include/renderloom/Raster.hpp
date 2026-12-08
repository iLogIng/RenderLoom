#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "renderloom/Export.hpp"
#include "renderloom/Types.hpp"

namespace renderloom {

// Converts a normalized SVG document to a bitmap. Implementations are not
// required to be thread-safe; the renderer creates one instance per
// post-processing worker.
class RENDERLOOM_API SvgRasterizer
{
public:
    virtual ~SvgRasterizer();

    SvgRasterizer(const SvgRasterizer&) = delete;
    SvgRasterizer& operator=(const SvgRasterizer&) = delete;

    [[nodiscard]] virtual std::string_view name() const = 0;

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

} // namespace renderloom
