#pragma once
#include <cstdint>

namespace aiverse {
// The archive revision depends on the active components and numeric mode.
// The signature identifies the generation even for compact layout revisions.
inline constexpr uint32_t kSimulationSaveMagic = 0x35535641; // "AVS5"
inline constexpr uint32_t kLegacySimulationSaveMagic = 0x56535452; // "RTSV"
inline constexpr char kLegacySaveError[] =
    "AIVERSE 4.x or earlier save. Open it in the original game version. AIVERSE 5 cannot convert saves.";
} // namespace aiverse
