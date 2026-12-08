#pragma once

#include <memory>
#include <string>

#include "renderloom/Export.hpp"
#include "renderloom/Runtime.hpp"

namespace renderloom {

struct ThreadRuntimeConfig : RuntimeConfig {
    // Embedded runtime module source (the *-embed.mjs bundle). The host supplies
    // the text; the library never reads files or assets.
    std::string embeddedBundle;
};

// Creates a runtime that evaluates the bundle with an embedded QuickJS-ng
// context per lane. Returns nullptr and fills `errorMessage` on invalid
// configuration or when the build has no embedded runtime.
RENDERLOOM_API std::unique_ptr<RuntimeEnv> createThreadRuntime(
    const ThreadRuntimeConfig& config,
    std::string* errorMessage = nullptr);

} // namespace renderloom
