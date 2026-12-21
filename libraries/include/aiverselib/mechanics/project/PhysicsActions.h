#pragma once
#include "PhysicsBindings.h"
#include "engine/game/GameCore.h"
#include "engine/mechanics/UmbraSupport.h"

namespace aiverse::lib::mechanics::authoring {

// The controlling entity owns the relationship. Never persist a pointer to a
// native body, or a duplicate transform, path or movement controller.
struct MagnetGrip { Entity target{}; uint8_t player{}; bool held{}; };
struct ShadowHold { Entity target{}; uint8_t player{}; };
struct ResonanceDrive { Real frequencyHz{}, level{}; uint32_t rises{}; uint8_t player{}; };

inline void io(Archive& ar, MagnetGrip& g) {
    ar(g.target,g.player,g.held);
    if (!ar.writing() && (g.target.valid() != bool(g.player) || (g.held && !g.player))) ar.fail();
}
inline void io(Archive& ar, ShadowHold& g) {
    ar(g.target,g.player);
    if (!ar.writing() && g.target.valid() != bool(g.player)) ar.fail();
}
inline void io(Archive& ar, ResonanceDrive& d) {
    ar(d.frequencyHz,d.level,d.rises,d.player);
    if (!ar.writing() && (!(d.frequencyHz >= 0_fx && d.frequencyHz <= 20000_fx &&
        d.level >= 0_fx && d.level <= 1_fx) || (d.frequencyHz > 0_fx) != bool(d.player))) ar.fail();
}

inline SystemAccess physicsActionAccess() {
    return SystemAccess::named("project.physics.actions")
        .read<Owner,Transform,game::Unit,game::Mobile,game::Buffs,game::LaneWalker,
              polaris::Magnet,resonance::Resonator,umbra::Projection>()
        .readResource<game::GameState>()
        .write<MagnetGrip,ShadowHold,ResonanceDrive>().hasOrderedEffects();
}

namespace physics_actions {
// GPU-TWIN: exempt — command admission, timed holds and dispatch to existing movement and mechanic owners.
// SIMD: exempt — sparse entity links with ordered effects, no new bulk kernel.
inline bool available(const World& world, Entity e, uint8_t player) {
    const auto* owner = world.tryGetConst<Owner>(e);
    const auto* unit = world.tryGetConst<game::Unit>(e);
    const auto* tr = world.tryGetConst<Transform>(e);
    constexpr auto blocked = game::kUnitOffMap | game::kUnitHidden | game::kUnitInTransit |
                             game::kUnitUnderConstruction | game::kUnitDisabled;
    const auto bounded = [](Real value){ return value >= -100000_fx && value <= 100000_fx; };
    return player && owner && owner->player == player && unit && unit->hp > 0_fx &&
        !(unit->flags & blocked) && tr && bounded(tr->pos.x) && bounded(tr->pos.y) && bounded(tr->pos.z);
}
inline bool mobile(const World& w, Entity source, Entity target, uint8_t player) {
    return source != target && available(w,target,player) && w.has<game::Mobile>(target) &&
        w.has<game::Buffs>(target) && !w.has<game::LaneWalker>(target) &&
        !(w.tryGetConst<game::Unit>(target)->flags & (game::kUnitPossessed | game::kUnitFollower));
}
inline bool occupied(const World& w, Entity target) {
    bool found = false;
    w.eachExistingConst<MagnetGrip>([&](Entity, const MagnetGrip& grip){ found |= grip.target == target; });
    w.eachExistingConst<ShadowHold>([&](Entity, const ShadowHold& hold){ found |= hold.target == target; });
    return found;
}
inline Vec3 attraction(const World& w, Entity source, Entity target) {
    const auto* a = w.tryGetConst<polaris::Magnet>(source);
    const auto* b = w.tryGetConst<polaris::Magnet>(target);
    if (!a || !b || a->pole == polaris::Pole::Passive) return {};
    return polaris::force(*b,*a,w.tryGetConst<Transform>(source)->pos - w.tryGetConst<Transform>(target)->pos);
}
inline bool supported(Simulation& sim, Entity source, Entity target) {
    const auto& w = sim.world();
    const auto* p = w.tryGetConst<umbra::Projection>(source);
    if (!p) return false;
    const auto shape = umbra::project(*p);
    const auto local = w.tryGetConst<Transform>(target)->pos - w.tryGetConst<Transform>(source)->pos;
    if (!shape || fxAbs(local.y-p->receiverY) > Real::fromRatio(1,2)) return false;
    const auto& types = game::hostOf(sim).rules().types;
    const auto type = w.tryGetConst<game::Unit>(target)->type;
    return type < types.size() && bool(umbra::carry(umbra::Support{*shape,*shape,local.xz(),types[type].radius}));
}
inline void drive(World& world, Entity source, ResonanceDrive& drive) {
    const auto* r = world.tryGetConst<resonance::Resonator>(source);
    if (!r || (drive.player && !available(world,source,drive.player))) {
        drive = {};
        return;
    }
    const resonance::Drive pulse{drive.frequencyHz,drive.player ? 1_fx : 0_fx};
    const auto response = resonance::advance(pulse,*r,drive.level);
    drive.level = response.level;
    if (!response.crossed) return;
    if (drive.rises < UINT32_MAX) ++drive.rises;
    if (auto* magnet = world.tryGet<polaris::Magnet>(source)) {
        if (magnet->pole == polaris::Pole::North) magnet->pole = polaris::Pole::South;
        else if (magnet->pole == polaris::Pole::South) magnet->pole = polaris::Pole::North;
    }
}
inline void hold(Simulation& sim, Entity e) {
    // One-tick lease on the regular unit status, never shorten a different stun.
    auto& until = sim.world().get<game::Buffs>(e).stunUntil;
    if (sim.tick() < UINT32_MAX) until = std::max(until,sim.tick()+1);
}

inline void guide(Simulation& sim, Entity source, MagnetGrip& grip) {
    auto& w = sim.world();
    if (!available(w,source,grip.player) || !mobile(w,source,grip.target,grip.player)) {
        grip = {};
        return;
    }
    const auto target = grip.target;
    const auto force = attraction(w,source,target);
    const Vec3 delta = w.tryGetConst<Transform>(source)->pos - w.tryGetConst<Transform>(target)->pos;
    const auto planar = force.xz();
    if (planar == Vec2{}) { grip = {}; return; }
    const bool attracts = planar.dot(delta.xz()) > 0_fx;
    if (attracts && delta.xz().length() <= 1_fx) {
        grip.held = true;
        hold(sim,target);
        return;
    }
    const auto* motion = w.tryGetConst<game::Mobile>(target);
    if (motion->moving || motion->pathWait) { grip = {}; return; }
    grip.held = false;
    // A guided, speed-limited step. GameCore alone decides path, collision,
    // avoidance and position. Never leave a residual path after this phase.
    Vec3 goal = w.tryGetConst<Transform>(target)->pos;
    const auto length = planar.length();
    if (length <= 0_fx) { grip = {}; return; }
    const auto distance = fxMin(1_fx,length*sim.dt());
    goal += Vec3{force.x,{},force.z} / length * distance;
    auto& host = game::hostOf(sim);
    const auto& grid = host.state(sim).grid;
    if (!grid.inside(grid.cellX(goal.x),grid.cellY(goal.z))) { grip = {}; return; }
    host.moveTo(sim,target,goal,0_fx);
}
inline void step(Simulation& sim) {
    auto& world = sim.world();
    if (auto* drives = world.prepareExistingWrite<ResonanceDrive>()) {
        for (size_t i=0; i<drives->size(); ++i) {
            auto& channel = drives->dataAt(i);
            if (channel.player || channel.level > 0_fx) drive(world,drives->entityAt(i),channel);
        }
    }
    if (auto* pins = world.prepareExistingWrite<ShadowHold>()) {
        for (size_t i=0; i<pins->size(); ++i) {
            auto& pin = pins->dataAt(i);
            if (!pin.player) continue;
            const auto e = pins->entityAt(i);
            if (available(world,e,pin.player) && mobile(world,e,pin.target,pin.player) && supported(sim,e,pin.target))
                hold(sim,pin.target);
            else pin = {};
        }
    }
    if (auto* grips = world.prepareExistingWrite<MagnetGrip>()) {
        for (size_t i=0; i<grips->size(); ++i) {
            auto& grip = grips->dataAt(i);
            if (grip.player) guide(sim,grips->entityAt(i),grip);
        }
    }
}
} // namespace physics_actions

inline bool physicsAction(Simulation& sim, std::string_view action, const Command& cmd) {
    using namespace physics_actions;
    auto& w = sim.world();
    if (cmd.units.size()!=1 || cmd.tick != sim.tick() || cmd.point != Vec3{}) return false;
    const auto e = cmd.units.front();
    if (!available(w,e,cmd.player)) return false;
    if (action == "resonance_drive" || action == "resonance_stop") {
        const auto* d = w.tryGetConst<ResonanceDrive>(e);
        if (!d || (d->player && d->player != cmd.player) || !w.has<resonance::Resonator>(e) || cmd.target.valid())
            return false;
        if (action == "resonance_drive") {
            if (cmd.args.size()!=1 || cmd.args[0]<1 || cmd.args[0]>20000) return false;
            auto& out = w.get<ResonanceDrive>(e);
            out.frequencyHz = Real::fromInt(cmd.args[0]);
            out.player = cmd.player;
        } else {
            if (!cmd.args.empty() || !d->player) return false;
            auto& out = w.get<ResonanceDrive>(e);
            out.frequencyHz = {};
            out.player = 0;
        }
        return true;
    }
    if (!cmd.args.empty()) return false;
    if (action == "polaris_release" || action == "umbra_release") {
        if (cmd.target.valid()) return false;
        if (action == "polaris_release") {
            const auto* grip = w.tryGetConst<MagnetGrip>(e);
            if (!grip || grip->player != cmd.player) return false;
            w.get<MagnetGrip>(e) = {};
        } else {
            const auto* pin = w.tryGetConst<ShadowHold>(e);
            if (!pin || pin->player != cmd.player) return false;
            w.get<ShadowHold>(e) = {};
        }
        return true;
    }
    if (action != "polaris_engage" && action != "umbra_pin") return false;
    const auto target = cmd.target;
    if (!mobile(w,e,target,cmd.player) || occupied(w,target)) return false;
    const auto* state = w.resourceConst<game::GameState>();
    if (!state || state->grid.surf) return false;
    if (action == "polaris_engage") {
        const auto* grip = w.tryGetConst<MagnetGrip>(e);
        const auto* motion = w.tryGetConst<game::Mobile>(target);
        if (!grip || grip->player || motion->moving || motion->pathWait || game::hostOf(sim).rules().movement.asyncPaths ||
            attraction(w,e,target).xz() == Vec2{}) return false;
        w.get<MagnetGrip>(e) = {target,cmd.player,false};
    } else {
        const auto* pin = w.tryGetConst<ShadowHold>(e);
        if (!pin || pin->player || !supported(sim,e,target)) return false;
        w.get<ShadowHold>(e) = {target,cmd.player};
    }
    return true;
}

inline void installPhysicsActions(Simulation& sim, std::span<const Binding> bindings) {
    bool grips=false, pins=false, drives=false;
    for (const auto& b : bindings) {
        if (!b.spec || !b.spec->id || !sim.world().alive(b.entity)) continue;
        const std::string_view id = b.spec->id;
        if (id=="Polaris" && sim.world().has<polaris::Magnet>(b.entity))
            physics_detail::attach(sim,b.entity,"polaris.grip",grips,MagnetGrip{});
        if (id=="Resonance" && sim.world().has<resonance::Resonator>(b.entity))
            physics_detail::attach(sim,b.entity,"resonance.drive",drives,ResonanceDrive{});
        if (id=="Umbra" && sim.world().has<umbra::Projection>(b.entity))
            physics_detail::attach(sim,b.entity,"umbra.hold",pins,ShadowHold{});
    }
    if (!grips && !pins && !drives) return;
    size_t phase=0;
    while (phase<sim.systemCount() && sim.systemName(phase)!="movement") ++phase;
    if (phase==sim.systemCount()) throw std::invalid_argument("Project physics requires GameCore movement");
    auto access = SystemAccess::named("project.physics.prepare").include(physicsActionAccess())
        .write<game::Unit,Transform,game::Mobile,game::Buffs,polaris::Magnet>()
        .writeResource<game::GameState>().stage("movement");
    sim.insertSystem(phase,std::move(access),physics_actions::step);
    const size_t afterMovement = phase+2;
    if (grips) sim.insertSystem(afterMovement,SystemAccess::named("project.physics.finish")
        .read<MagnetGrip>().write<game::Mobile>().hasOrderedEffects().stage("movement"),
        [](Simulation& s) {
            s.world().eachExistingConst<MagnetGrip>([&](Entity,const MagnetGrip& g) {
                if (g.player && !g.held && s.world().alive(g.target)) game::hostOf(s).stopMoving(s,g.target);
            });
        });
}
} // namespace aiverse::lib::mechanics::authoring
