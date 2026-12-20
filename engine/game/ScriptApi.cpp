// The `game` table of the scripting API: queries (simulation and view scripts) and actions (simulation
// scripts only). Every entity is an integer handle (index | generation << 32) checked on each call: a
// dead or foreign handle gives nil / false, never a crash. Actions go through the module's own paths
// (spawn, dealDamage, addStatus, applyCommand...) so data rules, events and hashing stay consistent.
// Reference: docs/scripting.md (keep scriptApiReference() below in sync).
#include "engine/game/ObjectDeformation.h"
#include "engine/game/MapZone.h"
#include "ScriptInternal.h"
#include "engine/core/ApiVersion.h"
#include <algorithm>
#include "Internal.h"
#include "UnitVitals.h"

namespace aiverse::game {
using namespace script;
using namespace detail;
namespace detail { void changeUnitType(GameCore& m, Simulation& sim, Entity e, uint16_t type); }   // Effects.cpp

namespace script {

void pushEntity(lua_State* L, Entity e) { lua_pushinteger(L, lua_Integer(e.packed())); }
bool argEntity(lua_State* L, int idx, Entity& out) {
    if (!lua_isinteger(L, idx)) return false;
    out = Entity::fromPacked(uint64_t(lua_tointeger(L, idx)));
    return true;
}

namespace {

#define CTX GameCore& m = *vm.module; Simulation& sim = *vm.sim; World& w = sim.world(); const Rules& R = m.rules(); \
    (void)m; (void)w; (void)R

// A living unit/structure handle, or false (no error: dead handles are normal).
bool unitArg(lua_State* L, Vm& vm, int idx, Entity& e) {
    const World& w = vm.sim->world();
    return argEntity(L, idx, e) && w.alive(e) && w.has<Unit>(e) && w.has<Transform>(e);
}
const PlayerInfo* requirePlayer(Vm& vm, int64_t slot) {
    const auto* info = playerInfoAt(vm.sim->world(), slot);
    if (!info) vm.err = "unknown player " + std::to_string(slot);
    return info;
}
bool playerArg(lua_State* L, Vm& vm, int idx, uint8_t& p, bool allowNeutral = false) {
    int64_t v;
    if (!argInt(L, vm, idx, v, "player")) return false;
    if (v == 0 && allowNeutral) { p = 0; return true; }
    if (!requirePlayer(vm, v)) return false;
    p = uint8_t(v);
    return true;
}
bool nameArg(lua_State* L, Vm& vm, int idx, std::string& out, const char* what) {
    if (lua_type(L, idx) != LUA_TSTRING) { vm.err = std::string(what) + ": string expected"; return false; }
    out = lua_tostring(L, idx);
    return true;
}
int typeArg(lua_State* L, Vm& vm, int idx) {
    std::string id;
    if (!nameArg(L, vm, idx, id, "type")) return -1;
    int t = gameRules(vm.sim->world())->findType(id);
    if (t < 0) vm.err = "unknown type '" + id + "'";
    return t;
}
int resArg(lua_State* L, Vm& vm, int idx) {
    std::string id;
    if (!nameArg(L, vm, idx, id, "resource")) return -1;
    int r = gameRules(vm.sim->world())->findResource(id);
    if (r < 0) vm.err = "unknown resource '" + id + "'";
    return r;
}
void setF(lua_State* L, const char* k, Real v) { pushFx(L, v); lua_setfield(L, -2, k); }
void setI(lua_State* L, const char* k, int64_t v) { lua_pushinteger(L, v); lua_setfield(L, -2, k); }
void setS(lua_State* L, const char* k, const std::string& v) { lua_pushlstring(L, v.data(), v.size()); lua_setfield(L, -2, k); }
void setB(lua_State* L, const char* k, bool v) { lua_pushboolean(L, v); lua_setfield(L, -2, k); }

// ---------------------------------------------------------------- unit filter
struct Filter {
    int owner = -1;
    int type = -1;
    uint64_t tags = 0;
    int kind = 0;                  // 1 units, 2 structures
    int area = -1;
    bool circle = false;
    Vec3 center{};
    Real radius{};
    int limit = 0;
    std::string has;               // entities whose game.data table has this key
    bool byDist = false;           // sort = "dist": nearest first (ties by handle), needs x/z
};
// fields are read raw (no metamethods): {owner=, type=, tag=, kind=, area=, x=, z=, radius=, limit=}
bool readFilter(lua_State* L, Vm& vm, int idx, Filter& f) {
    if (lua_isnoneornil(L, idx)) return true;
    if (!lua_istable(L, idx)) { vm.err = "filter table expected"; return false; }
    idx = lua_absindex(L, idx);
    const int top = lua_gettop(L);   // every field read is undone with settop (also on errors)
    auto field = [&](const char* k) { lua_pushstring(L, k); return lua_rawget(L, idx); };
    bool ok = true;
    if (field("owner") != LUA_TNIL) {
        int64_t v = -1; ok = ok && argInt(L, vm, -1, v, "filter.owner");
        if (ok && (v < -1 || v > 255)) { vm.err = "filter.owner outside -1..255"; ok = false; }
        if (ok) f.owner = int(v);
    }
    lua_settop(L, top);
    if (ok && field("type") != LUA_TNIL) { f.type = typeArg(L, vm, -1); ok = f.type >= 0; }
    lua_settop(L, top);
    if (ok && field("tag") != LUA_TNIL) {
        const char* t = lua_tostring(L, -1);
        f.tags = t ? gameRules(vm.sim->world())->tagMask(t) : 0;
        if (!f.tags) { vm.err = std::string("unknown tag '") + (t ? t : "?") + "'"; ok = false; }
    }
    lua_settop(L, top);
    if (ok && field("kind") != LUA_TNIL) {
        std::string k = lua_tostring(L, -1) ? lua_tostring(L, -1) : "";
        f.kind = k == "unit" ? 1 : k == "structure" ? 2 : -1;
        if (f.kind < 0) { vm.err = "filter.kind: \"unit\" or \"structure\""; ok = false; }
    }
    lua_settop(L, top);
    if (ok && field("area") != LUA_TNIL) {
        const char* a = lua_tostring(L, -1);
        f.area = a ? triggerSet(vm.sim->world()).findArea(a) : -1;
        if (f.area < 0) { vm.err = std::string("unknown area '") + (a ? a : "?") + "'"; ok = false; }
    }
    lua_settop(L, top);
    if (ok && field("radius") != LUA_TNIL) {
        f.circle = true;
        ok = argFx(L, vm, -1, f.radius, "filter.radius");
        lua_settop(L, top);
        if (ok) { field("x"); ok = argFx(L, vm, -1, f.center.x, "filter.x"); lua_settop(L, top); }
        if (ok) { field("z"); ok = argFx(L, vm, -1, f.center.z, "filter.z"); }
    }
    lua_settop(L, top);
    if (ok && field("limit") != LUA_TNIL) { int64_t v = 0; ok = argInt(L, vm, -1, v, "filter.limit"); f.limit = int(v); }
    lua_settop(L, top);
    if (ok && field("has") != LUA_TNIL) {
        const char* k = lua_tostring(L, -1);
        if (k) f.has = k; else { vm.err = "filter.has: data key (string) expected"; ok = false; }
    }
    lua_settop(L, top);
    if (ok && field("sort") != LUA_TNIL) {
        const char* k = lua_tostring(L, -1);
        f.byDist = k && std::string(k) == "dist";
        if (!f.byDist && !(k && std::string(k) == "id")) { vm.err = "filter.sort: \"id\" or \"dist\""; ok = false; }
        if (ok && f.byDist && !f.circle) {
            lua_settop(L, top); field("x"); ok = argFx(L, vm, -1, f.center.x, "filter.x");
            lua_settop(L, top); if (ok) { field("z"); ok = argFx(L, vm, -1, f.center.z, "filter.z"); }
        }
    }
    lua_settop(L, top);
    return ok;
}
// The radius-query grid: living on-map units in buckets of `cell` world units (positions outside the map
// go to the edge buckets). Only an accelerator: results are filtered exactly and sorted like the full scan.
void buildSpatial(Vm& vm) {
    const World& w = vm.sim->world();
    const MapGrid& g = w.resourceConst<GameState>()->grid;
    Vm::Spatial& sp = vm.spatial;
    sp.w = std::max(1, (g.w + sp.cell - 1) / sp.cell); sp.h = std::max(1, (g.h + sp.cell - 1) / sp.cell);
    if (sp.buckets.size() != size_t(sp.w * sp.h)) { sp.buckets.assign(size_t(sp.w * sp.h), {}); sp.used.clear(); }
    for (int32_t b : sp.used) sp.buckets[size_t(b)].clear();
    sp.used.clear();
    // SIMD: exempt — sparse component joins and data-dependent bucket insertion.
    // GPU-TWIN: exempt — existing VM scratch index, consumed synchronously by the current callback.
    w.eachExistingConst<Unit>([&](Entity e, const Unit& u) {
        if (u.hp <= Real{} || (u.flags & kUnitOffMap) || !w.has<Owner>(e)) return;
        const auto* transform = w.tryGetConst<Transform>(e);
        if (!transform) return;
        const Transform& t = *transform;
        int bx = std::clamp(int(t.pos.x.floorInt()) / sp.cell, 0, sp.w - 1), by = std::clamp(int(t.pos.z.floorInt()) / sp.cell, 0, sp.h - 1);
        auto& bk = sp.buckets[size_t(by * sp.w + bx)];
        if (bk.empty()) sp.used.push_back(by * sp.w + bx);
        bk.push_back(e);
    });
    vm.spatialOk = true;
}

// Matching living units sorted by entity index (deterministic and independent of ECS history).
// SIMD: exempt — sparse handle lookups and ordered Lua predicates with early exits.
// GPU-TWIN: exempt — VM filtering observes pending script writes in the same handler.
std::vector<Entity> query(Vm& vm, const Filter& f) {
    const World& w = vm.sim->world();
    const Rules& R = *gameRules(w);
    std::vector<Entity> out;
    const TrigArea* ar = f.area >= 0 ? &mapZone(w, size_t(f.area)).bounds : nullptr;
    auto test = [&](Entity e, const Unit& u, const Owner& o, const Transform& t) {
        if (u.hp <= Real{} || (u.flags & kUnitOffMap)) return;
        if (f.owner >= 0 && o.player != f.owner) return;
        if (f.type >= 0 && u.type != f.type) return;
        const UnitType& ut = R.types[u.type];
        if (f.tags && !(ut.tags & f.tags)) return;
        if (f.kind == 1 && ut.structure) return;
        if (f.kind == 2 && !ut.structure) return;
        if (ar && !ar->contains(t.pos)) return;
        if (f.circle && dist2D(t.pos, f.center) > f.radius) return;
        out.push_back(e);
    };
    if (f.circle && !w.resourceConst<GameState>()->grid.surf && f.radius >= Real{}) {   // bucket grid (flat maps)
        if (!vm.spatialOk) buildSpatial(vm);
        const Vm::Spatial& sp = vm.spatial;
        auto bucket = [&](Real v, int n) { return std::clamp(int(v.floorInt()) / sp.cell, 0, n - 1); };
        const int x0 = bucket(f.center.x - f.radius, sp.w), x1 = bucket(f.center.x + f.radius, sp.w);
        const int y0 = bucket(f.center.z - f.radius, sp.h), y1 = bucket(f.center.z + f.radius, sp.h);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
                for (Entity e : sp.buckets[size_t(y * sp.w + x)]) {
                    const auto* u = w.tryGetConst<Unit>(e);
                    const auto* o = w.tryGetConst<Owner>(e);
                    const auto* tr = w.tryGetConst<Transform>(e);
                    if (u && o && tr) test(e, *u, *o, *tr);
                }
    } else {
        // the cheap tests on the dense Unit pool first; owner and position only for the units that pass them
        // (same result: every match needs all three components, and the list is sorted below)
        w.eachExistingConst<Unit>([&](Entity e, const Unit& u) {
            if (u.hp <= Real{} || (u.flags & kUnitOffMap)) return;
            if (f.type >= 0 && u.type != f.type) return;
            if (f.tags && !(R.types[u.type].tags & f.tags)) return;
            const Owner* o = w.tryGetConst<Owner>(e);
            const Transform* t = o ? w.tryGetConst<Transform>(e) : nullptr;
            if (t) test(e, u, *o, *t);
        });
    }
    std::sort(out.begin(), out.end(), [](Entity a, Entity b) { return a.index < b.index; });
    if (f.byDist) {
        std::vector<std::pair<Real, Entity>> d;
        d.reserve(out.size());
        for (Entity e : out) d.push_back({dist2D(w.tryGetConst<Transform>(e)->pos, f.center), e});
        std::stable_sort(d.begin(), d.end(), [](auto& a, auto& b) { return a.first < b.first; });
        for (size_t i = 0; i < d.size(); ++i) out[i] = d[i].second;
    }
    if (!f.has.empty()) {
        std::vector<Entity> keep;
        for (Entity e : out)
            if (vm.dataHas ? vm.dataHas(e, f.has.c_str()) : hasScriptDataKey(w, e, f.has.c_str())) keep.push_back(e);
        out.swap(keep);
    }
    if (f.limit > 0 && out.size() > size_t(f.limit)) out.resize(size_t(f.limit));
    return out;
}

// ---------------------------------------------------------------- queries
int gApiVersion(lua_State* L, Vm&) { lua_pushstring(L, kApiVersionString); return 1; }
int gSeed(lua_State* L, Vm& vm) { lua_pushinteger(L, static_cast<lua_Integer>(vm.sim->config().seed)); return 1; }
int gTick(lua_State* L, Vm& vm) { lua_pushinteger(L, vm.sim->tick()); return 1; }
int gTime(lua_State* L, Vm& vm) { pushFx(L, Real::fromRatio(int64_t(vm.sim->tick()), int64_t(vm.sim->tickRate()))); return 1; }
int gTickRate(lua_State* L, Vm& vm) { lua_pushinteger(L, vm.sim->tickRate()); return 1; }
int gPlayers(lua_State* L, Vm& vm) {
    lua_newtable(L);
    int n = 0;
    for (const auto& p : ConstPlayerList(&vm.sim->world())) { lua_pushinteger(L, p.slot); lua_rawseti(L, -2, ++n); }
    return 1;
}
int gPlayer(lua_State* L, Vm& vm) {
    const World& world = vm.sim->world();
    int64_t s;
    if (!argInt(L, vm, 1, s, "player")) return -1;
    const auto* pi = playerInfoAt(world, s);
    if (!pi) { lua_pushnil(L); return 1; }
    lua_createtable(L, 0, 8);
    setS(L, "controller", controllerName(pi->controller));
    setI(L, "slot", pi->slot); setI(L, "team", pi->team); setB(L, "alive", pi->alive); setS(L, "name", pi->name);
    if (pi->slot < sideEconomySlots(world)) {
        const auto& economy = sideEconomy(world, pi->slot);
        setS(L, "faction", economy.faction);
        setF(L, "supply", economy.supplyUsed); setF(L, "supply_cap", economy.supplyCap);
    }
    return 1;
}
int gAlivePlayer(lua_State* L, Vm& vm) {
    int64_t s;
    if (!argInt(L, vm, 1, s, "player")) return -1;
    const auto* pi = playerInfoAt(vm.sim->world(), s);
    lua_pushboolean(L, pi && pi->alive);
    return 1;
}
int gTeam(lua_State* L, Vm& vm) {
    int64_t slot;
    if (!argInt(L, vm, 1, slot, "player")) return -1;
    const auto* info = requirePlayer(vm, slot);
    if (!info) return -1;
    lua_pushinteger(L, info->team);
    return 1;
}
int gHostile(lua_State* L, Vm& vm) {
    int64_t a, b;
    if (!argInt(L, vm, 1, a, "player") || !argInt(L, vm, 2, b, "player")) return -1;
    if (a < 0 || a > 255 || b < 0 || b > 255) return fail(vm, "owner outside 0..255");
    lua_pushboolean(L, hostileSides(vm.sim->world(), uint8_t(a), uint8_t(b)));
    return 1;
}
int gResource(lua_State* L, Vm& vm) {
    const World& w = vm.sim->world();
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    int r = resArg(L, vm, 2); if (r < 0) return -1;
    pushFx(L, p < sideEconomySlots(w) ? sideEconomy(w, p).stock[size_t(r)] : Real{});
    return 1;
}
int gResources(lua_State* L, Vm& vm) {
    const World& w = vm.sim->world();
    const Rules& R = *gameRules(w);
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    lua_newtable(L);
    for (size_t r = 0; r < R.resources.size(); ++r) setF(L, R.resources[r].id.c_str(), p < sideEconomySlots(w) ? sideEconomy(w, p).stock[r] : Real{});
    return 1;
}
int gUnits(lua_State* L, Vm& vm) {
    Filter f;
    if (!readFilter(L, vm, 1, f)) return -1;
    std::vector<Entity> v = query(vm, f);
    lua_createtable(L, int(v.size()), 0);
    for (size_t i = 0; i < v.size(); ++i) { pushEntity(L, v[i]); lua_rawseti(L, -2, lua_Integer(i + 1)); }
    return 1;
}
int gCount(lua_State* L, Vm& vm) {
    Filter f;
    if (!readFilter(L, vm, 1, f)) return -1;
    lua_pushinteger(L, lua_Integer(query(vm, f).size()));
    return 1;
}
int gNearest(lua_State* L, Vm& vm) {
    const World& w = vm.sim->world();
    Vec3 p{};
    if (!argFx(L, vm, 1, p.x, "x") || !argFx(L, vm, 2, p.z, "z")) return -1;
    Filter f;
    if (!readFilter(L, vm, 3, f)) return -1;
    Entity best;
    Real bd{};
    for (Entity e : query(vm, f)) {
        Real d = dist2D(w.tryGetConst<Transform>(e)->pos, p);
        if (!best.valid() || d < bd) { best = e; bd = d; }
    }
    if (best.valid()) pushEntity(L, best); else lua_pushnil(L);
    return 1;
}
int gUnit(lua_State* L, Vm& vm) {
    const World& w = vm.sim->world();
    const Rules& R = *gameRules(w);
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushnil(L); return 1; }
    const Unit& u = *w.tryGetConst<Unit>(e);
    const UnitType& t = R.types[u.type];
    const Vec3 pos = w.tryGetConst<Transform>(e)->pos;
    lua_createtable(L, 0, 16);
    pushEntity(L, e); lua_setfield(L, -2, "id");
    setS(L, "type", t.id); setS(L, "name", t.name);
    setI(L, "owner", w.tryGetConst<Owner>(e)->player);
    setF(L, "x", pos.x); setF(L, "y", pos.y); setF(L, "z", pos.z);
    setF(L, "hp", u.hp); setF(L, "max_hp", hostOf(*vm.sim).stat(*vm.sim, e, Stat::MaxHp)); setF(L, "energy", u.energy);
    setB(L, "structure", t.structure);
    setB(L, "under_construction", u.flags & kUnitUnderConstruction);
    setB(L, "alive", u.hp > Real{});
    if (auto* h = w.tryGetConst<Hero>(e)) setI(L, "level", h->level);
    if (auto* g = w.tryGetConst<Garrison>(e)) setI(L, "garrison", g->count);
    lua_newtable(L);
    int n = 0;
    for (size_t i = 0; i < R.tagNames.size() && i < 64; ++i)
        if (t.tags & (uint64_t(1) << i)) { lua_pushstring(L, R.tagNames[i].c_str()); lua_rawseti(L, -2, ++n); }
    lua_setfield(L, -2, "tags");
    lua_newtable(L);
    n = 0;
    if (auto* st = w.tryGetConst<Statuses>(e))
        for (auto& in : st->list)
            if (in.def < R.statuses.size()) { lua_pushstring(L, R.statuses[in.def].id.c_str()); lua_rawseti(L, -2, ++n); }
    lua_setfield(L, -2, "statuses");
    return 1;
}
int gAlive(lua_State* L, Vm& vm) { Entity e; lua_pushboolean(L, unitArg(L, vm, 1, e) && vm.sim->world().tryGetConst<Unit>(e)->hp > Real{}); return 1; }
int gOwner(lua_State* L, Vm& vm) { Entity e; if (unitArg(L, vm, 1, e)) lua_pushinteger(L, vm.sim->world().tryGetConst<Owner>(e)->player); else lua_pushnil(L); return 1; }
int gTypeOf(lua_State* L, Vm& vm) {
    Entity e;
    if (unitArg(L, vm, 1, e)) lua_pushstring(L, gameRules(vm.sim->world())->types[vm.sim->world().tryGetConst<Unit>(e)->type].id.c_str()); else lua_pushnil(L);
    return 1;
}
int gPos(lua_State* L, Vm& vm) {
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushnil(L); return 1; }
    Vec3 p = vm.sim->world().tryGetConst<Transform>(e)->pos;
    pushFx(L, p.x); pushFx(L, p.z);
    return 2;
}
int gHp(lua_State* L, Vm& vm) {
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushnil(L); return 1; }
    pushFx(L, vm.sim->world().tryGetConst<Unit>(e)->hp);
    pushFx(L, hostOf(*vm.sim).stat(*vm.sim, e, Stat::MaxHp));
    return 2;
}
int gStat(lua_State* L, Vm& vm) {
    Entity e;
    std::string s;
    if (!nameArg(L, vm, 2, s, "stat")) return -1;
    bool ok = false;
    Stat st = parseStat(s, &ok);
    if (!ok) return fail(vm, "unknown stat '" + s + "'");
    if (!unitArg(L, vm, 1, e)) { lua_pushnil(L); return 1; }
    pushFx(L, hostOf(*vm.sim).stat(*vm.sim, e, st));
    return 1;
}
int gHasStatus(lua_State* L, Vm& vm) {
    const World& w = vm.sim->world();
    const Rules& R = *gameRules(w);
    std::string s;
    if (!nameArg(L, vm, 2, s, "status")) return -1;
    int d = R.findStatus(s);
    if (d < 0) return fail(vm, "unknown status '" + s + "'");
    Entity e;
    bool has = false;
    if (unitArg(L, vm, 1, e))
        if (auto* st = w.tryGetConst<Statuses>(e)) for (auto& in : st->list) has |= in.def == d;
    lua_pushboolean(L, has);
    return 1;
}
int gTypeInfo(lua_State* L, Vm& vm) {
    const Rules& R = *gameRules(vm.sim->world());
    std::string id;
    if (!nameArg(L, vm, 1, id, "type")) return -1;
    int k = R.findType(id);
    if (k < 0) { lua_pushnil(L); return 1; }
    const UnitType& t = R.types[size_t(k)];
    lua_createtable(L, 0, 8);
    setS(L, "id", t.id); setS(L, "name", t.name); setB(L, "structure", t.structure);
    setF(L, "max_hp", t.maxHp); setF(L, "speed", t.speed); setF(L, "armor", t.armor);
    lua_newtable(L);
    for (auto& c : t.cost) if (c.res < R.resources.size()) setF(L, R.resources[c.res].id.c_str(), c.value);
    lua_setfield(L, -2, "cost");
    lua_newtable(L);
    int n = 0;
    for (size_t i = 0; i < R.tagNames.size() && i < 64; ++i)
        if (t.tags & (uint64_t(1) << i)) { lua_pushstring(L, R.tagNames[i].c_str()); lua_rawseti(L, -2, ++n); }
    lua_setfield(L, -2, "tags");
    lua_createtable(L, int(t.upgrades.size()), 0);   // in-place upgrades
    for (size_t i = 0; i < t.upgrades.size(); ++i) { lua_pushstring(L, R.types[t.upgrades[i]].id.c_str()); lua_rawseti(L, -2, lua_Integer(i + 1)); }
    lua_setfield(L, -2, "upgrades");
    return 1;
}
int gTypes(lua_State* L, Vm& vm) {
    const Rules& R = *gameRules(vm.sim->world());
    lua_createtable(L, int(R.types.size()), 0);
    for (size_t i = 0; i < R.types.size(); ++i) { lua_pushstring(L, R.types[i].id.c_str()); lua_rawseti(L, -2, lua_Integer(i + 1)); }
    return 1;
}
int gMapSize(lua_State* L, Vm& vm) {
    const MapGrid& g = vm.sim->world().resourceConst<GameState>()->grid;
    lua_pushinteger(L, g.w); lua_pushinteger(L, g.h);
    return 2;
}
bool cellArgs(lua_State* L, Vm& vm, int& cx, int& cy, Vec3& p) {
    if (!argFx(L, vm, 1, p.x, "x") || !argFx(L, vm, 2, p.z, "z")) return false;
    const MapGrid& g = vm.sim->world().resourceConst<GameState>()->grid;
    cx = g.cellX(p.x); cy = g.cellY(p.z);
    return true;
}
int gPassable(lua_State* L, Vm& vm) {
    int cx, cy; Vec3 p{};
    if (!cellArgs(L, vm, cx, cy, p)) return -1;
    std::string layer = lua_isstring(L, 3) ? lua_tostring(L, 3) : "ground";
    uint8_t lay = layer == "air" ? kLayerAir : layer == "naval" ? kLayerNaval : kLayerGround;
    const MapGrid& g = vm.sim->world().resourceConst<GameState>()->grid;
    lua_pushboolean(L, g.inside(cx, cy) && g.passable(cx, cy, lay));
    return 1;
}
int gLevel(lua_State* L, Vm& vm) {
    int cx, cy; Vec3 p{};
    if (!cellArgs(L, vm, cx, cy, p)) return -1;
    lua_pushinteger(L, mapLevel(vm.sim->world(), p));
    return 1;
}
int gHeight(lua_State* L, Vm& vm) {
    int cx, cy; Vec3 p{};
    if (!cellArgs(L, vm, cx, cy, p)) return -1;
    pushFx(L, mapHeight(vm.sim->world(), p));
    return 1;
}
int gArea(lua_State* L, Vm& vm) {
    std::string n;
    if (!nameArg(L, vm, 1, n, "area")) return -1;
    const TriggerSet& ts = triggerSet(vm.sim->world());
    int a = ts.findArea(n);
    if (a < 0) { lua_pushnil(L); return 1; }
    const TrigArea& ar = mapZone(vm.sim->world(), size_t(a)).bounds;
    lua_createtable(L, 0, 4);
    setF(L, "x", ar.x); setF(L, "z", ar.z); setF(L, "w", ar.w); setF(L, "h", ar.h);
    return 1;
}
int gVar(lua_State* L, Vm& vm) {
    std::string n;
    if (!nameArg(L, vm, 1, n, "variable")) return -1;
    auto& vars = triggerState(std::as_const(vm.sim->world())).vars;
    auto it = vars.find(n);
    pushFx(L, it == vars.end() ? Real{} : it->second);
    return 1;
}
// game.data(h): the entity's own Lua table (simulation: persistent, saved and hashed; view: a read-only copy)
int gData(lua_State* L, Vm& vm) {
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushnil(L); return 1; }
    if (vm.pushData) { vm.pushData(e); return 1; }
    const auto* sd = vm.sim->world().tryGetConst<ScriptData>(e);
    if (!sd || sd->blob.empty()) lua_newtable(L);
    else deserialize(L, sd->blob);
    return 1;
}
int gHasData(lua_State* L, Vm& vm) {
    Entity e;
    std::string k;
    if (!nameArg(L, vm, 2, k, "key")) return -1;
    World& w = vm.sim->world();
    bool has = unitArg(L, vm, 1, e) && (vm.dataHas ? vm.dataHas(e, k.c_str()) : hasScriptDataKey(w, e, k.c_str()));
    lua_pushboolean(L, has);
    return 1;
}
int gLog(lua_State* L, Vm& vm) {
    std::string s;
    for (int i = 1; i <= lua_gettop(L); ++i) {
        if (Real* f = testFx(L, i)) s += fxText(*f);
        else if (const char* c = lua_tostring(L, i)) s += c;
        else s += luaL_typename(L, i);
        if (i < lua_gettop(L)) s += ' ';
    }
    if (vm.log) vm.log(false, s);
    return 0;
}

