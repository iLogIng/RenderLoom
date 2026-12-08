#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

#include "renderloom/Export.hpp"

namespace renderloom {

// Non-owning, generational job handle issued by the renderer facade.
//
// `index` selects a job slot and `generation` validates the instance. A handle
// is valid only while its slot is alive; completing or cancelling a job bumps
// the generation, so stale handles become harmless no-ops.
struct JobHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] bool valid() const noexcept { return generation != 0; }
    friend bool operator==(const JobHandle&, const JobHandle&) = default;
};

} // namespace renderloom

namespace std {

template <>
struct hash<renderloom::JobHandle> {
    std::size_t operator()(const renderloom::JobHandle& handle) const noexcept
    {
        const std::size_t index = static_cast<std::size_t>(handle.index);
        const std::size_t generation = static_cast<std::size_t>(handle.generation);
        return index ^ (generation * static_cast<std::size_t>(0x9e3779b97f4a7c15ull));
    }
};

} // namespace std
