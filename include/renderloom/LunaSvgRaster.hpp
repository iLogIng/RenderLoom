#pragma once

#include <memory>
#include <string_view>

#include "renderloom/Export.hpp"
#include "renderloom/Raster.hpp"

namespace renderloom {

// LunaSVG bitmap adapter. Returns nullptr when the adapter is not part of the
// build.
RENDERLOOM_API std::unique_ptr<SvgRasterizer> createLunaSvgRasterizer();

// Registers a font face for text elements. LunaSVG does not read system font
// configuration by itself; hosts should register the families their SVGs
// reference for deterministic output.
RENDERLOOM_API bool addLunaSvgFontFromFile(std::string_view family,
                                           bool bold,
                                           bool italic,
                                           std::string_view path);

} // namespace renderloom
