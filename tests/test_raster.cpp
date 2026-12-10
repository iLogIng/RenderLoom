#include "test_support.h"

#include "renderloom/LunaSvgRaster.hpp"
#include "renderloom/QtSvgRaster.hpp"
#include "renderloom/Raster.hpp"
#include "renderloom/Renderer.hpp"
#include "runtime_support.h"

#if defined(RENDERLOOM_TEST_HAS_QT)
#include <QGuiApplication>
#endif

#include <string>
#include <string_view>

using namespace renderloom;
using namespace testsupport;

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
    return bitmap.pixels[offset] > 200 && bitmap.pixels[offset + 1] < 60
           && bitmap.pixels[offset + 2] < 60;
}

#if defined(RENDERLOOM_TEST_HAS_LUNASVG) || defined(RENDERLOOM_TEST_HAS_QT)
void testBackend(std::unique_ptr<SvgRasterizer> rasterizer)
{
    CHECK(rasterizer != nullptr);
    if (!rasterizer) {
        return;
    }
    CHECK(!rasterizer->name().empty());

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
    CHECK_EQ(static_cast<int>(error.code), static_cast<int>(RenderErrorCode::raster_failed));
}

#endif

#if (defined(RENDERLOOM_TEST_HAS_PROCESS_RUNTIME) && defined(RENDERLOOM_TEST_QJS)) \
    || defined(RENDERLOOM_TEST_HAS_THREAD_RUNTIME)
void testRendererRaster(std::function<std::unique_ptr<SvgRasterizer>()> factory)
{
    std::string error;
    std::unique_ptr<Renderer> renderer;

#if defined(RENDERLOOM_TEST_HAS_PROCESS_RUNTIME) && defined(RENDERLOOM_TEST_QJS)
    renderer = makeProcessRenderer({}, factory, &error);
#elif defined(RENDERLOOM_TEST_HAS_THREAD_RUNTIME)
    renderer = makeThreadRenderer({}, factory, &error);
#endif
    CHECK_MSG(renderer != nullptr, error);
    if (!renderer) {
        return;
    }

    RenderRequest request = mathRequest("\\sum_{n=1}^{10} n = 55");
    request.theme.foreground = "#000000";
    request.raster.enabled = true;
    request.raster.scale = 2.0;
    request.raster.background = Color{255, 255, 255, 255};

    const auto result = renderer->renderSync(std::move(request));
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
#endif

} // namespace

int main(int argc, char** argv)
{
    (void)argc;
    (void)argv;
#if defined(RENDERLOOM_TEST_HAS_QT)
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    QGuiApplication application(argc, argv);
#endif

#if defined(RENDERLOOM_TEST_HAS_LUNASVG)
    CHECK(!addLunaSvgFontFromFile("", false, false, "/nonexistent/renderloom-font.ttf"));
    CHECK(!addLunaSvgFontFromData("", false, false, std::string_view{}));
    CHECK(!addLunaSvgFontFromData("", false, false, "not a font"));
#endif
#if defined(RENDERLOOM_TEST_HAS_QT)
    CHECK(!addQtSvgFontFromFile("/nonexistent/renderloom-font.ttf"));
    CHECK(!addQtSvgFontFromData(std::string_view{}));
#endif

    bool any = false;
#if defined(RENDERLOOM_TEST_HAS_LUNASVG)
    any = true;
    testBackend(createLunaSvgRasterizer());
#endif
#if defined(RENDERLOOM_TEST_HAS_QT)
    any = true;
    testBackend(createQtSvgRasterizer());
#endif
    if (!any) {
        return skipTest("test_raster", "no raster adapter is built");
    }

#if defined(RENDERLOOM_TEST_HAS_LUNASVG)
    testRendererRaster([]() { return createLunaSvgRasterizer(); });
#endif
    return testResult("test_raster");
}
