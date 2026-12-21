#pragma once
#include <aiverselib/BehaviorRuntime.h>
#include "engine/game/Script.h"
#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <string_view>

namespace workshop {

// Stable graph action IDs are one-based. They do not depend on rules.json
// member order, localized labels or the engine's script command indices.
inline constexpr std::array<std::string_view, 19> actions{
    "chronos_move", "chronos_echo", "nexus_pulse", "oath_equip",
    "forensics_interview", "glyph_learn", "glyph_toggle", "fold_cross",
    "polaris_engage", "polaris_release", "resonance_drive", "resonance_stop",
    "umbra_pin", "umbra_release", "fold_toggle", "palimpsest_break",
    "palimpsest_restore", "parallax_far", "parallax_near"
};

// GPU-TWIN: exempt — bounded command routing through the existing AI tree.
// Offers belong to one seat and tick. The graph may select an offered command,
// never construct a new target or apply an effect to the world.
inline std::optional<aiverse::Command> propose(const aiverse::lib::AiPlanningDefinition& tree,
    const aiverse::World& world, uint8_t seat, uint32_t tick, std::span<const aiverse::Command> offers) {
    using namespace aiverse;
    if (!seat || offers.empty() || offers.size() > actions.size()) return std::nullopt;
    const auto& defs = game::scriptCommands(world);
    std::array<const Command*, actions.size()> slots{};
    lib::AiFacts facts = 0;
    for (const auto& cmd : offers) {
        if (cmd.player != seat || cmd.tick != tick || cmd.type != game::kCmdScript ||
            cmd.param < 0 || size_t(cmd.param) >= defs.size()) return std::nullopt;
        const auto& def = defs[size_t(cmd.param)];
        if (def.native != "project_mechanics") return std::nullopt;
        auto found = std::find(actions.begin(), actions.end(), def.id);
        if (found == actions.end()) return std::nullopt;
        const auto i = size_t(found - actions.begin());
        if (slots[i]) return std::nullopt;
        slots[i] = &cmd;
        facts |= lib::AiFacts(1) << i;
    }
    const auto result = lib::evaluateAiDefinition(tree, facts, {}, {});
    if (result.status != lib::AiPlanStatus::Found || result.waiting ||
        result.action == 0 || result.action > slots.size()) return std::nullopt;
    const auto* chosen = slots[result.action - 1];
    if (!chosen) return std::nullopt;
    return *chosen;
}

} // namespace workshop
