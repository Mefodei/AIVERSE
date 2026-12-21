#pragma once
#include "engine/mechanics/MechanicFields.h"

namespace aiverse::lib::mechanics::authoring {

inline constexpr Field chronosFields[] = {
    {"player", "Controlling player slot", 1, 8, 1},
    {"maxDoubles", "Active doubles per source", 1, 8, 2}
};
inline constexpr Field palimpsestFields[] = {
    {"historyTicks", "History window (ticks)", 1, 3600, 120},
    {"health", "Initial health", 1, 1000000, 100},
    {"armor", "Armor per hit", 0, 10000, 0}
};
inline constexpr Field parallaxFields[] = {
    {"maxDepthM", "Maximum depth (m)", 1, 1000, 100},
    {"maxScalePercent", "Maximum size (%)", 100, 1000, 300},
    {"keepDensity", "Preserve density (0 keeps mass)", 0, 1, 1}
};
inline constexpr Field foldFields[] = {
    {"halfWidthCm", "Half width (cm)", 10, 5000, 100},
    {"halfHeightCm", "Half height (cm)", 10, 5000, 150},
    {"exitOffsetM", "Local exit offset (m)", 1, 1000, 10},
    {"open", "Initially open", 0, 1, 1}
};
inline constexpr Spec timeSpecs[] = {
    {"Chronos", "CHRONOS", "Replay accepted actions for a player-controlled source.", chronosFields},
    {"Palimpsest", "PALIMPSEST", "Record damage to a local structural piece.", palimpsestFields},
    {"Parallax", "PARALLAX", "Set placement limits and mass policy for a carried object.", parallaxFields},
    {"Fold", "FOLD", "Link two perpendicular gates in the object's local frame.", foldFields}
};

} // namespace aiverse::lib::mechanics::authoring
