#pragma once

#include "renderloom/export.h"

namespace renderloom {

// Registers the QtSvg bitmap backend. The host must own a QGuiApplication
// instance before the first raster call.
RENDERLOOM_API bool installQtSvgRasterizer();

} // namespace renderloom
