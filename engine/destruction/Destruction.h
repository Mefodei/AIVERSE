// SHATTER D1: the engine's destruction owner. One path for every destructible thing: damage requests -> chunk
// health -> break (children activate, pending bonds enable) -> FRACTURE support cascade -> durable events and one
// dirty region per tick for the owners of collision, navigation, rendering, VFX and saves.
//
// Reuses FRACTURE (engine/world/FractureEcs.h) for Member/Bond/Collapse and the support graph; nothing here moves or
// rewrites it. A chunk is an entity with Chunk + fracture::Collapse, plus fracture::Member once active: dormant
// children stay out of the support graph until their parent breaks. Bonds are fracture::Bond
// entities; a PendingBond marker keeps a bond disabled until both of its chunks are active (hierarchical assets).
//
// Deterministic: integer health and damage, requests processed by (key, target) ascending, event keys from Hasher,
// entity order by packed id. Real only for bounds. No RNG, no float.
//
// GPU-TWIN: exempt — control/bookkeeping: the inbox drain is O(requests) per tick (capped by kMaxRequestsPerTick)
// with one ECS write per hit chunk; the bulk work (area falloff, load propagation, island labelling) arrives in D3
// with its GPU twins (docs/agents/destruction.md); the debris stage only forms islands and copies integrator state,
// the motion itself is Debris.h with its twin GpuDestructionDebris.h; the runtime split turns Split.h cells (twin
// GpuDestructionSplit.h) into chunks once per break.
#pragma once
#include "engine/destruction/Debris.h"
#include "engine/destruction/Load.h"
#include "engine/destruction/Split.h"
#include "engine/world/FractureEcs.h"
#include "engine/mechanics/world/SpatialWorld.h"
#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::destruction {

inline constexpr std::size_t kMaxRequestsPerTick = 4096;
inline constexpr std::int64_t kMaxHealth = 1000000000;
inline constexpr std::uint16_t kMaxLevels = 8;

enum class DebrisMode : std::uint8_t { Gameplay = 0, Cosmetic = 1 };

// On the destructible object (the owner of its chunks).
struct Destructible {
    std::uint64_t asset = 0;     // destruction asset id (D2); 0 = built in code
    std::uint32_t material = 0;  // presentation/audio material id; SHATTER never interprets it
    DebrisMode debris = DebrisMode::Gameplay;
};

// One piece of a destructible. Level 0 is the intact object; children (level+1) stay dormant until their parent
// breaks. `box` is in simulation space and feeds the dirty region.
struct Chunk {
    Entity owner = kNullEntity;
    Entity parent = kNullEntity;
    std::uint16_t level = 0;
    bool dormant = false;
    bool anchored = false;  // copied into fracture::Member when the chunk becomes active
    std::int64_t health = 100, maxHealth = 100;
    std::int64_t armor = 0;  // subtracted from each hit, never below zero damage
    world::Bounds box{};
    std::uint32_t mass = 1;  // load units carried through bonds (D3), 1..2^19
};

// On a fracture::Bond entity: enable the bond once both of its chunks are active.
struct PendingBond {};

enum class Delivery : std::uint8_t { Empty = 0, Pending = 1, Acknowledged = 2 };
// Durable "this chunk broke" outbox on the chunk (the FRACTURE Collapse outbox records detachment).
struct Breakage {
    std::uint64_t eventKey = 0;
    std::uint32_t tick = 0;
    Delivery delivery = Delivery::Empty;
};

struct DamageRequest {
    std::uint64_t key = 0;  // unique per source event; 0 is invalid
    Entity target = kNullEntity;
    std::int64_t amount = 0;
};
// Damage around a point (D3): full amount at the centre, falling to 0 at the radius (see Load.h).
struct AreaDamageRequest {
    std::uint64_t key = 0;
    Vec3 centre{};
    Real radius{};  // 1/256 m .. 128 m
    std::int64_t amount = 0;  // 1 .. 2^30
};

// World singletons, on the entity install() creates.
struct DamageInbox {
    std::vector<DamageRequest> requests;
    std::vector<AreaDamageRequest> areas;
    std::uint64_t lastKey = 0;  // keys must grow: a replayed or delayed duplicate never applies twice
};
struct DirtyRegion {
    std::uint32_t tick = 0;
    bool any = false;
    world::Bounds box{};
};
struct Settings {
    std::uint32_t maxChunks = static_cast<std::uint32_t>(fracture::kMaxMembers);
    bool loadPaths = true;    // D3: bonds break when the weight they carry exceeds their remaining strength
    bool loadPending = true;  // structure changed: solve load paths on the next tick
    bool sharedLoad = false;  // weight split over all supports, supports only from below (Load.h), not one parent
    bool bendingLoad = false; // with sharedLoad: off-centre loads add bending to the support joints (Load.h)
};
struct Root {};  // marks the singleton entity

inline void io(Archive& a, Destructible& v) {
    a(v.asset, v.material, v.debris);
    if (!a.writing() && static_cast<std::uint8_t>(v.debris) > 1) a.fail();
}
inline void io(Archive& a, Chunk& v) {
    a(v.owner, v.parent, v.level, v.dormant, v.anchored, v.health, v.maxHealth, v.armor, v.box.min, v.box.max, v.mass);
    if (!a.writing() && (v.level >= kMaxLevels || v.maxHealth <= 0 || v.maxHealth > kMaxHealth || v.health < 0 ||
                         v.health > v.maxHealth || v.armor < 0 || v.armor > kMaxHealth || v.mass < 1 || v.mass > kMaxChunkMass))
        a.fail();
}
inline void io(Archive&, PendingBond&) {}
inline void io(Archive& a, Breakage& v) {
    a(v.eventKey, v.tick, v.delivery);
    if (!a.writing() && (static_cast<std::uint8_t>(v.delivery) > 2 || (v.delivery != Delivery::Empty && !v.eventKey)))
        a.fail();
}
inline void io(Archive& a, DamageRequest& v) { a(v.key, v.target, v.amount); }
inline void io(Archive& a, AreaDamageRequest& v) { a(v.key, v.centre, v.radius, v.amount); }
inline void io(Archive& a, DamageInbox& v) {
    a(v.requests, v.areas, v.lastKey);
    if (!a.writing() && (v.requests.size() > kMaxRequestsPerTick || v.areas.size() > kMaxAreaRequests)) a.fail();
}
inline void io(Archive& a, DirtyRegion& v) { a(v.tick, v.any, v.box.min, v.box.max); }
inline void io(Archive& a, Settings& v) {
    a(v.maxChunks, v.loadPaths, v.loadPending, v.sharedLoad, v.bendingLoad);
    if (!a.writing() && (v.maxChunks == 0 || v.maxChunks > fracture::kMaxMembers)) a.fail();
}
inline void io(Archive&, Root&) {}

// D5: runtime Voronoi split, on a Destructible. A breaking chunk without authored children splits into up to `pieces`
// cells (Split.h) seeded by its break event key, while its level is below `maxLevel` and its largest extent is at
// least `minSize`. Pieces inherit the parent's bonds to neighbours they touch; neighbouring pieces are bonded with
// `bondPerFace` per shared sample face.
struct RuntimeFracture {
    std::uint32_t pieces = 8;   // 2..32 sites
    std::uint32_t grid = 12;    // 2..32 samples per axis
    std::uint16_t maxLevel = 2; // split chunks of level < maxLevel only
    Real minSize = Real::fromRatio(1, 4);
    std::int64_t bondPerFace = 4;
};
// On a piece made by a runtime split: its parent and the cell index (sites follow from the parent's Breakage key).
struct SplitPiece {
    Entity parent = kNullEntity;
    std::uint32_t cell = 0;
};
// On a chunk that split at runtime: what D6/presentation needs to rebuild the exact cells.
struct SplitRecord {
    std::uint64_t key = 0;
    std::uint32_t grid = 0, pieces = 0;
    std::array<std::int32_t, 3> focus{};  // grid units: half the sites crowd around the impact (focusRadius > 0)
    std::int32_t focusRadius = 0;
};
inline void io(Archive& a, RuntimeFracture& v) {
    a(v.pieces, v.grid, v.maxLevel, v.minSize, v.bondPerFace);
    if (!a.writing() && (v.pieces < kMinSplitSites || v.pieces > kMaxSplitSites || v.grid < kMinSplitGrid ||
                         v.grid > kMaxSplitGrid || v.bondPerFace < 1 || v.bondPerFace > fracture::kMaxBondStrength))
        a.fail();
}
inline void io(Archive& a, SplitPiece& v) { a(v.parent, v.cell); }
inline void io(Archive& a, SplitRecord& v) {
    a(v.key, v.grid, v.pieces, v.focus[0], v.focus[1], v.focus[2], v.focusRadius);
}

struct DebrisSettings {
    Real gravity = Real::fromRatio(98, 10);  // m/s^2, down -Y
    Real groundY{};                          // ground plane of the deterministic integrator
    std::int32_t bounce = 51;                // Q8 restitution (0.2)
    std::int32_t friction = 204;             // Q8 tangential keep on contact (0.8)
    Real restSpeed = Real::fromRatio(1, 2);  // m/s
    std::uint32_t lifetime = 1800;           // ticks until a body expires (0 = never)
    std::uint32_t maxBodies = 512;
    std::uint32_t tickRate = 60;
    bool external = false;                   // float mode only: a physics bridge moves the bodies
    std::uint32_t dropped = 0;               // islands not spawned because the budget was full
    bool brittle = false;                    // every detached chunk falls as its own body (masonry, concrete panels)
    Real scatter{};                          // m/s: random horizontal speed at spawn, seeded by the body key (0 = none)
    std::int32_t tumble = 256;               // Q8 scale of the seeded spawn spin (256 = 1x, up to 8x)
    std::int32_t topple = 0;                 // Q14 rad per tick: supported bodies turn to lie on their broadest face (0 = off)
    bool splitOnDetach = false;              // a chunk that loses support breaks into its runtime Voronoi pieces first
    Real splitOnImpact{};                    // m/s: a falling one-chunk body that lands this fast breaks into its Voronoi pieces (0 = off);
                                             // detached chunks then fall without seeded spin/scatter, the pieces get them
};
struct DebrisBody {
    Entity owner = kNullEntity;              // the destructible
    std::uint64_t key = 0;                   // spawn event key
    std::uint32_t spawnTick = 0;
    std::uint32_t mass = 1;                  // sum of chunk masses (capped at 2^31)
    std::array<std::int32_t, 3> origin{};    // Q8 centre at spawn
    DebrisState state{};                     // Debris.h integrator state (pos/sub/vel/half, flags, age)
    std::array<std::int32_t, 4> rotation{0, 0, 0, 16384};  // Q14 quaternion x,y,z,w (both modes)
    bool external = false;
    std::array<std::int32_t, 4> spin{};      // Q14 rad per tick (deterministic integrator; seeded at spawn)
    bool impact = false;                     // landed hard last tick: breaks into its pieces (splitOnImpact)
};
struct DebrisPiece {
    Entity body = kNullEntity;
    bool gone = false;  // its body expired: the chunk left the world
};

