#pragma once
#include "engine/game/GameCore.h"
#include "engine/game/Script.h"
#include <string_view>

namespace aiverse::lib::mechanics::authoring {

// GPU-TWIN: exempt — one validated command card and its seat cursor, no bulk work.
// SIMD: exempt — ordered admission and dispatch to the existing action owners.
struct ActionCursor {
    uint32_t tick = 0, sequence = 0;
    uint8_t accepted = 0;
};
inline void io(Archive& ar, ActionCursor& c) {
    ar(c.tick, c.sequence, c.accepted);
    if (c.accepted > 1 || (!c.accepted && (c.tick || c.sequence))) ar.fail();
}

enum class ActionGroup { None, Time, Physics, Rules };
inline ActionGroup actionGroup(std::string_view id) {
    if (id.starts_with("chronos_") || id.starts_with("palimpsest_") ||
        id.starts_with("fold_") || id.starts_with("parallax_")) return ActionGroup::Time;
    if (id.starts_with("polaris_") || id.starts_with("resonance_") ||
        id.starts_with("umbra_")) return ActionGroup::Physics;
    if (id.starts_with("nexus_") || id.starts_with("oath_") ||
        id.starts_with("forensics_") || id.starts_with("glyph_")) return ActionGroup::Rules;
    return ActionGroup::None;
}

inline void installActionCursors(Simulation& sim) {
    sim.registerPersistentComponent<ActionCursor>("mechanics.action.cursor", 1);
    for (const auto& seat : sim.players())
        sim.world().add<ActionCursor>(sim.playerEntity(seat.slot));
}

inline SystemAccess actionAccess() {
    return SystemAccess{}.read<PlayerInfo, Owner, game::Unit>().readResource<PlayerRoster>()
        .write<ActionCursor>().hasOrderedEffects();
}

// Invoked by ScriptEngine after it validates rules, selected units, cooldown and cost.
// Interpret only declared slots. Unrelated top-level target and point are never trusted.
template<class Handler>
[[nodiscard]] bool runProjectAction(Simulation& sim, const game::ScriptCommandDef& def,
                                    const Command& wire, Handler handle) {
    if (def.native != "project_mechanics" || wire.type != game::kCmdScript ||
        wire.tick != sim.tick() || !wire.player || wire.units.size() != 1) return false;
    auto& w = sim.world();
    const auto seat = sim.playerEntity(wire.player);
    const auto* player = w.tryGetConst<PlayerInfo>(seat);
    const auto* cursor = w.tryGetConst<ActionCursor>(seat);
    if (!player || !player->alive || player->slot != wire.player ||
        player->controller == SeatController::Empty || !cursor) return false;
    // The transport orders by player and sequence within a tick. Zero is a valid first sequence.
    if (cursor->accepted && (wire.tick < cursor->tick ||
        (wire.tick == cursor->tick && wire.seq <= cursor->sequence))) return false;
    const auto source = wire.units.front();
    const auto* unit = w.tryGetConst<game::Unit>(source);
    const auto* owner = w.tryGetConst<Owner>(source);
    if (!owner || owner->player != wire.player || !unit || unit->hp <= Real{} ||
        (unit->flags & game::kUnitOffMap)) return false;

    Command action = wire;
    action.target = kNullEntity;
    action.point = {};
    if (def.args.size() > 1) return false;
    if (def.args.empty()) {
        if (!wire.args.empty()) return false;
    } else {
        const auto& arg = def.args.front();
        if (wire.args.size() != size_t(arg.slots())) return false;
        switch (arg.kind) {
        case game::ScriptArgDef::Unit: {
            action.target = Entity::fromPacked(uint64_t(wire.args[0]));
            const auto* other = w.tryGetConst<game::Unit>(action.target);
            const auto* control = w.tryGetConst<Owner>(action.target);
            if (!other || other->hp <= Real{} || (other->flags & game::kUnitOffMap) ||
                !control || control->player != wire.player) return false;
            action.args.clear();
            break;
        }
        case game::ScriptArgDef::Point:
            action.point = game::scriptCommandPoint(wire.args[0],wire.args[1]);
            action.args.clear();
            break;
        case game::ScriptArgDef::Int:
            if (wire.args[0] < arg.min || wire.args[0] > arg.max) return false;
            break;
        default: return false;
        }
    }
    if (!handle(sim, std::string_view(def.id), action)) return false;
    // A handler may spawn or remove entities. Reacquire the seat component after dispatch.
    w.get<ActionCursor>(seat) = {wire.tick, wire.seq, 1};
    return true;
}
} // namespace aiverse::lib::mechanics::authoring
