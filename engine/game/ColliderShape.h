// ColliderShape: the collision shape of one entity, as an ECS component. A vertical circle (trunk, post, rock) or a
// horizontal capsule (log, fence, wall) around the entity's Transform position, with a height above it. For units of
// any number whose size varies per entity (a seeded forest, rubble, props), where a per-type move.radius does not fit
// and map "collider" circles (Colliders.h) cannot follow entities created at run time.
//
// Data, not a solver: who collides with it is up to the caller. Queries go through the unit hash of GameState
// (colliders on units are found like any unit); nearestColliderGap() / forEachColliderNear() give the horizontal gap
// from a point to the shape's edge.
//
// GPU-TWIN: exempt — per-query gap of a handful of shapes found through the unit hash (control-rate lookups and one
// presentation sweep per frame, no bulk work).
//
// Persistent: registerColliderShape(sim) once from the game's setup (idempotent) puts it into saves.
#pragma once
#include "GameCore.h"
#include "DeformationCollision.h"
#include "../core/Archive.h"
#include "../core/ECS.h"
#include "../core/Fixed.h"
#include "../sim/CommonComponents.h"
#include "../sim/Simulation.h"
#include "engine/nav/MapGrid.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace aiverse::game {

struct ColliderShape {
    enum Kind : uint8_t { Circle = 0, Capsule = 1 };
    Kind kind = Circle;
    Real radius{};        // metres: circle radius, capsule radius
    Real halfLength{};    // capsule: half length of its segment through the Transform position
    Vec2 dir{Real::fromInt(1), Real{}};   // capsule: unit direction of the segment in (x, z)
    Real height{};        // metres above Transform.pos.y the shape reaches (0: not given)
    uint8_t layer = 1;    // bit mask, matched against the query's layers
    friend void io(Archive& a, ColliderShape& c) {
        using aiverse::io;
        io(a, c.kind); io(a, c.radius); io(a, c.halfLength); io(a, c.dir); io(a, c.height); io(a, c.layer);
    }
};

// Horizontal distance from p to the edge of the shape at `at` (negative inside).
inline Real colliderGap(const ColliderShape& c, Vec3 at, Vec3 p) {
    Vec2 d{p.x - at.x, p.z - at.z};
    if (c.kind == ColliderShape::Capsule) {
        const Real t = fxClamp(d.x * c.dir.x + d.y * c.dir.y, -c.halfLength, c.halfLength);
        d = d - c.dir * t;
    }
    return d.length() - c.radius;
}

// Furthest a shape reaches from its entity's position: the hash query widens by this.
inline Real colliderReach(const ColliderShape& c) { return c.radius + (c.kind == ColliderShape::Capsule ? c.halfLength : Real{}); }

// Read the current ECS shape when querying an entity. Standalone shapes keep
// the legacy API. A capsule still uses its nearest point along the spine.
inline DeformedContact colliderDeformation(const World& world,Entity entity){
    const auto* rules=gameRules(world);
    return rules?deformationContact(world,*rules,entity):DeformedContact{};
}
inline Real colliderGap(const World& world,Entity entity,const ColliderShape& c,Vec3 at,Vec3 p){
    const auto contact=colliderDeformation(world,entity);
    if(!contact)return colliderGap(c,at,p);
    const auto gap=colliderGap(c,at,p);
    return gap+c.radius-contact.radius({p.x-at.x,Real{},p.z-at.z},c.radius);
}

// Every collider (on a unit in `hash`) of `layers` whose edge comes within `reach` of p: fn(entity, shape, transform,
// gap). `maxExtent` = the largest colliderReach of the shapes that may be met (the hash holds unit positions only).
template <class Fn>
void forEachColliderNear(const World& world, const SpatialHash& hash, Vec3 p, Real reach, Real maxExtent, uint8_t layers, Fn&& fn) {
    hash.query(p, reach + maxExtent*(world.resourceConst<DeformationContacts>()?2:1) + Real::fromInt(1), [&](Entity e) {
        const auto* c = world.tryGetConst<ColliderShape>(e);
        const auto* t = world.tryGetConst<Transform>(e);
        if (!c || !t || !(c->layer & layers)) return;
        const Real gap = colliderGap(world,e,*c,t->pos,p);
        if (gap <= reach) fn(e, *c, *t, gap);
    });
}