inline void io(Archive& a, DebrisSettings& v) {
    a(v.gravity, v.groundY, v.bounce, v.friction, v.restSpeed, v.lifetime, v.maxBodies, v.tickRate, v.external, v.dropped, v.brittle, v.scatter, v.tumble, v.topple, v.splitOnDetach, v.splitOnImpact);
    if (!a.writing() && (v.bounce < 0 || v.bounce > 255 || v.friction < 0 || v.friction > 256 || v.maxBodies == 0 ||
                         v.maxBodies > kMaxDebrisBodies || v.tickRate < 10 || v.tickRate > 240 || v.scatter < Real{} ||
                         v.scatter > Real::fromInt(64) || v.tumble < 0 || v.tumble > 2048 || v.topple < 0 ||
                         v.topple > kMaxDebrisSpin))
        a.fail();
}
inline void io(Archive& a, DebrisBody& v) {
    a(v.owner, v.key, v.spawnTick, v.mass, v.external, v.impact);
    for (auto& x : v.origin) a(x);
    for (auto* q : {&v.state.pos, &v.state.sub, &v.state.vel, &v.state.half, &v.rotation, &v.spin})
        for (auto& x : *q) a(x);
    if (!a.writing() && (!validDebrisState(v.state) || !validDebrisSpin(DebrisSpin{v.rotation, v.spin, {}}))) a.fail();
}
inline void io(Archive& a, DebrisPiece& v) { a(v.body, v.gone); }


inline bool validBox(const world::Bounds& b) { return b.min.x <= b.max.x && b.min.y <= b.max.y && b.min.z <= b.max.z; }

inline Entity root(const World& world) {
    Entity found = kNullEntity;
    world.eachExistingConst<Root>([&](Entity e, const Root&) {
        if (world.alive(e) && (!found.valid() || e.packed() < found.packed())) found = e;
    });
    return found;
}
inline Entity ensureRoot(World& world) {
    Entity e = root(world);
    if (e.valid()) return e;
    e = world.create();
    world.add<Root>(e);
    world.add<DamageInbox>(e);
    world.add<DirtyRegion>(e);
    world.add<Settings>(e);
    world.add<DebrisSettings>(e);
    return e;
}

// ---- authoring (setup, map hydration, D2 asset loader) ----
inline Entity createDestructible(World& world, Destructible d = {}) {
    if (static_cast<std::uint8_t>(d.debris) > 1) return kNullEntity;
    const Entity e = world.create();
    world.add<Destructible>(e, d);
    return e;
}
struct ChunkSpec {
    Entity parent = kNullEntity;
    std::int64_t health = 100, armor = 0;
    bool anchored = false;
    world::Bounds box{};
    std::uint32_t mass = 1;
};
// Children of a parent chunk start dormant. Returns kNullEntity on invalid input or a full budget.
inline Entity addChunk(World& world, Entity owner, const ChunkSpec& spec) {
    const World& read = world;
    const Entity r = ensureRoot(world);
    if (!world.alive(owner) || !read.has<Destructible>(owner) || spec.health <= 0 || spec.health > kMaxHealth ||
        spec.armor < 0 || spec.armor > kMaxHealth || !validBox(spec.box) || spec.mass < 1 ||
        spec.mass > kMaxChunkMass)
        return kNullEntity;
    if (read.countExisting<Chunk>() >= read.tryGetConst<Settings>(r)->maxChunks ||
        read.countExisting<Chunk>() >= fracture::kMaxMembers)
        return kNullEntity;
    std::uint16_t level = 0;
    if (spec.parent.valid()) {
        const auto* p = world.alive(spec.parent) ? read.tryGetConst<Chunk>(spec.parent) : nullptr;
        if (!p || p->owner != owner || p->level + 1 >= kMaxLevels) return kNullEntity;
        level = static_cast<std::uint16_t>(p->level + 1);
    }
    const Entity e = world.create();
    const bool dormant = spec.parent.valid();
    world.add<Chunk>(e, Chunk{owner, spec.parent, level, dormant, spec.anchored, spec.health, spec.health,
                              spec.armor, spec.box, spec.mass});
    world.get<Settings>(r).loadPending = true;
    // A dormant chunk is not in the support graph yet: it gets its Member when its parent breaks.
    if (!dormant) world.add<fracture::Member>(e, fracture::Member{spec.anchored, false, false});
    world.add<fracture::Collapse>(e);
    world.add<Breakage>(e);
    return e;
}
// A bond between two chunks of one destructible. A bond touching a dormant chunk is added pending (disabled).
inline Entity addBond(World& world, Entity a, Entity b, std::int64_t strength) {
    const World& read = world;
    if (a == b || !world.alive(a) || !world.alive(b) || strength <= 0 || strength > fracture::kMaxBondStrength)
        return kNullEntity;
    const auto *ca = read.tryGetConst<Chunk>(a), *cb = read.tryGetConst<Chunk>(b);
    if (!ca || !cb || ca->owner != cb->owner || read.countExisting<fracture::Bond>() >= fracture::kMaxBonds)
        return kNullEntity;
    const bool pending = ca->dormant || cb->dormant;
    const Entity e = world.create();
    world.get<Settings>(ensureRoot(world)).loadPending = true;
    world.add<fracture::Bond>(e, fracture::Bond{a, b, strength, 0, !pending});
    if (pending) world.add<PendingBond>(e);
    return e;
}

// ---- runtime input ----
// Queue a hit on one chunk. Rejected (false, nothing changes): key 0 or not above every key seen before, a dead or
// non-chunk target, a non-positive amount, a full inbox.
inline bool applyDamage(World& world, const DamageRequest& request) {
    const World& read = world;
    const Entity r = ensureRoot(world);
    const auto* inbox = read.tryGetConst<DamageInbox>(r);
    if (!request.key || request.key <= inbox->lastKey || request.amount <= 0 || request.amount > kMaxHealth ||
        !world.alive(request.target) || !read.has<Chunk>(request.target) ||
        inbox->requests.size() >= kMaxRequestsPerTick)
        return false;
    for (const auto& q : inbox->requests)
        if (q.key == request.key) return false;
    for (const auto& q : inbox->areas)
        if (q.key == request.key) return false;
    world.get<DamageInbox>(r).requests.push_back(request);
    return true;
}

// Q8 quantization for the Load.h kernels; false outside +-2^30 (the chunk or request is then ignored).
inline bool quantize(Real v, std::int32_t& out) {
    const std::int64_t q = (v * Real::fromInt(256)).floorInt();
    if (q < -kMaxQuantized || q > kMaxQuantized) return false;
    out = static_cast<std::int32_t>(q);
    return true;
}
inline bool quantizeBox(const world::Bounds& b, std::int64_t armor, AreaChunk& out) {
    AreaChunk a;
    if (!quantize(b.min.x, a.lo[0]) || !quantize(b.min.y, a.lo[1]) || !quantize(b.min.z, a.lo[2]) ||
        !quantize(b.max.x, a.hi[0]) || !quantize(b.max.y, a.hi[1]) || !quantize(b.max.z, a.hi[2]))
        return false;
    a.lo[3] = static_cast<std::int32_t>(std::clamp<std::int64_t>(armor, 0, kMaxAreaAmount));
    a.hi[3] = 1;
    out = a;
    return true;
}
inline bool quantizeArea(const AreaDamageRequest& q, AreaRequest& out) {
    AreaRequest a;
    std::int32_t radius = 0;
    if (!quantize(q.centre.x, a.centre[0]) || !quantize(q.centre.y, a.centre[1]) || !quantize(q.centre.z, a.centre[2]) ||
        !quantize(q.radius, radius) || radius < 1 || radius > static_cast<std::int32_t>(kMaxAreaRadius) ||
        q.amount < 1 || q.amount > static_cast<std::int64_t>(kMaxAreaAmount))
        return false;
    a.centre[3] = radius;
    a.amount[0] = static_cast<std::uint32_t>(q.amount);
    out = a;
    return true;
}
// Queue damage around a point. Same key rule as applyDamage (keys of both kinds grow together).
inline bool applyAreaDamage(World& world, const AreaDamageRequest& request) {
    const World& read = world;
    const Entity r = ensureRoot(world);
    const auto* inbox = read.tryGetConst<DamageInbox>(r);
    AreaRequest q;
    if (!request.key || request.key <= inbox->lastKey || !quantizeArea(request, q) ||
        inbox->areas.size() >= kMaxAreaRequests)
        return false;
    for (const auto& x : inbox->requests)
        if (x.key == request.key) return false;
    for (const auto& x : inbox->areas)
        if (x.key == request.key) return false;
    world.get<DamageInbox>(r).areas.push_back(request);
    return true;
}

inline std::uint64_t breakEventKey(Entity e, std::uint32_t tick) {
    Hasher h;
    h.u64(0x5348415454455221ull);  // "SHATTER!"
    h.u64(e.packed());
    h.u32(tick);
    const std::uint64_t k = h.value();
    return k ? k : 1;
}

