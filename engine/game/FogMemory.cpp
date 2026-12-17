// Fog memory (rules fogOfWar.memory; docs/fog-of-war.md): every player keeps the last state it saw of the other
// players' and neutral objects (structures, optionally units). The view shows that record instead of the live
// object wherever the ground is out of sight, and orders may target it: an attack on a remembered object walks to
// where it was last seen and turns into a normal attack once the object is in sight again, or ends when the player
// sees that ground and the object is not there any more.
//
// Update (after each vision pass): an object in sight (vision 2 and not hidden by statuses) refreshes its record;
// a record whose cell is in sight but whose object was not seen there is dropped (destroyed, moved, hidden). Records
// are kept sorted by (entity index, generation), so the result never depends on pool order.
//
// GPU-TWIN: exempt — per-object record bookkeeping (a branchy merge over the objects of a match every 5 ticks, no
// per-cell or per-pair bulk math); the per-cell vision it reads already has its twin (GpuVisionFlat).
#include "Internal.h"
#include <algorithm>

namespace aiverse::game {
using namespace detail;

namespace {
bool entityLess(const Entity& a, const Entity& b) { return a.index != b.index ? a.index < b.index : a.gen < b.gen; }
} // namespace

void updateFogMemory(Simulation& sim, const Rules& rules, const GameCore& queries) {
    const GameState& gs = *sim.world().resource<GameState>();
    const uint8_t want = rules.fog.memory;
    World& w = sim.world();
    if (!want || gs.fogMode == uint8_t(FogMode::None)) { clearSides<SideFogMemory>(w); return; }
    const size_t np = game::sideCount<game::SideVision>(w);
    if (!np) clearSides<SideFogMemory>(w);
    else if (sideCount<SideFogMemory>(w) != np) assignSides<SideFogMemory>(w, SideFogMemory{});
    std::vector<FogMemoryRecord> objects;
    w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& t) {
        if (u.flags & kUnitOffMap) return;
        if (u.type >= rules.types.size()) return;
        const UnitType& ut = rules.types[u.type];
        if (!(want & (ut.structure ? FogRules::kMemoryStructures : FogRules::kMemoryUnits))) return;
        FogMemoryRecord r;
        r.entity = e; r.type = u.type; r.owner = o.player;
        r.cell = gs.grid.cellOf(t.pos);
        if (r.cell < 0) return;
        r.pos = t.pos; r.facing = u.facing; r.hp = u.hp;
        r.build = Real::fromInt(1);
        if (const auto* c = w.tryGetConst<Construction>(e)) { r.build = c->progress; r.flags |= kFogMemUnderConstruction; }
        r.tick = sim.tick();
        objects.push_back(r);
    });
    std::sort(objects.begin(), objects.end(), [](const FogMemoryRecord& a, const FogMemoryRecord& b) { return entityLess(a.entity, b.entity); });
    std::vector<FogMemoryRecord> next;
    for (size_t p = 1; p < np; ++p) {
        const std::vector<uint8_t>& vis = game::sideOf<game::SideVision>(w, p).cells;
        auto inSight = [&](int32_t cell) { return cell >= 0 && size_t(cell) < vis.size() && vis[size_t(cell)] == 2; };
        std::vector<FogMemoryRecord>& mem = game::sideOf<game::SideFogMemory>(w, p).records;
        next.clear();
        size_t i = 0;   // merge: old records (sorted) with the objects seen now (sorted)
        for (const FogMemoryRecord& ob : objects) {
            if (ob.owner == p || (ob.owner != 0 && sim.allied(uint8_t(p), ob.owner))) continue;   // own / allied: always known
            if (!inSight(ob.cell) || !queries.canSee(sim, ob.entity, uint8_t(p))) continue;
            for (; i < mem.size() && entityLess(mem[i].entity, ob.entity); ++i)
                if (!inSight(mem[i].cell)) next.push_back(mem[i]);   // not seen, ground out of sight: keep
            if (i < mem.size() && mem[i].entity == ob.entity) ++i;     // refreshed below
            next.push_back(ob);
        }
        for (; i < mem.size(); ++i) if (!inSight(mem[i].cell)) next.push_back(mem[i]);
        mem.swap(next);
    }
}

const FogMemoryRecord* GameCore::rememberedObject(const Simulation& sim, uint8_t player, Entity e) const {
    const auto* gs = sim.world().resourceConst<GameState>();
    if (!gs || !e.valid() || player >= game::sideCount<game::SideFogMemory>(sim.world())) return nullptr;
    const auto& mem = game::sideOf<game::SideFogMemory>(sim.world(), player).records;
    auto it = std::lower_bound(mem.begin(), mem.end(), e, [](const FogMemoryRecord& r, Entity x) { return entityLess(r.entity, x); });
    return it != mem.end() && it->entity == e ? &*it : nullptr;
}

bool GameCore::targetInSight(Simulation& sim, uint8_t player, Entity e) const {
    World& w = sim.world();
    if (!w.alive(e) || !w.has<Transform>(e)) return false;
    const GameState& gs = *w.resource<GameState>();
    if (player == 0 || player >= game::sideCount<game::SideVision>(w)) return true;
    const int32_t c = gs.grid.cellOf(w.get<Transform>(e).pos);
    return c >= 0 && size_t(c) < game::sideOf<game::SideVision>(w, player).cells.size() && game::sideOf<game::SideVision>(w, player).cells[size_t(c)] == 2 && canSee(sim, e, player);
}

} // namespace aiverse::game
