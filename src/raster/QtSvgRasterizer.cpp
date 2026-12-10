#include "renderloom/QtSvgRaster.hpp"

#include <QByteArray>
#include <QFontDatabase>
#include <QImage>
#include <QPainter>
#include <QString>
#include <QSvgRenderer>

#include <algorithm>
#include <cmath>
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
    return std::max(1, static_cast<int>(std::lround(std::min(value, kMax))));
}

class QtSvgRasterizer final : public SvgRasterizer
{
public:
    [[nodiscard]] std::string_view name() const override { return "qtsvg"; }

    bool rasterize(std::string_view svg,
                   double intrinsicWidth,
                   double intrinsicHeight,
                   const RasterOptions& options,
                   Bitmap* bitmap,
                   RenderError* error) override
    {
        QSvgRenderer renderer(QByteArray(svg.data(), static_cast<int>(svg.size())));
        if (!renderer.isValid()) {
            error->code = RenderErrorCode::raster_failed;
            error->message = "QtSvg cannot parse the SVG document";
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

        QImage image(clampDimension(width), clampDimension(height), QImage::Format_RGBA8888);
        image.fill(QColor(options.background.r, options.background.g, options.background.b,
                          options.background.a));

        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::TextAntialiasing, true);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        renderer.render(&painter, QRectF(0, 0, image.width(), image.height()));
        painter.end();

        bitmap->width = image.width();
        bitmap->height = image.height();
        bitmap->stride = image.bytesPerLine();
        const auto* data = image.constBits();
        bitmap->pixels.assign(data, data + static_cast<std::size_t>(bitmap->stride)
                                           * static_cast<std::size_t>(bitmap->height));
        return true;
    }
};

} // namespace

std::unique_ptr<SvgRasterizer> createQtSvgRasterizer()
{
    return std::make_unique<QtSvgRasterizer>();
}

bool addQtSvgFontFromFile(std::string_view path)
{
    if (path.empty()) {
        return false;
    }
    const QString fileName = QString::fromUtf8(path.data(), static_cast<int>(path.size()));
    return QFontDatabase::addApplicationFont(fileName) >= 0;
}

bool addQtSvgFontFromData(std::string_view data)
{
    if (data.empty()) {
        return false;
    }
    const QByteArray bytes(data.data(), static_cast<int>(data.size()));
    return QFontDatabase::addApplicationFontFromData(bytes) >= 0;
}

} // namespace renderloom
