#pragma once

#include <string_view>

#include "renderloom/export.h"

namespace renderloom {

// Registers the LunaSVG bitmap backend with the core registry. Returns false
// when the adapter is disabled in this build.
RENDERLOOM_API bool installLunaSvgRasterizer();

// Registers a font face for text elements. LunaSVG does not read system font
// configuration; hosts must register the families their SVGs reference.
RENDERLOOM_API bool addLunaSvgFontFromFile(std::string_view family,
                                           bool bold,
                                           bool italic,
                                           std::string_view path);

} // namespace renderloom
