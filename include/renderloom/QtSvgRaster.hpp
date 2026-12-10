#pragma once

#include <memory>
#include <string_view>

#include "renderloom/Export.hpp"
#include "renderloom/Raster.hpp"

namespace renderloom {

// QtSvg bitmap adapter. Returns nullptr when the adapter is not part of the
// build. The host must own a QGuiApplication before the first raster call.
RENDERLOOM_API std::unique_ptr<SvgRasterizer> createQtSvgRasterizer();

// Registers an application font with Qt's font database. The font becomes a
// fallback for missing glyphs and is available to all rasterizers in the
// process. The host must own a QGuiApplication when calling either function.
RENDERLOOM_API bool addQtSvgFontFromFile(std::string_view path);
RENDERLOOM_API bool addQtSvgFontFromData(std::string_view data);

} // namespace renderloom
