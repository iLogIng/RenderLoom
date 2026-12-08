#include "test_support.h"

#include "renderloom/raster.h"
#include "renderloom/raster_lunasvg.h"
#include "renderloom/raster_qt.h"
#include "renderloom/renderer.h"

#if defined(RENDERLOOM_TEST_HAS_QT)
#include <QGuiApplication>
#endif

#include <string>

using namespace renderloom;

namespace {

const char* kRectSvg
    = R"(<svg xmlns="http://www.w3.org/2000/svg" width="10" height="10" viewBox="0 0 10 10"><rect width="10" height="10" fill="#ff0000"/></svg>)";

bool pixelIsRed(const Bitmap& bitmap, int x, int y)
{
    if (bitmap.empty() || x < 0 || y < 0 || x >= bitmap.width || y >= bitmap.height) {
        return false;
    }
    const std::size_t offset = static_cast<std::size_t>(y) * static_cast<std::size_t>(bitmap.stride)
                               + static_cast<std::size_t>(x) * 4;
    if (offset + 3 >= bitmap.pixels.size()) {
        return false;
    }
    const auto r = bitmap.pixels[offset];
    const auto g = bitmap.pixels[offset + 1];
    const auto b = bitmap.pixels[offset + 2];
    return r > 200 && g < 60 && b < 60;
}

void testBackend(RasterBackend backend)
{
    auto rasterizer = createRasterizer(backend);
    CHECK(rasterizer != nullptr);
    if (!rasterizer) {
        return;
    }

    Bitmap bitmap;
    RenderError error;
    RasterOptions options;
    options.scale = 2.0;
    const bool ok = rasterizer->rasterize(kRectSvg, 10.0, 10.0, options, &bitmap, &error);
    CHECK_MSG(ok, error.message);
    CHECK_EQ(bitmap.width, 20);
    CHECK_EQ(bitmap.height, 20);
    CHECK(pixelIsRed(bitmap, 10, 10));

    Bitmap explicitSize;
    options.scale = 1.0;
    options.width = 40;
    options.height = 10;
    CHECK(rasterizer->rasterize(kRectSvg, 10.0, 10.0, options, &explicitSize, &error));
    CHECK_EQ(explicitSize.width, 40);
    CHECK_EQ(explicitSize.height, 10);

    Bitmap invalid;
    CHECK(!rasterizer->rasterize("<svg", 10.0, 10.0, options, &invalid, &error));
    CHECK(!error.ok());
}

void testRendererRaster()
{
    RendererOptions options;
    options.runtime = RuntimeKind::process;
#if defined(RENDERLOOM_TEST_QJS)
    options.qjsPath = RENDERLOOM_TEST_QJS;
#endif
    options.workerBundleDirectory = RENDERLOOM_TEST_DIST;

    std::string error;
    auto renderer = Renderer::create(options, &error);
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    RenderRequest request;
    request.kind = Kind::math;
    request.source = "\\sum_{n=1}^{10} n = 55";
    request.theme.foreground = "#000000";
    request.raster.enabled = true;
    request.raster.scale = 2.0;
    request.raster.background = Color{255, 255, 255, 255};

    const auto result = renderer->renderSync(request);
    CHECK_MSG(result.ok, result.error.message);
    CHECK(result.bitmap.has_value());
    if (result.bitmap) {
        CHECK(result.bitmap->width > 20);
        CHECK(result.bitmap->height > 10);
        CHECK_EQ(result.bitmap->pixels.size(),
                 static_cast<std::size_t>(result.bitmap->stride * result.bitmap->height));
    }
    renderer->shutdown();
}

} // namespace

int main()
{
    bool any = false;
    if (installLunaSvgRasterizer()) {
        any = true;
        testBackend(RasterBackend::lunasvg);
    }
    if (installQtSvgRasterizer()) {
        any = true;
        testBackend(RasterBackend::qtsvg);
    }
    if (!any) {
        return skipTest("test_raster", "no raster adapter is built");
    }
#if defined(RENDERLOOM_TEST_QJS)
    if (fileExists(std::string(RENDERLOOM_TEST_DIST) + "/mathjax-worker.mjs")) {
        testRendererRaster();
    }
#endif
    return testResult("test_raster");
}
