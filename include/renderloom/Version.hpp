#pragma once

#include "renderloom/Export.hpp"

// Library version and the pinned renderer/runtime versions. These values are
// part of the compatibility surface: a host-side cache must include them, and a
// process worker must match runtimeVersion to be accepted.

#define RENDERLOOM_VERSION_MAJOR 0
#define RENDERLOOM_VERSION_MINOR 1
#define RENDERLOOM_VERSION_PATCH 0

#define RENDERLOOM_VERSION_ENCODE(major, minor, micro) (((major) * 10000) + ((minor) * 100) + ((micro) * 1))
#define RENDERLOOM_VERSION RENDERLOOM_VERSION_ENCODE(RENDERLOOM_VERSION_MAJOR, RENDERLOOM_VERSION_MINOR, RENDERLOOM_VERSION_PATCH)

#define RENDERLOOM_VERSION_XSTRINGIZE(major, minor, patch) #major"."#minor"."#patch
#define RENDERLOOM_VERSION_STRINGIZE(major, minor, patch) RENDERLOOM_VERSION_XSTRINGIZE(major, minor, patch)
#define RENDERLOOM_VERSION_STRING RENDERLOOM_VERSION_STRINGIZE(RENDERLOOM_VERSION_MAJOR, RENDERLOOM_VERSION_MINOR, RENDERLOOM_VERSION_PATCH)

namespace renderloom {

inline constexpr int kProtocolVersion = 1;
inline constexpr char kQuickJsRuntimeVersion[] = "quickjs-ng-0.18.0";
inline constexpr char kMathJaxVersion[] = "3.2.2";
inline constexpr char kMermaidVersion[] = "13.0.0-alpha.3";

} // namespace renderloom
