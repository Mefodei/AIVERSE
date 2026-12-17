#pragma once
// anatomy-damage: optional pure bridge translating anatomical trauma events into
// NewWound inputs for engine/mechanics/WoundsDisease.h (no duplicate blood/infection owner).

#include "AnatomyTypes.h"
#include "engine/mechanics/WoundsDisease.h"
#include <algorithm>
#include <set>
#include <vector>

namespace aiverse::lib::mechanics {

class AnatomyWoundsBridge final {
public:
    static std::vector<NewWound> buildRequests(const AnatomyProfileDef& profile,
                                               int64_t bodyId,
                                               const AnatomyStepResult& result) {
        std::vector<NewWound> requests;
        if (bodyId <= 0) {
            return requests;
        }

        // Track zones severed this tick so we emit a single arterial wound rather than redundant cuts.
        std::set<int64_t> severedRoots;
        for (const auto& frag : result.severedFragments) {
            if (!severedRoots.insert(frag.rootZoneId).second) {
                continue;
            }
            const auto it = profile.zones.find(frag.rootZoneId);
            if (it != profile.zones.end() && it->second.severWoundType > 0) {
                requests.push_back({bodyId, it->second.severWoundType, frag.rootZoneId, 1000});
            }
        }

        for (const auto& frac : result.fractures) {
            if (severedRoots.contains(frac.zoneId)) {
                continue;
            }
            const auto it = profile.zones.find(frac.zoneId);
            if (it != profile.zones.end() && it->second.fractureWoundType > 0) {
                requests.push_back({bodyId, it->second.fractureWoundType, frac.zoneId, 750});
            }
        }

        std::set<int64_t> cutZones;
        for (const auto& cue : result.surfaceCues) {
            if (severedRoots.contains(cue.zoneId) || !cutZones.insert(cue.zoneId).second) {
                continue;
            }
            const auto it = profile.zones.find(cue.zoneId);
            if (it == profile.zones.end() || it->second.cutWoundType <= 0) {
                continue;
            }
            if (cue.exposedKind == AnatomyLayerKind::Armor ||
                cue.exposedKind == AnatomyLayerKind::Mechanical) {
                continue;
            }
            const int64_t severity = std::clamp<int64_t>(cue.intensityMilli, 50, 900);
            requests.push_back({bodyId, it->second.cutWoundType, cue.zoneId, severity});
        }

        return requests;
    }
};

} // namespace aiverse::lib::mechanics
