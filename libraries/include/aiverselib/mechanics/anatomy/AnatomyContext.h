#pragma once
// anatomy-damage: working step context shared across pipeline passes.
// Pure deterministic simulation (Q47.16 Fixed / integer only).

#include "AnatomyGeometry.h"
#include "AnatomyWoundAndSupport.h"
#include <algorithm>
#include <cstdint>
#include <map>
#include <vector>

namespace aiverse::lib::mechanics {

struct AnatomyHitOutcome {
    int64_t zoneId = 0;
    int32_t effectiveSeverEnergy = 0;
    int32_t overkillEnergy = 0;
    int32_t appliedLayerDamage = 0;
    int32_t structuralDamageApplied = 0;
    int32_t mitigatedTraumaMilli = 0;
    bool reachedStructuralLayer = false;
    bool hitApplied = false;
};

// Working execution context shared across pipeline passes.
class AnatomyStepContext final {
public:
    AnatomyStepContext(const AnatomyProfileDef& profile,
                       AnatomyBodyState& state,
                       uint32_t tick,
                       AnatomyStepResult& result)
        : profile_(profile),
          state_(state),
          tick_(tick),
          result_(result) {
        rng_.restore(state_.rngState, state_.rngInc);
    }

    const AnatomyProfileDef& profile() const noexcept { return profile_; }
    AnatomyBodyState& state() noexcept { return state_; }
    const AnatomyBodyState& state() const noexcept { return state_; }
    uint32_t tick() const noexcept { return tick_; }
    AnatomyStepResult& result() noexcept { return result_; }
    Random& rng() noexcept { return rng_; }

    void flushRng() noexcept {
        state_.rngState = rng_.state();
        state_.rngInc = rng_.inc();
    }

    const AnatomyZoneDef* findZoneDef(int64_t zoneId) const noexcept {
        const auto it = profile_.zones.find(zoneId);
        return it == profile_.zones.end() ? nullptr : &it->second;
    }

    AnatomyZoneState* findZoneState(int64_t zoneId) noexcept {
        const auto it = state_.zones.find(zoneId);
        return it == state_.zones.end() ? nullptr : &it->second;
    }

    const AnatomyZoneState* findZoneState(int64_t zoneId) const noexcept {
        const auto it = state_.zones.find(zoneId);
        return it == state_.zones.end() ? nullptr : &it->second;
    }

    bool isZoneAlive(int64_t zoneId) const noexcept {
        const auto* zs = findZoneState(zoneId);
        return zs != nullptr && zs->isAlive();
    }

    // Collects rootZoneId and all currently alive descendants in canonical ascending ID order.
    std::vector<int64_t> collectAliveSubtree(int64_t rootZoneId) const {
        std::vector<int64_t> subtree;
        if (!isZoneAlive(rootZoneId)) {
            return subtree;
        }
        subtree.push_back(rootZoneId);
        bool added = true;
        while (added) {
            added = false;
            for (const auto& [zoneId, zoneDef] : profile_.zones) {
                if (!isZoneAlive(zoneId)) {
                    continue;
                }
                if (std::find(subtree.begin(), subtree.end(), zoneId) != subtree.end()) {
                    continue;
                }
                if (std::find(subtree.begin(), subtree.end(), zoneDef.parentId) != subtree.end()) {
                    subtree.push_back(zoneId);
                    added = true;
                }
            }
        }
        std::sort(subtree.begin(), subtree.end());
        return subtree;
    }

    std::vector<int64_t> directAliveChildren(int64_t parentZoneId) const {
        std::vector<int64_t> children;
        for (const auto& [zoneId, zoneDef] : profile_.zones) {
            if (zoneDef.parentId == parentZoneId && isZoneAlive(zoneId)) {
                children.push_back(zoneId);
            }
        }
        return children;
    }

    static bool isArmorOnlyZone(const AnatomyZoneDef& def) noexcept {
        for (const auto& layer : def.layers) {
            if (layer.kind != AnatomyLayerKind::Armor) {
                return false;
            }
        }
        return !def.layers.empty();
    }

