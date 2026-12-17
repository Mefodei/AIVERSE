#pragma once
#include <cstddef>
#include <cstdint>

namespace aiverse::game {
// Independent extensions of the archive checksum. Live state uses every bit.
inline constexpr uint32_t kHashCadence = 1u;
inline constexpr uint32_t kHashRegionsAndZones = 2u;
inline constexpr uint32_t kHashWaves = 4u;

// Built-in match state that the World tree should not offer as selectable scene objects.
std::size_t nonSceneSavePoolCount();
}