// ---------------------------------------------------------------- actions (simulation scripts)
int gGive(lua_State* L, Vm& vm) {
    CTX;
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    int r = resArg(L, vm, 2); if (r < 0) return -1;
    Real a; if (!argFx(L, vm, 3, a, "amount")) return -1;
    m.addResource(sim, p, uint16_t(r), a);
    return 0;
}
int gTake(lua_State* L, Vm& vm) {
    CTX;
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    int r = resArg(L, vm, 2); if (r < 0) return -1;
    Real a; if (!argFx(L, vm, 3, a, "amount")) return -1;
    Real& s = sideEconomy(sim.world(), p).stock[size_t(r)];
    Real taken = fxMax(Real{}, fxMin(s, a));
    s -= taken;
    pushFx(L, taken);
    return 1;
}
int gSpawn(lua_State* L, Vm& vm) {
    CTX;
    int t = typeArg(L, vm, 1); if (t < 0) return -1;
    int64_t owner; if (!argInt(L, vm, 2, owner, "owner")) return -1;
    if (owner != 0 && owner != kHostileNeutral && !sim.player(uint8_t(owner))) return fail(vm, "spawn: unknown owner " + std::to_string(owner));
    Vec3 p{};
    if (!argFx(L, vm, 3, p.x, "x") || !argFx(L, vm, 4, p.z, "z")) return -1;
    GameState& gs = m.state(sim);
    const UnitType& ut = R.types[size_t(t)];
    int cx, cy;
    if (!gs.grid.cellXY(p, cx, cy)) { lua_pushnil(L); return 1; }
    if (!ut.structure) {
        const int ox = cx, oy = cy;
        if (!gs.grid.nearestPassable(cx, cy, ut.pathLayer, 6)) { lua_pushnil(L); return 1; }
        if (cx != ox || cy != oy) p = gs.grid.cellCenter(cx, cy);
    }
    pushEntity(L, m.spawn(sim, uint16_t(t), uint8_t(owner), p));
    return 1;
}
int gAttackEvent(lua_State* L, Vm& vm) {
    Entity actor, target;
    auto& w = vm.sim->world();
    if (!unitArg(L, vm, 1, actor) || !unitArg(L, vm, 2, target) ||
        w.get<Unit>(actor).hp <= Real{} || w.get<Unit>(target).hp <= Real{}) {
        lua_pushboolean(L, 0); return 1;
    }
    // Scripted combat owns damage; this is the standard animation/FX/audio cue only.
    vm.sim->emit({kEvAttack, w.get<Owner>(actor).player, actor, target, -1,
                  w.get<Transform>(actor).pos});
    lua_pushboolean(L, 1); return 1;
}
int gKill(lua_State* L, Vm& vm) {
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    Unit& u = vm.sim->world().get<Unit>(e);
    if (lua_toboolean(L, 2)) u.flags |= kUnitSilent;   // remove without death effects
    u.hp = Real{};
    lua_pushboolean(L, 1);
    return 1;
}
int gDamage(lua_State* L, Vm& vm) {
    CTX;
    Real a; if (!argFx(L, vm, 2, a, "amount")) return -1;
    Entity e, src;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    uint8_t so = 0;
    if (!lua_isnoneornil(L, 3) && unitArg(L, vm, 3, src)) so = w.get<Owner>(src).player;
    std::string dt = lua_isstring(L, 4) ? lua_tostring(L, 4) : "";
    uint16_t dti = 0;
    for (size_t i = 0; i < R.damageTypes.size(); ++i) if (R.damageTypes[i] == dt) dti = uint16_t(i);
    m.dealDamage(sim, e, a, dti, src, so);
    lua_pushboolean(L, 1);
    return 1;
}
int gHeal(lua_State* L, Vm& vm) {
    CTX;
    Real a; if (!argFx(L, vm, 2, a, "amount")) return -1;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    Unit& u = w.get<Unit>(e);
    if (u.hp > Real{}) u.hp = fxMin(m.stat(sim, e, Stat::MaxHp), u.hp + a);
    lua_pushboolean(L, 1);
    return 1;
}
int gSetOwner(lua_State* L, Vm& vm) {
    CTX;
    uint8_t p; if (!playerArg(L, vm, 2, p, true)) return -1;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    m.setUnitOwner(sim, e, p);   // GameplayActions.cpp (shared with native modules)
    lua_pushboolean(L, 1);
    return 1;
}
int gAddStatus(lua_State* L, Vm& vm) {
    CTX;
    std::string s;
    if (!nameArg(L, vm, 2, s, "status")) return -1;
    int d = R.findStatus(s);
    if (d < 0) return fail(vm, "unknown status '" + s + "'");
    Real dur; if (!optFx(L, vm, 3, dur, Real{}, "seconds")) return -1;
    if (!R.advancedEffects) return fail(vm, "add_status: the game has no statuses");
    Entity e, caster;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    EffectCtx ctx;
    if (!lua_isnoneornil(L, 4) && unitArg(L, vm, 4, caster)) { ctx.caster = caster; ctx.owner = w.get<Owner>(caster).player; ctx.sourceType = w.get<Unit>(caster).type; }
    else ctx.owner = w.get<Owner>(e).player;
    ctx.target = e; ctx.point = w.get<Transform>(e).pos;
    m.addStatus(sim, e, d, dur, ctx);
    lua_pushboolean(L, 1);
    return 1;
}
int gBuff(lua_State* L, Vm& vm) {
    CTX;
    std::string s;
    if (!nameArg(L, vm, 2, s, "stat")) return -1;
    bool ok = false;
    Stat st = parseStat(s, &ok);
    if (!ok) return fail(vm, "unknown stat '" + s + "'");
    Real add, mul, dur;
    if (!optFx(L, vm, 3, add, Real{}, "add") || !optFx(L, vm, 4, mul, Real::fromInt(1), "mul") || !optFx(L, vm, 5, dur, Real{}, "seconds")) return -1;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    m.addBuff(sim, e, st, add, mul, dur);   // GameplayActions.cpp
    lua_pushboolean(L, 1);
    return 1;
}
// Units argument: a handle or an array of handles; living ones grouped by owner.
bool unitsArg(lua_State* L, Vm& vm, int idx, std::vector<Entity>& out) {
    Entity e;
    if (lua_isinteger(L, idx)) { if (unitArg(L, vm, idx, e)) out.push_back(e); return true; }
    if (!lua_istable(L, idx)) { vm.err = "unit handle or list of handles expected"; return false; }
    const lua_Integer n = lua_Integer(lua_rawlen(L, idx));
    for (lua_Integer i = 1; i <= n; ++i) {
        lua_rawgeti(L, idx, i);
        if (unitArg(L, vm, -1, e)) out.push_back(e);
        lua_pop(L, 1);
    }
    return true;
}
const std::pair<const char*, uint16_t> kCommands[] = {
    {"move", kCmdMove}, {"attack", kCmdAttack}, {"stop", kCmdStop}, {"hold", kCmdHold}, {"patrol", kCmdPatrol},
    {"gather", kCmdGather}, {"build", kCmdBuild}, {"train", kCmdTrain}, {"cancel", kCmdCancelTrain}, {"rally", kCmdRally},
    {"smart", kCmdSmart}, {"send", kCmdSend}, {"research", kCmdResearch}, {"place", kCmdPlace}, {"sell", kCmdSell},
    {"deploy", kCmdDeploy}, {"ability", kCmdAbility}, {"reinforce", kCmdReinforce}, {"claim", kCmdClaim},
    {"auto_build", kCmdAutoBuild}, {"upgrade", kCmdUpgrade}, {"surrender", kCmdSurrender}, {"player_ability", kCmdPlayerAbility},
    {"dig", kCmdDig}, {"paint_room", kCmdPaintRoom}, {"pick_up", kCmdPickUp}, {"drop", kCmdDrop}, {"slap", kCmdSlap},
    {"possess", kCmdPossess}, {"direct", kCmdDirect}, {"build_road", kCmdBuildRoad}, {"connect_road", kCmdConnectRoad},
    {"transit", kCmdTransit}, {"stance", kCmdStance}, {"retreat", kCmdRetreat}, {"load", kCmdLoad}, {"unload", kCmdUnload},
    {"guard", kCmdGuard}, {"follow", kCmdFollow}, {"formation", kCmdFormation}, {"build_line", kCmdBuildLine},
    {"merge", kCmdMerge}, {"split", kCmdSplit}, {"trade", kCmdTrade}, {"trade_route", kCmdTradeRoute}, {"tribute", kCmdTribute},
    {"diplomacy", kCmdDiplomacy}, {"buy_item", kCmdBuyItem}, {"use_item", kCmdUseItem}, {"drop_item", kCmdDropItem},
    {"pick_item", kCmdPickItem}, {"learn", kCmdLearn}, {"bounty", kCmdBounty}, {"rotate", kCmdRotate}, {"lock", kCmdLock},
    {"end_turn", kCmdEndTurn}, {"raid", kCmdRaid}, {"topdown", kCmdDirectControl}, {"topdown_ability", kCmdDirectControlAbility}, {"topdown_enter", kCmdDirectControlEnter}, {"commerce", kCmdCommerce}, {"career", kCmdCareer}, {"prompt", kCmdPrompt}, {"topdown_weapon", kCmdDirectControlWeapon},
    {"progression", kCmdProgression},
};
const std::pair<const char*, int> kStances[] = {{"aggressive", 0}, {"defensive", 1}, {"hold", 2}, {"passive", 3}};
const std::pair<const char*, int> kFormations[] = {{"line", 0}, {"box", 1}, {"wedge", 2}, {"loose", 3}, {"none", -1}};
// Packed params from named fields (GameCore.h CommandType comments); `param` given as a number wins.
bool commandParam(lua_State* L, Vm& vm, int t, Command& c) {
    const Rules& R = vm.module->rules();
    const int top = lua_gettop(L);
    auto field = [&](const char* k) { lua_settop(L, top); lua_pushstring(L, k); return lua_rawget(L, t) != LUA_TNIL; };
    auto num = [&](const char* k, int64_t& v, int64_t def) { v = def; return !field(k) || argInt(L, vm, -1, v, k); };
    auto res = [&](int64_t& r) {
        r = 0;
        if (!field("resource")) return true;
        if (lua_type(L, -1) != LUA_TSTRING) return argInt(L, vm, -1, r, "resource");
        r = R.findResource(lua_tostring(L, -1));
        if (r < 0) vm.err = std::string("unknown resource '") + lua_tostring(L, -1) + "'";
        return r >= 0;
    };
    bool ok = true;
    int64_t a = 0, b = 0, d = 0;
    switch (c.type) {
    case kCmdDig: case kCmdPaintRoom: case kCmdBuildRoad:
        ok = num("w", a, 1) && num("h", b, 1) && num("extra", d, 0);
        if (ok && !field("param")) c.param = rectParam(int(a), int(b), int(d));
        break;
    case kCmdBuildLine:
        ok = num("end_x", a, 0) && num("end_z", b, 0);
        if (ok) c.param = (c.param & 0xFFFF) | (a & 0xFFFF) << 16 | (b & 0xFFFF) << 32;
        break;
    case kCmdTrade:
        ok = res(a);
        if (ok && field("sell")) c.param = a | (lua_toboolean(L, -1) ? 1 << 8 : 0);
        else if (ok && !field("param")) c.param = a;
        break;
    case kCmdTribute:
        ok = res(a) && num("to", b, 0) && num("amount", d, 0);
        if (ok && !field("param")) c.param = a | b << 8 | d << 16;
        break;
    case kCmdDiplomacy:
        ok = num("other", a, 0);
        if (ok && !field("param")) { field("ally"); c.param = a | (lua_toboolean(L, -1) ? 1 << 8 : 0); }
        break;
    case kCmdBounty:
        ok = res(a) && num("reward", b, 0);
        if (ok && !field("param")) c.param = a | b << 8;
        break;
    case kCmdDirectControl: {   // hero stick (DirectControl.h): angle / aim_angle in binary turns (0..65535, 0 = +z), magnitude per mille
        ok = num("angle", a, 0) && num("magnitude", b, 0) && num("aim_angle", d, 0);
        direct_control::Input in;
        in.moveAngle = int32_t(a & 0xFFFF); in.moveMag = int32_t(std::clamp<int64_t>(b, 0, direct_control::kMagMax)); in.aimAngle = int32_t(d & 0xFFFF);
        field("aim"); in.aim = lua_toboolean(L, -1);
        field("fire"); in.fire = lua_toboolean(L, -1);
        if (ok && !field("param")) c.param = direct_control::pack(in);
        break;
    }
    case kCmdProgression: {   // level-up offers (Progression.h): op = "choose" | "reroll" | "close" | "open", card (1-based), revision
        int64_t op = kProgChoose;
        if (field("op")) {
            const char* o = lua_tostring(L, -1);
            const std::string n = o ? o : "";
            op = n == "choose" ? int64_t(kProgChoose) : n == "reroll" ? int64_t(kProgReroll) : n == "close" ? int64_t(kProgClose) : n == "open" ? int64_t(kProgOpen) : int64_t(0);
            if (!op) { vm.err = "command: progression op must be choose, reroll, close or open"; ok = false; }
        }
        ok = ok && num("card", a, 1) && num("revision", b, 0);
        if (ok && !field("param")) c.param = progressionParam(op, int(a - 1), uint32_t(b));
        break;
    }
    case kCmdStance: case kCmdFormation:
        if (field("param") && lua_type(L, -1) == LUA_TSTRING) {
            std::string n = lua_tostring(L, -1);
            ok = false;
            if (c.type == kCmdStance) { for (auto& [k, v] : kStances) if (n == k) { c.param = v; ok = true; } }
            else for (auto& [k, v] : kFormations) if (n == k) { c.param = v; ok = true; }
            if (!ok) vm.err = "command: unknown " + std::string(c.type == kCmdStance ? "stance" : "formation") + " '" + n + "'";
        }
        break;
    default: break;
    }
    lua_settop(L, top);
    return ok;
}
// game.command(player, {type=, units=, x=, z=, target=, param=, queue=}): any player command, applied now
// with the normal validation (invalid commands are ignored, like commands from the network).
int gCommand(lua_State* L, Vm& vm) {
    CTX;
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    if (!lua_istable(L, 2)) return fail(vm, "command: table expected");
    Command c;
    c.player = p;
    c.tick = sim.tick();
    lua_pushstring(L, "type"); lua_rawget(L, 2);
    std::string type = lua_tostring(L, -1) ? lua_tostring(L, -1) : "";
    lua_pop(L, 1);
    bool known = false;
    for (auto& [n, v] : kCommands) if (type == n) { c.type = v; known = true; }
    if (!known) return fail(vm, "command: unknown type '" + type + "'");
    lua_pushstring(L, "units");
    if (lua_rawget(L, 2) != LUA_TNIL && !unitsArg(L, vm, lua_gettop(L), c.units)) return -1;
    lua_pop(L, 1);
    lua_pushstring(L, "target");
    if (lua_rawget(L, 2) != LUA_TNIL) { Entity t; if (unitArg(L, vm, -1, t)) c.target = t; }
    lua_pop(L, 1);
    lua_pushstring(L, "x");
    if (lua_rawget(L, 2) != LUA_TNIL && !argFx(L, vm, -1, c.point.x, "command.x")) return -1;
    lua_pop(L, 1);
    lua_pushstring(L, "z");
    if (lua_rawget(L, 2) != LUA_TNIL && !argFx(L, vm, -1, c.point.z, "command.z")) return -1;
    lua_pop(L, 1);
    lua_pushstring(L, "queue");
    if (lua_rawget(L, 2) == LUA_TBOOLEAN && lua_toboolean(L, -1)) c.flags |= kCmdQueue;
    lua_pop(L, 1);
    lua_pushstring(L, "param");
    int pt = lua_rawget(L, 2);
    if (pt == LUA_TSTRING && (c.type == kCmdStance || c.type == kCmdFormation)) {
        // named below (commandParam)
    } else if (pt == LUA_TSTRING) {   // names: types (train/build/upgrade/build_line), techs (research), player abilities
        std::string n = lua_tostring(L, -1);
        int k = c.type == kCmdResearch ? R.findTech(n) : c.type == kCmdPlayerAbility ? R.findPlayerAbility(n) : R.findType(n);
        if (k < 0) { lua_pop(L, 1); return fail(vm, "command: unknown '" + n + "'"); }
        c.param = k;
    } else if (pt != LUA_TNIL) {
        int64_t v;
        if (!argInt(L, vm, -1, v, "command.param")) { lua_pop(L, 1); return -1; }
        c.param = v;
    }
    lua_pop(L, 1);
    if (!commandParam(L, vm, 2, c)) return -1;
    m.applyCommand(sim, c);
    return 0;
}
// game.order(units, "move"|"attack"|"patrol"|"stop"|"hold", x, z) / game.order(units, "attack", target)
int gOrder(lua_State* L, Vm& vm) {
    CTX;
    std::vector<Entity> us;
    if (!unitsArg(L, vm, 1, us)) return -1;
    std::string kind;
    if (!nameArg(L, vm, 2, kind, "order")) return -1;
    Command c;
    c.tick = sim.tick();
    bool known = false;
    for (auto& [n, v] : kCommands) if (kind == n && v <= kCmdPatrol) { c.type = v; known = true; }
    if (!known) return fail(vm, "order: move, attack, patrol, stop or hold");
    Entity t;
    if (lua_isinteger(L, 3) && lua_isnoneornil(L, 4)) { if (!unitArg(L, vm, 3, t)) return 0; c.target = t; c.point = w.get<Transform>(t).pos; }
    else if (!lua_isnoneornil(L, 3) && (!argFx(L, vm, 3, c.point.x, "x") || !argFx(L, vm, 4, c.point.z, "z"))) return -1;
    m.orderUnits(sim, std::move(us), c.type, c.point, c.target);   // GameplayActions.cpp
    return 0;
}
// game.cast(unit, ability (index from 0 or id), target | x, z): orders the unit to use its ability
int gCast(lua_State* L, Vm& vm) {
    CTX;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    const UnitType& t = R.types[w.get<Unit>(e).type];
    int idx = -1;
    if (lua_type(L, 2) == LUA_TSTRING) {
        std::string id = lua_tostring(L, 2);
        for (size_t i = 0; i < t.abilities.size(); ++i) if (t.abilities[i].id == id) idx = int(i);
    } else { int64_t v; if (!argInt(L, vm, 2, v, "ability")) return -1; idx = int(v); }
    if (idx < 0 || size_t(idx) >= t.abilities.size() || !m.canCast(sim, e, idx)) { lua_pushboolean(L, 0); return 1; }
    Command c;
    c.tick = sim.tick(); c.player = w.get<Owner>(e).player; c.type = kCmdAbility; c.param = idx; c.units = {e};
    Entity tg;
    if (lua_isinteger(L, 3) && lua_isnoneornil(L, 4)) { if (unitArg(L, vm, 3, tg)) { c.target = tg; c.point = w.get<Transform>(tg).pos; } }
    else if (!lua_isnoneornil(L, 3) && (!argFx(L, vm, 3, c.point.x, "x") || !argFx(L, vm, 4, c.point.z, "z"))) return -1;
    if (c.player == 0 || c.player == kHostileNeutral) m.castAbility(sim, e, idx, c.target, c.point);
    else m.applyCommand(sim, c);
    lua_pushboolean(L, 1);
    return 1;
}
// game.player_ability(player, id, x, z [, free]): free casts skip cost / cooldown / loadout
int gPlayerAbility(lua_State* L, Vm& vm) {
    CTX;
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    std::string id;
    if (!nameArg(L, vm, 2, id, "ability")) return -1;
    int k = R.findPlayerAbility(id);
    if (k < 0) return fail(vm, "unknown player ability '" + id + "'");
    Vec3 pt{};
    if (!argFx(L, vm, 3, pt.x, "x") || !argFx(L, vm, 4, pt.z, "z")) return -1;
    if (!lua_toboolean(L, 5)) { lua_pushboolean(L, m.castPlayerAbility(sim, p, k, pt, kNullEntity)); return 1; }
    EffectCtx ctx; ctx.owner = p; ctx.point = pt; ctx.origin = pt;
    sim.emit({kEvPlayerAbility, p, kNullEntity, kNullEntity, k, pt});
    m.applyPayload(sim, m.playerAbilityFor(sim, p, k).payload, ctx);
    lua_pushboolean(L, 1);
    return 1;
}
int gSetVar(lua_State* L, Vm& vm) {
    std::string n;
    Real v;
    if (!nameArg(L, vm, 1, n, "variable") || !argFx(L, vm, 2, v, "value")) return -1;
    vm.module->setVar(*vm.sim, n, v);
    return 0;
}
int gAddVar(lua_State* L, Vm& vm) {
    std::string n;
    Real v;
    if (!nameArg(L, vm, 1, n, "variable") || !argFx(L, vm, 2, v, "value")) return -1;
    Real& x = triggerState(vm.sim->world()).vars[n];
    x += v;
    pushFx(L, x);
    return 1;
}
// game.message(player (0 = everyone), text [, x, z])
int gMessage(lua_State* L, Vm& vm) {
    CTX;
    int64_t p;
    if (!argInt(L, vm, 1, p, "player")) return -1;
    size_t len = 0;
    const char* s = luaL_tolstring(L, 2, &len);   // strings / numbers / fx (__tostring)
    std::string text(s, len);
    lua_pop(L, 1);
    Vec3 at{};
    if (!lua_isnoneornil(L, 3) && (!argFx(L, vm, 3, at.x, "x") || !argFx(L, vm, 4, at.z, "z"))) return -1;
    float duration = -1.f;
    if (!lua_isnoneornil(L, 5)) {
        Real seconds;
        if (!argFx(L, vm, 5, seconds, "duration")) return -1;
        duration = std::max(0.f, float(seconds.toDouble()));
    }
    const std::string style = lua_isstring(L, 6) ? lua_tostring(L, 6) : "";
    m.postMessage(sim, uint8_t(p), text, at, duration, style);   // GameplayActions.cpp
    return 0;
}
int gVictory(lua_State* L, Vm& vm) {
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    vm.module->declareVictory(*vm.sim, p);
    return 0;
}
int gDraw(lua_State*, Vm& vm) { vm.module->state(*vm.sim).winnerTeam = 0; return 0; }
int gDefeat(lua_State* L, Vm& vm) {
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    if (auto* pi = vm.sim->player(p); pi && pi->alive) { pi->alive = false; vm.sim->emit({kEvPlayerDefeated, p, kNullEntity, kNullEntity, 0, {}}); }
    return 0;
}
int gResearch(lua_State* L, Vm& vm) {
    CTX;
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    std::string id;
    if (!nameArg(L, vm, 2, id, "tech")) return -1;
    int k = R.findTech(id);
    if (k < 0) return fail(vm, "unknown tech '" + id + "'");
    sideEconomy(sim.world(), p).researched[size_t(k)] = 1;
    m.recomputeMods(sim, p);
    return 0;
}
int gEnableType(lua_State* L, Vm& vm) {
    CTX;
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    int t = typeArg(L, vm, 2); if (t < 0) return -1;
    sideEconomy(sim.world(), p).typeDisabled[size_t(t)] = !lua_toboolean(L, 3);
    return 0;
}
// ---------------------------------------------------------------- direct unit control and state queries (G4)
const char* const kOrderNames[] = {"move", "attack_move", "attack", "patrol", "gather", "return", "build", "repair", "enter", "cast",
                                   "dig", "claim_cell", "need", "haul", "board", "unload", "follow", "rearm", "trade", "pick_item", "merge", "reclaim"};
