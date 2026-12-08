#pragma once

#include "renderloom/export.h"

// Library version and the pinned renderer/runtime versions. These values are
// part of the compatibility surface: an SVG cache keyed by a host must include
// them, and a process worker must match runtimeVersion to be accepted.

#define RENDERLOOM_VERSION_MAJOR 0
#define RENDERLOOM_VERSION_MINOR 1
#define RENDERLOOM_VERSION_PATCH 0
#define RENDERLOOM_VERSION_STRING "0.1.0"

namespace renderloom {

inline constexpr int kProtocolVersion = 1;
inline constexpr char kQuickJsRuntimeVersion[] = "quickjs-ng-0.18.0";
inline constexpr char kMathJaxVersion[] = "3.2.2";
inline constexpr char kMermaidVersion[] = "13.0.0-alpha.3";

} // namespace renderloom
