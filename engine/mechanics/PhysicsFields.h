#pragma once
#include "engine/mechanics/MechanicFields.h"

namespace aiverse::lib::mechanics::authoring {

inline constexpr Field polarisFields[] = {
    {"pole", "Pole (-1 south, 0 passive, 1 north)", -1, 1, 1},
    {"susceptibilityPct", "Susceptibility (%)", 0, 100, 100},
    {"radiusCm", "Field radius (cm)", 1, 1000000, 400},
    {"maxForceN", "Maximum force (N)", 1, 1000000, 60},
};
inline constexpr Field resonanceFields[] = {
    {"naturalHz", "Natural frequency (Hz)", 1, 20000, 80},
    {"halfWidthHz", "Half bandwidth (Hz)", 1, 20000, 6},
    {"dampingPct", "Envelope damping per tick (%)", 1, 100, 25},
    {"thresholdPct", "Activation threshold (%)", 1, 100, 50},
};
inline constexpr Field umbraFields[] = {
    {"lightXcm", "Light offset X (cm)", -12800, 12800, 0},
    {"lightHeightCm", "Light height (cm)", 200, 12800, 400},
    {"casterHeightCm", "Plate height (cm)", 1, 150, 100},
    {"halfWidthCm", "Plate half width (cm)", 10, 12800, 100},
};
inline constexpr Spec physicsSpecs[] = {
    {"Polaris", "POLARIS", "Set a magnetic pole or a passive target for pair forces.", polarisFields},
    {"Resonance", "RESONANCE", "Tune the response to mechanical vibration.", resonanceFields},
    {"Umbra", "UMBRA", "Project a triangular plate onto the local floor under a point light.", umbraFields},
};
} // namespace aiverse::lib::mechanics::authoring
