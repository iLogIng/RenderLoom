#pragma once

#include <memory>

#include "renderloom/Export.hpp"
#include "renderloom/Raster.hpp"

namespace renderloom {

// QtSvg bitmap adapter. Returns nullptr when the adapter is not part of the
// build. The host must own a QGuiApplication before the first raster call.
RENDERLOOM_API std::unique_ptr<SvgRasterizer> createQtSvgRasterizer();

} // namespace renderloom
