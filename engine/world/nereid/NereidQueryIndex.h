// AIVERSE NEREID stage 4 -- transient, deterministic X/Z water broadphase.
// Construct per read phase / simulation tick. Never persist this derived index.
// This header depends on the generic NEREID ECS policy, not on any game.
#pragma once
#include "NereidWaterSystems.h"
#include "engine/spatial/Bvh.h"
#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::lib::nereid {

struct WaterBoundsXZ {
    Real minX{},maxX{},minZ{},maxZ{};
    bool contains(Vec3 position) const {
        return position.x>=minX && position.x<=maxX &&
               position.z>=minZ && position.z<=maxZ;
    }
};

// Signed saturation avoids undefined overflow while building an AABB for
// extremely large footprints. All math stays deterministic integer/Fixed.
namespace water_index_detail {
inline Real plusPositive(Real value,Real positive) {
    if(q16(value)>std::numeric_limits<int64_t>::max()-q16(positive))
        return fromQ16(std::numeric_limits<int64_t>::max());
    return fromQ16(q16(value)+q16(positive));
}
inline Real minusPositive(Real value,Real positive) {
    if(q16(value)<std::numeric_limits<int64_t>::min()+q16(positive))
        return fromQ16(std::numeric_limits<int64_t>::min());
    return fromQ16(q16(value)-q16(positive));
}
inline WaterBoundsXZ combine(WaterBoundsXZ a,WaterBoundsXZ b) {
    return {fxMin(a.minX,b.minX),fxMax(a.maxX,b.maxX),
            fxMin(a.minZ,b.minZ),fxMax(a.maxZ,b.maxZ)};
}
inline WaterBoundsXZ boundsOf(const WaterBodyComponent& body,
                              const WaterGeometryComponent* geometry) {
    if(geometry && geometry->enabled) {
        // Caller validates geometry; these finite AABBs include polygon
        // edges and variable-width spline endcaps. Fixed arithmetic in the
        // exact policy may round by a few raw units; widen conservatively.
        const Real margin=fromQ16(8);
        bool first=true;
        WaterBoundsXZ bounds{};
        for(const auto& point:geometry->points) {
            const Real width=geometry->kind==WaterGeometryKind::RiverSpline
                ?point.halfWidth:Real{};
            WaterBoundsXZ p{
                minusPositive(point.x,width),plusPositive(point.x,width),
                minusPositive(point.z,width),plusPositive(point.z,width)};
            if(first){bounds=p;first=false;}
            else bounds=combine(bounds,p);
        }
        bounds.minX=minusPositive(bounds.minX,margin);
        bounds.minZ=minusPositive(bounds.minZ,margin);
        bounds.maxX=plusPositive(bounds.maxX,margin);
        bounds.maxZ=plusPositive(bounds.maxZ,margin);
        return bounds;
    }
    const Real hx=body.footprint==WaterFootprint::Box
        ?body.halfExtents.x:body.radius;
    const Real hz=body.footprint==WaterFootprint::Box
        ?body.halfExtents.y:body.radius;
    return {minusPositive(body.center.x,hx),plusPositive(body.center.x,hx),
            minusPositive(body.center.z,hz),plusPositive(body.center.z,hz)};
}
} // namespace water_index_detail

// Immutable *during its read phase*, not a second ECS water source of truth.
// A balanced AABB hierarchy rejects far-away rivers/lakes before the costly
// exact polygon or polyline test. Infinite oceans are evaluated separately.
// Use the common deterministic integer BVH2 (four entries per leaf).
// Tree visitation order may differ; water candidate selection is a total
// priority/surface/full-entity-ID reduction, independent of visit order.
class WaterQueryIndex {
public:
    explicit WaterQueryIndex(const World& world):world_(world) {
        std::vector<Index::Entry> finite;
        world_.eachExistingConst<WaterBodyComponent>(
            [&](Entity entity,const WaterBodyComponent& body) {
                if(!world_.alive(entity) || !body.enabled ||
                   body.surfaceY<=body.bottomY)return;
                const auto* geometry=world_.tryGetConst<WaterGeometryComponent>(entity);
                if(geometry && geometry->enabled) {
                    if(!validWaterGeometry(*geometry))return;
                }else if(!validWaterBody(body))return;
                if((!geometry || !geometry->enabled) &&
                   body.footprint==WaterFootprint::Infinite) {
                    infinite_.push_back(entity);
                    return;
                }
                const auto bounds=water_index_detail::boundsOf(body,geometry);
                finite.push_back({entity.packed(),{{q16(bounds.minX),q16(bounds.minZ)},
                                                   {q16(bounds.maxX),q16(bounds.maxZ)}}});
            });
        index_.build(finite,4);
    }

    WaterSample sample(Vec3 position) const {
        WaterSample out;
        for(Entity entity:infinite_)consider(entity,position,out);
        index_.visitPoint({q16(position.x),q16(position.z)},[&](uint64_t packed){
            consider(Entity::fromPacked(packed),position,out);
        });
        applyWaterConfluenceFlow(world_,position,out);
        applyWaterCascadeFlow(world_,position,out);
        applyNereidFlowObstructions(world_,position,out);
        return applyNereidFloodSample(
            world_,world_.resourceConst<WaterFloodResource>(),position,out);
    }
    size_t finiteBodyCount() const {return index_.size();}
    size_t infiniteBodyCount() const {return infinite_.size();}

private:
    using Index=algorithms::Bvh2D<uint64_t>;
    const World& world_;
    Index index_;
    std::vector<Entity> infinite_;

    void consider(Entity entity,Vec3 position,WaterSample& out) const {
        if(!world_.alive(entity))return;
        const auto* body=world_.tryGetConst<WaterBodyComponent>(entity);
        if(!body)return;
        const auto* geometry=world_.tryGetConst<WaterGeometryComponent>(entity);
        if(!coversWaterBody(*body,geometry,position))return;
        const auto* field=world_.tryGetConst<WaterCurrentFieldComponent>(entity);
        const auto* vortices=world_.tryGetConst<WaterVortexFieldComponent>(entity);
        considerWaterCandidate(out,entity,*body,position,geometry,field,vortices,world_.tryGetConst<WaterRiverGradeComponent>(entity));
    }

};

// Alternative to addWaterSamplingSystem; register exactly one sampling stage.
// Rebuild from authoritative ECS bodies every tick, so no stale pointers or
// cache invalidation after rollback, movement, edits or deserialization.
// Updates only WaterContact; never touches source water bodies or the renderer.
inline void addIndexedWaterSamplingSystem(Simulation& sim,std::string name) {
    sim.addSystem(SystemAccess::named(std::move(name))
        .read<WaterProbeComponent>()
        .write<WaterContactComponent>()
        .include(waterQueryAccess()),[](Simulation& current) {
        World& world=current.world();
        if(!world.countExisting<WaterContactComponent>())return;
        auto* contacts=&world.pool<WaterContactComponent>();
        const World& read=world;
        const WaterQueryIndex index(read);
        for(size_t i=0;i<contacts->size();++i) {
            const Entity entity=contacts->entityAt(i);
            if(!read.alive(entity))continue;
            const auto* probe=read.tryGetConst<WaterProbeComponent>(entity);
            world.notifyComponentChange<WaterContactComponent>(entity);
            auto& contact=contacts->dataAt(i);
            contact.sample=probe?index.sample(probe->position):WaterSample{};
            contact.sampledTick=current.tick();
        }
    });
}

} // namespace aiverse::lib::nereid
