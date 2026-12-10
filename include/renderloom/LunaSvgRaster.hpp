#pragma once

#include <memory>
#include <string_view>

#include "renderloom/Export.hpp"
#include "renderloom/Raster.hpp"

namespace renderloom {

// LunaSVG bitmap adapter. Returns nullptr when the adapter is not part of the
// build.
RENDERLOOM_API std::unique_ptr<SvgRasterizer> createLunaSvgRasterizer();

// Registers a font face for text elements.
// LunaSVG does not read system font configuration by itself;
// hosts should register the families their SVGs reference,
// or pass an empty `family` to register a fallback face for missing glyphs.
// Font data is copied; the caller may release the buffer immediately.
//
// LunaSVG accepts TTF/OTF files. TTC collections are not supported by this API.
RENDERLOOM_API bool addLunaSvgFontFromFile(std::string_view family,
                                           bool bold,
                                           bool italic,
                                           std::string_view path);

RENDERLOOM_API bool addLunaSvgFontFromData(std::string_view family,
                                           bool bold,
                                           bool italic,
                                           std::string_view data);

} // namespace renderloom