inline void grow(DirtyRegion& d, const world::Bounds& b) {
    if (!d.any) {
        d.any = true;
        d.box = b;
        return;
    }
    d.box.min = {fxMin(d.box.min.x, b.min.x), fxMin(d.box.min.y, b.min.y), fxMin(d.box.min.z, b.min.z)};
    d.box.max = {fxMax(d.box.max.x, b.max.x), fxMax(d.box.max.y, b.max.y), fxMax(d.box.max.z, b.max.z)};
}

// The split of `chunk` (Split.h input) from its box and the destructible's RuntimeFracture; false if it must not split.
// Impact of the hit that broke a chunk (Q8 metres): the split crowds half of its sites around it, so pieces are small
// where the chunk was hit and large away from it.
struct SplitImpact {
    std::array<std::int64_t, 3> point{};
    std::int64_t radius = 0;
};
inline bool runtimeSplitInput(const Chunk& c, const RuntimeFracture& f, std::uint64_t key, SplitInput& out,
                              std::array<std::int64_t, 3>& lo, std::array<std::int64_t, 3>& ext,
                              const SplitImpact* impact = nullptr, std::array<std::int32_t, 3>* focusOut = nullptr,
                              std::int32_t* focusRadiusOut = nullptr) {
    if (f.pieces < kMinSplitSites || f.pieces > kMaxSplitSites || f.grid < kMinSplitGrid || f.grid > kMaxSplitGrid ||
        c.level >= f.maxLevel || c.level + 1 >= kMaxLevels)
        return false;
    AreaChunk q;
    if (!quantizeBox(c.box, 0, q)) return false;
    std::int64_t maxExt = 0;
    for (int a = 0; a < 3; ++a) {
        lo[a] = q.lo[a];
        ext[a] = std::int64_t(q.hi[a]) - q.lo[a];
        maxExt = std::max(maxExt, ext[a]);
    }
    std::int32_t minSize = 0;
    if (!quantize(f.minSize, minSize) || maxExt < std::max<std::int64_t>(1, minSize) || maxExt > (std::int64_t(1) << 24))
        return false;
    SplitInput in;
    in.grid = f.grid;
    for (int a = 0; a < 3; ++a) in.weight[a] = static_cast<std::int32_t>(std::max<std::int64_t>(1, ext[a] * 256 / maxExt));
    std::array<std::int32_t, 3> focus{};
    std::int32_t focusRadius = 0;
    if (impact && impact->radius > 0) {
        const std::int64_t span = std::int64_t(f.grid) * 32;
        for (int a = 0; a < 3; ++a) {
            const std::int64_t e = std::max<std::int64_t>(1, ext[a]);
            const std::int64_t u = (std::clamp(impact->point[a], lo[a], lo[a] + ext[a]) - lo[a]) * span / e;
            focus[std::size_t(a)] = static_cast<std::int32_t>(std::clamp<std::int64_t>(u, 0, span - 1));
        }
        focusRadius = static_cast<std::int32_t>(std::clamp<std::int64_t>(impact->radius * span / std::max<std::int64_t>(1, maxExt), 32, span / 2));
    }
    in.sites = splitSites(key, f.grid, f.pieces, focusRadius ? &focus : nullptr, focusRadius);
    if (focusOut) *focusOut = focus;
    if (focusRadiusOut) *focusRadiusOut = focusRadius;
    if (!validSplitInput(in)) return false;
    out = std::move(in);
    return true;
}
inline bool boxesTouch(const world::Bounds& a, const world::Bounds& b, Real tol) {
    return a.min.x <= b.max.x + tol && b.min.x <= a.max.x + tol && a.min.y <= b.max.y + tol && b.min.y <= a.max.y + tol &&
           a.min.z <= b.max.z + tol && b.min.z <= a.max.z + tol;
}
inline Real boxGap(const world::Bounds& a, const world::Bounds& b) {
    auto gap = [](Real a0, Real a1, Real b0, Real b1) { return fxMax(Real{}, fxMax(b0 - a1, a0 - b1)); };
    return gap(a.min.x, a.max.x, b.min.x, b.max.x) + gap(a.min.y, a.max.y, b.min.y, b.max.y) +
           gap(a.min.z, a.max.z, b.min.z, b.max.z);
}
// Split a breaking leaf chunk into active pieces (D5). Returns the new pieces in creation order.
inline std::vector<Entity> runtimeSplit(World& world, Entity e, std::uint64_t key, const SplitImpact* impact = nullptr) {
    const World& read = world;
    const Chunk parent = *read.tryGetConst<Chunk>(e);
    const auto* f = read.alive(parent.owner) ? read.tryGetConst<RuntimeFracture>(parent.owner) : nullptr;
    const Entity r = root(read);
    SplitInput in;
    std::array<std::int64_t, 3> lo{}, ext{};
    std::array<std::int32_t, 3> focus{};
    std::int32_t focusRadius = 0;
    if (!f || !r.valid() || !runtimeSplitInput(parent, *f, key, in, lo, ext, impact, &focus, &focusRadius)) return {};
    const auto result = splitReference(in);
    const std::uint32_t sc = static_cast<std::uint32_t>(in.sites.size()), g = in.grid, total = g * g * g;
    std::vector<std::uint32_t> used;
    for (std::uint32_t s = 0; s < sc; ++s)
        if (result.cells[s * kSplitCellWords]) used.push_back(s);
    const auto* settings = read.tryGetConst<Settings>(r);
    const std::size_t have = read.countExisting<Chunk>();
    if (used.size() < 2 || have + used.size() > settings->maxChunks || have + used.size() > fracture::kMaxMembers ||
        read.countExisting<fracture::Bond>() + used.size() * used.size() > fracture::kMaxBonds)
        return {};
    // Bonds of the parent that still hold (to chunks that are not the parent's own pieces).
    std::vector<std::pair<Entity, std::int64_t>> neighbours;
    read.eachExistingConst<fracture::Bond>([&](Entity b, const fracture::Bond& bond) {
        if (!read.alive(b) || !fracture::validBond(bond) || (bond.first != e && bond.second != e)) return;
        const Entity o = bond.first == e ? bond.second : bond.first;
        if (read.alive(o) && read.has<Chunk>(o)) neighbours.emplace_back(o, bond.strength - bond.damage);
    });
    std::sort(neighbours.begin(), neighbours.end(), [](const auto& a, const auto& b) { return a.first.packed() < b.first.packed(); });

    auto coord = [&](int a, std::int64_t idx) { return Real::fromRatio(lo[a] + idx * ext[a] / g, 256); };
    std::vector<Entity> pieces;
    std::vector<world::Bounds> boxes;
    std::map<std::uint32_t, Entity> byCell;
    for (const std::uint32_t s : used) {
        const auto* c = &result.cells[s * kSplitCellWords];
        const world::Bounds b{{coord(0, c[1]), coord(1, c[2]), coord(2, c[3])}, {coord(0, c[4] + 1), coord(1, c[5] + 1), coord(2, c[6] + 1)}};
        const std::int64_t health = std::max<std::int64_t>(1, parent.maxHealth * c[0] / total);
        const auto mass = static_cast<std::uint32_t>(std::max<std::uint64_t>(1, std::uint64_t(parent.mass) * c[0] / total));
        const Entity p = world.create();
        const bool anchored = parent.anchored && c[7];
        world.add<Chunk>(p, Chunk{parent.owner, e, static_cast<std::uint16_t>(parent.level + 1), false, anchored, health,
                                  health, parent.armor, b, mass});
        world.add<fracture::Member>(p, fracture::Member{anchored, false, false});
        world.add<fracture::Collapse>(p);
        world.add<Breakage>(p);
        world.add<SplitPiece>(p, SplitPiece{e, s});
        pieces.push_back(p);
        boxes.push_back(b);
        byCell[s] = p;
    }
    for (std::uint32_t a = 0; a < sc; ++a)
        for (std::uint32_t b = a + 1; b < sc; ++b) {
            const std::uint32_t faces = result.contacts[a * sc + b];
            if (!faces || !byCell.count(a) || !byCell.count(b)) continue;
            const std::int64_t strength = std::min<std::int64_t>(fracture::kMaxBondStrength, f->bondPerFace * faces);
            world.add<fracture::Bond>(world.create(), fracture::Bond{byCell[a], byCell[b], strength, 0, true});
        }
    const Real tol = Real::fromRatio(1, 256);
    for (const auto& [o, strength] : neighbours) {
        const world::Bounds ob = read.tryGetConst<Chunk>(o)->box;
        bool any = false;
        for (std::size_t i = 0; i < pieces.size(); ++i)
            if (boxesTouch(boxes[i], ob, tol)) {
                world.add<fracture::Bond>(world.create(), fracture::Bond{pieces[i], o, std::max<std::int64_t>(1, strength), 0, true});
                any = true;
            }
        if (any) continue;
        std::size_t best = 0;
        for (std::size_t i = 1; i < pieces.size(); ++i)
            if (boxGap(boxes[i], ob) < boxGap(boxes[best], ob)) best = i;
        world.add<fracture::Bond>(world.create(), fracture::Bond{pieces[best], o, std::max<std::int64_t>(1, strength), 0, true});
    }
    // The parent's own bonds were handed to its pieces above: drop them, a broken chunk holds nothing.
    std::vector<Entity> old;
    read.eachExistingConst<fracture::Bond>([&](Entity b, const fracture::Bond& bond) {
        if (read.alive(b) && (bond.first == e || bond.second == e)) old.push_back(b);
    });
    for (const Entity b : old) world.destroy(b);
    world.add<SplitRecord>(e, SplitRecord{key, g, sc, focus, focusRadius});
    world.get<Settings>(r).loadPending = true;
    return pieces;
}

