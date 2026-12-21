#pragma once
#include "TimeBindings.h"
#include "engine/game/GameCore.h"
#include "engine/mechanics/Persistence.h"

namespace aiverse::lib::mechanics {
// Carry owns free props. Register its real instance and pose with the project
// only when a placement is present. Collision generations are host-local.
inline void io(Archive& ar, CarryableDef& v) {
    ar(v.id, v.collider, v.mass, v.half, v.throwable);
    if (!valid(v) || !v.collider) ar.fail();
}
inline void io(Archive& ar, CarryObjectPose& v) {
    ar(v.id, v.position);
    if (v.id <= 0 || !physBounded(v.position)) ar.fail();
}

namespace authoring {
struct TimeOrigin { Vec3 point{}; uint32_t first = 0; };
struct TimeDouble {
    MotionState motion{};
    Vec3 goal{};
    Real speed{};
    uint8_t layer{};
};
struct TimeClaim { uint8_t player = 0; int64_t debris = 0; uint32_t sample = 0; };
inline void io(Archive& ar, TimeOrigin& v) {
    ar(v.point, v.first);
    if (!policyBounded(v.point)) ar.fail();
}
inline void io(Archive& ar, TimeDouble& v) {
    ar(v.motion, v.goal, v.speed, v.layer);
    if (!policyBounded(v.goal) || !(v.speed > Real{} && v.speed <= 100_fx)) ar.fail();
}
inline void io(Archive& ar, TimeClaim& v) {
    ar(v.player, v.debris, v.sample);
    if (v.debris < 0 || bool(v.debris) != bool(v.player)) ar.fail();
}

namespace time_detail {
inline bool controls(const World& world, Entity e, uint8_t player) {
    const auto* owner = world.tryGetConst<Owner>(e);
    const auto* unit = world.tryGetConst<game::Unit>(e);
    return owner && player && owner->player == player && unit && unit->hp > Real{} &&
        !(unit->flags & (game::kUnitOffMap | game::kUnitDisabled | game::kUnitUnderConstruction |
                         game::kUnitInTransit | game::kUnitPossessed | game::kUnitFollower));
}
inline bool passable(const World& w, Vec3 point, uint8_t layer) {
    const auto* state = w.resourceConst<game::GameState>();
    int x, z;
    return state && policyBounded(point) && state->grid.cellXY(point,x,z) &&
           state->grid.passable(x,z,layer);
}
inline bool walkable(const World& world, Vec3 from, Vec3 to, uint8_t layer) {
    const auto* state = world.resourceConst<game::GameState>();
    int x0,z0,x1,z1;
    return state && state->grid.cellXY(from,x0,z0) && state->grid.cellXY(to,x1,z1) &&
           state->grid.passable(x1,z1,layer) && state->grid.lineWalkable(x0,z0,x1,z1,layer);
}
inline const game::UnitType* mobile(Simulation& sim, Entity e) {
    const auto& w = sim.world();
    if (!w.has<game::Mobile>(e) || !w.has<game::Orders>(e) || !w.has<Transform>(e)) return nullptr;
    const auto& types = game::hostOf(sim).rules().types;
    const auto type = w.tryGetConst<game::Unit>(e)->type;
    return type < types.size() && types[type].speed > Real{} && types[type].speed <= 100_fx ?
        &types[type] : nullptr;
}
// GPU-TWIN: exempt — resolve one authorized order using the existing movement owner.
// SIMD: exempt — one action, one source and one clip cursor.
inline bool chronosOrder(Simulation& sim, Entity e, const Command& cmd, bool echo) {
    auto& w = sim.world();
    const auto* rule = controlled(sim,e,cmd.player);
    const auto* type = mobile(sim,e);
    if (!rule || !type) return false;
    auto* origin = w.tryGet<TimeOrigin>(e);
    auto* clip = w.tryGet<ChronosClip>(e);
    if (echo) {
        if (!origin || !clip || origin->first != clip->firstTick ||
            !passable(w,origin->point,type->pathLayer)) return false;
        const auto start = origin->point;
        const Entity actor = spawnChronosDouble(sim,e,cmd.player,rule->maxDoubles);
        if (!actor.valid()) return false;
        w.add<Transform>(actor,Transform{start,start,{}});
        w.add<TimeDouble>(actor,TimeDouble{{},start,type->speed,type->pathLayer});
        return true;
    }
    if (cmd.point.y != Real{} || !passable(w,cmd.point,type->pathLayer)) return false;
    // Once the first recorded move has left the ring, the corresponding
    // starting transform is stale. Begin a fresh route on the next order.
    if (clip && origin && clip->firstTick != origin->first) {
        w.remove<ChronosClip>(e);
        clip = nullptr;
    }
    if (!clip) {
        if (!beginProjectChronos(sim,e,cmd.player,controls)) return false;
        w.add<TimeOrigin>(e, TimeOrigin{w.get<Transform>(e).pos,sim.tick()});
    }
    Command move;
    move.type = game::kCmdMove;
    move.units = {e};
    move.tick = sim.tick();
    move.player = cmd.player;
    move.point = cmd.point;
    if (!captureChronosAction(sim,move)) return false;
    game::Order order;
    order.type = game::OrderType::Move;
    order.point = move.point;
    game::hostOf(sim).issue(sim,e,order,false);
    return true;
}

// The echo has a Transform and a motor, never a cloned Unit, inventory or
// permission. Only movement may replay. A blocked cell stops the motor.
inline void playback(Simulation& sim) {
    auto& w = sim.world();
    w.eachExisting<ChronosClip>([&](Entity e, ChronosClip& clip) {
        if (!clip.actor.valid()) {
            if (w.has<TimeOrigin>(e) && uint64_t(clip.firstTick)+clip.frames.size() == sim.tick())
                (void)recordChronos(clip,w,sim.tick(),nullptr);
            return;
        }
        auto* body = w.tryGet<TimeDouble>(e);
        auto* tr = w.tryGet<Transform>(e);
        if (!body || !tr || clip.actor != e) return;
        if (!chronosSourcePresent(w,clip) || !controlled(sim,clip.source,clip.player) ||
            !controls(w,clip.source,clip.player)) {
            clip.cursor = uint32_t(clip.frames.size());
            return;
        }
        const auto step = stepChronos(clip,w,sim.tick());
        if (step.step == ChronosStep::Rejected) return;
        if (step.proposal && step.proposal->type == game::kCmdMove)
            body->goal = step.proposal->point;
        MotionConfig config;
        config.groundSpeed = body->speed;
        const Vec3 delta = body->goal-tr->pos;
        const Vec3 wish = delta.lengthSq() > Real{} ? fxNormalize(delta) : Vec3{};
        const auto motion = stepMotion(config,body->motion,{{wish.x,wish.z},true},sim.tick(),sim.dt());
        if (!motion) return;
        const auto increment = motion->velocity*sim.dt();
        const auto next = increment.lengthSq() >= delta.lengthSq() ? body->goal : tr->pos+increment;
        tr->prevPos = tr->pos;
        if (walkable(w,tr->pos,next,body->layer)) tr->pos = next;
        else body->motion.velocity = {};
    });
}

inline StructurePiece support() {
    StructurePiece part;
    part.id = 1;
    part.box = {{},{1_fx,1_fx,1_fx}};
    part.anchored = true;
    return part;
}
inline bool structure(Simulation& sim, Entity e, uint8_t player, bool restore) {
    auto& w = sim.world();
    auto* past = w.tryGet<PalimpsestHistory>(e);
    auto* state = w.tryGet<StructureState>(e);
    if (!past || !state) return false;
    if (restore) {
        const auto* claim = w.tryGetConst<TimeClaim>(e);
        if (!claim || claim->player != player || !claim->debris ||
            !past->inWindow(claim->sample, sim.tick())) return false;
        // The local one-piece socket is empty while its only piece is broken.
        world::SpatialWorld local;
        nav::NavLink link{1,{}, {1_fx,1_fx,{}}};
        link.enabled = false;
        const PalimpsestRequest request{e,claim->sample,1,claim->debris,local.mutationVersion()};
        auto check = confirmPalimpsestRestore<WorldCollision>(w,local,request,support(),{},1,link,
            [player](const World& world, Entity owner, const DebrisBody& b) {
                const auto* lease = world.tryGetConst<TimeClaim>(owner);
                return controls(world,owner,player) && lease && lease->player == player && lease->debris == b.id;
            });
        if (!check.allowed()) return false;
        w.remove<TimeClaim>(e);
        return true;
    }
    if (w.has<TimeClaim>(e) || !state->pieces.contains(1) || sim.tick() == UINT32_MAX) return false;
    const auto& piece = state->pieces.at(1);
    if (!piece.anchored || piece.armor > 10000 || piece.health > 1000000) return false;
    StructureDamage damage{1,{},1_fx,piece.health+piece.armor,{}};
    auto next = *state;
    const auto result = stepStructure({},next,sim.tick()+1,sim.dt(),std::span(&damage,1));
    if (!result || result->spawned.size()!=1 || next.pieces.contains(1)) return false;
    if (!past->at(w,e,1,sim.tick()) && !past->record(w,e,sim.tick())) return false;
    *state = std::move(next);
    w.add<TimeClaim>(e,TimeClaim{player,result->spawned.front().id,sim.tick()});
    return true;
}

// Dimensions and placement are local to the authored stand. Rebuild the
// two pads from fixed geometry and the live Carry state, never archive an
// address or host-specific SpatialWorld generation.
inline bool place(Simulation& sim, Entity e, uint8_t player, bool far) {
    auto& w = sim.world();
    if (!w.has<ParallaxPolicy>(e)) return false;
    const auto* prop = w.tryGetConst<CarryableDef>(e);
    const auto* pose = w.tryGetConst<CarryObjectPose>(e);
    const auto depth = far ? 8_fx : 4_fx;
    if (!prop || !pose || pose->position.z == depth) return false;
    world::SpatialWorld local;
    const auto half = Real::fromRatio(1,2);
    if (!local.add({prop->collider,physBox(pose->position,prop->half)}) ||
        !local.add({2,{{-1_fx,-1_fx,3_fx},{1_fx,{},5_fx}}}) ||
        !local.add({3,{{-half,-2_fx,7_fx},{half,{},9_fx}}})) return false;
    const uint32_t pad = far ? 3 : 2;
    const ParallaxRequest request{e,local.colliderGeneration(prop->collider),pad,
                                   local.colliderGeneration(pad),depth};
    ParallaxView from, to;
    from.eye.y = pose->position.y;
    to.eye.y = depth/16_fx;
    nav::NavLink link{19};
    return confirmProjectParallax(w,local,request,from,to,link,[player](const World& world, Entity owner) {
        return controls(world,owner,player);
    }).placement.has_value();
}

inline bool cross(Simulation& sim, Entity e, Entity target, uint8_t player) {
    auto& w = sim.world();
    const auto* pair = w.tryGetConst<FoldPair>(target);
    const auto* anchor = w.tryGetConst<Transform>(target);
    const auto* type = mobile(sim,e);
    if (e == target || !pair || !anchor || !type || !controls(w,target,player)) return false;
    auto& tr = w.get<Transform>(e);
    auto gates = pair->gates;
    auto& a = gates.at(1);
    auto& b = gates.at(2);
    a.center += anchor->pos;
    b.center += anchor->pos;
    // The local entrance faces the approach from negative map Z.
    a.normal.z = -1_fx;
    const auto& gate = (tr.pos-a.center).lengthSq() <= (tr.pos-b.center).lengthSq() ? a : b;
    if ((tr.pos-gate.center).lengthSq() > 25_fx) return false;
    const auto start = tr.pos;
    const auto distance = (start-gate.center).dot(gate.normal);
    if (distance <= Real{} ||
        !walkable(w,start,start-gate.normal*distance,type->pathLayer)) return false;
    const auto& mobileState = w.get<game::Mobile>(e);
    PortalBody body{int64_t(e.index)+1,start-gate.normal*(distance+1_fx),
                    mobileState.vel,gate.normal * -1_fx};
    const auto* existing = w.tryGetConst<FoldBudget>(e);
    auto budget = existing ? *existing : FoldBudget{};
    const auto resident = [&](Vec3 p) { return passable(w,p,type->pathLayer); };
    nav::NavLink route{1};
    Vec3 up{{},1_fx,{}};
    // Synchronous request and commit share this tick's world exclusion.
    const uint64_t revision = uint64_t(sim.tick())+1;
    const FoldRequest request{revision,gate.id,body.id,sim.tick(),budget,{start,body.position}};
    const auto crossing = confirmFoldBody(gates,gate.id,route,resident,revision,request,sim.tick(),
                                          start,body,up,type->radius,budget);
    if (!crossing || !walkable(w,crossing->start,crossing->end,type->pathLayer)) return false;
    game::hostOf(sim).stopMoving(sim,e);
    w.get<game::Orders>(e).queue.clear();
    auto& mover = w.get<game::Mobile>(e);
    mover.vel = body.velocity;
    mover.yielded = false;
    mover.flowArrived = mover.flowGoalCell = -1;
    tr.prevPos = tr.pos = body.position;
    tr.yaw = fxAtan2Turns(body.facing.x,body.facing.z);
    w.get<game::Unit>(e).facing = body.facing;
    w.add<FoldBudget>(e,budget);
    return true;
}
} // namespace time_detail

inline SystemAccess timeActionAccess() {
    return SystemAccess::named("project.time.actions").changesStructure().hasOrderedEffects()
        .read<Owner, PlayerInfo, ChronosSource, ParallaxPolicy>()
        .readResource<PlayerRoster, game::GameState>()
        .write<game::Unit, game::Mobile, game::Orders, game::Combat, Transform, ChronosClip,
               TimeDouble, TimeOrigin, StructureState, PalimpsestHistory, TimeClaim,
               FoldPair, FoldBudget, CarryableDef, CarryObjectPose>();
}

inline bool timeAction(Simulation& sim, std::string_view action, const Command& cmd) {
    if (cmd.units.size()!=1 || cmd.tick != sim.tick() || !cmd.args.empty() || !cmd.player) return false;
    auto& w = sim.world();
    const auto e = cmd.units.front();
    if (!time_detail::controls(w,e,cmd.player) || cmd.flags ||
        (action!="fold_cross" && cmd.target != kNullEntity) ||
        (action!="chronos_move" && cmd.point != Vec3{})) return false;
    if (action=="chronos_move" || action=="chronos_echo")
        return time_detail::chronosOrder(sim,e,cmd,action=="chronos_echo");
    if (action=="palimpsest_break" || action=="palimpsest_restore")
        return time_detail::structure(sim,e,cmd.player,action=="palimpsest_restore");
    if (action=="parallax_far" || action=="parallax_near")
        return time_detail::place(sim,e,cmd.player,action=="parallax_far");
    if (action=="fold_cross") return time_detail::cross(sim,e,cmd.target,cmd.player);
    if (action=="fold_toggle") {
        auto* pair = w.tryGet<FoldPair>(e);
        if (!pair) return false;
        const bool open = !pair->gates.at(2).open;
        pair->gates.at(1).open = pair->gates.at(2).open = open;
        return true;
    }
    return false;
}

inline void installTimeActions(Simulation& sim, std::span<const Binding> bindings) {
    auto& w = sim.world();
    bool chronos = false, history = false, plank = false;
    for (const auto& binding : bindings) {
        if (!binding.spec || !binding.spec->id || !w.alive(binding.entity)) continue;
        const auto e = binding.entity;
        const std::string_view id(binding.spec->id);
        if (id=="Chronos" && w.has<ChronosSource>(e)) chronos = true;
        if (id=="Palimpsest" && w.has<PalimpsestHistory>(e)) history = true;
        if (id!="Parallax" || !w.has<ParallaxPolicy>(e) ||
            w.has<CarryableDef>(e) || w.has<CarryObjectPose>(e)) continue;
        plank = true;
        CarryableDef prop;
        prop.id = int64_t(e.index)+1;
        prop.collider = 1;
        prop.half = {1_fx,Real::fromRatio(1,4),Real::fromRatio(1,2)};
        w.add<CarryableDef>(e,prop);
        w.add<CarryObjectPose>(e,CarryObjectPose{prop.id,{{},prop.half.y,4_fx}});
    }
    if (plank) {
        time_detail::registerOwner<CarryableDef>(sim,"project.parallax.plank");
        time_detail::registerOwner<CarryObjectPose>(sim,"project.parallax.pose");
    }
    if (history) time_detail::registerOwner<TimeClaim>(sim,"project.palimpsest.claim");
    if (!chronos) return;
    time_detail::registerOwner<TimeOrigin>(sim,"project.chronos.origin");
    time_detail::registerOwner<TimeDouble>(sim,"project.chronos.motor");
    sim.addSystem(SystemAccess::named("project.time.playback").stage("input")
        .read<TimeOrigin, ChronosSource, Owner, PlayerInfo, game::Unit>()
        .readResource<PlayerRoster, game::GameState>()
        .write<TimeDouble, Transform, ChronosClip>().hasOrderedEffects(),time_detail::playback);
    addChronosCleanup(sim, [](Simulation&,Entity){}, SystemAccess::named("project.time.release"));
}
} // namespace authoring
} // namespace aiverse::lib::mechanics
