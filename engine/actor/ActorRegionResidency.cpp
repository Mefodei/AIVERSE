// Opt-in authoritative region residency for world-space actor ECS (W1.40).
// The selector reads only canonical ECS state at the start of a fixed tick;
// it never reads cameras, render visibility or asynchronous stream callbacks.
// Parking and waking use the shared RegionDormancyController and the
// persisted RegionLifecycleRuntime queue: no second region solver.
#include "ActorModule.h"
#include "engine/mechanics/world/RegionResidencyConfig.h"
#include <algorithm>
#include <map>
#include <set>
#include <utility>
#include <stdexcept>
#include <vector>

namespace aiverse::actor {
namespace {
constexpr int kRegionCell=32;   // the ActorHost ownership grid (synchronizeRegionOwnership)
}

void ActorHost::setupResidency(Simulation& sim,const Json& block) {
    const auto authored=world::readRegionResidencyBlock(block);
    // Round resets restore every map vehicle, including far parked ones.
    if(config_.mode=="bomb")
        throw JsonError("regionOwnership.residency: bomb rounds reset every vehicle; residency is not supported");
    const int64_t radius=authored.radius;
    const int64_t budget=authored.maxTransitionsPerTick;
    // An observer must never reach a parked object: raise the radius to the
    // largest interaction reach (weapons, explosions, interaction, melee)
    // plus one region of travel margin. Parked regions are always beyond it.
    Real reach=fxMax(config_.systems.interactRange,fxMax(config_.systems.blastRadius,
        fxMax(config_.systems.flashRadius,config_.systems.smokeRadius)));
    for(const auto& weapon:config_.weapons)reach=fxMax(reach,weapon.range);
    reach=fxMax(reach,fxMax(config_.melee.range,config_.melee.lockRange));
    reach=fxMax(reach,25_fx);   // bot loot goals (ActorBots.cpp, 25 m) and decision LOD (2 regions)
    const int64_t reachCells=reach.toInt()/kRegionCell+2;
    residencyRadius_=uint32_t(std::min<int64_t>(std::max<int64_t>(radius,reachCells),1024));
    residencyBudget_=uint32_t(budget);

    world::RegionDormancyController controller;
    controller.setPositionReader(regionPositionReader(), SystemAccess{}
        .read<CharacterBody, Vehicle, Loot, Projectile, world::RegionDormantAnchor>());
    controller.enableDormantAnchors();
    world::RegionLifecycleRuntime::GuardedPolicy guarded;
    // Loot and resting arcade vehicles have no clock: nothing changes them
    // while no observer is near, so pausing is exact (no catch-up needed).
    if(!controller.registerComponent<Loot>("aiverse.actor.loot",1) ||
       !controller.registerComponent<Vehicle>("aiverse.actor.vehicle",1) ||
       !guarded.plan.addPaused<Loot>("aiverse.actor.loot") ||
       !guarded.plan.addPaused<Vehicle>("aiverse.actor.vehicle"))
        throw std::logic_error("regionOwnership.residency: codec registration failed");
    guarded.admissionAccess.read<CharacterBody, Projectile, Loot, Vehicle, world::RegionDormant,
                                 vehicles::VehicleDrive, vehicles::VehicleOccupant>();
    guarded.mayPark=[this](const Simulation& s,world::Cell,std::span<const Entity> members) {
        return residencyParkable(s.world(),members);
    };
    // Wake only onto resident streamed collision (readyToStep pins it first).
    guarded.mayWake=[this](const Simulation&,world::Cell cell,std::span<const Entity>) {
        return residencyCollisionReady(cell);
    };
    residencyController_=std::make_shared<const world::RegionDormancyController>(controller);
    residencyPolicy_=std::make_shared<const world::RegionLifecycleRuntime::GuardedPolicy>(guarded);
    // Selector first, then the shared queue drain, then gameplay systems.
    sim.addSystem(SystemAccess::named("actor.regionResidency")
        .include(controller.lifecycleAccess()).include(guarded.admissionAccess)
        .writeResource<world::RegionActivationQueue>(),[](Simulation& s){host(s).stepResidency(s);});
    world::RegionLifecycleRuntime::installGuarded(sim,std::move(controller),std::move(guarded),residencyBudget_);
}

world::Bounds ActorHost::residencyCellBounds(world::Cell cell) {
    const Vec3 min{Real::fromInt(int64_t(cell.x)*kRegionCell),Real::fromInt(int64_t(cell.y)*kRegionCell),
                   Real::fromInt(int64_t(cell.z)*kRegionCell)};
    const Real edge=Real::fromInt(kRegionCell)-Real::fromRatio(1,1000);
    return {min,min+Vec3{edge,edge,edge}};
}

bool ActorHost::residencyCollisionReady(world::Cell cell) const {
    if(!streamManifest_.getBool("async"))return true;
    return streamedCollision_ && streamedCollision_->covers(residencyCellBounds(cell));
}

std::set<world::Cell> ActorHost::residencyWakeCells(const Simulation& sim,uint64_t ring) const {
    std::set<world::Cell> result;
    const World& view=sim.world();
    const auto* ledger=view.resourceConst<world::RegionEntityLedger>();
    if(!residencyRadius_ || !ledger)return result;
    const world::SpatialWorld grid(kRegionCell);
    std::vector<world::Cell> observers;
    view.eachExistingConst<CharacterBody>([&](Entity,const CharacterBody& body){observers.push_back(grid.cell(body.pos));});
    view.eachExistingConst<Projectile>([&](Entity,const Projectile& shot){observers.push_back(grid.cell(shot.pos));});
    view.eachExistingConst<world::RegionDormant>([&](Entity e,const world::RegionDormant&) {
        const auto* tag=view.tryGetConst<world::RegionStableIdentity>(e);
        const auto* record=tag?ledger->find(tag->id):nullptr;
        if(!record)return;
        for(const auto& o:observers)
            if(world::cellDistance(record->owner,o)<=ring){result.insert(record->owner);break;}
    });
    return result;
}

bool ActorHost::residencyParkable(const World& w,std::span<const Entity> members) const {
    if(members.empty())return false;
    std::set<uint32_t> occupied;
    w.eachExistingConst<CharacterBody>([&](Entity,const CharacterBody& body) {
        if(body.vehicle)occupied.insert(body.vehicle);
    });
    for(Entity e:members) {
        if(!w.alive(e) || w.has<CharacterBody>(e) || w.has<Projectile>(e) ||
           w.has<world::RegionDormant>(e))return false;
        const bool loot=w.has<Loot>(e);
        const auto* car=w.tryGetConst<Vehicle>(e);
        if(loot==(car!=nullptr))return false;
        if(car && (car->driver || occupied.contains(car->id) ||
                   w.has<vehicles::VehicleDrive>(e) || w.has<vehicles::VehicleOccupant>(e)))
            return false;
    }
    return true;
}

void ActorHost::stepResidency(Simulation& sim) {
    if(!residencyController_ || !residencyPolicy_)return;
    World& ecs=sim.world();
    const World& view=ecs;
    if(!view.resourceConst<world::RegionEntityLedger>() || !view.resourceConst<world::RegionColdStore>() ||
       !view.resourceConst<world::RegionActivationQueue>())
        throw std::logic_error("regionOwnership.residency: lifecycle resources missing");
    RegionResidencyDiagnostics diag;
    diag.tick=sim.tick();
    // A request left in the queue was refused last tick (the queue drain runs
    // right after this selector with the same budget). Cancel it so it cannot
    // block the queue head, and decide again from the current state.
    {
        std::vector<world::Cell> left;
        for(const auto& [cell,target]:view.resourceConst<world::RegionActivationQueue>()->pending) {
            (void)target;
            left.push_back(cell);
        }
        for(const auto cell:left)world::RegionLifecycleRuntime::cancel(sim,cell);
        diag.cancelled=uint32_t(left.size());
    }
    const world::SpatialWorld grid(kRegionCell);
    std::vector<world::Cell> observers;
    view.eachExistingConst<CharacterBody>([&](Entity,const CharacterBody& body) {
        observers.push_back(grid.cell(body.pos));
    });
    view.eachExistingConst<Projectile>([&](Entity,const Projectile& shot) {
        observers.push_back(grid.cell(shot.pos));
    });
    std::sort(observers.begin(),observers.end());
    observers.erase(std::unique(observers.begin(),observers.end()),observers.end());
    diag.observers=uint32_t(observers.size());
    auto nearest=[&](world::Cell cell) {
        uint64_t best=UINT64_MAX;
        for(const auto& o:observers)best=std::min(best,world::cellDistance(cell,o));
        return best;
    };

    // Canonical membership of every live ledger identity, by owner cell.
    const auto* ledger=view.resourceConst<world::RegionEntityLedger>();
    std::map<world::RegionEntityId,Entity> byId;
    view.eachExistingConst<world::RegionStableIdentity>([&](Entity e,const world::RegionStableIdentity& tag) {
        if(tag.id)byId.emplace(tag.id,e);
    });
    std::map<world::Cell,std::vector<Entity>> members,dormant;
    for(const auto id:ledger->liveIds()) {
        const auto* record=ledger->find(id);
        const auto it=byId.find(id);
        if(!record || it==byId.end())
            throw std::logic_error("regionOwnership.residency: live identity is not materialized");
        members[record->owner].push_back(it->second);
        if(view.has<world::RegionDormant>(it->second))dormant[record->owner].push_back(it->second);
    }
    diag.dormantCells=uint32_t(dormant.size());
    for(const auto& [cell,list]:dormant){(void)cell;diag.dormant+=uint32_t(list.size());}

    // Wakes are required for correctness and are never deferred: a region
    // within the radius of an observer, or one that a live entity entered
    // (spawn, respawn, drop), is restored before any gameplay system runs.
    for(const auto& [cell,sleeping]:dormant) {
        const bool mixed=sleeping.size()!=members[cell].size();
        const bool near=nearest(cell)<=residencyRadius_;
        if(!mixed && !near)continue;
        // A far mixed region (e.g. a drop landing there) waits for its
        // collision; regions near an observer are pinned in readyToStep.
        if(!near && !residencyCollisionReady(cell))continue;
        auto* cold=ecs.resource<world::RegionColdStore>();
        ledger=view.resourceConst<world::RegionEntityLedger>();
        std::string error;
        const auto& wake=residencyPolicy_->mayWake;
        if(!residencyController_->advanceAndWakeGroup(ecs,*ledger,*cold,sleeping,cell,sim.tick(),
               residencyPolicy_->plan,
               [&](const World&,world::Cell c,std::span<const Entity> group){return wake(std::as_const(sim),c,group);},
               &error))
            throw std::logic_error("regionOwnership.residency: wake refused: "+error);
        ++diag.wakes;
        if(mixed)++diag.mixedWakes;
    }

    // Parking is optional work: only regions beyond the radius plus one
    // (hysteresis), fully parkable, and at most the queue budget per tick.
    ledger=view.resourceConst<world::RegionEntityLedger>();
    for(const auto& [cell,list]:members) {
        if(diag.parkRequests>=residencyBudget_)break;
        if(dormant.contains(cell) || nearest(cell)<=uint64_t(residencyRadius_)+1)continue;
        if(!residencyParkable(view,list))continue;
        if(!world::RegionLifecycleRuntime::request(sim,cell,false))break;
        ++diag.parkRequests;
    }
    residencyDiagnostics_=diag;
}
} // namespace aiverse::actor
