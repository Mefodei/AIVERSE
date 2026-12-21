#pragma once

#include "engine/mechanics/TimeFields.h"
#include <aiverselib/mechanics/Parallax.h>
#include <aiverselib/mechanics/portals-rewind/ChronosEcs.h>
#include <aiverselib/mechanics/portals-rewind/Fold.h>
#include <aiverselib/mechanics/portals-rewind/Palimpsest.h>
#include <algorithm>
#include <string_view>
#include <utility>

namespace aiverse::lib::mechanics::authoring {

// The map selects the allowed seat. It cannot grant an authenticated player
// control of that seat or bypass the project's ordinary source permission.
struct ChronosSource {
    uint8_t player = 1, maxDoubles = 2;
};
inline void io(Archive& ar, ChronosSource& value) {
    ar(value.player, value.maxDoubles);
    if (!value.player || value.player > 8 || !value.maxDoubles || value.maxDoubles > 8) ar.fail();
}

namespace time_detail {
// A composed host may already have registered chronos.clip through
// addChronosPlayback, or may install a later batch during the same setup.
template<class T>
inline void registerOwner(Simulation& sim, const char* name) {
    const auto ids = sim.persistentEcs().componentIds();
    if (std::find(ids.begin(), ids.end(), name) == ids.end())
        sim.registerPersistentComponent<T>(name);
}

inline const ChronosSource* controlled(const Simulation& sim, Entity e, uint8_t player) {
    if (!player || player > 8) return nullptr;
    const auto& w = sim.world();
    const auto* source = w.tryGetConst<ChronosSource>(e);
    const auto* seat = w.tryGetConst<PlayerInfo>(sim.playerEntity(player));
    return source && source->player == player && seat && seat->slot == player &&
           seat->alive && seat->controller != SeatController::Empty ? source : nullptr;
}
inline int setting(const Binding& binding, const Field& field) {
    return int(std::clamp<int64_t>(binding.config.getInt(field.key, field.initial),
                                   field.low, field.high));
}
} // namespace time_detail

// Start only on demand. A dormant map placement should not allocate a
// 30-second command ring. Capture accepted inputs and idle ticks through the
// existing Chronos owner. Replayed actions still require live authorization.
template<class Authorize>
[[nodiscard]] inline bool beginProjectChronos(Simulation& sim, Entity e, uint8_t player,
                                             Authorize authorize) {
    return time_detail::controlled(sim, e, player) &&
           authorize(std::as_const(sim.world()), e, player) && beginChronosRecording(sim, e, player);
}
template<class Authorize>
[[nodiscard]] inline Entity confirmProjectChronos(Simulation& sim, const Command& cmd,
                                                 uint16_t type, Authorize authorize) {
    if (cmd.units.size() != 1) return {};
    const auto* source = time_detail::controlled(sim, cmd.units.front(), cmd.player);
    if (!source) return {};
    return confirmChronosSpawn(sim, cmd, type, source->maxDoubles, authorize);
}

// Carry and collision identities come from the physical object owner. This
// policy is attached to the same entity, without reserving collider IDs.
struct ParallaxPolicy {
    ParallaxLimits limits{};
    ParallaxMass mass = ParallaxMass::KeepDensity;
};
inline void io(Archive& ar, ParallaxPolicy& policy) {
    auto& l = policy.limits;
    uint8_t density = uint8_t(policy.mass);
    ar(l.minDepth, l.maxDepth, l.minScale, l.maxScale, density);
    if (!valid(l) || l.maxDepth < 1_fx || l.maxDepth > 1000_fx ||
        l.maxScale < 1_fx || l.maxScale > 10_fx || density > 1) ar.fail();
    if (ar.ok() && !ar.writing()) policy.mass = ParallaxMass(density);
}
template<class Authorize>
[[nodiscard]] inline ParallaxReview confirmProjectParallax(
        World& w, world::SpatialWorld& space, const ParallaxRequest& request,
        const ParallaxView& from, const ParallaxView& to, nav::NavLink& link, Authorize authorize) {
    const auto* policy = w.tryGetConst<ParallaxPolicy>(request.entity);
    if (!policy) return {};
    return confirmParallaxPlacement(w, space, request, from, to, policy->limits,
                                    policy->mass, link, authorize);
}

// Local IDs belong to one pair. Its parent entity supplies the world transform.
// Persist both live gates, including an independently closed destination.
struct FoldPair {
    PortalSet gates;
};
inline void io(Archive& ar, FoldPair& pair) {
    if (ar.writing() && (pair.gates.size() != 2 || !pair.gates.contains(1) ||
                         !pair.gates.contains(2))) {
        ar.fail();
        return;
    }
    for (int id : {1, 2}) {
        auto& gate = pair.gates[id];
        ar(gate.id, gate.link, gate.center, gate.normal, gate.up, gate.halfWidth,
           gate.halfHeight, gate.open, gate.speedScale);
        if (!ar.ok() || gate.id != id || gate.halfWidth < Real::fromRatio(1,10) ||
            gate.halfHeight < Real::fromRatio(1,10) || gate.halfWidth > 50_fx ||
            gate.halfHeight > 50_fx) {
            ar.fail();
            return;
        }
    }
    auto geometry = pair.gates;
    geometry.at(1).open = geometry.at(2).open = true;
    if (!mapFoldPoint(geometry, 1, {})) ar.fail();
}

// GPU-TWIN: exempt — install opt-in ECS schemas and decode map settings at setup.
// SIMD: exempt — discrete registration and owner calls on heterogeneous entities.
inline void installTime(Simulation& sim, std::span<const Binding> bindings) {
    auto& w = sim.world();
    bool chronos = false, history = false, placement = false, fold = false;
    for (const auto& binding : bindings) {
        const auto e = binding.entity;
        if (!binding.spec || !binding.spec->id || !w.alive(e)) continue;
        const std::string_view id(binding.spec->id);
        const auto value = [&](const Field& field) { return time_detail::setting(binding, field); };
        if (id == "Chronos") {
            if (w.has<ChronosSource>(e)) continue;
            if (!chronos) {
                time_detail::registerOwner<ChronosSource>(sim, "project.chronos.source");
                time_detail::registerOwner<ChronosAdmission>(sim, "chronos.admission");
                time_detail::registerOwner<ChronosClip>(sim, "chronos.clip");
                chronos = true;
            }
            w.add<ChronosSource>(e, ChronosSource{uint8_t(value(chronosFields[0])),
                                                 uint8_t(value(chronosFields[1]))});
            if (!w.has<ChronosAdmission>(e)) w.add<ChronosAdmission>(e);
        } else if (id == "Palimpsest") {
            if (w.has<PalimpsestHistory>(e) || w.has<StructureState>(e)) continue;
            if (!history) {
                time_detail::registerOwner<StructureState>(sim, "project.palimpsest.structure");
                time_detail::registerOwner<PalimpsestHistory>(sim, "project.palimpsest.history");
                history = true;
            }
            StructurePiece part;
            part.id = 1;
            part.box = {{}, {1_fx, 1_fx, 1_fx}};
            part.anchored = true;
            part.health = value(palimpsestFields[1]);
            part.armor = value(palimpsestFields[2]);
            StructureState structure;
            if (!addPiece(structure, part)) continue;
            w.add<StructureState>(e, std::move(structure));
            auto& past = w.add<PalimpsestHistory>(e, PalimpsestHistory{
                e, part.id, uint32_t(value(palimpsestFields[0]))});
            (void)past.record(w, e, sim.tick());
        } else if (id == "Parallax") {
            if (w.has<ParallaxPolicy>(e)) continue;
            if (!placement) {
                time_detail::registerOwner<ParallaxPolicy>(sim, "project.parallax.policy");
                placement = true;
            }
            auto& policy = w.add<ParallaxPolicy>(e);
            policy.limits.maxDepth = Real::fromInt(value(parallaxFields[0]));
            policy.limits.maxScale = Real::fromRatio(value(parallaxFields[1]), 100);
            policy.mass = value(parallaxFields[2]) ? ParallaxMass::KeepDensity : ParallaxMass::KeepMass;
        } else if (id == "Fold") {
            if (w.has<FoldPair>(e)) continue;
            if (!fold) {
                time_detail::registerOwner<FoldPair>(sim, "project.fold.pair");
                time_detail::registerOwner<FoldBudget>(sim, "project.fold.budget");
                fold = true;
            }
            auto& gates = w.add<FoldPair>(e).gates;
            auto& entry = gates[1];
            entry.id = 1;
            entry.link = 2;
            entry.halfWidth = Real::fromRatio(value(foldFields[0]), 100);
            entry.halfHeight = Real::fromRatio(value(foldFields[1]), 100);
            entry.open = value(foldFields[3]) != 0;
            auto& exit = gates[2];
            exit = entry;
            exit.id = 2;
            exit.link = 1;
            exit.center.x = Real::fromInt(value(foldFields[2]));
            exit.normal = {1_fx, {}, {}};
        }
    }
}

} // namespace aiverse::lib::mechanics::authoring
