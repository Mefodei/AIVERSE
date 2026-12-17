#pragma once
// anatomy-damage: focused service for zone healing, armour repair, and regrowable reattachment.
// Pure deterministic simulation (Q47.16 Fixed / integer only).

#include "AnatomyContext.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace aiverse::lib::mechanics {

class AnatomyRepairService final {
public:
    static bool apply(AnatomyStepContext& ctx, const AnatomyRepairCommand& cmd) {
        const auto* zoneDef = ctx.findZoneDef(cmd.zoneId);
        auto* zoneState = ctx.findZoneState(cmd.zoneId);
        if (!zoneDef || !zoneState || cmd.amount < 0 || cmd.amount > kAnatomyMaxLayerIntegrity) {
            return false;
        }

        switch (cmd.kind) {
            case AnatomyRepairKind::ReattachZone:
                return applyReattach(ctx, *zoneDef, *zoneState);
            case AnatomyRepairKind::HealLayer:
                return applyLayerRestore(*zoneDef, *zoneState, cmd.layerIndex, cmd.amount, false);
            case AnatomyRepairKind::RepairArmor:
                return applyLayerRestore(*zoneDef, *zoneState, cmd.layerIndex, cmd.amount, true);
        }
        return false;
    }

private:
    static bool applyReattach(AnatomyStepContext& ctx,
                              const AnatomyZoneDef& zoneDef,
                              AnatomyZoneState& zoneState) {
        if (!zoneDef.regrowable || zoneState.isAlive()) {
            return false;
        }
        // Cannot reattach a child zone while its parent zone is still detached.
        if (zoneDef.parentId != 0 && !ctx.isZoneAlive(zoneDef.parentId)) {
            return false;
        }
        zoneState.detached = false;
        zoneState.gibbed = false;
        zoneState.fractured = false;
        zoneState.exposedLayerIndex = 0;
        zoneState.accumulatedTraumaMilli = 0;
        for (std::size_t i = 0; i < zoneDef.layers.size(); ++i) {
            zoneState.layerIntegrity[i] = zoneDef.layers[i].maxIntegrity;
        }
        ctx.removeWoundsForZone(zoneDef.id);
        return true;
    }

    static bool applyLayerRestore(const AnatomyZoneDef& zoneDef,
                                  AnatomyZoneState& zoneState,
                                  int32_t layerIndex,
                                  int32_t amount,
                                  bool armorOnly) {
        if (!zoneState.isAlive() || amount <= 0) {
            return false;
        }
        if (layerIndex >= 0 && static_cast<std::size_t>(layerIndex) >= zoneDef.layers.size()) {
            return false;
        }

        bool restoredAny = false;
        for (std::size_t i = 0; i < zoneDef.layers.size(); ++i) {
            if (layerIndex >= 0 && static_cast<int32_t>(i) != layerIndex) {
                continue;
            }
            const auto& layerDef = zoneDef.layers[i];
            if (!layerDef.repairable) {
                continue;
            }
            if (armorOnly && layerDef.kind != AnatomyLayerKind::Armor) {
                continue;
            }
            if (!armorOnly && layerDef.kind == AnatomyLayerKind::Armor) {
                continue;
            }
            const int32_t before = zoneState.layerIntegrity[i];
            const int64_t restored = std::min<int64_t>(
                layerDef.maxIntegrity, int64_t(before) + int64_t(amount));
            zoneState.layerIntegrity[i] = static_cast<int32_t>(restored);
            if (zoneState.layerIntegrity[i] > before) {
                restoredAny = true;
            }
        }

        if (!restoredAny) {
            return false;
        }

        // Update exposed layer index and clear bone fracture once structural integrity recovers.
        zoneState.exposedLayerIndex = static_cast<uint8_t>(zoneDef.layers.size());
        bool boneStillBroken = false;
        for (std::size_t i = 0; i < zoneDef.layers.size(); ++i) {
            if (zoneState.layerIntegrity[i] > 0 &&
                zoneState.exposedLayerIndex == zoneDef.layers.size()) {
                zoneState.exposedLayerIndex = static_cast<uint8_t>(i);
            }
            if (isStructuralLayer(zoneDef.layers[i].kind)) {
                const int64_t curScaled = int64_t(zoneState.layerIntegrity[i]) * kAnatomyMilliScale;
                const int64_t threshold =
                    int64_t(zoneDef.layers[i].maxIntegrity) * zoneDef.fractureBoneRatioMilli;
                if (curScaled <= threshold) {
                    boneStillBroken = true;
                }
            }
        }
        if (!boneStillBroken) {
            zoneState.fractured = false;
        }
        return true;
    }
};

} // namespace aiverse::lib::mechanics
