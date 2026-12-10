#include "renderloom/LunaSvgRaster.hpp"

#include <lunasvg.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>

namespace renderloom {

namespace {

int clampDimension(double value)
{
    if (!(value > 0.0)) {
        return 1;
    }
    constexpr double kMax = 16384.0;
    const double clamped = value < kMax ? value : kMax;
    return std::max(1, static_cast<int>(std::lround(clamped)));
}

std::uint32_t backgroundValue(const Color& color)
{
    // LunaSVG expects 0xRRGGBBAA.
    return (static_cast<std::uint32_t>(color.r) << 24)
           | (static_cast<std::uint32_t>(color.g) << 16)
           | (static_cast<std::uint32_t>(color.b) << 8) | static_cast<std::uint32_t>(color.a);
}

class LunaSvgRasterizer final : public SvgRasterizer
{
public:
    [[nodiscard]] std::string_view name() const override { return "lunasvg"; }

    bool rasterize(std::string_view svg,
                   double intrinsicWidth,
                   double intrinsicHeight,
                   const RasterOptions& options,
                   Bitmap* bitmap,
                   RenderError* error) override
    {
        auto document = lunasvg::Document::loadFromData(std::string(svg));
        if (!document) {
            error->code = RenderErrorCode::raster_failed;
            error->message = "LunaSVG cannot parse the SVG document";
            return false;
        }

        const double scale = options.scale > 0.0 ? options.scale : 1.0;
        double width = options.width > 0 ? static_cast<double>(options.width)
                                         : intrinsicWidth * scale;
        double height = options.height > 0 ? static_cast<double>(options.height)
                                           : intrinsicHeight * scale;
        if (options.width > 0 && options.height <= 0 && intrinsicWidth > 0.0) {
            height = width * intrinsicHeight / intrinsicWidth;
        } else if (options.height > 0 && options.width <= 0 && intrinsicHeight > 0.0) {
            width = height * intrinsicWidth / intrinsicHeight;
        }

        const int pixelWidth = clampDimension(width);
        const int pixelHeight = clampDimension(height);

        auto rendered = document->renderToBitmap(pixelWidth, pixelHeight,
                                                 backgroundValue(options.background));
        if (rendered.width() <= 0 || rendered.height() <= 0) {
            error->code = RenderErrorCode::raster_failed;
            error->message = "LunaSVG produced an empty bitmap";
            return false;
        }
        rendered.convertToRGBA();

        const int stride = rendered.stride();
        const std::size_t total = static_cast<std::size_t>(stride)
                                  * static_cast<std::size_t>(rendered.height());
        bitmap->width = rendered.width();
        bitmap->height = rendered.height();
        bitmap->stride = stride;
        bitmap->pixels.assign(rendered.data(), rendered.data() + total);
        return true;
    }
};

} // namespace

std::unique_ptr<SvgRasterizer> createLunaSvgRasterizer()
{
    return std::make_unique<LunaSvgRasterizer>();
}

bool addLunaSvgFontFromFile(std::string_view family,
                            bool bold,
                            bool italic,
                            std::string_view path)
{
    const std::string familyText(family);
    const std::string pathText(path);
    return lunasvg_add_font_face_from_file(familyText.c_str(), bold, italic, pathText.c_str());
}

bool addLunaSvgFontFromData(std::string_view family,
                            bool bold,
                            bool italic,
                            std::string_view data)
{
    if (data.empty()) {
        return false;
    }

    const std::string familyText(family);
    auto* buffer = new std::uint8_t[data.size()];
    std::memcpy(buffer, data.data(), data.size());

    const bool added = lunasvg_add_font_face_from_data(
        familyText.c_str(), bold, italic, buffer, data.size(),
        [](void* pointer) { delete[] static_cast<std::uint8_t*>(pointer); }, nullptr);
    if (!added) {
        delete[] buffer;
    }
    return added;
}

} // namespace renderloom