void pushOrder(lua_State* L, const Order& o) {
    lua_createtable(L, 0, 6);
    const size_t k = size_t(o.type);
    setS(L, "order", k < std::size(kOrderNames) ? kOrderNames[k] : "other");
    setF(L, "x", o.point.x); setF(L, "z", o.point.z);
    if (o.target.valid()) { pushEntity(L, o.target); lua_setfield(L, -2, "target"); }
    setI(L, "param", o.param);
    setI(L, "state", o.state);
}
// game.orders(h): the order queue, current first: {order=, x=, z=, target=, param=, state=}
int gOrders(lua_State* L, Vm& vm) {
    const World& w = vm.sim->world();
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushnil(L); return 1; }
    auto* o = w.tryGetConst<Orders>(e);
    lua_createtable(L, o ? int(o->queue.size()) : 0, 0);
    if (o) for (size_t i = 0; i < o->queue.size(); ++i) { pushOrder(L, o->queue[i]); lua_rawseti(L, -2, lua_Integer(i + 1)); }
    return 1;
}
int gCurrentOrder(lua_State* L, Vm& vm) {
    const World& w = vm.sim->world();
    Entity e;
    auto* o = unitArg(L, vm, 1, e) ? w.tryGetConst<Orders>(e) : nullptr;
    if (!o || o->queue.empty()) { lua_pushnil(L); return 1; }
    pushOrder(L, o->queue.front());
    return 1;
}
// game.target(h): what the unit is fighting (weapon target), else the current order's target
int gTarget(lua_State* L, Vm& vm) {
    const World& w = vm.sim->world();
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushnil(L); return 1; }
    Entity t;
    if (auto* c = w.tryGetConst<Combat>(e); c && w.alive(c->target)) t = c->target;
    else if (auto* o = w.tryGetConst<Orders>(e); o && !o->queue.empty() && w.alive(o->queue.front().target)) t = o->queue.front().target;
    if (t.valid()) pushEntity(L, t); else lua_pushnil(L);
    return 1;
}
// game.idle(h): no orders, not moving, not fighting, nothing in production
int gIdle(lua_State* L, Vm& vm) {
    const World& w = vm.sim->world();
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushnil(L); return 1; }
    bool busy = false;
    if (auto* o = w.tryGetConst<Orders>(e)) busy |= !o->queue.empty();
    if (auto* mb = w.tryGetConst<Mobile>(e)) busy |= mb->moving;
    if (auto* c = w.tryGetConst<Combat>(e)) busy |= w.alive(c->target);
    if (auto* p = w.tryGetConst<Production>(e)) busy |= !p->queue.empty();
    lua_pushboolean(L, !busy);
    return 1;
}
int gFacing(lua_State* L, Vm& vm) {
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushnil(L); return 1; }
    const Vec3 f = vm.sim->world().tryGetConst<Unit>(e)->facing;
    pushFx(L, f.x); pushFx(L, f.z);
    return 2;
}
int gVelocity(lua_State* L, Vm& vm) {
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushnil(L); return 1; }
    auto* mb = vm.sim->world().tryGetConst<Mobile>(e);
    pushFx(L, mb ? mb->vel.x : Real{}); pushFx(L, mb ? mb->vel.z : Real{});
    return 2;
}
// game.path(h): the remaining waypoints {{x=, z=}, ...} ending at the goal; empty when not moving
int gPath(lua_State* L, Vm& vm) {
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushnil(L); return 1; }
    auto* mb = vm.sim->world().tryGetConst<Mobile>(e);
    lua_newtable(L);
    if (!mb || !mb->moving) return 1;
    int n = 0;
    auto add = [&](Vec3 p) { lua_createtable(L, 0, 2); setF(L, "x", p.x); setF(L, "z", p.z); lua_rawseti(L, -2, ++n); };
    for (size_t i = mb->pathPos; i < mb->path.size(); ++i) add(mb->path[i]);
    if (mb->path.empty() || mb->path.back().x != mb->goal.x || mb->path.back().z != mb->goal.z) add(mb->goal);
    return 1;
}
int gEnergy(lua_State* L, Vm& vm) {
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushnil(L); return 1; }
    pushFx(L, vm.sim->world().tryGetConst<Unit>(e)->energy);
    pushFx(L, gameRules(vm.sim->world())->types[vm.sim->world().tryGetConst<Unit>(e)->type].maxEnergy);
    return 2;
}