// Gap from p to the nearest collider edge within `reach` (`reach` when there is none).
inline Real nearestColliderGap(const World& world, const SpatialHash& hash, Vec3 p, Real reach, Real maxExtent, uint8_t layers = 0xFF) {
    Real best = reach;
    forEachColliderNear(world, hash, p, reach, maxExtent, layers, [&](Entity, const ColliderShape&, const Transform&, Real gap) { best = fxMin(best, gap); });
    return best;
}

// Largest colliderReach() of all shapes in the world (the maxExtent argument of the queries below).
inline Real maxColliderReach(const World& world) {
    Real best{};
    world.eachExistingConst<ColliderShape>([&](Entity, const ColliderShape& c) { best = fxMax(best, colliderReach(c)); });
    return best;
}
// Presentation sweep (camera booms, aim probes): how far a sphere of `radius` moves from `origin` along the unit
// `dir` before it touches a collider (horizontal gap below `radius` and not above the shape's top) or the ground
// (`ground`, optional: height at x, z). Marches in steps of radius * 3/8 and returns the last free distance, or
// `maxDistance` when nothing is met. A shape the sphere already touches at the origin (a trunk the target climbs or
// leans on) does not stop it. Floats: rendering-side, not simulation state.
inline float sweepColliders(const World& world, const SpatialHash& hash, const float origin[3], const float dir[3],
                            float maxDistance, float radius, Real maxExtent, uint8_t layers = 0xFF,
                            const std::function<float(float, float)>& ground = {}) {
    if (!(maxDistance > 0) || !(radius > 0)) return std::max(0.f, maxDistance);
    struct Shape { float x, y, top, r, half, dx, dz; DeformedContact contact; };
    std::vector<Shape> shapes;
    const float half = maxDistance * 0.5f;
    const auto real = [](float v) { return Real::fromRatio(int64_t(std::llround(double(v) * 1024)), 1024); };
    const Vec3 mid{real(origin[0] + dir[0] * half), real(origin[1] + dir[1] * half), real(origin[2] + dir[2] * half)};
    const auto gapOf = [&](const Shape& s, float x, float z) {
        float dx = x - s.x, dz = z - s.y;
        if (s.half > 0) {
            const float t = std::clamp(dx * s.dx + dz * s.dz, -s.half, s.half);
            dx -= s.dx * t; dz -= s.dz * t;
        }
        const float extent=s.contact?float(s.contact.radius({real(x-s.x),Real{},real(z-s.y)},real(s.r)).toDouble()):s.r;
        return std::sqrt(dx * dx + dz * dz) - extent;
    };
    hash.query(mid, real(half + radius) + maxExtent*(world.resourceConst<DeformationContacts>()?2:1) + Real::fromInt(1), [&](Entity e) {
        const auto* c = world.tryGetConst<ColliderShape>(e);
        const auto* t = world.tryGetConst<Transform>(e);
        if (!c || !t || !(c->layer & layers)) return;
        const float h = float(c->height.toDouble());
        Shape s{float(t->pos.x.toDouble()), float(t->pos.z.toDouble()),
                h > 0 ? float(t->pos.y.toDouble()) + h : INFINITY, float(c->radius.toDouble()),
                c->kind == ColliderShape::Capsule ? float(c->halfLength.toDouble()) : 0.f,
                float(c->dir.x.toDouble()), float(c->dir.y.toDouble()),colliderDeformation(world,e)};
        if (gapOf(s, origin[0], origin[2]) < radius && origin[1] <= s.top + radius) return;   // starts touching it
        shapes.push_back(s);
    });
    const float step = radius * 0.375f;
    float free = 0;
    for (float d = step; d < maxDistance; d += step) {
        const float x = origin[0] + dir[0] * d, y = origin[1] + dir[1] * d, z = origin[2] + dir[2] * d;
        if (ground && y < ground(x, z) + radius * 0.86f) return free;
        for (const auto& s : shapes)
            if (y <= s.top + radius && gapOf(s, x, z) < radius) return free;
        free = d;
    }
    return maxDistance;
}
// Saves carry ColliderShape once a game uses it (call from setup; idempotent).
inline void registerColliderShape(Simulation& sim) {
    PersistentEcsRegistry::ComponentValue probe;
    if (!sim.persistentEcs().componentDefault("game.collider_shape", probe))
        sim.registerPersistentComponent<ColliderShape>("game.collider_shape", 1);
}

}  // namespace aiverse::game
