#pragma once
#include <aiverselib/BehaviorRuntime.h>
#include "engine/game/TransmuteMap.h"
#include "engine/mechanics/EcsTransmuteHost.h"
#include <optional>

namespace transmute_example {
namespace tx = aiverse::lib::mechanics::transmute;

// In this project's AI graph fact bit 0 means the plate needs more mass.
// A proposal cannot write the bodies or bypass the authoritative command checks.
inline std::optional<aiverse::Command> propose(const aiverse::lib::AiPlanningDefinition& tree,
    bool needsMass, uint8_t player, tx::Transfer request, uint32_t duration) {
    const auto result = aiverse::lib::evaluateAiDefinition(tree, needsMass ? 1u : 0u, {}, {});
    if (result.status != aiverse::lib::AiPlanStatus::Found || result.waiting || result.action != 1)
        return std::nullopt;
    return tx::bodyCommand(aiverse::game::kCmdTransmute, player, tx::BodyField::Mass,
                           tx::BodyAction::Transfer, request, duration);
}
}