// System stage 1, before fracture::advance: drain the inbox, break chunks, activate children, enable pending bonds.
inline void applyStage(World& world, std::uint32_t tick) {
    const World& read = world;
    const Entity r = root(world);
    if (!r.valid()) return;
    {
        const auto* d = read.tryGetConst<DirtyRegion>(r);
        if (d->any || d->tick != tick) world.get<DirtyRegion>(r) = DirtyRegion{tick, false, {}};
    }
    const auto* inbox = read.tryGetConst<DamageInbox>(r);
    if (inbox->requests.empty() && inbox->areas.empty()) return;
    auto requests = std::move(world.get<DamageInbox>(r).requests);
    auto areas = std::move(world.get<DamageInbox>(r).areas);
    world.get<DamageInbox>(r).requests.clear();
    world.get<DamageInbox>(r).areas.clear();
    std::sort(requests.begin(), requests.end(), [](const DamageRequest& a, const DamageRequest& b) {
        return a.key != b.key ? a.key < b.key : a.target.packed() < b.target.packed();
    });
    std::sort(areas.begin(), areas.end(), [](const AreaDamageRequest& a, const AreaDamageRequest& b) { return a.key < b.key; });
    std::uint64_t last = read.tryGetConst<DamageInbox>(r)->lastKey;
    if (!requests.empty()) last = std::max(last, requests.back().key);
    if (!areas.empty()) last = std::max(last, areas.back().key);
    world.get<DamageInbox>(r).lastKey = last;

    // Total hit per chunk: direct hits (armor per hit) plus area hits (Load.h kernel). Health is clamped once,
    // which equals applying the hits one by one.
    std::map<std::uint64_t, std::pair<Entity, std::int64_t>> total;
    for (const auto& q : requests) {
        if (!world.alive(q.target)) continue;
        const auto* c = read.tryGetConst<Chunk>(q.target);
        const auto* m = read.tryGetConst<fracture::Member>(q.target);
        if (!c || !m || c->dormant || c->health <= 0 || m->broken) continue;
        const std::int64_t hit = std::max<std::int64_t>(0, q.amount - c->armor);
        auto& t = total[q.target.packed()];
        t.first = q.target;
        t.second = std::min<std::int64_t>(kMaxHealth, t.second + hit);
    }
    std::vector<AreaRequest> impactAreas;
    if (!areas.empty()) {
        std::vector<Entity> ids;
        std::vector<AreaChunk> chunks;
        read.eachExistingConst<Chunk>([&](Entity e, const Chunk& c) {
            const auto* m = read.alive(e) ? read.tryGetConst<fracture::Member>(e) : nullptr;
            AreaChunk a;
            if (!m || c.dormant || c.health <= 0 || m->broken || !quantizeBox(c.box, c.armor, a)) return;
            ids.push_back(e);
            chunks.push_back(a);
        });
        std::vector<AreaRequest> quantized;
        for (const auto& q : areas) {
            AreaRequest a;
            if (quantizeArea(q, a)) quantized.push_back(a);
        }
        impactAreas = quantized;
        const auto hits = areaDamageReference(chunks, quantized);
        for (std::size_t i = 0; i < ids.size(); ++i) {
            if (!hits[i]) continue;
            auto& t = total[ids[i].packed()];
            t.first = ids[i];
            t.second = std::min<std::int64_t>(kMaxHealth, t.second + static_cast<std::int64_t>(hits[i]));
        }
    }
    std::vector<Entity> broken;
    for (const auto& [packed, t] : total) {
        (void)packed;
        if (!t.second) continue;
        auto& chunk = world.get<Chunk>(t.first);
        chunk.health = std::max<std::int64_t>(0, chunk.health - t.second);
        if (chunk.health == 0) broken.push_back(t.first);
    }
    if (broken.empty()) return;
    std::sort(broken.begin(), broken.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });

    // Children of broken chunks, in packed order.
    std::map<std::uint64_t, std::vector<Entity>> children;
    read.eachExistingConst<Chunk>([&](Entity e, const Chunk& c) {
        if (read.alive(e) && c.dormant && c.parent.valid()) children[c.parent.packed()].push_back(e);
    });
    auto& dirty = world.get<DirtyRegion>(r);
    std::vector<Entity> activated;
    for (const Entity e : broken) {
        world.get<fracture::Member>(e).broken = true;
        auto& out = world.get<Breakage>(e);
        if (out.delivery == Delivery::Empty) out = Breakage{breakEventKey(e, tick), tick, Delivery::Pending};
        grow(dirty, read.tryGetConst<Chunk>(e)->box);
        auto it = children.find(e.packed());
        if (it == children.end()) {
            // The first blast of this tick that reaches the chunk is its impact (direct hits split uniformly).
            std::optional<SplitImpact> impact;
            AreaChunk box;
            if (!impactAreas.empty() && quantizeBox(read.tryGetConst<Chunk>(e)->box, 0, box))
                for (const auto& q : impactAreas) {
                    std::int64_t d2 = 0;
                    SplitImpact i;
                    for (int a = 0; a < 3; ++a) {
                        i.point[std::size_t(a)] = q.centre[std::size_t(a)];
                        const std::int64_t c = std::clamp<std::int64_t>(q.centre[std::size_t(a)], box.lo[std::size_t(a)], box.hi[std::size_t(a)]);
                        d2 += (c - q.centre[std::size_t(a)]) * (c - q.centre[std::size_t(a)]);
                    }
                    i.radius = q.centre[3];
                    if (d2 < i.radius * i.radius) {
                        impact = i;
                        break;
                    }
                }
            const auto pieces = runtimeSplit(world, e, read.tryGetConst<Breakage>(e)->eventKey, impact ? &*impact : nullptr);
            for (const Entity p : pieces) {
                grow(world.get<DirtyRegion>(r), read.tryGetConst<Chunk>(p)->box);
                activated.push_back(p);
            }
            if (pieces.empty()) {  // pulverized (too small to split again): its bonds hold nothing any more
                std::vector<Entity> old;
                read.eachExistingConst<fracture::Bond>([&](Entity b, const fracture::Bond& bond) {
                    if (read.alive(b) && (bond.first == e || bond.second == e)) old.push_back(b);
                });
                for (const Entity b : old) world.destroy(b);
            }
            continue;
        }
        std::sort(it->second.begin(), it->second.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
        for (const Entity child : it->second) {
            auto& c = world.get<Chunk>(child);
            c.dormant = false;
            world.add<fracture::Member>(child, fracture::Member{c.anchored, false, false});
            activated.push_back(child);
            grow(dirty, read.tryGetConst<Chunk>(child)->box);
        }
    }
    if (activated.empty()) return;
    std::vector<Entity> enable;
    read.eachExistingConst<PendingBond>([&](Entity e, const PendingBond&) {
        const auto* b = read.alive(e) ? read.tryGetConst<fracture::Bond>(e) : nullptr;
        if (!b) return;
        const auto *ca = read.tryGetConst<Chunk>(b->first), *cb = read.tryGetConst<Chunk>(b->second);
        if (ca && cb && !ca->dormant && !cb->dormant) enable.push_back(e);
    });
    std::sort(enable.begin(), enable.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
    for (const Entity e : enable) {
        world.get<fracture::Bond>(e).enabled = true;
        world.remove<PendingBond>(e);
    }
}

// The load graph of active chunks (not dormant, not broken, not detached) in packed entity order.
struct LoadInput {
    std::vector<Entity> chunks;
    LoadGraph graph;
};
inline bool buildLoadInput(const World& world, LoadInput& out, bool gravity = false, bool bending = false) {
    LoadInput in;
    world.eachExistingConst<Chunk>([&](Entity e, const Chunk& c) {
        const auto* m = world.alive(e) ? world.tryGetConst<fracture::Member>(e) : nullptr;
        if (m && !c.dormant && !m->broken && !m->detached) in.chunks.push_back(e);
    });
    std::sort(in.chunks.begin(), in.chunks.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
    if (in.chunks.size() > kMaxLoadChunks) return false;
    std::map<std::uint64_t, std::uint32_t> index;
    for (std::uint32_t i = 0; i < in.chunks.size(); ++i) index.emplace(in.chunks[i].packed(), i);
    const auto n = static_cast<std::uint32_t>(in.chunks.size());
    std::vector<std::vector<std::uint32_t>> next(n);
    world.eachExistingConst<fracture::Bond>([&](Entity e, const fracture::Bond& b) {
        if (!world.alive(e) || !fracture::validBond(b)) return;
        const auto x = index.find(b.first.packed()), y = index.find(b.second.packed());
        if (x == index.end() || y == index.end()) return;
        next[x->second].push_back(y->second);
        next[y->second].push_back(x->second);
    });
    in.graph.offsets.push_back(0);
    for (std::uint32_t i = 0; i < n; ++i) {
        const auto* c = world.tryGetConst<Chunk>(in.chunks[i]);
        in.graph.mass.push_back(std::min(c->mass, kMaxChunkMass));
        in.graph.anchor.push_back(world.tryGetConst<fracture::Member>(in.chunks[i])->anchored ? 1u : 0u);
        if (gravity) {  // shared load: supports only from below, by the bottom of each chunk (Load.h)
            std::int32_t bottom = 0;
            if (!quantize(c->box.min.y, bottom)) return false;
            in.graph.height.push_back(static_cast<std::uint32_t>(static_cast<std::int64_t>(bottom) + kMaxQuantized));
        }
        if (bending) {  // boxes for the load centres (Load.h bendingStress); a chunk too large drops bending
            std::array<std::int32_t, 6> q{};
            if (!quantize(c->box.min.x, q[0]) || !quantize(c->box.min.y, q[1]) || !quantize(c->box.min.z, q[2]) ||
                !quantize(c->box.max.x, q[3]) || !quantize(c->box.max.y, q[4]) || !quantize(c->box.max.z, q[5]))
                return false;
            in.graph.box.push_back(q);
        }
        auto& v = next[i];
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
        in.graph.adjacency.insert(in.graph.adjacency.end(), v.begin(), v.end());
        in.graph.offsets.push_back(static_cast<std::uint32_t>(in.graph.adjacency.size()));
    }
    out = std::move(in);
    return true;
}

// System stage 2, before fracture::advance: when the structure changed, solve load paths and sever every bond whose
// carried load exceeds its remaining strength (the lowest-id valid bond between a chunk and its parent carries it).
inline void loadStage(World& world, std::uint32_t tick) {
    (void)tick;
    const World& read = world;
    const Entity r = root(world);
    if (!r.valid()) return;
    const auto* settings = read.tryGetConst<Settings>(r);
    if (!settings->loadPaths || (!settings->loadPending && !read.tryGetConst<DirtyRegion>(r)->any)) return;
    world.get<Settings>(r).loadPending = false;
    const bool shared = settings->sharedLoad;
    const bool bending = shared && settings->bendingLoad;
    // Rounds within the tick: solve, then sever the overloaded bonds. Tree mode keeps the single round. Shared mode
    // severs only the worst overloaded joints of a round (stress / strength at least half of the worst ratio) and
    // solves again: the weak joint next to a lost support gives first, so the load it would have passed on never
    // reaches the far columns (a bay falls, its neighbours stand). At most kLoadRounds rounds per tick.
    for (std::uint32_t round = 0; round < (shared ? kLoadRounds : 1u); ++round) {
        LoadInput in;
        if (!buildLoadInput(read, in, shared, bending)) return;
        if (bending && !validLoadGraph(in.graph)) in.graph.box.clear();  // over the extent cap: shares only
        const auto solved = loadPathsReference(in.graph, shared);
        const auto bend = bendingStress(in.graph, solved);  // zeros without boxes
        // (child, support) -> carrying bond, with the load it carries. Tree mode: the parent takes the whole load
        // of the child; shared mode: every support takes its share (loadShare) plus the child's bending.
        std::map<std::pair<std::uint64_t, std::uint64_t>, std::pair<Entity, std::uint32_t>> carrier;
        for (std::uint32_t i = 0; i < in.graph.size(); ++i) {
            if (solved.parent[i] == kNone) continue;
            if (!shared) {
                carrier[{in.chunks[i].packed(), in.chunks[solved.parent[i]].packed()}] = {kNullEntity, solved.load[i]};
                continue;
            }
            for (std::uint32_t k = in.graph.offsets[i]; k < in.graph.offsets[i + 1]; ++k) {
                const std::uint32_t j = in.graph.adjacency[k];
                if (!supports(in.graph, solved, j, i)) continue;
                const std::uint64_t stress = std::uint64_t(loadShare(in.graph, solved, i, j)) + bend[i];
                carrier[{in.chunks[i].packed(), in.chunks[j].packed()}] = {kNullEntity, std::uint32_t(std::min<std::uint64_t>(stress, 0xffffffffu))};
            }
        }
        // Gravity: a chunk with no support from below that still hangs on bonds to supported chunks (a slab from
        // the column above it, a floor cantilevered from its neighbour) tears them: columns and joints carry no
        // tension.
        std::vector<Entity> sever;
        std::map<std::uint64_t, std::uint32_t> at;
        if (shared)
            for (std::uint32_t i = 0; i < in.graph.size(); ++i) at.emplace(in.chunks[i].packed(), i);
        read.eachExistingConst<fracture::Bond>([&](Entity e, const fracture::Bond& b) {
            if (!read.alive(e) || !fracture::validBond(b)) return;
            if (shared) {
                const auto x = at.find(b.first.packed()), y = at.find(b.second.packed());
                if (x != at.end() && y != at.end() && (solved.level[x->second] == kNone) != (solved.level[y->second] == kNone))
                    sever.push_back(e);
            }
            for (const auto& key : {std::pair{b.first.packed(), b.second.packed()}, std::pair{b.second.packed(), b.first.packed()}}) {
                auto it = carrier.find(key);
                if (it != carrier.end() && (!it->second.first.valid() || e.packed() < it->second.first.packed())) it->second.first = e;
            }
        });
        // Overload ratio in Q16 (stress < 2^32, so the shift stays in 64 bits).
        std::vector<std::pair<Entity, std::uint64_t>> over;
        std::uint64_t worst = 0;
        for (const auto& [key, c] : carrier) {
            const auto* b = read.tryGetConst<fracture::Bond>(c.first);
            if (!b) continue;
            const std::int64_t left = b->strength - b->damage;
            if (static_cast<std::int64_t>(c.second) <= left) continue;
            const std::uint64_t ratio = (std::uint64_t(c.second) << 16) / std::uint64_t(std::max<std::int64_t>(1, left));
            over.emplace_back(c.first, ratio);
            worst = std::max(worst, ratio);
        }
        for (const auto& [e, ratio] : over)
            if (!shared || 2 * ratio >= worst) sever.push_back(e);
        if (sever.empty()) break;
        std::sort(sever.begin(), sever.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
        sever.erase(std::unique(sever.begin(), sever.end()), sever.end());
        for (const Entity e : sever) {
            auto& b = world.get<fracture::Bond>(e);
            b.damage = b.strength;
        }
    }
}

// System stage 3, after fracture::advance: chunks detached this tick join the dirty region.
inline void publishStage(World& world, std::uint32_t tick) {
    const World& read = world;
    const Entity r = root(world);
    if (!r.valid()) return;
    std::vector<world::Bounds> boxes;
    read.eachExistingConst<fracture::Collapse>([&](Entity e, const fracture::Collapse& c) {
        const auto* chunk = read.alive(e) ? read.tryGetConst<Chunk>(e) : nullptr;
        if (chunk && c.delivery == fracture::Delivery::Pending && c.detachedTick == tick) boxes.push_back(chunk->box);
    });
    if (boxes.empty()) return;
    world.get<Settings>(r).loadPending = true;  // support changed: loads may reroute on the next tick
    auto& dirty = world.get<DirtyRegion>(r);
    for (const auto& b : boxes) grow(dirty, b);  // union is order independent
}


// ---- debris (D4) ----
// Chunks that lose support in one tick form islands (connected through their still intact bonds); each island of a
// Gameplay destructible becomes one DebrisBody entity (DebrisSettings::brittle: one body per chunk). Cosmetic destructibles get no bodies: presentation spawns
// its own shards from the Detached events. In the deterministic numeric mode the body moves with the integer
// integrator of Debris.h (GPU twin GpuDestructionDebris.h); in the float mode a physics bridge may own the motion
// (DebrisSettings::external, see engine/destruction/DestructionDebris.h). Chunk boxes stay as authored; the current
// box of a chunk is its box moved by the body's offset (chunkBox).
inline bool externalDebrisAllowed() {
#if AIVERSE_NUMERIC_FLOAT
    return true;
#else
    return false;  // deterministic mode: gameplay debris is simulation state, moved by the integer integrator
#endif
}
inline const DebrisSettings& debrisSettings(const World& world) {
    static const DebrisSettings defaults{};
    const Entity r = root(world);
    const auto* s = r.valid() ? world.tryGetConst<DebrisSettings>(r) : nullptr;
    return s ? *s : defaults;
}
// Integrator parameters from the settings (per-tick units of Debris.h); false if a value is out of range.
inline bool debrisParams(const DebrisSettings& s, std::uint32_t count, DebrisParams& out) {
    if (s.tickRate < 10 || s.tickRate > 240 || s.gravity < Real{} || s.restSpeed < Real{}) return false;
    const std::int64_t rate = s.tickRate;
    const std::int64_t g = (s.gravity * Real::fromInt(65536) / Real::fromInt(rate * rate)).floorInt();
    const std::int64_t rest = (s.restSpeed * Real::fromInt(65536) / Real::fromInt(rate)).floorInt();
    std::int32_t ground = 0;
    if (!quantize(s.groundY, ground) || ground < -kMaxDebrisGround || ground > kMaxDebrisGround || g > kMaxDebrisSpeed ||
        rest > kMaxDebrisSpeed)
        return false;
    DebrisParams p;
    p.motion = {static_cast<std::int32_t>(g), ground, s.bounce, s.friction};
    p.limits = {static_cast<std::int32_t>(rest), s.lifetime ? static_cast<std::int32_t>(std::min<std::uint32_t>(s.lifetime, 1u << 30)) : (1 << 30),
                static_cast<std::int32_t>(count), 0};
    p.shape = {s.topple, 0, 0, 0};
    if (!validDebrisParams(p)) return false;
    out = p;
    return true;
}
inline std::uint64_t debrisEventKey(Entity first, std::uint32_t tick) {
    Hasher h;
    h.u64(0x5348415244454252ull);  // "SHARDEBR"
    h.u64(first.packed());
    h.u32(tick);
    const std::uint64_t k = h.value();
    return k ? k : 1;
}
// Offset of a body since spawn, in metres.
inline Vec3 debrisOffset(const DebrisBody& b) {
    return {Real::fromRatio(b.state.pos[0] - b.origin[0], 256), Real::fromRatio(b.state.pos[1] - b.origin[1], 256),
            Real::fromRatio(b.state.pos[2] - b.origin[2], 256)};
}
inline world::Bounds debrisBox(const DebrisBody& b) {
    const auto e = debrisExtent(b.rotation, b.state.half);
    const Vec3 c{Real::fromRatio(b.state.pos[0], 256), Real::fromRatio(b.state.pos[1], 256), Real::fromRatio(b.state.pos[2], 256)};
    const Vec3 h{Real::fromRatio(e[0], 256), Real::fromRatio(e[1], 256), Real::fromRatio(e[2], 256)};
    return {c - h, c + h};
}
// Where a point given in the spawn frame of a body is now: rotated about the spawn centre, moved with the body.
inline Vec3 debrisTransform(const DebrisBody& b, Vec3 p) {
    const Vec3 o{Real::fromRatio(b.origin[0], 256), Real::fromRatio(b.origin[1], 256), Real::fromRatio(b.origin[2], 256)};
    const Vec3 c{Real::fromRatio(b.state.pos[0], 256), Real::fromRatio(b.state.pos[1], 256), Real::fromRatio(b.state.pos[2], 256)};
    const auto m = debrisMatrix(b.rotation);
    const Vec3 d = p - o;
    auto row = [&](int r) {
        return (d.x * Real::fromInt(m[std::size_t(r * 3)]) + d.y * Real::fromInt(m[std::size_t(r * 3 + 1)]) +
                d.z * Real::fromInt(m[std::size_t(r * 3 + 2)])) / Real::fromInt(16384);
    };
    return {c.x + row(0), c.y + row(1), c.z + row(2)};
}
// The current box of a chunk: authored box, moved and rotated with its debris body (if any); the box of the rotated box.
inline world::Bounds chunkBox(const World& world, Entity chunk) {
    const auto* c = world.alive(chunk) ? world.tryGetConst<Chunk>(chunk) : nullptr;
    if (!c) return {};
    const auto* piece = world.tryGetConst<DebrisPiece>(chunk);
    const auto* body = piece && world.alive(piece->body) ? world.tryGetConst<DebrisBody>(piece->body) : nullptr;
    if (!body) return c->box;
    const Real two = Real::fromInt(2);
    const Vec3 centre = debrisTransform(*body, {(c->box.min.x + c->box.max.x) / two, (c->box.min.y + c->box.max.y) / two,
                                                (c->box.min.z + c->box.max.z) / two});
    const auto m = debrisMatrix(body->rotation);
    const Vec3 h{(c->box.max.x - c->box.min.x) / two, (c->box.max.y - c->box.min.y) / two, (c->box.max.z - c->box.min.z) / two};
    auto ext = [&](int r) {
        return (h.x * Real::fromInt(std::abs(m[std::size_t(r * 3)])) + h.y * Real::fromInt(std::abs(m[std::size_t(r * 3 + 1)])) +
                h.z * Real::fromInt(std::abs(m[std::size_t(r * 3 + 2)]))) / Real::fromInt(16384);
    };
    const Vec3 e{ext(0), ext(1), ext(2)};
    return {centre - e, centre + e};
}
// Spin of a new body: seeded by its event key, slower for larger bodies (Q14 rad per tick).
inline std::array<std::int32_t, 4> debrisSpawnSpin(std::uint64_t key, const std::array<std::int32_t, 4>& half, std::int32_t tumble = 256) {
    const std::int32_t size = std::max({half[0], half[1], half[2], 256});
    const std::int32_t range = std::clamp<std::int32_t>(900 * 256 / size * std::clamp(tumble, 0, 2048) / 256, 1, kMaxDebrisSpin);
    std::array<std::int32_t, 4> w{};
    for (int a = 0; a < 3; ++a) {
        Hasher h;
        h.u64(key);
        h.u32(0x5350494eu + std::uint32_t(a));  // "SPIN"
        w[std::size_t(a)] = std::int32_t(h.value() % std::uint64_t(2 * range + 1)) - range;
    }
    return w;
}

// Horizontal spawn velocity (1/65536 m per tick) within +-scatter m/s per axis, from the body key.
inline std::array<std::int32_t, 4> debrisSpawnScatter(std::uint64_t key, const DebrisSettings& s) {
    std::array<std::int32_t, 4> v{};
    if (s.scatter <= Real{} || s.scatter > Real::fromInt(64) || s.tickRate < 10) return v;
    const std::int64_t range = (s.scatter * Real::fromInt(65536) / Real::fromInt(std::int64_t(s.tickRate))).floorInt();
    if (range < 1) return v;
    for (int a : {0, 2}) {
        Hasher h;
        h.u64(key);
        h.u32(0x53434154u + std::uint32_t(a));  // "SCAT"
        v[std::size_t(a)] = static_cast<std::int32_t>(std::int64_t(h.value() % std::uint64_t(2 * range + 1)) - range);
    }
    return v;
}

// System stage 4, after publish: spawn bodies for this tick's islands, then advance the integrator.
inline void debrisStage(World& world, std::uint32_t tick) {
    const World& read = world;
    const Entity r = root(world);
    if (!r.valid() || !read.has<DebrisSettings>(r)) return;
    const DebrisSettings settings = *read.tryGetConst<DebrisSettings>(r);

    // 1. Islands of chunks detached this tick (not broken: a broken chunk was replaced by its children or destroyed).
    std::vector<Entity> fresh;
    read.eachExistingConst<fracture::Collapse>([&](Entity e, const fracture::Collapse& c) {
        const auto* chunk = read.alive(e) ? read.tryGetConst<Chunk>(e) : nullptr;
        const auto* m = chunk ? read.tryGetConst<fracture::Member>(e) : nullptr;
        if (!m || m->broken || c.delivery != fracture::Delivery::Pending || c.detachedTick != tick ||
            read.has<DebrisPiece>(e))
            return;
        const auto* d = read.alive(chunk->owner) ? read.tryGetConst<Destructible>(chunk->owner) : nullptr;
        if (d && d->debris == DebrisMode::Gameplay) fresh.push_back(e);
    });
    if (!fresh.empty()) {
        std::sort(fresh.begin(), fresh.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
        // splitOnDetach: a falling chunk does not fall whole. It breaks into its runtime Voronoi pieces (D5, the same
        // split as a blast, sites from its break key), which take its place as detached chunks this tick.
        if (settings.splitOnDetach) {
            std::vector<Entity> expanded;
            for (const Entity e : fresh) {
                const std::uint64_t key = breakEventKey(e, tick);
                const auto pieces = runtimeSplit(world, e, key);
                if (pieces.empty()) {
                    expanded.push_back(e);
                    continue;
                }
                world.get<fracture::Member>(e).broken = true;
                auto& out = world.get<Breakage>(e);
                if (out.delivery == Delivery::Empty) out = Breakage{key, tick, Delivery::Pending};
                for (const Entity p : pieces) {
                    world.get<fracture::Member>(p).detached = true;
                    auto& c = world.get<fracture::Collapse>(p);
                    c.eventKey = fracture::collapseEventKey(p, tick);
                    c.detachedTick = tick;
                    c.delivery = fracture::Delivery::Pending;
                    expanded.push_back(p);
                }
            }
            fresh = std::move(expanded);
            std::sort(fresh.begin(), fresh.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
        }
        std::map<std::uint64_t, std::size_t> index;
        for (std::size_t i = 0; i < fresh.size(); ++i) index.emplace(fresh[i].packed(), i);
        std::vector<std::size_t> up(fresh.size());
        for (std::size_t i = 0; i < up.size(); ++i) up[i] = i;
        auto find = [&](std::size_t x) {
            while (up[x] != x) x = up[x] = up[up[x]];
            return x;
        };
        read.eachExistingConst<fracture::Bond>([&](Entity e, const fracture::Bond& b) {
            if (settings.brittle || !read.alive(e) || !fracture::validBond(b)) return;
            const auto x = index.find(b.first.packed()), y = index.find(b.second.packed());
            if (x == index.end() || y == index.end()) return;
            const std::size_t a = find(x->second), z = find(y->second);
            if (a != z) up[std::max(a, z)] = std::min(a, z);  // the island root is its lowest chunk
        });
        std::map<std::size_t, std::vector<Entity>> islands;  // by lowest chunk index -> packed order
        for (std::size_t i = 0; i < fresh.size(); ++i) islands[find(i)].push_back(fresh[i]);
        std::size_t bodies = read.countExisting<DebrisBody>();
        for (auto& [first, chunks] : islands) {
            (void)first;
            world::Bounds box = read.tryGetConst<Chunk>(chunks[0])->box;
            std::uint64_t mass = 0;
            for (const Entity e : chunks) {
                const auto& b = read.tryGetConst<Chunk>(e)->box;
                box.min = {fxMin(box.min.x, b.min.x), fxMin(box.min.y, b.min.y), fxMin(box.min.z, b.min.z)};
                box.max = {fxMax(box.max.x, b.max.x), fxMax(box.max.y, b.max.y), fxMax(box.max.z, b.max.z)};
                mass += read.tryGetConst<Chunk>(e)->mass;
            }
            AreaChunk q;
            DebrisState st;
            bool ok = bodies < settings.maxBodies && bodies < kMaxDebrisBodies && quantizeBox(box, 0, q);
            if (ok) {
                for (int a = 0; a < 3; ++a) {
                    const std::int64_t lo = q.lo[a], hi = q.hi[a];
                    st.half[a] = static_cast<std::int32_t>(std::min<std::int64_t>((hi - lo) / 2, kMaxDebrisHalf));
                    st.pos[a] = static_cast<std::int32_t>(lo + (hi - lo) / 2);
                }
                ok = validDebrisState(st);
            }
            if (!ok) {
                ++world.get<DebrisSettings>(r).dropped;
                continue;
            }
            const Entity body = world.create();
            DebrisBody b;
            b.owner = read.tryGetConst<Chunk>(chunks[0])->owner;
            b.key = debrisEventKey(chunks[0], tick);
            b.spawnTick = tick;
            b.mass = static_cast<std::uint32_t>(std::min<std::uint64_t>(mass, 0x7fffffffu));
            b.origin = {st.pos[0], st.pos[1], st.pos[2]};
            b.state = st;
            b.external = settings.external && externalDebrisAllowed();
            // With splitOnImpact the structure falls as it stood (no seeded spin or scatter) and the pieces it
            // breaks into on impact take them.
            if (!b.external && settings.splitOnImpact <= Real{}) {
                b.spin = debrisSpawnSpin(b.key, st.half, settings.tumble);
                b.state.vel = debrisSpawnScatter(b.key, settings);
            }
            world.add<DebrisBody>(body, b);
            for (const Entity e : chunks) world.add<DebrisPiece>(e, DebrisPiece{body, false});
            ++bodies;
        }
        // Brittle: every body is one loose chunk, so its bonds hold nothing any more (they are not needed for the
        // islands either); dropping them keeps the bond budget for the structure that still stands.
        if (settings.brittle) {
            std::vector<Entity> loose;
            read.eachExistingConst<fracture::Bond>([&](Entity b, const fracture::Bond& bond) {
                if (!read.alive(b)) return;
                const bool x = index.count(bond.first.packed()) && read.has<DebrisPiece>(bond.first);
                const bool y = index.count(bond.second.packed()) && read.has<DebrisPiece>(bond.second);
                if (x || y) loose.push_back(b);
            });
            for (const Entity b : loose) world.destroy(b);
        }
    }

    // 1b. splitOnImpact: a one-chunk body that landed hard on the previous tick breaks into its runtime Voronoi
    // pieces (D5 split, sites from its break key). Each piece becomes its own body where the piece is now: the
    // parent's motion and rotation, the parent's velocity plus a seeded scatter and spin. The parent body expires.
    if (settings.splitOnImpact > Real{}) {
        std::vector<Entity> hit;
        read.eachExistingConst<DebrisBody>([&](Entity e, const DebrisBody& b) {
            if (read.alive(e) && b.impact && !b.external && !(b.state.pos[3] & kDebrisExpired)) hit.push_back(e);
        });
        std::sort(hit.begin(), hit.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
        std::map<std::uint64_t, std::vector<Entity>> members;  // body -> chunks
        if (!hit.empty())
            read.eachExistingConst<DebrisPiece>([&](Entity e, const DebrisPiece& p) {
                if (read.alive(e) && !p.gone && std::binary_search(hit.begin(), hit.end(), p.body,
                                                                   [](Entity a, Entity b) { return a.packed() < b.packed(); }))
                    members[p.body.packed()].push_back(e);
            });
        std::size_t bodies = read.countExisting<DebrisBody>();
        std::vector<DebrisState> removed;  // bodies that broke up: whatever rested on them falls again
        for (const Entity be : hit) {
            world.get<DebrisBody>(be).impact = false;
            auto it = members.find(be.packed());
            if (it == members.end() || it->second.size() != 1) continue;
            const Entity chunk = it->second[0];
            const DebrisBody parent = *read.tryGetConst<DebrisBody>(be);
            const std::uint64_t key = breakEventKey(chunk, tick);
            const auto pieces = bodies + 8 < std::min<std::size_t>(settings.maxBodies, kMaxDebrisBodies) ? runtimeSplit(world, chunk, key)
                                                                                                         : std::vector<Entity>{};
            if (pieces.empty()) continue;
            world.get<fracture::Member>(chunk).broken = true;
            auto& out = world.get<Breakage>(chunk);
            if (out.delivery == Delivery::Empty) out = Breakage{key, tick, Delivery::Pending};
            world.get<DebrisBody>(be).state.pos[3] |= kDebrisExpired;  // step 3 retires it; its chunk is broken
            removed.push_back(parent.state);
            const Real two = Real::fromInt(2);
            for (const Entity p : pieces) {
                world.get<fracture::Member>(p).detached = true;
                auto& c = world.get<fracture::Collapse>(p);
                c.eventKey = fracture::collapseEventKey(p, tick);
                c.detachedTick = tick;
                c.delivery = fracture::Delivery::Pending;
                const auto& box = read.tryGetConst<Chunk>(p)->box;
                AreaChunk q;
                auto drop = [&] {  // no body for this piece: it leaves the world with its parent
                    ++world.get<DebrisSettings>(r).dropped;
                    world.add<DebrisPiece>(p, DebrisPiece{kNullEntity, true});
                };
                if (bodies >= settings.maxBodies || bodies >= kMaxDebrisBodies || !quantizeBox(box, 0, q)) {
                    drop();
                    continue;
                }
                DebrisBody b;
                b.owner = parent.owner;
                b.key = debrisEventKey(p, tick);
                b.spawnTick = tick;
                b.mass = read.tryGetConst<Chunk>(p)->mass;
                DebrisState st;
                for (int a = 0; a < 3; ++a) {
                    const std::int64_t lo = q.lo[a], hi = q.hi[a];
                    st.half[a] = static_cast<std::int32_t>(std::min<std::int64_t>((hi - lo) / 2, kMaxDebrisHalf));
                    b.origin[std::size_t(a)] = static_cast<std::int32_t>(lo + (hi - lo) / 2);
                }
                const Vec3 now = debrisTransform(parent, {(box.min.x + box.max.x) / two, (box.min.y + box.max.y) / two,
                                                          (box.min.z + box.max.z) / two});
                std::int32_t at[3];
                if (!quantize(now.x, at[0]) || !quantize(now.y, at[1]) || !quantize(now.z, at[2])) {
                    drop();
                    continue;
                }
                const auto scatter = debrisSpawnScatter(b.key, settings);
                for (int a = 0; a < 3; ++a) {
                    st.pos[a] = at[a];
                    st.vel[a] = parent.state.vel[a] + scatter[std::size_t(a)];
                }
                if (!validDebrisState(st)) {
                    drop();
                    continue;
                }
                b.state = st;
                b.rotation = parent.rotation;
                b.spin = debrisSpawnSpin(b.key, st.half, settings.tumble);
                const Entity nb = world.create();
                world.add<DebrisBody>(nb, b);
                world.add<DebrisPiece>(p, DebrisPiece{nb, false});
                ++bodies;
            }
            // The pieces fly apart as separate bodies: the bonds of the parent and between its pieces hold nothing
            // any more and would only fill the bond budget.
            std::vector<Entity> loose;
            read.eachExistingConst<fracture::Bond>([&](Entity b, const fracture::Bond& bond) {
                auto ours = [&](Entity x) { return x == chunk || std::find(pieces.begin(), pieces.end(), x) != pieces.end(); };
                if (read.alive(b) && (ours(bond.first) || ours(bond.second))) loose.push_back(b);
            });
            for (const Entity b : loose) world.destroy(b);
        }
        // A resting body is frozen; one that rested on a body that just broke up would hang in the air.
        // The wake spreads up the pile: a body that wakes releases what rests on it in turn.
        for (int round = 0; round < 64 && !removed.empty(); ++round) {
            std::vector<Entity> wake;
            read.eachExistingConst<DebrisBody>([&](Entity e, const DebrisBody& b) {
                if (!read.alive(e) || !(b.state.pos[3] & kDebrisResting) || (b.state.pos[3] & kDebrisExpired)) return;
                for (const auto& o : removed)
                    if (b.state.pos[1] > o.pos[1] && std::abs(b.state.pos[0] - o.pos[0]) < b.state.half[0] + o.half[0] + o.half[1] &&
                        std::abs(b.state.pos[2] - o.pos[2]) < b.state.half[2] + o.half[2] + o.half[1]) {
                        wake.push_back(e);
                        break;
                    }
            });
            std::sort(wake.begin(), wake.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
            removed.clear();
            for (const Entity e : wake) {
                auto& b = world.get<DebrisBody>(e);
                b.state.pos[3] &= ~kDebrisResting;
                removed.push_back(b.state);
            }
        }
    }

    // 2. Integrate the bodies SHATTER owns (packed order; each body is independent).
    std::vector<Entity> owned;
    read.eachExistingConst<DebrisBody>([&](Entity e, const DebrisBody& b) {
        if (read.alive(e) && !b.external && !(b.state.pos[3] & kDebrisExpired)) owned.push_back(e);
    });
    std::sort(owned.begin(), owned.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
    DebrisParams params;
    if (!owned.empty() && debrisParams(settings, static_cast<std::uint32_t>(owned.size()), params)) {
        std::vector<DebrisState> states;
        std::vector<DebrisSpin> spins;
        states.reserve(owned.size());
        spins.reserve(owned.size());
        for (const Entity e : owned) {
            const auto* b = read.tryGetConst<DebrisBody>(e);
            states.push_back(b->state);
            spins.push_back({b->rotation, b->spin, {}});
        }
        // Standing chunks are the static boxes the bodies collide with (packed order).
        std::vector<std::pair<std::uint64_t, DebrisStatic>> boxes;
        read.eachExistingConst<Chunk>([&](Entity e, const Chunk& c) {
            if (!read.alive(e) || c.dormant || read.has<DebrisPiece>(e)) return;
            const auto* m = read.tryGetConst<fracture::Member>(e);
            AreaChunk q;
            if (!m || m->broken || m->detached || !quantizeBox(c.box, 0, q)) return;
            DebrisStatic b;
            for (int a = 0; a < 3; ++a) {
                const std::int64_t lo = q.lo[a], hi = q.hi[a];
                b.half[std::size_t(a)] = static_cast<std::int32_t>(std::min<std::int64_t>((hi - lo) / 2, kMaxDebrisHalf));
                b.centre[std::size_t(a)] = static_cast<std::int32_t>(lo + (hi - lo) / 2);
            }
            if (validDebrisStatic(b)) boxes.emplace_back(e.packed(), b);
        });
        std::sort(boxes.begin(), boxes.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        if (boxes.size() > std::size_t(kMaxDebrisStatics)) boxes.resize(std::size_t(kMaxDebrisStatics));
        std::vector<DebrisStatic> statics;
        statics.reserve(boxes.size());
        for (const auto& [k, b] : boxes) statics.push_back(b);
        params.limits[3] = static_cast<std::int32_t>(statics.size());
        // A body that is born standing on the ground or on a standing chunk does not start to spin; one born inside
        // another box (irregular pieces have overlapping boxes) starts as a ghost until it is free.
        for (std::size_t i = 0; i < owned.size(); ++i) {
            if (read.tryGetConst<DebrisBody>(owned[i])->spawnTick != tick) continue;
            auto& st = states[i];
            auto inside = [&](const std::array<std::int32_t, 4>& c, const std::array<std::int32_t, 4>& h) {
                for (int a = 0; a < 3; ++a)
                    if (std::abs(st.pos[a] - c[a]) >= st.half[a] + h[a]) return false;
                return true;
            };
            bool ghost = false;
            for (const auto& b : statics) ghost = ghost || inside(b.centre, b.half);
            for (std::size_t j = 0; j < owned.size() && !ghost; ++j)
                if (j != i && !(states[j].pos[3] & kDebrisExpired)) ghost = inside(states[j].pos, states[j].half);
            if (ghost) st.pos[3] |= kDebrisGhost;
            bool supported = st.pos[1] - st.half[1] <= params.motion[1];
            for (const auto& b : statics) {
                if (supported) break;
                supported = st.pos[1] - st.half[1] == b.centre[1] + b.half[1] &&
                            std::abs(st.pos[0] - b.centre[0]) < st.half[0] + b.half[0] &&
                            std::abs(st.pos[2] - b.centre[2]) < st.half[2] + b.half[2];
            }
            if (supported) spins[i].spin = {0, 0, 0, 0};
        }
        debrisTickReference(states, spins, statics, params);
        // splitOnImpact: a sharp stop of a fast fall (ground, a standing chunk, another body) marks the body.
        std::int64_t impactSpeed = 0;
        if (settings.splitOnImpact > Real{} && settings.tickRate >= 10)
            impactSpeed = (settings.splitOnImpact * Real::fromInt(65536) / Real::fromInt(std::int64_t(settings.tickRate))).floorInt();
        for (std::size_t i = 0; i < owned.size(); ++i) {
            const bool wasResting = read.tryGetConst<DebrisBody>(owned[i])->state.pos[3] & kDebrisResting;
            const std::int64_t before = read.tryGetConst<DebrisBody>(owned[i])->state.vel[1], after = states[i].vel[1];
            auto& body = world.get<DebrisBody>(owned[i]);
            if (impactSpeed > 0 && before < -impactSpeed && after - before > impactSpeed / 2) body.impact = true;
            body.state = states[i];
            body.rotation = spins[i].rot;
            body.spin = spins[i].spin;
            if (!wasResting && (states[i].pos[3] & kDebrisResting)) grow(world.get<DirtyRegion>(r), debrisBox(*read.tryGetConst<DebrisBody>(owned[i])));
        }
    }

    // 3. Expired bodies leave the world; their chunks are marked gone.
    std::vector<Entity> expired;
    read.eachExistingConst<DebrisBody>([&](Entity e, const DebrisBody& b) {
        if (read.alive(e) && (b.state.pos[3] & kDebrisExpired)) expired.push_back(e);
    });
    if (expired.empty()) return;
    std::sort(expired.begin(), expired.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
    std::vector<Entity> pieces;
    read.eachExistingConst<DebrisPiece>([&](Entity e, const DebrisPiece& p) {
        if (read.alive(e) && p.body.valid() && std::binary_search(expired.begin(), expired.end(), p.body,
                                                                    [](Entity a, Entity b) { return a.packed() < b.packed(); }))
            pieces.push_back(e);
    });
    std::sort(pieces.begin(), pieces.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
    for (const Entity e : pieces) world.get<DebrisPiece>(e) = DebrisPiece{kNullEntity, true};
    for (const Entity e : expired) {
        grow(world.get<DirtyRegion>(r), debrisBox(*read.tryGetConst<DebrisBody>(e)));
        world.destroy(e);
    }
}

// Float mode bridge input: the bodies a physics owner moves (external), in packed order.
inline std::vector<Entity> externalDebris(const World& world) {
    std::vector<Entity> out;
    world.eachExistingConst<DebrisBody>([&](Entity e, const DebrisBody& b) {
        if (world.alive(e) && b.external && !(b.state.pos[3] & kDebrisExpired)) out.push_back(e);
    });
    std::sort(out.begin(), out.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
    return out;
}
// Float mode bridge output: pose of an external body (centre in metres, unit quaternion x,y,z,w). Ages the body and
// expires it at its lifetime; false for a non-external or dead body or a pose outside +-2^30 Q8.
inline bool setDebrisPose(World& world, Entity body, Vec3 centre, const std::array<Real, 4>& rotation, bool resting) {
    const World& read = world;
    const auto* b = world.alive(body) ? read.tryGetConst<DebrisBody>(body) : nullptr;
    if (!b || !b->external) return false;
    std::array<std::int32_t, 3> pos{};
    if (!quantize(centre.x, pos[0]) || !quantize(centre.y, pos[1]) || !quantize(centre.z, pos[2])) return false;
    auto& w = world.get<DebrisBody>(body);
    const auto& s = debrisSettings(read);
    const bool wasResting = w.state.pos[3] & kDebrisResting;
    w.state.pos = {pos[0], pos[1], pos[2], (w.state.pos[3] & kDebrisExpired) | (resting ? kDebrisResting : 0)};
    for (int i = 0; i < 4; ++i)
        w.rotation[i] = static_cast<std::int32_t>(std::clamp<std::int64_t>((rotation[i] * Real::fromInt(16384)).floorInt(), -16384, 16384));
    w.state.sub[3] += 1;
    if (s.lifetime && static_cast<std::uint32_t>(w.state.sub[3]) >= s.lifetime) w.state.pos[3] |= kDebrisExpired;
    const Entity r = root(read);
    if (r.valid() && resting && !wasResting) grow(world.get<DirtyRegion>(r), debrisBox(w));
    return true;
}

// ---- output ----
enum class EventKind : std::uint8_t { Broken = 0, Detached = 1 };
struct Event {
    EventKind kind = EventKind::Broken;
    Entity chunk = kNullEntity;
    std::uint64_t key = 0;
    std::uint32_t tick = 0;
};
// Pending events, Broken before Detached, each in packed entity order.
inline std::vector<Event> pending(const World& world) {
    std::vector<Event> events;
    world.eachExistingConst<Breakage>([&](Entity e, const Breakage& b) {
        if (world.alive(e) && b.delivery == Delivery::Pending) events.push_back({EventKind::Broken, e, b.eventKey, b.tick});
    });
    std::sort(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.chunk.packed() < b.chunk.packed(); });
    for (const auto& f : fracture::pending(world))
        if (world.has<Chunk>(f.entity)) events.push_back({EventKind::Detached, f.entity, f.key, f.tick});
    return events;
}
// Acknowledge only after the consequence (collider removed, debris spawned, ...) is durably handled.
inline bool acknowledge(World& world, const Event& event) {
    if (!world.alive(event.chunk)) return false;
    if (event.kind == EventKind::Detached) return fracture::acknowledge(world, {event.chunk, event.key, event.tick});
    const auto* b = static_cast<const World&>(world).tryGetConst<Breakage>(event.chunk);
    if (!b || b->delivery != Delivery::Pending || b->eventKey != event.key || b->tick != event.tick) return false;
    world.get<Breakage>(event.chunk).delivery = Delivery::Acknowledged;
    return true;
}
// The union of everything that changed in the last processed tick (nullopt if nothing did).
inline std::optional<world::Bounds> dirtyRegion(const World& world) {
    const Entity r = root(world);
    if (!r.valid()) return std::nullopt;
    const auto* d = world.tryGetConst<DirtyRegion>(r);
    return d && d->any ? std::optional<world::Bounds>(d->box) : std::nullopt;
}

struct Stats {
    std::size_t destructibles = 0, chunks = 0, active = 0, dormant = 0, broken = 0, detached = 0;
    std::size_t pendingBonds = 0, queuedDamage = 0, pendingEvents = 0;
    std::size_t debrisBodies = 0, restingBodies = 0, externalBodies = 0, goneChunks = 0, droppedIslands = 0;
};
inline Stats stats(const World& world) {
    Stats s;
    s.destructibles = world.countExisting<Destructible>();
    world.eachExistingConst<Chunk>([&](Entity e, const Chunk& c) {
        if (!world.alive(e)) return;
        ++s.chunks;
        const auto* m = world.tryGetConst<fracture::Member>(e);
        if (c.dormant) ++s.dormant;
        else if (m && m->broken) ++s.broken;
        else if (m && m->detached) ++s.detached;
        else ++s.active;
    });
    s.pendingBonds = world.countExisting<PendingBond>();
    const Entity r = root(world);
    if (r.valid()) s.queuedDamage = world.tryGetConst<DamageInbox>(r)->requests.size();
    s.pendingEvents = pending(world).size();
    world.eachExistingConst<DebrisBody>([&](Entity e, const DebrisBody& b) {
        if (!world.alive(e)) return;
        ++s.debrisBodies;
        if (b.state.pos[3] & kDebrisResting) ++s.restingBodies;
        if (b.external) ++s.externalBodies;
    });
    world.eachExistingConst<DebrisPiece>([&](Entity e, const DebrisPiece& p) {
        if (world.alive(e) && p.gone) ++s.goneChunks;
    });
    s.droppedIslands = debrisSettings(world).dropped;
    return s;
}

inline void registerPersistence(Simulation& sim) {
    sim.registerPersistentComponent<Destructible>("destruction.destructible", 1);
    sim.registerPersistentComponent<Chunk>("destruction.chunk", 1);
    sim.registerPersistentComponent<PendingBond>("destruction.pending_bond", 1);
    sim.registerPersistentComponent<Breakage>("destruction.breakage", 1);
    sim.registerPersistentComponent<DamageInbox>("destruction.damage_inbox", 1);
    sim.registerPersistentComponent<DirtyRegion>("destruction.dirty_region", 1);
    sim.registerPersistentComponent<Settings>("destruction.settings", 1);
    sim.registerPersistentComponent<Root>("destruction.root", 1);
    sim.registerPersistentComponent<DebrisSettings>("destruction.debris_settings", 1);
    sim.registerPersistentComponent<DebrisBody>("destruction.debris_body", 1);
    sim.registerPersistentComponent<DebrisPiece>("destruction.debris_piece", 1);
    sim.registerPersistentComponent<RuntimeFracture>("destruction.runtime_fracture", 1);
    sim.registerPersistentComponent<SplitPiece>("destruction.split_piece", 1);
    sim.registerPersistentComponent<SplitRecord>("destruction.split_record", 1);
}
// Install once in Simulation::setup: apply -> load -> fracture.support -> publish -> debris. Also installs FRACTURE (do not install it a second time).
inline void install(Simulation& sim) {
    registerPersistence(sim);
    ensureRoot(sim.world());
    sim.addSystem(SystemAccess::named("destruction.apply")
        .read<Root, RuntimeFracture>()
        .write<DirtyRegion, DamageInbox, Chunk, fracture::Member, Breakage, PendingBond, fracture::Bond,
               fracture::Collapse, SplitPiece, SplitRecord, Settings>().changesStructure(), [](Simulation& s) { applyStage(s.world(), s.tick()); });
    sim.addSystem(SystemAccess::named("destruction.load")
        .read<Root, DirtyRegion, Chunk, fracture::Member>().write<Settings, fracture::Bond>(), [](Simulation& s) { loadStage(s.world(), s.tick()); });
    fracture::install(sim);
    sim.addSystem(SystemAccess::named("destruction.publish")
        .read<Root, fracture::Collapse, Chunk>().write<Settings, DirtyRegion>(), [](Simulation& s) { publishStage(s.world(), s.tick()); });
    sim.addSystem(SystemAccess::named("destruction.debris")
        .read<Root, Destructible>()
        .write<DebrisSettings, DebrisBody, DebrisPiece, DirtyRegion, Chunk, Breakage, Settings,
               fracture::Member, fracture::Collapse, fracture::Bond, SplitPiece, SplitRecord>()
        .read<RuntimeFracture>().changesStructure(), [](Simulation& s) { debrisStage(s.world(), s.tick()); });
}

}  // namespace aiverse::destruction