// game.set_pos(h, x, z [, exact]): teleports a mobile unit (nearest passable cell unless exact or flying);
// structures don't move. False when it can't be placed.
int gSetPos(lua_State* L, Vm& vm) {
    CTX;
    Vec3 p{};
    if (!argFx(L, vm, 2, p.x, "x") || !argFx(L, vm, 3, p.z, "z")) return -1;
    Entity e;
    if (!unitArg(L, vm, 1, e) || !w.has<Mobile>(e)) { lua_pushboolean(L, 0); return 1; }
    GameState& gs = m.state(sim);
    const UnitType& ut = R.types[w.get<Unit>(e).type];
    int cx, cy;
    if (!gs.grid.cellXY(p, cx, cy)) { lua_pushboolean(L, 0); return 1; }
    if (!(ut.layer & kLayerAir) && !gs.grid.passable(cx, cy, ut.layer)) {
        if (lua_toboolean(L, 4) || !gs.grid.nearestPassable(cx, cy, ut.layer, 6)) { lua_pushboolean(L, 0); return 1; }
        p = gs.grid.cellCenter(cx, cy);
    }
    Transform& tr = w.get<Transform>(e);
    tr.pos = flat(p); tr.prevPos = tr.pos;
    m.stopMoving(sim, e);
    if (auto* lw = w.tryGet<LaneWalker>(e); lw && lw->lane >= 0 && size_t(lw->lane) < laneNetwork(w).lanes.size()) {
        const auto& pts = laneNetwork(w).lanes[size_t(lw->lane)].points;   // continue from the nearest point of the own lane
        Real best{}; uint16_t bi = lw->pos;
        for (size_t i = 0; i < pts.size(); ++i) {
            Real d = dist2D(pts[lw->reverse ? pts.size() - 1 - i : i], tr.pos);
            if (i == 0 || d < best) { best = d; bi = uint16_t(i); }
        }
        lw->pos = bi;
    }
    lua_pushboolean(L, 1);
    return 1;
}
// game.set_facing(h, dx, dz): direction (any length > 0)
int gSetFacing(lua_State* L, Vm& vm) {
    Vec3 d{};
    if (!argFx(L, vm, 2, d.x, "dx") || !argFx(L, vm, 3, d.z, "dz")) return -1;
    Entity e;
    Real len = d.length();
    if (!unitArg(L, vm, 1, e) || len <= Real{}) { lua_pushboolean(L, 0); return 1; }
    vm.sim->world().get<Unit>(e).facing = d / len;
    lua_pushboolean(L, 1);
    return 1;
}
// Slide a mobile unit by `d` in 8 steps, stopping at the first impassable step (ground units).
bool pushUnit(Vm& vm, Entity e, Vec3 d) {
    CTX;
    if (!w.has<Mobile>(e)) return false;
    Transform& tr = w.get<Transform>(e);
    const UnitType& ut = R.types[w.get<Unit>(e).type];
    const MapGrid& g = m.state(sim).grid;
    for (int k = 0; k < 8; ++k) {
        Vec3 np = tr.pos + d * Real::fromRatio(1, 8);
        if (!(ut.layer & kLayerAir) && (!g.inside(g.cellX(np.x), g.cellY(np.z)) || !g.passableAt(np, ut.layer))) break;
        tr.pos = np;
    }
    m.stopMoving(sim, e);
    return true;
}
// game.impulse(h, dx, dz): pushes the unit by (dx, dz) world units, blocked by terrain
int gImpulse(lua_State* L, Vm& vm) {
    Vec3 d{};
    if (!argFx(L, vm, 2, d.x, "dx") || !argFx(L, vm, 3, d.z, "dz")) return -1;
    Entity e;
    lua_pushboolean(L, unitArg(L, vm, 1, e) && pushUnit(vm, e, d));
    return 1;
}
// game.knockback(h, x, z, distance): pushes the unit away from (x, z) (negative distance: towards it)
int gKnockback(lua_State* L, Vm& vm) {
    Vec3 c{};
    Real dist;
    if (!argFx(L, vm, 2, c.x, "x") || !argFx(L, vm, 3, c.z, "z") || !argFx(L, vm, 4, dist, "distance")) return -1;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    Vec3 d = flat(vm.sim->world().get<Transform>(e).pos - c);
    d.y = Real{};
    Real dl = d.length();
    if (dl == Real{}) { d = {kOne, Real{}, Real{}}; dl = kOne; }
    if (dist < Real{}) dist = -fxMin(-dist, dl);
    lua_pushboolean(L, pushUnit(vm, e, d / dl * dist));
    return 1;
}
// game.set_hp(h, hp): clamped to [0, max hp]; 0 kills the unit (normal death)
int gSetHp(lua_State* L, Vm& vm) {
    CTX;
    Real v;
    if (!argFx(L, vm, 2, v, "hp")) return -1;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    lua_pushboolean(L, setUnitHp(m,sim,e,v));
    return 1;
}
// game.set_garrison(h, n): units inside a garrison structure (>= 0, may exceed the growth max like
// scripted reinforcements); false for units without a garrison
int gSetGarrison(lua_State* L, Vm& vm) {
    CTX;
    Real v;
    if (!argFx(L, vm, 2, v, "count")) return -1;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    Garrison* g = w.tryGet<Garrison>(e);
    if (!g) { lua_pushboolean(L, 0); return 1; }
    g->count = std::max(0, int(v.toInt()));
    lua_pushboolean(L, 1);
    return 1;
}
// game.modes(): read-only snapshot of the match modes state (HUD timers, level stars);
// nil when the match has no modes block. Per-slot tables are keyed by player slot, koh by team.
int gModes(lua_State* L, Vm& vm) {
    const World& w = vm.sim->world();
    const Rules& R = *gameRules(w);
    const ModesRules& mr = modesRules(w);
    if (!mr.any) { lua_pushnil(L); return 1; }
    const ModesState& ms = w.resourceConst<GameState>()->modes;
    lua_newtable(L);
    setF(L, "real_time", ms.realTime);
    setF(L, "speed", ms.speed);
    if (mr.timeLimit) setF(L, "time_left", ms.timeLeft);
    if (mr.suddenDeath) {
        setF(L, "sudden_death_at", mr.sdAt);
        lua_pushinteger(L, ms.sdPhase); lua_setfield(L, -2, "sudden_death");
        lua_pushboolean(L, ms.sdCounter); lua_setfield(L, -2, "sd_counter");
    }
    if (mr.koh) {
        lua_newtable(L);
        for (size_t t = 0; t < ms.kohScore.size(); ++t) { pushFx(L, ms.kohScore[t]); lua_rawseti(L, -2, lua_Integer(t)); }
        lua_setfield(L, -2, "koh");
    }
    lua_createtable(L, int(ms.points.size()), 0);
    for (size_t i = 0; i < ms.points.size(); ++i) {
        const ModePoint& mp = ms.points[i];
        lua_newtable(L);
        if (w.alive(mp.e)) { pushEntity(L, mp.e); lua_setfield(L, -2, "unit"); }
        lua_pushstring(L, mp.kind == 1 ? "domination" : "koh"); lua_setfield(L, -2, "kind");
        setF(L, "hold", mp.hold);
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    lua_setfield(L, -2, "points");
    lua_newtable(L);
    const size_t setLevels = sideCount<SideMatch>(w) ? sideOf<SideMatch>(w, 0).level.size() : 0;
    for (size_t j = 0; j < mr.levels.size() && j < setLevels; ++j) {
        if (mr.levels[j].res < 0 || size_t(mr.levels[j].res) >= R.resources.size()) continue;
        lua_newtable(L);
        for (size_t p = 0; p < sideCount<SideMatch>(w); ++p) { lua_pushinteger(L, sideOf<SideMatch>(w, p).level[j]); lua_rawseti(L, -2, lua_Integer(p)); }
        lua_setfield(L, -2, R.resources[size_t(mr.levels[j].res)].id.c_str());
    }
    lua_setfield(L, -2, "levels");
    lua_newtable(L);
    for (size_t p = 0; p < sideCount<SideMatch>(w); ++p) { lua_pushinteger(L, sideOf<SideMatch>(w, p).outcome); lua_rawseti(L, -2, lua_Integer(p)); }
    lua_setfield(L, -2, "outcome");
    return 1;
}
// game.player_abilities(p): the player's skill cards (rules playerAbilities), read-only (a game's own HUD)
int gPlayerAbilities(lua_State* L, Vm& vm) {
    Simulation& sim = *vm.sim;
    const World& w = vm.sim->world();
    const Rules& R = *gameRules(w);
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    lua_createtable(L, int(R.playerAbilities.size()), 0);
    if (p >= game::sideCount<game::SideAbilities>(w)) return 1;
    const auto& st = game::sideOf<game::SideAbilities>(w, p).list;
    const uint32_t tick = sim.tick(), rate = std::max<uint32_t>(1, sim.tickRate());
    for (size_t i = 0; i < R.playerAbilities.size() && i < st.size(); ++i) {
        const PlayerAbilityDef& d = R.advancedEffects ? abilityDefinition(w, p, int(i)) : R.playerAbilities[i];
        lua_newtable(L);
        lua_pushstring(L, R.playerAbilities[i].id.c_str()); lua_setfield(L, -2, "id");
        lua_pushinteger(L, lua_Integer(i)); lua_setfield(L, -2, "index");
        lua_pushboolean(L, st[i].owned); lua_setfield(L, -2, "owned");
        lua_pushboolean(L, d.passive || d.autoEvery > Real{}); lua_setfield(L, -2, "automatic");
        lua_pushinteger(L, st[i].level); lua_setfield(L, -2, "level");
        lua_pushinteger(L, st[i].charges); lua_setfield(L, -2, "charges");
        setF(L, "cooldown", d.cooldown);
        setF(L, "ready_in", st[i].readyAt > tick ? Real::fromRatio(int64_t(st[i].readyAt - tick), int64_t(rate)) : Real{});
        lua_pushboolean(L, abilityAvailable(w, sim.tick(), p, int(i))); lua_setfield(L, -2, "usable");
        lua_newtable(L);
        for (const auto& c : d.cost) if (c.res < R.resources.size()) setF(L, R.resources[c.res].id.c_str(), c.value);
        lua_setfield(L, -2, "cost");
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    return 1;
}
// game.set_ability_cooldown(p, id, seconds): restarts a player ability's cooldown (0 = ready now); false for an
// unknown ability (tutorials, scripted events)
int gSetAbilityCooldown(lua_State* L, Vm& vm) {
    CTX;
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    std::string id;
    if (!nameArg(L, vm, 2, id, "ability")) return -1;
    Real sec;
    if (!argFx(L, vm, 3, sec, "seconds")) return -1;
    const int i = R.findPlayerAbility(id);
    if (i < 0 || p >= game::sideCount<game::SideAbilities>(sim.world()) || size_t(i) >= game::sideOf<game::SideAbilities>(sim.world(), p).list.size()) { lua_pushboolean(L, 0); return 1; }
    const Real ticks = std::max(Real{}, sec) * Real::fromInt(int64_t(sim.tickRate()));
    game::sideOf<game::SideAbilities>(sim.world(), p).list[size_t(i)].readyAt = sim.tick() + uint32_t((ticks + Real::fromRatio(65535, 65536)).toInt());
    lua_pushboolean(L, 1);
    return 1;
}
int gSetEnergy(lua_State* L, Vm& vm) {
    CTX;
    Real v;
    if (!argFx(L, vm, 2, v, "energy")) return -1;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    lua_pushboolean(L, setUnitEnergy(m,sim,e,v));
    return 1;
}
// game.set_stat_base(h, stat, value | nil): replaces the type's base value of a stat for this unit (techs,
// levels and buffs still apply on top); nil restores the type's value
int gSetStatBase(lua_State* L, Vm& vm) {
    CTX;
    std::string s;
    if (!nameArg(L, vm, 2, s, "stat")) return -1;
    bool ok = false;
    Stat st = parseStat(s, &ok);
    if (!ok) return fail(vm, "unknown stat '" + s + "'");
    Real v;
    const bool clear = lua_isnoneornil(L, 3);
    if (!clear && !argFx(L, vm, 3, v, "value")) return -1;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    Unit& u = w.get<Unit>(e);
    const Real oldMax = m.stat(sim, e, Stat::MaxHp);
    auto* ss = w.tryGet<ScriptStats>(e);
    if (!ss && clear) { lua_pushboolean(L, 1); return 1; }
    if (!ss) ss = &w.add<ScriptStats>(e);
    auto it = std::find_if(ss->list.begin(), ss->list.end(), [&](const ScriptStats::Entry& x) { return x.stat == uint8_t(st); });
    if (clear) { if (it != ss->list.end()) ss->list.erase(it); }
    else if (it != ss->list.end()) it->base = v;
    else ss->list.push_back({uint8_t(st), v});
    if (ss->list.empty()) w.remove<ScriptStats>(e);
    if (st == Stat::MaxHp && oldMax > Real{} && u.hp > Real{})   // keep the hp fraction
        u.hp = fxMax(fromQ16(1), u.hp * m.stat(sim, e, Stat::MaxHp) / oldMax);
    lua_pushboolean(L, 1);
    return 1;
}
// ---- gameplay data for the built-in systems (ECS-only E4.2: what native hooks used to answer). Each setter puts the
// component on the unit / structure (on the side's seat entity for set_defeat_guard); nil (or false) clears it.
// Only simulation Lua can publish a shape. Native systems use the same ECS component.
int gSetDeformation(lua_State* L,Vm& vm){
    CTX;
    Entity e;
    if(!unitArg(L,vm,1,e))return fail(vm,"set_deformation: expected live unit");
    if(lua_isnil(L,2)){clearObjectDeformation(w,e);return 0;}
    if(!lua_istable(L,2))return fail(vm,"set_deformation: expected table or nil");
    bool enabled=false;
    for(const auto& schema:sim.persistentSchemas())enabled|=schema.id=="game.deformation";
    if(!enabled)return fail(vm,"Enable objectDeformation in rules first");
    const auto& view=R.types[w.get<Unit>(e).type].view;
    const bool sprite=view["sprite"].isObject();
    const auto& base=sprite?view["sprite"]["deformation"]:view["deformation"];
    DeformationShape shape;
    if(auto* current=w.tryGetConst<ObjectDeformation>(e);current&&current->shape)shape=*current->shape;
    else if(base.isObject()){
        try{shape=readDeformation(base,sprite);}
        catch(const std::invalid_argument& ex){return fail(vm,ex.what());}
    }
    auto axis=[&](const char* name,int32_t& axisValue){
        lua_getfield(L,2,name);
        if(!lua_isnil(L,-1)){
            if(!lua_isinteger(L,-1)||lua_tointeger(L,-1)<2||lua_tointeger(L,-1)>48)return false;
            axisValue=int32_t(lua_tointeger(L,-1));
        }
        lua_pop(L,1);return true;
    };
    if(!axis("columns",shape.columns)||!axis("rows",shape.rows))
        return fail(vm,"set_deformation: expected grid integers 2..48");
    lua_getfield(L,2,"byHealth");
    if(!lua_isnil(L,-1)){
        if(!lua_isboolean(L,-1))return fail(vm,"set_deformation: expected boolean byHealth");
        shape.byHealth=lua_toboolean(L,-1);
    }
    lua_pop(L,1);
    lua_getfield(L,2,"points");
    if(!lua_isnil(L,-1)){
        if(!lua_istable(L,-1))return fail(vm,"set_deformation: expected points array");
        shape.points.clear();
        const auto count=lua_rawlen(L,-1);
        for(size_t i=0;i<count;++i){
            lua_rawgeti(L,-1,lua_Integer(i+1));
            if(!lua_istable(L,-1))return fail(vm,"set_deformation: expected point table");
            DeformationPoint p;
            if(sprite)p.x=Real::fromRatio(1,2);
            auto field=[&](const char* key,Real& value){
                lua_getfield(L,-1,key);
                bool ok=lua_isnil(L,-1)||argFx(L,vm,-1,value,key);
                lua_pop(L,1);return ok;
            };
            if(!field("x",p.x)||!field("y",p.y)||!field("z",p.z)||!field("radius",p.radius)||
               !field("dx",p.dx)||!field("dy",p.dy)||!field("dz",p.dz)||!field("strength",p.strength))return -1;
            shape.points.push_back(p);lua_pop(L,1);
        }
    }
    lua_pop(L,1);
    if(!setObjectDeformation(w,e,std::move(shape),sprite))return fail(vm,"set_deformation: invalid control");
    lua_pushboolean(L,1);return 1;
}

// game.set_speed_modifier(h, add, mul): Speed stat after the built-in modifiers, (... + add) * mul
int gSetSpeedModifier(lua_State* L, Vm& vm) {
    CTX;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    if (lua_isnoneornil(L, 2) && lua_isnoneornil(L, 3)) { if (w.has<SpeedModifier>(e)) w.remove<SpeedModifier>(e); lua_pushboolean(L, 1); return 1; }
    SpeedModifier mod;
    if (!lua_isnoneornil(L, 2) && !argFx(L, vm, 2, mod.add, "add")) return -1;
    if (!lua_isnoneornil(L, 3) && !argFx(L, vm, 3, mod.mul, "mul")) return -1;
    if (auto* cur = w.tryGet<SpeedModifier>(e)) *cur = mod; else w.add<SpeedModifier>(e, mod);
    lua_pushboolean(L, 1);
    return 1;
}
// game.set_send_gate(h, refuse_incoming, refuse_outgoing): garrison sends to / from this structure are refused
int gSetSendGate(lua_State* L, Vm& vm) {
    CTX;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    const SendGate gate{uint8_t(lua_toboolean(L, 2) ? 1 : 0), uint8_t(lua_toboolean(L, 3) ? 1 : 0)};
    if (!gate.refuseIncoming && !gate.refuseOutgoing) { if (w.has<SendGate>(e)) w.remove<SendGate>(e); }
    else if (auto* cur = w.tryGet<SendGate>(e)) *cur = gate; else w.add<SendGate>(e, gate);
    lua_pushboolean(L, 1);
    return 1;
}
// game.set_damage_taken(h, mul): damage this unit takes is multiplied (0: not hit at all)
int gSetDamageTaken(lua_State* L, Vm& vm) {
    CTX;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    if (lua_isnoneornil(L, 2)) { if (w.has<DamageTaken>(e)) w.remove<DamageTaken>(e); lua_pushboolean(L, 1); return 1; }
    DamageTaken taken;
    if (!argFx(L, vm, 2, taken.mul, "mul")) return -1;
    if (taken.mul < Real{}) return fail(vm, "mul must be >= 0");
    if (auto* cur = w.tryGet<DamageTaken>(e)) *cur = taken; else w.add<DamageTaken>(e, taken);
    lua_pushboolean(L, 1);
    return 1;
}
// game.set_defeat_guard(player, on): match modes and game.defeat keep this side in the match
int gSetDefeatGuard(lua_State* L, Vm& vm) {
    CTX;
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    const auto* roster = w.resourceConst<SideRoster>();
    if (!roster || p == 0 || p >= roster->bySlot.size()) return fail(vm, "set_defeat_guard: no seat " + std::to_string(p));
    const Entity seat = roster->bySlot[p];
    if (lua_toboolean(L, 2)) { if (!w.has<DefeatGuard>(seat)) w.add<DefeatGuard>(seat); }
    else if (w.has<DefeatGuard>(seat)) w.remove<DefeatGuard>(seat);
    lua_pushboolean(L, 1);
    return 1;
}
// game.set_garrison_growth(h, rate, cap): growth factor of this garrison (replaces 1 owned / 0 neutral) and, when cap
// is given, its maximum; nil rate clears
int gSetGarrisonGrowth(lua_State* L, Vm& vm) {
    CTX;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    if (lua_isnoneornil(L, 2)) { if (w.has<GarrisonGrowthMod>(e)) w.remove<GarrisonGrowthMod>(e); lua_pushboolean(L, 1); return 1; }
    GarrisonGrowthMod mod;
    if (!argFx(L, vm, 2, mod.rate, "rate")) return -1;
    if (mod.rate < Real{}) return fail(vm, "rate must be >= 0");
    if (!lua_isnoneornil(L, 3)) {
        if (!lua_isinteger(L, 3) || lua_tointeger(L, 3) < 0) return fail(vm, "cap must be an integer >= 0");
        mod.cap = int32_t(std::min<lua_Integer>(lua_tointeger(L, 3), INT32_MAX));
    }
    if (auto* cur = w.tryGet<GarrisonGrowthMod>(e)) *cur = mod; else w.add<GarrisonGrowthMod>(e, mod);
    lua_pushboolean(L, 1);
    return 1;
}
// game.set_upgrade_modifier(h, {cost =, time =, type =, refuse =}): this structure's upgrade orders; nil clears
int gSetUpgradeModifier(lua_State* L, Vm& vm) {
    CTX;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    if (lua_isnoneornil(L, 2)) { if (w.has<UpgradeModifier>(e)) w.remove<UpgradeModifier>(e); lua_pushboolean(L, 1); return 1; }
    if (!lua_istable(L, 2)) return fail(vm, "set_upgrade_modifier: second argument is a table or nil");
    UpgradeModifier mod;
    lua_getfield(L, 2, "cost");
    if (!lua_isnil(L, -1) && !argFx(L, vm, lua_gettop(L), mod.cost, "cost")) return -1;
    lua_pop(L, 1);
    lua_getfield(L, 2, "time");
    if (!lua_isnil(L, -1) && !argFx(L, vm, lua_gettop(L), mod.time, "time")) return -1;
    lua_pop(L, 1);
    if (mod.cost < Real{} || mod.time < Real{}) return fail(vm, "cost and time must be >= 0");
    lua_getfield(L, 2, "type");
    if (!lua_isnil(L, -1)) {
        const int t = typeArg(L, vm, lua_gettop(L));
        if (t < 0) return -1;
        mod.replaceType = t;
    }
    lua_pop(L, 1);
    lua_getfield(L, 2, "refuse");
    mod.refuse = lua_toboolean(L, -1) ? 1 : 0;
    lua_pop(L, 1);
    if (auto* cur = w.tryGet<UpgradeModifier>(e)) *cur = mod; else w.add<UpgradeModifier>(e, mod);
    lua_pushboolean(L, 1);
    return 1;
}
// game.transform(h, type): changes the unit's type in place (same handle, data, orders; hp keeps its
// fraction); units stay units and structures stay structures
int gTransform(lua_State* L, Vm& vm) {
    CTX;
    int t = typeArg(L, vm, 2); if (t < 0) return -1;
    Entity e;
    if (!unitArg(L, vm, 1, e)) { lua_pushboolean(L, 0); return 1; }
    if (R.types[size_t(t)].structure != R.types[w.get<Unit>(e).type].structure) return fail(vm, "transform: a unit can't become a structure (or back)");
    m.transformUnit(sim, e, uint16_t(t));   // GameplayActions.cpp
    lua_pushboolean(L, 1);
    return 1;
}

// ---------------------------------------------------------------- script commands (G1)
// game.commands(): the rules "commands" definitions {id, label, icon, hotkey, tip, cooldown, cost, args}
int gCommands(lua_State* L, Vm& vm) {
    const auto& cs = scriptCommands(vm.sim->world());
    const Rules& R = *gameRules(vm.sim->world());
    lua_createtable(L, int(cs.size()), 0);
    static const char* const kinds[] = {"int", "enum", "bool", "point", "unit", "entity"};
    for (size_t i = 0; i < cs.size(); ++i) {
        const ScriptCommandDef& d = cs[i];
        lua_createtable(L, 0, 8);
        setS(L, "id", d.id); setS(L, "label", d.label); setS(L, "icon", d.icon); setS(L, "hotkey", d.hotkey); setS(L, "tip", d.tip);
        setF(L, "cooldown", d.cooldown);
        lua_newtable(L);
        for (auto& [r, a] : d.cost) setF(L, R.resources[r].id.c_str(), a);
        lua_setfield(L, -2, "cost");
        lua_createtable(L, int(d.args.size()), 0);
        for (size_t k = 0; k < d.args.size(); ++k) {
            const ScriptArgDef& a = d.args[k];
            lua_createtable(L, 0, 4);
            setS(L, "name", a.name); setS(L, "type", kinds[a.kind]);
            if (a.kind == ScriptArgDef::Int) { setI(L, "min", a.min); setI(L, "max", a.max); setI(L, "default", a.def); }
            if (a.kind == ScriptArgDef::Enum) {
                lua_createtable(L, int(a.values.size()), 0);
                for (size_t v = 0; v < a.values.size(); ++v) { lua_pushstring(L, a.values[v].c_str()); lua_rawseti(L, -2, lua_Integer(v + 1)); }
                lua_setfield(L, -2, "values");
            }
            lua_rawseti(L, -2, lua_Integer(k + 1));
        }
        lua_setfield(L, -2, "args");
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    return 1;
}
// game.command_cooldown(p, id): seconds (fx) until the player can use the command again
int gCommandCooldown(lua_State* L, Vm& vm) {
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    std::string id;
    if (!nameArg(L, vm, 2, id, "command")) return -1;
    const World& w = vm.sim->world();
    const int k = scriptCommandIndex(scriptCommands(w), id);
    if (k < 0) return fail(vm, "unknown command '" + id + "'");
    pushFx(L, scriptCommandCooldown(w, vm.sim->tick(), vm.sim->tickRate(), p, k));
    return 1;
}

int gAddScore(lua_State* L, Vm& vm) {
    CTX;
    uint8_t p; if (!playerArg(L, vm, 1, p)) return -1;
    Real a; if (!argFx(L, vm, 2, a, "amount")) return -1;
    GameState& gs = m.state(sim);
    uint8_t t = m.teamOf(sim, p);
    if (t < gs.score.size()) gs.score[t] += a;
    return 0;
}
int gClearData(lua_State* L, Vm& vm) {
    Entity e;
    if (unitArg(L, vm, 1, e)) vm.sim->world().remove<ScriptData>(e);
    return 0;
}
int gEnableTrigger(lua_State* L, Vm& vm) {
    CTX;
    std::string id;
    if (!nameArg(L, vm, 1, id, "trigger")) return -1;
    int k = m.triggers().findTrigger(id);
    if (k < 0) return fail(vm, "unknown trigger '" + id + "'");
    auto& handlers = triggerState(sim.world()).handlers;
    if (size_t(k) < handlers.size()) handlers.dataAt(size_t(k)).enabled = lua_toboolean(L, 2);
    return 0;
}

// game.traffic_light(x, z [, "x"|"z"]): the signal of the junction at / next to the point for traffic along that axis
// (default: the road the point is on), "green" | "yellow" | "red", or nil (no signalised junction there)
int gTrafficLight(lua_State* L, Vm& vm) {
    Simulation& sim = *vm.sim;
    Real x, z;
    if (!argFx(L, vm, 1, x, "x") || !argFx(L, vm, 2, z, "z")) return -1;
    const TrafficData* t = trafficData(sim.world());
    const int j = t && trafficActive(*t) ? trafficJunctionAt(*t, x, z) : -1;
    if (j < 0 || !t->net.junctions[size_t(j)].signal) { lua_pushnil(L); return 1; }
    lib::mechanics::TrafficAxis axis = lib::mechanics::TrafficAxis::X;
    if (lua_isstring(L, 3)) axis = std::string(lua_tostring(L, 3)) == "z" ? lib::mechanics::TrafficAxis::Z : lib::mechanics::TrafficAxis::X;
    else {
        const auto& net = t->net;
        const int cx = int(x.floorInt()), cz = int(z.floorInt());
        if (cx >= 0 && cz >= 0 && cx < net.w && cz < net.h)
            if (const int pi = net.pieceAt[size_t(cz * net.w + cx)]; pi >= 0) axis = net.pieces[size_t(pi)].axis;
    }
    static const char* names[3] = {"green", "yellow", "red"};
    lua_pushstring(L, names[int(trafficLight(sim, j, axis))]);
    return 1;
}

// game.traffic_report(kind, x, z [, offender]): something happened ("injured" | "crime" | "fire" | "wreck"); the
// city services answer it. Returns the incident id or nil (ignored: no witness for a crime, traffic off)
int gTrafficReport(lua_State* L, Vm& vm) {
    CTX;
    std::string kind;
    Real x, z;
    if (!nameArg(L, vm, 1, kind, "kind") || !argFx(L, vm, 2, x, "x") || !argFx(L, vm, 3, z, "z")) return -1;
    static const char* names[kIncidentKinds] = {"injured", "crime", "fire", "wreck"};
    int k = -1;
    for (int i = 0; i < kIncidentKinds; ++i) if (kind == names[i]) k = i;
    if (k < 0) return fail(vm, "traffic_report: injured, crime, fire or wreck");
    Entity who = kNullEntity;
    if (!lua_isnoneornil(L, 4)) unitArg(L, vm, 4, who);
    const TrafficData* t = trafficData(sim.world());
    Entity subject = kNullEntity;
    if (t && trafficActive(*t) && k == kIncidentFire && t->rules.incidents.fire != UINT16_MAX) subject = m.spawn(sim, t->rules.incidents.fire, 0, Vec3{x, Real{}, z});
    const uint32_t id = t && trafficActive(*t) ? trafficReport(sim, uint8_t(k), Vec2{x, z}, subject, who) : 0;
    if (id) lua_pushinteger(L, lua_Integer(id)); else lua_pushnil(L);
    return 1;
}
// game.traffic_incidents(): {{id, kind, x, z, state = "open"|"coming"|"working"}, ...} (HUD, minimap, missions)
int gTrafficIncidents(lua_State* L, Vm& vm) {
    Simulation& sim = *vm.sim;
    lua_newtable(L);
    const TrafficData* t = trafficData(sim.world());
    auto* st = t && trafficActive(*t) ? sim.world().resourceConst<TrafficStore>() : nullptr;
    if (!st) return 1;
    static const char* names[kIncidentKinds] = {"injured", "crime", "fire", "wreck"};
    static const char* states[3] = {"open", "coming", "working"};
    int n = 0;
    for (auto& i : st->incidents) {
        lua_createtable(L, 0, 5);
        lua_pushinteger(L, lua_Integer(i.id)); lua_setfield(L, -2, "id");
        lua_pushstring(L, names[i.kind]); lua_setfield(L, -2, "kind");
        pushFx(L, i.pos.x); lua_setfield(L, -2, "x");
        pushFx(L, i.pos.y); lua_setfield(L, -2, "z");
        lua_pushstring(L, states[std::min<int>(i.state, 2)]); lua_setfield(L, -2, "state");
        if (i.kind == kIncidentInjured) { lua_pushboolean(L, i.fatal); lua_setfield(L, -2, "fatal"); }
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}
// game.traffic_clock() -> hour of the game day as fx (0..24), or nil without a population
int gTrafficClock(lua_State* L, Vm& vm) {
    Simulation& sim = *vm.sim;
    const TrafficData* t = trafficData(sim.world());
    if (!t || !trafficActive(*t) || t->rules.population.count <= 0) { lua_pushnil(L); return 1; }
    pushFx(L, Real::fromRatio(trafficMinuteOfDay(sim), 60));
    return 1;
}
// game.traffic_gang() -> {state = "unseen"|"drive"|"out"|"rob"|"back"|"flee", x, z (the place they rob), car = handle,
//  size, loot} of the gang that is out now, or nil; second value: {robberies, caught, loot} so far
int gTrafficGang(lua_State* L, Vm& vm) {
    Simulation& sim = *vm.sim;
    const TrafficData* t = trafficData(sim.world());
    auto* st = t && trafficActive(*t) ? sim.world().resourceConst<TrafficStore>() : nullptr;
    if (!st) { lua_pushnil(L); return 1; }
    const TrafficGang& g = st->gang;
    if (g.state == kGangNone || g.target < 0) lua_pushnil(L);
    else {
        static const char* states[] = {"none", "unseen", "drive", "out", "rob", "back", "flee"};
        lua_createtable(L, 0, 6);
        lua_pushstring(L, states[std::min<int>(g.state, 6)]); lua_setfield(L, -2, "state");
        pushFx(L, t->places[size_t(g.target)].pos.x); lua_setfield(L, -2, "x");
        pushFx(L, t->places[size_t(g.target)].pos.y); lua_setfield(L, -2, "z");
        if (g.car.valid() && sim.world().alive(g.car)) { pushEntity(L, g.car); lua_setfield(L, -2, "car"); }
        lua_pushinteger(L, lua_Integer(g.members.size())); lua_setfield(L, -2, "size");
        lua_pushinteger(L, g.loot); lua_setfield(L, -2, "loot");
    }
    lua_createtable(L, 0, 3);
    lua_pushinteger(L, st->gangRobberies); lua_setfield(L, -2, "robberies");
    lua_pushinteger(L, st->gangCaught); lua_setfield(L, -2, "caught");
    lua_pushinteger(L, lua_Integer(st->gangLoot)); lua_setfield(L, -2, "loot");
    return 2;
}
// game.traffic_citizen(h) -> {id-less record of the citizen behind a person on the street or the car he drives} or nil:
// {state = "to_work"|"to_home"|..., commute = "walk"|"car"|"bus", leg = "walk"|"to_stop"|"at_stop"|"drive" (on his way),
//  home = {x, z}, work = {x, z, kind, open}, shift = {from, to} (hours)}
int gTrafficCitizen(lua_State* L, Vm& vm) {
    Simulation& sim = *vm.sim;
    Entity e;
    const TrafficData* t = trafficData(sim.world());
    const TrafficCitizen* c = t && trafficActive(*t) && unitArg(L, vm, 1, e) ? trafficCitizenOf(sim, e) : nullptr;
    if (!c) { lua_pushnil(L); return 1; }
    static const char* states[] = {"home", "to_work", "work", "to_home", "hospital", "dead", "gang", "jail"};
    lua_createtable(L, 0, 4);
    lua_pushstring(L, states[std::min<int>(c->state, 7)]); lua_setfield(L, -2, "state");
    static const char* commutes[] = {"walk", "car", "bus"};
    static const char* legs[] = {"walk", "to_stop", "at_stop", "ride", "drive"};
    lua_pushstring(L, commutes[std::min<int>(c->commute, 2)]); lua_setfield(L, -2, "commute");
    if (c->line >= 0 && (c->state == kCitizenToWork || c->state == kCitizenToHome)) { lua_pushstring(L, trafficLineId(*t, c->line).c_str()); lua_setfield(L, -2, "line"); }
    if (c->state == kCitizenToWork || c->state == kCitizenToHome) { lua_pushstring(L, legs[std::min<int>(c->leg, 4)]); lua_setfield(L, -2, "leg"); }
    auto place = [&](int i, const char* key) {
        if (i < 0) return;
        const auto& p = t->places[size_t(i)];
        lua_createtable(L, 0, 4);
        pushFx(L, p.pos.x); lua_setfield(L, -2, "x");
        pushFx(L, p.pos.y); lua_setfield(L, -2, "z");
        lua_pushstring(L, t->rules.population.kinds[p.kind].id.c_str()); lua_setfield(L, -2, "kind");
        lua_pushboolean(L, trafficPresent(sim, i) > 0); lua_setfield(L, -2, "open");
        lua_setfield(L, -2, key);
    };
    place(c->home, "home");
    place(c->work, "work");
    place(c->school, "school");   // where his child goes
    if (c->via) { lua_pushboolean(L, 1); lua_setfield(L, -2, "via_school"); }
    if (c->work >= 0) {
        const auto& sh = t->rules.population.kinds[t->places[size_t(c->work)].kind].shifts[c->shift];
        lua_createtable(L, 0, 2);
        pushFx(L, Real::fromRatio(sh.first, 60)); lua_setfield(L, -2, "from");
        pushFx(L, Real::fromRatio(sh.second, 60)); lua_setfield(L, -2, "to");
        lua_setfield(L, -2, "shift");
    }
    return 1;
}
// game.traffic_kind(h): "car" | "bus" | "emergency" for a vehicle the traffic drives, else nil
int gTrafficKind(lua_State* L, Vm& vm) {
    Simulation& sim = *vm.sim;
    Entity e;
    const TrafficData* t = trafficData(sim.world());
    const int k = t && trafficActive(*t) && unitArg(L, vm, 1, e) ? trafficKindOf(sim, e) : -1;
    static const char* names[3] = {"car", "bus", "emergency"};
    if (k < 0 || k > 2) lua_pushnil(L); else lua_pushstring(L, names[k]);
    return 1;
}

} // namespace

const char* commandName(uint16_t type) {
    for (auto& [n, v] : kCommands) if (v == type) return n;
    return type == kCmdScript ? "script" : "other";
}

void openGameApi(Vm& vm) {
    lua_State* L = vm.L;
    static const luaL_Reg queries[] = {
        {"api_version", bindQ<gApiVersion>},
        {"seed", bindQ<gSeed>}, {"tick", bindQ<gTick>}, {"time", bindQ<gTime>}, {"tick_rate", bindQ<gTickRate>}, {"players", bindQ<gPlayers>},
        {"player", bindQ<gPlayer>}, {"player_alive", bindQ<gAlivePlayer>}, {"team", bindQ<gTeam>}, {"hostile", bindQ<gHostile>},
        {"resource", bindQ<gResource>}, {"resources", bindQ<gResources>}, {"units", bindQ<gUnits>}, {"count", bindQ<gCount>},
        {"nearest", bindQ<gNearest>}, {"unit", bindQ<gUnit>}, {"alive", bindQ<gAlive>}, {"owner", bindQ<gOwner>},
        {"type_of", bindQ<gTypeOf>}, {"pos", bindQ<gPos>}, {"hp", bindQ<gHp>}, {"stat", bindQ<gStat>},
        {"has_status", bindQ<gHasStatus>}, {"type_info", bindQ<gTypeInfo>}, {"types", bindQ<gTypes>}, {"map_size", bindQ<gMapSize>},
        {"passable", bindQ<gPassable>}, {"level", bindQ<gLevel>}, {"height", bindQ<gHeight>}, {"area", bindQ<gArea>},
        {"var", bindQ<gVar>}, {"log", bindQ<gLog>}, {"data", bindQ<gData>}, {"has_data", bindQ<gHasData>},
        {"orders", bindQ<gOrders>}, {"current_order", bindQ<gCurrentOrder>}, {"target", bindQ<gTarget>}, {"idle", bindQ<gIdle>},
        {"facing", bindQ<gFacing>}, {"velocity", bindQ<gVelocity>}, {"path", bindQ<gPath>}, {"energy", bindQ<gEnergy>},
        {"modes", bindQ<gModes>}, {"player_abilities", bindQ<gPlayerAbilities>},
        {"commands", bindQ<gCommands>}, {"command_cooldown", bindQ<gCommandCooldown>}, {"traffic_light", bindQ<gTrafficLight>}, {"traffic_kind", bindQ<gTrafficKind>}, {"traffic_incidents", bindQ<gTrafficIncidents>}, {"traffic_gang", bindQ<gTrafficGang>}, {"traffic_clock", bindQ<gTrafficClock>}, {"traffic_citizen", bindQ<gTrafficCitizen>}, {nullptr, nullptr}};
    static const luaL_Reg actions[] = {
        {"give", bind<gGive>}, {"take", bind<gTake>}, {"spawn", bind<gSpawn>}, {"kill", bind<gKill>}, {"damage", bind<gDamage>},
        {"attack_event", bind<gAttackEvent>},
        {"heal", bind<gHeal>}, {"set_owner", bind<gSetOwner>}, {"add_status", bind<gAddStatus>}, {"buff", bind<gBuff>},
        {"command", bind<gCommand>}, {"order", bind<gOrder>}, {"cast", bind<gCast>}, {"player_ability", bind<gPlayerAbility>},
        {"set_var", bind<gSetVar>}, {"add_var", bind<gAddVar>}, {"message", bind<gMessage>}, {"victory", bind<gVictory>},
        {"draw", bind<gDraw>}, {"defeat", bind<gDefeat>}, {"research", bind<gResearch>}, {"enable_type", bind<gEnableType>},
        {"add_score", bind<gAddScore>}, {"enable_trigger", bind<gEnableTrigger>}, {"clear_data", bind<gClearData>},
        {"set_pos", bind<gSetPos>}, {"teleport", bind<gSetPos>}, {"set_facing", bind<gSetFacing>}, {"impulse", bind<gImpulse>},
        {"knockback", bind<gKnockback>}, {"set_hp", bind<gSetHp>}, {"set_energy", bind<gSetEnergy>}, {"set_garrison", bind<gSetGarrison>}, {"set_ability_cooldown", bind<gSetAbilityCooldown>},
        {"set_stat_base", bind<gSetStatBase>}, {"transform", bind<gTransform>}, {"traffic_report", bind<gTrafficReport>},
        {"set_deformation", bind<gSetDeformation>}, {"set_speed_modifier", bind<gSetSpeedModifier>}, {"set_send_gate", bind<gSetSendGate>},
        {"set_damage_taken", bind<gSetDamageTaken>}, {"set_defeat_guard", bind<gSetDefeatGuard>},
        {"set_garrison_growth", bind<gSetGarrisonGrowth>}, {"set_upgrade_modifier", bind<gSetUpgradeModifier>}, {nullptr, nullptr}};
    luaL_newlib(L, queries);
    if (vm.mode == Mode::Sim) {
        luaL_setfuncs(L, actions, 0);
        lua_getglobal(L, "math");
        lua_getfield(L, -1, "random");
        lua_setfield(L, -3, "random");
        lua_pop(L, 1);
    }
    openTerritoryApi(vm);
    openGridApi(vm);
    openRoutesApi(vm);
    lua_setglobal(L, "game");
    openFieldApi(vm);   // grid fields (GridFieldsApi.cpp)
    openRaidApi(vm);    // extraction raids (RaidApi.cpp)
    openProgressionApi(vm);   // in-match progression (ProgressionApi.cpp)
    openEncounterApi(vm);   // boss encounters (EncountersApi.cpp)
    openCommerceApi(vm);   // premises, businesses, the bank (CommerceApi.cpp)
    openDrivingApi(vm);    // vehicles (DrivingApi.cpp)
    openServicesApi(vm);   // traffic services (ServicesApi.cpp)
    openCareerApi(vm);     // career ladders (CareerApi.cpp)
    openPromptApi(vm);     // script choice menus (Prompts.cpp)
}

} // namespace script

// ================================================================= reference

Json scriptApiReference() {
    auto fn = [](const char* sig, const char* doc) {
        Json j = Json::object();
        j.set("signature", Json::string(sig));
        j.set("doc", Json::string(doc));
        return j;
    };
    Json r = Json::object();
    r.set("apiVersion", Json::string(kApiVersionString));
    r.set("overview", Json::string(
        "Lua 5.4 scripts in the game folder. Simulation scripts (rules/map \"scripts\": [\"scripts/x.lua\"]) run inside the deterministic "
        "tick: numbers are integers or fx (fixed point); float literals, '/' on plain numbers and float math raise errors - use "
        "fx(\"1.5\"), fx(3, 2), fx(a) / b, or // for integer division. Persistent data lives in the global table `state` "
        "(integers, fx, strings, booleans, nested tables with integer/string keys); globals are read-only after loading and "
        "file-level locals must not be changed by handlers. pairs() iterates in sorted key order. Entities are integer handles; "
        "dead handles give nil/false. Errors are logged with file:line and disable that handler. View scripts (\"viewScripts\") "
        "are presentation-only: floats allowed, read-only game queries, view.notice/effect/sound requests."));
    Json ev = Json::array();
    for (const char* e : {"on(\"start\", fn())", "on(\"tick\", fn(tick))", "every(seconds, fn(tick))", "on(\"unit_died\", fn(e)) e: unit, owner, unit_type, x, z, killer, killer_owner",
                          "on(\"spawned\"|\"built\"|\"trained\"|\"upgraded\", fn(e)) e: unit, owner, unit_type (trained: producer)",
                          "on(\"researched\", fn(e)) e: player, tech, producer", "on(\"captured\", fn(e)) e: unit, owner, old_owner, by",
                          "on(\"player_defeated\", fn(e)) e: player, surrendered", "on(\"ability\", fn(e)) e: caster, player, ability, index, target, x, z",
                          "on(\"damage\", fn(e)) e: unit, source, player (source owner), amount (fx)", "on(\"level_up\", fn(e)) e: unit, player, level",
                          "on_area(name, \"enter\"|\"leave\", fn(e)) e: unit, owner, area, x, z (checked every 5 ticks)",
                          "global functions named on_start, on_tick, on_unit_died, ... are registered too",
                          "on(\"<any GameEvent>\", fn(e)): gathered, attack, status_start, impact, ... e: event, player, tick, x, z, unit, other, value (+ unit_type / status / resource / amount / text)",
                          "before_damage(e) -> amount; before_command(player, c) / can_train(player, type, producer) / can_build(player, type, x, z, builder) / can_cast(caster, ability, target, x, z) -> false [, reason] refuses",
                          "game.after(seconds, \"global_fn\", arg): one-shot timer kept in the simulation state"})
        ev.push(Json::string(e));
    r.set("events", ev);
    Json q = Json::array();
    q.push(fn("game.api_version()", "public engine API as a major.minor string, shared with C++ and MCP"));
    q.push(fn("game.seed()", "immutable match seed as signed 64-bit bit pattern; does not advance simulation RNG"));
    q.push(fn("game.tick() / game.time() / game.tick_rate()", "tick number / seconds as fx / ticks per second"));
    q.push(fn("game.players() / game.player(p) / game.player_alive(p) / game.team(p) / game.hostile(a, b)", "player slots 1..254. player(p) = {slot, team, alive, name, controller, faction, supply, supply_cap}. Unknown seat returns nil for player and false for player_alive."));
    q.push(fn("game.resource(p, res) / game.resources(p)", "stock as fx / {res = fx}"));
    q.push(fn("game.units(filter) / game.count(filter) / game.nearest(x, z, filter)", "living units sorted by handle; filter = {owner, type, tag, kind=\"unit\"|\"structure\", area, x, z, radius, has (game.data key), sort=\"id\"|\"dist\", limit}; radius queries use a bucket grid"));
    q.push(fn("game.unit(h)", "{id, type, name, owner, x, y, z, hp, max_hp, energy, structure, under_construction, level, garrison, tags, statuses} or nil"));
    q.push(fn("game.alive(h) / game.owner(h) / game.type_of(h) / game.pos(h) -> x, z / game.hp(h) -> hp, max / game.stat(h, stat) / game.has_status(h, id)", "unit fields (nil for dead handles)"));
    q.push(fn("game.type_info(id) / game.types()", "{id, name, structure, max_hp, speed, armor, cost, tags, upgrades} / all type ids"));
    q.push(fn("game.map_size() -> w, h / game.passable(x, z [, \"ground\"|\"air\"|\"naval\"]) / game.level(x, z) / game.height(x, z) / game.area(name)", "map queries; area = {x, z, w, h}"));
    q.push(fn("game.grid_path(width,height,cells,start,goal[,label])", "pure four-neighbour shortest grid path; zero-based cells, boolean true mask or exact integer labels; returns a one-based path excluding start, or nil; max 262144 cells"));
    q.push(fn("game.grid_sample_segment(width,height,cells,x,z,tx,tz[,label[,margin[,density]]])", "pure fixed-point sampled segment query; same masks as grid_path, cross margin probes, density 1..16, max 65536 samples; excludes start, includes endpoint"));
    q.push(fn("game.traffic_light(x, z [, \"x\"|\"z\"])", "signal of the junction at / next to the point for traffic along that axis (default: the road there): \"green\"|\"yellow\"|\"red\", nil without a signalised junction (rules traffic, docs/traffic.md)"));
    q.push(fn("game.traffic_incidents()", "{{id, kind = \"injured\"|\"crime\"|\"fire\"|\"wreck\", x, z, state = \"open\"|\"coming\"|\"working\"}, ...}: what the city services are dealing with (docs/traffic.md)"));
    q.push(fn("game.traffic_gang()", "the gang that is out robbing now: {state, x, z, car, size, loot} or nil; second value {robberies, caught, loot} so far (rules traffic.gangs)"));
    q.push(fn("game.traffic_citizen(h) / game.traffic_clock()", "the citizen behind a person on the street or the car he drives: {state, commute, leg, home = {x, z, kind}, work = {x, z, kind, open}, shift = {from, to}} or nil / hour of the game day (rules traffic.population, docs/traffic.md)"));
    q.push(fn("game.traffic_kind(h)", "\"car\"|\"bus\"|\"emergency\" for a vehicle the traffic drives (sirens, HUD), nil otherwise"));
    q.push(fn("game.var(name)", "trigger variable (fx)"));
    q.push(fn("game.territory_at(x,z) / game.territory_count(player)", "owner at flat-map ground point (nil outside ground), or owned cell count"));
    q.push(fn("game.frontier(player)", "flat-map land boundary segments sorted by cell/edge: {x,z,nx,nz,owner,cell}; normal points outwards, owner is the neighbour"));
    q.push(fn("game.order_target(unit)", "first move/attack-move order destination x,z, or nil; lets a formation script consume normal player commands"));
    q.push(fn("game.data(h) / game.has_data(h, key)", "the entity's own persistent Lua table (created on first use, saved, hashed, gone with the entity; view: read-only copy) / key test"));
    q.push(fn("game.orders(h) / game.current_order(h)", "order queue / first order: {order, x, z, target, param, state}"));
    q.push(fn("game.target(h) / game.idle(h)", "weapon target, else the order's target / no orders, not moving, not fighting, no production"));
    q.push(fn("game.facing(h) -> dx, dz / game.velocity(h) -> vx, vz / game.path(h) / game.energy(h) -> e, max", "movement state; path = remaining waypoints {{x, z}, ...}"));
    q.push(fn("game.commands() / game.command_cooldown(p, id)", "rules \"commands\" definitions {id, label, icon, hotkey, tip, cooldown, cost, args} / seconds until ready"));
    q.push(fn("game.log(...) / print(...)", "to the script log (editor Console)"));
    r.set("queries", q);
    Json a = Json::array();
    a.push(fn("game.set_deformation(unit, fields | nil)", "Patch ECS deformation points, columns, rows or byHealth. Pass nil to restore the type."));
    a.push(fn("game.attack_event(actor,target)", "emit an attack animation/FX/audio cue only; no damage or orders; false for invalid/dead handles"));
    a.push(fn("game.paint_territory(player,x,z,radius [, connected])", "flat map, radius 0..64: claim ground cell centres in a disk; optional adjacency to pre-brush owned cells; returns changed count, emits normal territory events"));
    a.push(fn("game.set_position(unit,x,z)", "flat-map living mobile unit: place on ground (air units may cross water), preserve visual interpolation, clear orders/movement; false for invalid unit or destination; scripted formations, not pathfinding"));
    a.push(fn("game.give(p, res, amount) / game.take(p, res, amount) -> taken", "resources"));
    a.push(fn("game.spawn(type, owner, x, z) -> handle|nil", "create a unit / structure (owner 0 neutral, 255 hostile creeps)"));
    a.push(fn("game.kill(h [, silent]) / game.damage(h, amount [, source [, damageType]]) / game.heal(h, amount)", "unit changes"));
    a.push(fn("game.set_owner(h, p)", "ownership change (type counts, clears production / orders, fires captured)"));
    a.push(fn("game.set_pos(h, x, z [, exact]) / game.teleport(...)", "move a mobile unit (nearest passable cell unless exact / flying)"));
    a.push(fn("game.set_facing(h, dx, dz) / game.impulse(h, dx, dz) / game.knockback(h, x, z, distance)", "turn / push by a vector / away from a point (terrain stops it)"));
    a.push(fn("game.set_hp(h, hp) / game.set_energy(h, e)", "clamped to [0, max]; hp 0 kills"));
    a.push(fn("game.set_garrison(h, n)", "units inside a garrison structure (>= 0, may exceed its max); false without a garrison"));
    a.push(fn("game.set_ability_cooldown(p, id, seconds)", "restart a player ability's cooldown (0 = ready now); false for an unknown ability"));
    a.push(fn("game.player_abilities(p)", "skill cards: {id, index, owned, automatic, level, charges, cooldown, ready_in (s), usable, cost {res = n}}"));
    a.push(fn("game.modes()", "match modes snapshot or nil: real_time, speed, time_left, sudden_death (0..3), sd_counter, koh[team], points {unit, kind, hold}, levels[resource][slot], outcome[slot]"));
    a.push(fn("game.set_stat_base(h, stat, value | nil)", "per-unit base stat (techs, buffs apply on top); nil restores the type's"));
    a.push(fn("game.transform(h, type)", "change the type in place (same handle and data, hp fraction kept)"));
    a.push(fn("game.add_status(h, status [, seconds [, caster]]) / game.buff(h, stat, add, mul [, seconds])", "statuses (rules \"statuses\") and stat modifiers"));
    a.push(fn("game.order(units, \"move\"|\"attack\"|\"patrol\"|\"stop\"|\"hold\", x, z | target)", "orders (through the normal command path)"));
    a.push(fn("game.command(p, {type, units, x, z, target, param, queue})", "any player command: move attack stop hold patrol gather build train cancel rally smart send research place sell deploy ability reinforce claim auto_build upgrade surrender player_ability dig paint_room pick_up drop slap possess direct build_road connect_road transit stance retreat load unload guard follow formation build_line merge split trade trade_route tribute diplomacy buy_item use_item drop_item pick_item learn bounty rotate lock end_turn topdown topdown_ability topdown_enter topdown_weapon; param may be a type / tech / player ability / stance / formation name; packed params by field: w h extra, end_x end_z, resource sell to amount other ally reward, topdown: angle magnitude aim_angle aim fire"));
    a.push(fn("game.cast(h, ability, target | x, z) / game.player_ability(p, id, x, z [, free])", "abilities"));
    a.push(fn("game.set_var(name, v) / game.add_var(name, v)", "trigger variables (shared with rules triggers)"));
    a.push(fn("game.message(p, text [, x, z, duration, style])", "notice for player p (0 = everyone)"));
    a.push(fn("game.victory(p) / game.defeat(p) / game.draw()", "end conditions"));
    a.push(fn("game.clear_data(h)", "forget the entity's game.data table"));
    a.push(fn("game.research(p, tech) / game.enable_type(p, type, on) / game.add_score(p, amount) / game.enable_trigger(id, on)", "rules state"));
    a.push(fn("game.random(n) / game.random(a, b) / math.random()", "simulation RNG: integers, or fx in [0,1)"));
    r.set("actions", a);
    Json n = Json::array();
    n.push(fn("fx(x) / fx(num, den) / fx(\"1.25\")", "fixed-point number (Q47.16); + - * / // % comparisons and .. with integers and fx"));
    n.push(fn("fx.sqrt fx.abs fx.min fx.max fx.lerp(a, b, t)", "fx math"));
    n.push(fn("fx.floor(v) fx.ceil(v) fx.round(v) fx.int(v) / v:floor() ...", "to integers"));
    n.push(fn("fx.is(v) / math.type(v) == \"fx\" / fx.num(v) (view only)", "type checks / float for presentation"));
    n.push(fn("NOTE", "fx(1) == 1 is false (Lua compares different types as unequal): compare with fx(1) == fx(1), or use < <= >= >"));
    r.set("numbers", n);
    Json d = Json::array();
    d.push(fn("ability effect {\"type\": \"script\", \"fn\": \"name\", ...}", "fn(ctx): ctx = {caster, owner, target, x, z, scale, source_type, targets, args}; runs at the end of the tick"));
    d.push(fn("trigger action {\"type\": \"script\", \"fn\": \"name\", ...}", "fn(ctx): ctx = {player, unit, x, z, tick, trigger, args}"));
    d.push(fn("trigger condition {\"type\": \"script\", \"fn\": \"name\", ...}", "fn(ctx) -> boolean"));
    d.push(fn("rules \"scriptBudget\": 1000000", "instructions per tick for all simulation scripts"));
    d.push(fn("rules \"commands\": {id: {label, icon, hotkey, tip, targets: [type | \"tag:x\" | \"any\"], args: [{name, type: int|enum|bool|point|unit|entity, min, max, default, values, own}], cost: {res: n}, cooldown: s, fn}}",
              "script commands: command card / hotkeys / view.send -> fn(player, id, args) (default on_command); return false refuses (nothing paid); args.units = the accepted selection"));
    d.push(fn("rules \"commandBudget\": 200000", "instructions per player per tick for script command handlers"));
    r.set("data", d);
    Json v = Json::array();
    v.push(fn("view.on(event, fn(e)) / view.on_frame(fn(dt))", "simulation events and local order {kind, player, unit, target, x, y, z, queued} / every frame"));
    v.push(fn("view.notice(text) / view.effect(name, x, z) / view.sound(name, x, z)", "requests to the host (UI notice, particle effect, sound)"));
    v.push(fn("view.player()", "the local player slot"));
    v.push(fn("view.render_texture{width,height}", "view-only persistent mask canvas; stroke/clear/destroy; docs/render-texture.md"));
    v.push(fn("view.paint_layer{bounds,texture?,resolution?,color?,opacity?,border?,source?,owner?}", "terrain mask surface; optional territory source; docs/render-texture.md"));
    v.push(fn("view.send(id, args)", "issue a rules \"commands\" command as the local player (args by name, args.units = selection)"));
    v.push(fn("view.state()", "read-only copy of the simulation scripts' state (this tick)"));
    v.push(fn("ui.set(key, value) / ui.open(name [, params]) / ui.close(name) / ui.on(event, fn(args))",
              "script UI: data model \"script\" of the game's ui/hud/<name>.rml documents; event('name', ...) / send('command', {...}) in documents"));
    r.set("view", v);
    Json fl = Json::array();   // grid fields (GridFieldsApi.cpp, docs/fields.md)
    fl.push(fn("field.ids() / field.info(id)", "grid fields of the game (rules \"fields\", map \"gridFields\"); info = {id, type, w, h, resolution, default, min, max, per_player, layers}"));
    fl.push(fn("field.get(id, x, z [, player]) / field.get_cell(id, cx, cz [, player])", "value at a world position / field cell: integer (\"int\" fields) or fx (\"fixed\"); per-player fields without player: the highest layer"));
    fl.push(fn("field.cell(id, x, z) -> cx, cz / field.center(id, cx, cz) -> x, z", "world <-> field cell (resolution map cells per field cell)"));
    fl.push(fn("field.sum(id, x0, z0, x1, z1 [, player]) / field.max(...) -> v, x, z / field.count(id, x0, z0, x1, z1, above [, player])", "aggregates over a world rectangle"));
    fl.push(fn("field.find(id, {above, below, x, z, radius, limit, player}) / field.find(id, fn(v, x, z), opts)", "cells matching (limit 64 by default, at most 4096; at most 65536 cells examined): {{x, z, v, cx, cz}, ...}"));
    fl.push(fn("field.set(id, x, z, v [, player]) / field.add(...) / field.set_cell / field.add_cell (simulation scripts)", "write one cell (clamped to min..max); per-player fields need the player"));
    fl.push(fn("field.fill_rect(id, x0, z0, x1, z1, v [, \"set\"|\"add\"|\"max\" [, player]]) / field.fill_circle(id, x, z, r, v [, mode [, player]])", "write many cells; returns cells changed"));
    fl.push(fn("on_field_threshold(id, value, fn(e) [, \"rise\"|\"fall\"])", "a cell crosses the value: e = {field, x, z, cx, cz, value, player} (in the scripts phase of the next tick at the latest)"));
    r.set("fields", fl);
    Json rd = Json::array();   // extraction raids (RaidApi.cpp, docs/raid.md)
    rd.push(fn("raid.active() / raid.phase() / raid.time_left()", "rules \"raid\": \"briefing\" | \"running\" | \"over\"; seconds left (fx, nil without a clock)"));
    rd.push(fn("raid.players() / raid.player(slot)", "raid players; {slot, team, status, value, kills, carried, secured, lost, objectives = {id = {done, progress}}}"));
    rd.push(fn("raid.points() / raid.point(id) / raid.can_use(slot, id)", "extraction points {id, phase (locked|sleep|inbound|open|departing), x, z, radius, fill, channel, used, caller}"));
    rd.push(fn("raid.receipt(slot)", "the player's receipt (JSON text; final once the raid is over): id = meta operation id"));
    rd.push(fn("raid.extract(slot [, point]) / raid.fail(slot [, \"dead\"|\"timeout\"|\"abandoned\"]) (simulation scripts)", "resolve a raider now"));
    rd.push(fn("raid.progress(slot, objective [, n]) / raid.complete(slot, objective) / raid.give(slot, item [, n [, secured]]) / raid.spawn_loot(table, x, z [, slot])", "objectives, items, loot tables"));
    rd.push(fn("raid_can_extract(player, point_id)", "global veto hook: return false (+ reason) to refuse an extraction or a call"));
    rd.push(fn("on(\"raid_phase\" | \"raid_point\" | \"raid_channel\" | \"raid_extracted\" | \"raid_loot\" | \"raid_interact\" | \"raid_objective\" | \"raid_player\", fn(e))", "raid events: e = {player, unit, other, value, x, z} (docs/raid.md: value encodings)"));
    r.set("raid", rd);
    Json pg = Json::array();   // in-match progression (ProgressionApi.cpp, docs/progression.md)
    pg.push(fn("progression.active() / progression.players() / progression.player(slot)", "rules \"progression\": {level, xp, xp_to_next, progress (0..1, the xp bar), levels (banked), kills, hero, offer_open, perks = {{id, key, slot, initial}}, recruits = {[slot] = n}}"));
    pg.push(fn("progression.offer(slot)", "the open level-up offer or nil: {revision, level, rerolls, cards = {{kind = \"perk\"|\"recruit\", perk (key), id, slot, unit (type), hook, scope}}}"));
    pg.push(fn("progression.orbs() / progression.points([slot]) / progression.unit(unit) / progression.stat(unit, stat [, base])", "xp orbs {id, x, z, value, owner, ready}; summon circles {id, x, z, radius, state, progress}; {player, slot, bearer}; perk pipeline value (milli)"));
    pg.push(fn("progression.choose(slot, card [, revision]) / reroll(slot) / open(slot) / close(slot) (simulation scripts)", "act on the offer (cards are 1-based); view scripts: view.progression_choose(card) / view.progression_reroll(); commands: game.command(p, {type = \"progression\", op = \"choose\", card = 1, revision = r})"));
    pg.push(fn("progression.grant_xp(slot, xp [, pickup]) / grant_perk(slot, perk [, deck slot]) / clear_perks(slot [, deck slot [, keep_initial]]) / magnet(slot) / spawn_orb(x, z, xp [, owner]) (simulation scripts)", "scripted rewards, magnets, orbs"));
    pg.push(fn("progression_can_offer(player, perk_key | \"recruit:<type>\")", "global veto hook: return false to keep a card out of offers"));
    pg.push(fn("on(\"progression_xp\" | \"progression_level\" | \"progression_offer\" | \"progression_perk\" | \"progression_recruit\" | \"progression_orb\" | \"progression_summon\", fn(e))", "progression events: e = {player, unit, other, value, x, z} (docs/progression.md: value encodings); a perk's \"hook\" global runs as hook({player, unit, x, z, args = {perk, id, slot, level}})"));
    r.set("progression", pg);
    Json en = Json::array();   // boss encounters (EncountersApi.cpp, docs/encounters.md)
    en.push(fn("encounters.active() / encounters.bosses() / encounters.boss(unit)", "rules \"encounters\": living bosses; {phase (0 = first), enraged, engaged, defeated, participant, target}"));
    en.push(fn("encounters.mob(unit) / encounters.telegraphs()", "mob mode (idle|wander|hunt|flee|return); running attacks {attack, caster, x, z, yaw, phase (windup|active|recovery), progress 0..1000}"));
    en.push(fn("encounters.waves_allowed(player)", "schedule gate: false while the player's personal boss is pending / alive (pauseWaves) or during the breather"));
    en.push(fn("encounters.cast(unit, attack, x, z [, target]) (simulation scripts)", "start a telegraphed attack of the unit toward (x, z); false when it cannot"));
    en.push(fn("on(\"boss_engaged\" | \"boss_phase\" | \"boss_enraged\" | \"boss_adds\" | \"boss_defeated\" | \"boss_window\" | \"telegraph_start\" | \"telegraph_strike\" | \"telegraph_end\", fn(e))", "encounter events: e = {player, unit, other, value, x, z} (docs/encounters.md: value encodings); applied statuses: \"status_start\""));
    r.set("encounters", en);
    return r;
}

} // namespace aiverse::game