    int32_t remainingNonArmorIntegrity(int64_t zoneId) const noexcept {
        const auto* def = findZoneDef(zoneId);
        const auto* zs = findZoneState(zoneId);
        if (!def || !zs) {
            return 0;
        }
        const bool armorOnly = isArmorOnlyZone(*def);
        int64_t sum = 0;
        for (std::size_t i = 0; i < def->layers.size(); ++i) {
            if (armorOnly || def->layers[i].kind != AnatomyLayerKind::Armor) {
                sum += zs->layerIntegrity[i];
            }
        }
        return static_cast<int32_t>(std::min<int64_t>(sum, kAnatomyMaxLayerIntegrity));
    }

    int32_t maxNonArmorIntegrity(int64_t zoneId) const noexcept {
        const auto* def = findZoneDef(zoneId);
        if (!def) {
            return 0;
        }
        const bool armorOnly = isArmorOnlyZone(*def);
        int64_t sum = 0;
        for (const auto& layer : def->layers) {
            if (armorOnly || layer.kind != AnatomyLayerKind::Armor) {
                sum += layer.maxIntegrity;
            }
        }
        return static_cast<int32_t>(std::min<int64_t>(sum, kAnatomyMaxLayerIntegrity));
    }

    // Registers a new fragment in the bounded active budget, retiring oldest entries FIFO.
    uint64_t registerFragment(int64_t rootZoneId, bool isGib) {
        const uint64_t id = state_.nextFragmentId++;
        state_.activeFragments.push_back({id, rootZoneId, tick_, isGib});
        while (state_.activeFragments.size() > profile_.maxActiveFragments) {
            const auto oldest = state_.activeFragments.front();
            state_.activeFragments.erase(state_.activeFragments.begin());
            result_.retiredFragments.push_back({oldest.fragmentId, oldest.rootZoneId});
        }
        return id;
    }

    uint64_t registerWound(AnatomyWoundRecord wound) {
        if (profile_.maxPersistentWounds > 0) {
            wound.woundId = state_.nextWoundId++;
            state_.wounds.push_back(wound);
            while (state_.wounds.size() > profile_.maxPersistentWounds) {
                const uint64_t oldestId = state_.wounds.front().woundId;
                state_.wounds.erase(state_.wounds.begin());
                result_.retiredWoundIds.push_back(oldestId);
            }
        } else {
            wound.woundId = ++transientWoundCounter_;
        }
        result_.wounds.push_back(wound);
        return wound.woundId;
    }

    void removeWoundsForZone(int64_t zoneId) {
        if (state_.wounds.empty()) {
            return;
        }
        for (const auto& w : state_.wounds) {
            if (w.zoneId == zoneId) {
                result_.retiredWoundIds.push_back(w.woundId);
            }
        }
        std::erase_if(state_.wounds, [zoneId](const AnatomyWoundRecord& w) {
            return w.zoneId == zoneId;
        });
    }

    static std::map<int32_t, int32_t> computeCapabilitySlots(const AnatomyProfileDef& profile,
                                                             const AnatomyBodyState& state) {
        std::map<int32_t, int32_t> slots;
        const bool lockstep = (profile.zones.size() == state.zones.size());
        auto sIt = state.zones.begin();
        for (const auto& [zoneId, zoneDef] : profile.zones) {
            const AnatomyZoneState* zsPtr = nullptr;
            if (lockstep && sIt != state.zones.end() && sIt->first == zoneId) {
                zsPtr = &sIt->second;
                ++sIt;
            } else {
                const auto it = state.zones.find(zoneId);
                if (it != state.zones.end()) zsPtr = &it->second;
            }
            if (!zsPtr) continue;
            const auto& zs = *zsPtr;
            for (const auto& cap : zoneDef.capabilities) {
                int32_t contrib = cap.intactMilli;
                if (!zs.isAlive()) {
                    contrib = cap.severedMilli;
                } else if (zs.fractured) {
                    contrib = cap.fracturedMilli;
                }
                slots[cap.slotId] = std::clamp<int32_t>(
                    slots[cap.slotId] + contrib, 0, kAnatomyMilliScale);
            }
        }
        return slots;
    }

private:
    const AnatomyProfileDef& profile_;
    AnatomyBodyState& state_;
    uint32_t tick_ = 0;
    AnatomyStepResult& result_;
    Random rng_{1};
    uint64_t transientWoundCounter_ = 0;
};

} // namespace aiverse::lib::mechanics
