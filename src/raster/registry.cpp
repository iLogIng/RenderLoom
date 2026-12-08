#include "renderloom/raster.h"

#include <map>
#include <mutex>

namespace renderloom {

namespace {

std::mutex& registryMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::map<RasterBackend, RasterizerFactory>& registry()
{
    static std::map<RasterBackend, RasterizerFactory> factories;
    return factories;
}

} // namespace

void registerRasterizer(RasterBackend backend, RasterizerFactory factory)
{
    if (backend == RasterBackend::none || factory == nullptr) {
        return;
    }
    std::lock_guard lock(registryMutex());
    registry()[backend] = factory;
}

void unregisterRasterizer(RasterBackend backend)
{
    std::lock_guard lock(registryMutex());
    registry().erase(backend);
}

std::vector<RasterBackend> availableRasterBackends()
{
    std::lock_guard lock(registryMutex());
    std::vector<RasterBackend> backends;
    for (const auto& [backend, factory] : registry()) {
        (void)factory;
        backends.push_back(backend);
    }
    return backends;
}

std::unique_ptr<SvgRasterizer> createRasterizer(RasterBackend backend)
{
    RasterizerFactory factory = nullptr;
    {
        std::lock_guard lock(registryMutex());
        const auto it = registry().find(backend);
        if (it == registry().end()) {
            return nullptr;
        }
        factory = it->second;
    }
    return factory();
}

std::string_view toString(RasterBackend backend)
{
    switch (backend) {
    case RasterBackend::lunasvg:
        return "lunasvg";
    case RasterBackend::qtsvg:
        return "qtsvg";
    case RasterBackend::none:
        break;
    }
    return "none";
}

SvgRasterizer::~SvgRasterizer() = default;

} // namespace renderloom
