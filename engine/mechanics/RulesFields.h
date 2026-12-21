#pragma once
#include "engine/mechanics/MechanicFields.h"

namespace aiverse::lib::mechanics::authoring {

inline constexpr Field nexusFields[] = {
    {"channel", "Pair channel", 1, 65535, 1},
    {"shareBps", "Damage shared (basis points)", 0, 10000, 5000}
};
inline constexpr Field oathFields[] = {
    {"durationTicks", "Duration (ticks)", 1, 360000, 600},
    {"forbiddenEquipBit", "Forbidden equipment tag bit", 0, 63, 0},
    {"rewardBit", "Reward tag bit", 0, 63, 1},
    {"breachEffect", "Breach effect ID (0 disables)", 0, 65535, 1}
};
inline constexpr Field forensicsFields[] = {
    {"credibility", "Witness credibility (per mille)", 0, 1000, 1000},
    {"acceptance", "Minimum trust times credibility", 0, 1000000, 250000},
    {"topicBit", "Initial knowledge bit", 0, 63, 0},
    {"shareEvidence", "Share initial topic (0 or 1)", 0, 1, 0}
};
inline constexpr Field glyphFields[] = {
    {"player", "Learner player slot", 1, 255, 1},
    {"revision", "Vocabulary revision", 1, 65535, 1},
    {"knownSigns", "Known gate signs", 0, 2, 0}
};

inline constexpr Spec rulesSpecs[] = {
    {"Nexus", "NEXUS", "Share damage with exactly one other entity on this channel.", nexusFields},
    {"Oath", "OATH", "Grant a reward until the vow expires or forbidden gear is equipped.", oathFields},
    {"Forensics", "FORENSICS", "Keep a private evidence file and control witness disclosure.", forensicsFields},
    {"Glyph", "GLYPH", "Give a learner a private notebook for a two-sign gate phrase.", glyphFields}
};

} // namespace aiverse::lib::mechanics::authoring
