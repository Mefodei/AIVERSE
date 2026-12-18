// The simulation script engine: loading, handlers (on / every / on_area / after), per-tick dispatch,
// calls from data (trigger conditions/actions, ability effects) and the persistent `state` table.
#include "engine/game/MapZone.h"
#include "ScriptInternal.h"
#include <algorithm>
#include <iterator>
#include "Internal.h"
#include "StdLua.h"
#include "UserScriptEvidence.h"
#include <stdexcept>
#include "engine/pulse/LuaScopes.h"

namespace aiverse::game {
using namespace script;
using namespace detail;

namespace {
#if defined(AIVERSE_GAME_NO_USER_SCRIPTS)
constexpr bool kUserScriptDispatch = false;
#else
constexpr bool kUserScriptDispatch = true;
#endif
enum Ev : uint8_t {
    EvStart, EvTick, EvUnitDied, EvSpawned, EvBuilt, EvTrained, EvResearched, EvCaptured, EvPlayerDefeated,
    EvAbility, EvDamage, EvLevelUp, EvUpgraded, EvEvery, EvEnterArea, EvLeaveArea, EvFieldThreshold, EvSim, EvCount
};
const char* const kEvNames[EvCount] = {"start", "tick", "unit_died", "spawned", "built", "trained", "researched", "captured",
                                        "player_defeated", "ability", "damage", "level_up", "upgraded", "every", "enter_area", "leave_area", "field_threshold", "event"};
constexpr int kNamedEvents = EvUpgraded + 1;   // events registered with on(name, fn) / global on_<name>

int evFromSim(uint16_t t) {
    switch (t) {
        case kEvDied: return EvUnitDied;
        case kEvSpawned: return EvSpawned;
        case kEvBuildDone: return EvBuilt;
        case kEvTrainDone: return EvTrained;
        case kEvResearched: return EvResearched;
        case kEvCaptured: return EvCaptured;
        case kEvPlayerDefeated: return EvPlayerDefeated;
        case kEvAbility: return EvAbility;
        case kEvHit: return EvDamage;
        case kEvLevelUp: return EvLevelUp;
        case kEvUpgraded: return EvUpgraded;
        default: return -1;
    }
}

struct Handler { Ev ev = EvStart; int ref = LUA_NOREF; uint32_t period = 0; int area = -1; std::string where; uint16_t simType = 0; };
struct PendingEffect { std::string fn; const Json* args = nullptr; EffectCtx ctx; std::vector<Entity> targets; };

void setInt(lua_State* L, const char* k, int64_t v) { lua_pushinteger(L, v); lua_setfield(L, -2, k); }
void setStr(lua_State* L, const char* k, const std::string& v) { lua_pushlstring(L, v.data(), v.size()); lua_setfield(L, -2, k); }
void setFx(lua_State* L, const char* k, Real v) { pushFx(L, v); lua_setfield(L, -2, k); }
void setEnt(lua_State* L, const char* k, Entity e) { if (e.valid()) { pushEntity(L, e); lua_setfield(L, -2, k); } }
} // namespace

struct ScriptEngine::Impl {
    ScriptEngine& self;
    GameCore& m;
    Vm vm;
    std::vector<Handler> handlers;
    uint32_t evMask = 0;
    uint64_t epochCounter = 0, lastEpoch = 0;
    bool stateDirty = false;
    struct DataEntry { uint64_t serial = 0; bool valid = false, dirty = false; };
    std::map<uint64_t, DataEntry> dataCache;   // entity (packed) -> its table in registry "game.data"
    std::vector<uint64_t> dataDirty;           // tables handed out since the last flush
    uint32_t budgetTick = UINT32_MAX;
    std::vector<bool> simWanted = std::vector<bool>(256, false);   // EvSim handlers by GameEvent type
    int hookDepth = 0;                            // before-hooks don't nest (a hook's own damage / casts skip them)
    std::map<uint8_t, int64_t> cmdUsed;          // script command handlers: instructions per player this tick
    int64_t cmdBudget = 200000;                   // rules "commandBudget"
    bool noCmdHandlerLogged = false;
    std::vector<PendingEffect> effects;
    int stdRefs[size_t(StdFn::Count)];
    uint32_t stdPeriod[size_t(StdFn::Count)] = {};   // std.period.<name>: call when tick % period == 0 (0: never)
    bool stdFailed[size_t(StdFn::Count)] = {};

    Impl(ScriptEngine& s, GameCore& mod) : self(s), m(mod) { for (int& r : stdRefs) r = LUA_NOREF; }

    void logLine(bool error, const std::string& text) {
        ScriptLogEntry e{error, vm.sim ? vm.sim->tick() : 0, text};
        if (error) ++self.errors_;
        if (self.log_.size() > 500) self.log_.erase(self.log_.begin());
        self.log_.push_back(e);
        if (self.onLog) self.onLog(e);
    }
    ScriptStore& store(Simulation& sim) { return *sim.world().resource<ScriptStore>(); }

    // ---- persistent state
    void restoreState(const std::string& blob) {
        lua_State* L = vm.L;
        lua_getfield(L, LUA_REGISTRYINDEX, "game.state");       // the table `state` was created with
        lua_pushnil(L);                                        // clear in place: scripts may hold `state` in locals
        while (lua_next(L, -2)) { lua_pop(L, 1); lua_pushvalue(L, -1); lua_pushnil(L); lua_rawset(L, -4); }
        if (blob.empty()) lua_pushnil(L);
        else deserialize(L, blob);
        if (lua_istable(L, -1)) {
            lua_pushnil(L);
            while (lua_next(L, -2)) { lua_pushvalue(L, -2); lua_insert(L, -2); lua_rawset(L, -5); }
        }
        lua_pop(L, 2);
    }
    // Incremental persistence: scripts change `state` and entity data in the VM; flush() writes the changed ones into
    // the world at the end of every tick (system "scripts.flush", ECS-only E4.3) and before the world is observed
    // outside a tick (checksum, rollback snapshot, save). A world that was replaced in between (rollback / load) is
    // detected by the epoch stamp and read back (enter()).
    void flushState(Simulation& sim) {
        if (!stateDirty) return;
        stateDirty = false;
        lua_State* L = vm.L;
        lua_getfield(L, LUA_REGISTRYINDEX, "game.state");
        std::string blob, where;
        serialize(L, -1, blob, where, 0, true);
        lua_pop(L, 1);
        if (!where.empty())
            logLine(true, "state" + (where[0] == '[' ? where : ": " + where) + " can't be kept in state (integers, fx, strings, booleans, "
                          "tables with integer/string keys only): left out of the saved state");
        store(sim).state.swap(blob);
    }
    void dataTable(uint64_t packed) {   // pushes registry "game.data"[packed] (or nil)
        lua_getfield(vm.L, LUA_REGISTRYINDEX, "game.data");
        lua_rawgeti(vm.L, -1, lua_Integer(packed));
        lua_remove(vm.L, -2);
    }
    void dropData(uint64_t packed) {
        lua_getfield(vm.L, LUA_REGISTRYINDEX, "game.data");
        lua_pushnil(vm.L);
        lua_rawseti(vm.L, -2, lua_Integer(packed));
        lua_pop(vm.L, 1);
    }
    void flushData(Simulation& sim) {
        World& w = sim.world();
        for (uint64_t pk : dataDirty) {
            auto it = dataCache.find(pk);
            if (it == dataCache.end()) continue;
            it->second.dirty = false;
            Entity e = Entity::fromPacked(pk);
            auto* sd = w.tryGet<ScriptData>(e);
            if (!sd) continue;
            dataTable(pk);
            std::string blob, where;
            if (lua_istable(vm.L, -1)) serialize(vm.L, -1, blob, where, 0, true);
            lua_pop(vm.L, 1);
            if (!where.empty()) logLine(true, "game.data" + (where[0] == '[' ? where : ": " + where) + " can't be stored (left out)");
            if (blob != sd->blob) {
                sd->blob.swap(blob);
                Hasher h;
                h.bytes(sd->blob.data(), sd->blob.size());
                sd->hash = h.value();
                sd->serial = ++epochCounter;
                it->second.serial = sd->serial;
            }
        }
        dataDirty.clear();
        // Normally all components have a cached table. Avoid a full scan on every observation.
        if (dataCache.size() <= w.count<ScriptData>()) return;
        for (auto it = dataCache.begin(); it != dataCache.end();) {   // entities that died: forget their tables
            if (w.has<ScriptData>(Entity::fromPacked(it->first))) { ++it; continue; }
            dropData(it->first);
            it = dataCache.erase(it);
        }
    }
    void resetFromWorld(Simulation& sim) {
        restoreState(store(sim).state);
        stateDirty = false;
        dataCache.clear();
        dataDirty.clear();
        lua_newtable(vm.L);
        lua_setfield(vm.L, LUA_REGISTRYINDEX, "game.data");
        budgetTick = UINT32_MAX;   // a replayed tick starts with a fresh budget, like the first time
    }
    // Before any script code runs in a tick: world replaced? per-tick budget, epoch stamp.
    void enter(Simulation& sim) {
        vm.sim = &sim; vm.spatialOk = false;
        ScriptStore& st = store(sim);
        // A failed deserialize restores the old stamp, including any pending global writes.
        if (st.serial != lastEpoch) resetFromWorld(sim);
        if (budgetTick != sim.tick()) {
            budgetTick = sim.tick(); vm.used = 0; vm.exceeded = false; cmdUsed.clear();
        }
        // A snapshot can split two callbacks in the same tick. The second callback
        // must not share the snapshot's stamp, even though its budget is shared.
        if (!stateDirty) st.serial = lastEpoch = ++epochCounter;
        stateDirty = true;
    }
    // game.data(h): the entity's table, created on first use; marked for the next flush
    bool pushData(Simulation& sim, Entity e) {
        World& w = sim.world();
        auto* sd = w.tryGet<ScriptData>(e);
        const bool created = !sd;
        if (!sd) sd = &w.add<ScriptData>(e);
        const uint64_t pk = e.packed();
        DataEntry& c = dataCache[pk];
        if (created) c.valid = false;   // a cleared / new component: never reuse an old table
        if (!c.valid || c.serial != sd->serial) {
            if (sd->blob.empty()) lua_newtable(vm.L);
            else { deserialize(vm.L, sd->blob); if (!lua_istable(vm.L, -1)) { lua_pop(vm.L, 1); lua_newtable(vm.L); } }
            lua_getfield(vm.L, LUA_REGISTRYINDEX, "game.data");
            lua_pushvalue(vm.L, -2);
            lua_rawseti(vm.L, -2, lua_Integer(pk));
            lua_pop(vm.L, 1);
            c.valid = true;
            c.serial = sd->serial;
        } else dataTable(pk);
        if (!c.dirty) { c.dirty = true; dataDirty.push_back(pk); }
        return true;
    }
    // Only uncommitted edits need the Lua table. Clean reads use the native ECS query.
    bool dataHas(Simulation& sim, Entity e, const char* key) {
        const World& world = sim.world();
        auto it = dataCache.find(e.packed());
        if (it == dataCache.end() || !it->second.dirty) return hasScriptDataKey(world, e, key);
        const auto* sd = world.tryGetConst<ScriptData>(e);
        if (!sd) return false;
        if (it->second.valid && it->second.serial == sd->serial) {
            lua_State* L = vm.L;
            const int top = lua_gettop(L);
            dataTable(e.packed());
            bool has = false;
            if (lua_istable(L, -1)) { lua_pushstring(L, key); has = lua_rawget(L, -2) != LUA_TNIL; }
            lua_settop(L, top);
            return has;
        }
        return blobHasKey(sd->blob, key);
    }

    // ---- calls
    bool callHandler(Simulation& sim, size_t hi, int nargs) {
        // stack: args; function is pushed under them
        if (vm.exceeded) { lua_pop(vm.L, nargs); return false; }   // budget spent this tick: skip, don't blame
        lua_rawgeti(vm.L, LUA_REGISTRYINDEX, handlers[hi].ref);
        lua_insert(vm.L, -nargs - 1);
        std::string err;
        if (protectedCall(vm, nargs, 0, &err)) return true;
        store(sim).disabled[hi] = 1;
        logLine(true, err + " [" + kEvNames[handlers[hi].ev] + " handler " + handlers[hi].where + " disabled]");
        return false;
    }
    bool fnDisabled(Simulation& sim, const std::string& fn) {
        auto& d = store(sim).disabledFns;
        return std::binary_search(d.begin(), d.end(), fn);
    }
    // Calls global function `fn` with the table on top of the stack; leaves `nres` results on success.
    bool callGlobal(Simulation& sim, const std::string& fn, int nres) {
        lua_State* L = vm.L;
        if (fnDisabled(sim, fn) || vm.exceeded) { lua_pop(L, 1); return false; }
        lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
        lua_pushlstring(L, fn.data(), fn.size());
        lua_rawget(L, -2);                                // no strict-globals metamethod
        lua_remove(L, -2);
        if (!lua_isfunction(L, -1)) {
            lua_pop(L, 2);
            auto& d = store(sim).disabledFns;
            d.insert(std::upper_bound(d.begin(), d.end(), fn), fn);
            logLine(true, "script function '" + fn + "' is not defined");
            return false;
        }
        lua_insert(L, -2);
        std::string err;
        if (protectedCall(vm, 1, nres, &err)) return true;
        auto& d = store(sim).disabledFns;
        d.insert(std::upper_bound(d.begin(), d.end(), fn), fn);
        logLine(true, err + " [function " + fn + " disabled]");
        return false;
    }

    void pushEvent(Simulation& sim, const SimEvent& ev, int kind) {
        lua_State* L = vm.L;
        const Rules& r = m.rules();
        lua_createtable(L, 0, 8);
        setStr(L, "event", kEvNames[kind]);
        setInt(L, "player", ev.player);
        setInt(L, "tick", sim.tick());
        setFx(L, "x", ev.pos.x);
        setFx(L, "z", ev.pos.z);
        auto typeName = [&](int64_t t) { return t >= 0 && size_t(t) < r.types.size() ? r.types[size_t(t)].id : std::string(); };
        switch (kind) {
        case EvUnitDied: case EvSpawned: case EvBuilt: case EvTrained: case EvUpgraded:
            setEnt(L, "unit", ev.a); setInt(L, "owner", ev.player); setStr(L, "unit_type", typeName(ev.value));
            if (kind == EvTrained) setEnt(L, "producer", ev.b);
            if (kind == EvUnitDied && ev.b.valid()) {   // the last damage source (it may be dead too)
                setEnt(L, "killer", ev.b);
                if (sim.world().alive(ev.b) && sim.world().has<Owner>(ev.b)) setInt(L, "killer_owner", sim.world().get<Owner>(ev.b).player);
            }
            break;
        case EvResearched:
            setEnt(L, "producer", ev.a);
            if (ev.value >= 0 && size_t(ev.value) < r.techs.size()) setStr(L, "tech", r.techs[size_t(ev.value)].id);
            break;
        case EvCaptured: setEnt(L, "unit", ev.a); setEnt(L, "by", ev.b); setInt(L, "owner", ev.player); setInt(L, "old_owner", ev.value); break;
        case EvPlayerDefeated: lua_pushboolean(L, ev.value == kDefeatSurrendered); lua_setfield(L, -2, "surrendered"); break;
        case EvAbility:
            setEnt(L, "caster", ev.a); setEnt(L, "target", ev.b); setInt(L, "index", ev.value);
            if (sim.world().alive(ev.a) && sim.world().has<Unit>(ev.a)) setStr(L, "ability", m.abilityFor(sim, ev.a, int(ev.value)).id);
            break;
        case EvDamage: setEnt(L, "unit", ev.a); setEnt(L, "source", ev.b); setFx(L, "amount", fromQ16(ev.value));
            lua_pushboolean(L, (ev.flags & kHitCritical) != 0); lua_setfield(L, -2, "critical"); break;
        case EvLevelUp: setEnt(L, "unit", ev.a); setInt(L, "level", ev.value); break;
        default: break;
        }
    }

    // Any GameEvent: {event, player, tick, x, z, unit (a), other (b), value} + unit_type / status / ability names
    void pushSimEvent(Simulation& sim, const SimEvent& ev) {
        lua_State* L = vm.L;
        const Rules& r = m.rules();
        lua_createtable(L, 0, 10);
        const char* n = simEventName(ev.type);
        setStr(L, "event", n ? n : "event");
        setInt(L, "player", ev.player);
        setInt(L, "tick", sim.tick());
        setFx(L, "x", ev.pos.x);
        setFx(L, "z", ev.pos.z);
        setEnt(L, "unit", ev.a);
        setEnt(L, "other", ev.b);
        setInt(L, "value", ev.value);
        switch (ev.type) {
        case kEvSpawned: case kEvDied: case kEvTrainStarted: case kEvTrainDone: case kEvBuildPlaced: case kEvBuildDone:
        case kEvUpgraded: case kEvReadyToPlace: case kEvInfected:
            if (ev.value >= 0 && size_t(ev.value) < r.types.size()) setStr(L, "unit_type", r.types[size_t(ev.value)].id);
            break;
        case kEvStatusStart: case kEvStatusEnd:
            if (ev.value >= 0 && size_t(ev.value) < r.statuses.size()) setStr(L, "status", r.statuses[size_t(ev.value)].id);
            break;
        case kEvGathered: case kEvDelivered: case kEvProduced:
            if (ev.value >= 0 && size_t(ev.value) < r.resources.size()) setStr(L, "resource", r.resources[size_t(ev.value)].id);
            break;
        case kEvHit: setFx(L, "amount", fromQ16(ev.value));
            lua_pushboolean(L, (ev.flags & kHitCritical) != 0); lua_setfield(L, -2, "critical"); break;
        case kEvBounty: setFx(L, "amount", fromQ16(ev.value));
            if (ev.resource < r.resources.size()) setStr(L, "resource", r.resources[ev.resource].id);
            if (ev.subjectType < r.types.size()) setStr(L, "unit_type", r.types[ev.subjectType].id);
            if (ev.subjectOwner <= UINT8_MAX) setInt(L, "victim_owner", ev.subjectOwner);
            break;
        case kEvPlayerLeft: setStr(L, "controller", controllerName(SeatController(ev.value))); break;
        case kEvChat:
            if (ev.message) setStr(L, "text", ev.message->text);
            break;
        case kEvMessage: {
            auto& msgs = triggerState(sim.world()).messages;
            if (ev.value >= 0 && size_t(ev.value) < msgs.size()) setStr(L, "text", msgs[size_t(ev.value)]);
            break;
        }
        default: break;
        }
    }

    // ---- before-hooks (G12): global functions found at load; budgeted like other handlers, no nesting
    bool hookCall(Simulation& sim, const char* fn, int nargs, int nres) {   // args on the stack; leaves nres results on success
        enter(sim);
        ++hookDepth;
        lua_rawgeti(vm.L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
        lua_getfield(vm.L, -1, fn);
        lua_remove(vm.L, -2);
        lua_insert(vm.L, -nargs - 1);
        const std::string name = fn;
        bool ok = !fnDisabled(sim, name) && !vm.exceeded && lua_isfunction(vm.L, -nargs - 1);
        if (!ok) lua_pop(vm.L, nargs + 1);
        else {
            std::string err;
            ok = protectedCall(vm, nargs, nres, &err);
            if (!ok) {
                auto& d = store(sim).disabledFns;
                d.insert(std::upper_bound(d.begin(), d.end(), name), name);
                logLine(true, err + " [function " + name + " disabled]");
            }
        }
        --hookDepth;
        return ok;
    }
    // veto hooks: false (+ optional reason, shown to the player) refuses; anything else allows
    bool hookAllows(Simulation& sim, const char* fn, int nargs, uint8_t player) {
        if (!hookCall(sim, fn, nargs, 2)) return true;
        const bool veto = lua_isboolean(vm.L, -2) && !lua_toboolean(vm.L, -2);
        if (veto && lua_type(vm.L, -1) == LUA_TSTRING && player > 0) {
            const std::string text = lua_tostring(vm.L, -1);
            auto it = std::find(triggerState(sim.world()).messages.begin(), triggerState(sim.world()).messages.end(), text);
            const int64_t idx = it - triggerState(sim.world()).messages.begin();
            if (it == triggerState(sim.world()).messages.end()) triggerState(sim.world()).messages.push_back(text);
            sim.emit({kEvMessage, player, kNullEntity, kNullEntity, idx, {}});
        }
        lua_pop(vm.L, 2);
        return !veto;
    }

    void tickAreas(Simulation& sim) {
        World& w = sim.world();
        ScriptStore& st = store(sim);
        auto& inside = scriptPart<ScriptAreaMembership>(w, st).inside;
        for (size_t hi = 0; hi < handlers.size(); ++hi) {
            const Handler& h = handlers[hi];
            if ((h.ev != EvEnterArea && h.ev != EvLeaveArea) || st.disabled[hi]) continue;
            const auto& zone = mapZone(w, size_t(h.area));
            const TrigArea& ar = zone.bounds;
            std::vector<uint64_t> now;
            w.each<Unit, Transform>([&](Entity e, Unit& u, Transform& t) { if (u.hp > Real{} && ar.contains(t.pos)) now.push_back(e.packed()); });
            std::sort(now.begin(), now.end());
            std::vector<uint64_t> fire;
            const std::vector<uint64_t>& prev = inside[hi];
            const auto& a = h.ev == EvEnterArea ? now : prev;
            const auto& b = h.ev == EvEnterArea ? prev : now;
            std::set_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(fire));
            inside[hi].swap(now);
            for (uint64_t pk : fire) {
                Entity e = Entity::fromPacked(pk);
                if (!w.alive(e) || !w.has<Unit>(e) || store(sim).disabled[hi]) continue;
                lua_createtable(vm.L, 0, 6);
                setStr(vm.L, "event", kEvNames[h.ev]);
                setEnt(vm.L, "unit", e);
                setInt(vm.L, "owner", w.get<Owner>(e).player);
                setStr(vm.L, "area", zone.name);
                setFx(vm.L, "x", w.get<Transform>(e).pos.x);
                setFx(vm.L, "z", w.get<Transform>(e).pos.z);
                callHandler(sim, hi, 1);
            }
        }
    }

    // grid field threshold crossings recorded since the last scripts phase (GridFields.cpp); handlers may
    // write fields: crossings they cause are dispatched in the next tick
    void tickFieldHooks(Simulation& sim) {
        const GridFieldsData* gf = gridFieldsData(sim.world());
        GridFieldStore* fs = sim.world().resource<GridFieldStore>();
        if (!gf || !fs || fs->crossings.empty()) return;
        std::vector<GridFieldStore::Crossing> cross;
        cross.swap(fs->crossings);
        for (const auto& c : cross) {
            const GridFieldHook& hk = gf->hooks[c.hook];
            const GridFieldDef& d = gf->defs[size_t(hk.field)];
            const int fw = sim.world().resource<GridFieldStore>()->fields[size_t(hk.field)].w;
            const int cx = c.cell % fw, cz = c.cell / fw;
            const Vec3 at = gridFieldCenterOf(*gf, hk.field, cx, cz);
            for (size_t hi = 0; hi < handlers.size(); ++hi) {
                if (handlers[hi].ev != EvFieldThreshold || handlers[hi].area != int(c.hook) || store(sim).disabled[hi]) continue;
                lua_State* L = vm.L;
                lua_createtable(L, 0, 9);
                setStr(L, "event", "field_threshold");
                setStr(L, "field", d.id);
                setFx(L, "x", at.x); setFx(L, "z", at.z);
                setInt(L, "cx", cx); setInt(L, "cz", cz);
                if (d.fixed) setFx(L, "value", fromQ16(c.value)); else setInt(L, "value", c.value);
                setInt(L, "player", c.layer);
                setInt(L, "tick", sim.tick());
                callHandler(sim, hi, 1);
            }
        }
    }

    void pushCtx(Simulation& sim, uint8_t player, Entity unit, Vec3 at, const Json* args) {
        lua_State* L = vm.L;
        lua_createtable(L, 0, 6);
        setInt(L, "player", player);
        if (sim.world().alive(unit)) setEnt(L, "unit", unit);
        setFx(L, "x", at.x);
        setFx(L, "z", at.z);
        setInt(L, "tick", sim.tick());
        if (args) { pushJson(L, *args); lua_setfield(L, -2, "args"); }
    }
};

// ================================================================= registration bindings

namespace {
ScriptEngine::Impl& implOf(Vm& vm) { return *static_cast<ScriptEngine::Impl*>(vm.owner); }

std::string whereOf(lua_State* L, int idx) {
    lua_Debug ar;
    lua_pushvalue(L, idx);
    if (!lua_getinfo(L, ">S", &ar)) return "?";
    return std::string(ar.short_src) + ":" + std::to_string(ar.linedefined);
}

int addHandler(lua_State* L, Vm& vm, Ev ev, int fnIdx, uint32_t period, int area) {
    if (!vm.loading) return fail(vm, "handlers are registered while the script files load (at the top level of a file)");
    if (!lua_isfunction(L, fnIdx)) return fail(vm, "function expected");
    auto& im = implOf(vm);
    Handler h;
    h.ev = ev; h.period = period; h.area = area;
    h.where = whereOf(L, fnIdx);
    lua_pushvalue(L, fnIdx);
    h.ref = luaL_ref(L, LUA_REGISTRYINDEX);
    im.handlers.push_back(std::move(h));
    im.evMask |= 1u << ev;
    return 0;
}

// The handler registrations below are referenced only when kUserScriptDispatch is true; [[maybe_unused]] keeps
// clang -Wunneeded-internal-declaration quiet when AIVERSE_GAME_NO_USER_SCRIPTS discards that branch.
// on("unit_died", function(e) ... end)
[[maybe_unused]] int lOn(lua_State* L, Vm& vm) {
    const char* name = lua_tostring(L, 1);
    if (!name) return fail(vm, "on: event name expected");
    for (int k = 0; k < kNamedEvents; ++k)
        if (std::string(name) == kEvNames[k]) return addHandler(L, vm, Ev(k), 2, 0, -1);
    if (int t = simEventType(name); t >= 0) {   // any other simulation event: generic table (G12)
        if (addHandler(L, vm, EvSim, 2, 0, -1) < 0) return -1;
        implOf(vm).handlers.back().simType = uint16_t(t);
        if (size_t(t) < implOf(vm).simWanted.size()) implOf(vm).simWanted[size_t(t)] = true;
        return 0;
    }
    return fail(vm, std::string("on: unknown event '") + name + "' (docs/scripting.md § Events)");
}
// every(seconds, function(tick) ... end)
[[maybe_unused]] int lEvery(lua_State* L, Vm& vm) {
    Real s;
    if (!argFx(L, vm, 1, s, "every: seconds")) return -1;
    if (s <= Real{}) return fail(vm, "every: seconds must be > 0");
    uint32_t period = uint32_t(std::max<int64_t>(1, (s * int64_t(vm.sim->tickRate())).toInt()));
    return addHandler(L, vm, EvEvery, 2, period, -1);
}
// on_area("gate", "enter" | "leave", function(e) ... end)
[[maybe_unused]] int lOnArea(lua_State* L, Vm& vm) {
    const char* area = lua_tostring(L, 1);
    const char* kind = lua_tostring(L, 2);
    if (!area || !kind) return fail(vm, "on_area(area, \"enter\"|\"leave\", fn)");
    int a = implOf(vm).m.triggers().findArea(area);
    if (a < 0) return fail(vm, std::string("on_area: unknown area '") + area + "' (map \"areas\")");
    std::string k = kind;
    if (k != "enter" && k != "leave") return fail(vm, "on_area: \"enter\" or \"leave\"");
    return addHandler(L, vm, k == "enter" ? EvEnterArea : EvLeaveArea, 3, 0, a);
}
// game.after(seconds, "function_name", arg): a timer kept in the simulation state
[[maybe_unused]] int lAfter(lua_State* L, Vm& vm) {
    Real s;
    if (!argFx(L, vm, 1, s, "after: seconds")) return -1;
    const char* fn = lua_tostring(L, 2);
    if (!fn) return fail(vm, "after: global function name expected (a string: timers must survive save/rollback)");
    std::string arg, where;
    if (!lua_isnoneornil(L, 3) && !serialize(L, 3, arg, where)) return fail(vm, "after: argument can't be stored: " + where);
    ScriptStore& st = implOf(vm).store(*vm.sim);
    auto& timers = scriptPart<ScriptTimers>(vm.sim->world(), st);
    ScriptTimer t;
    t.tick = vm.sim->tick() + uint32_t(std::max<int64_t>(1, (s * int64_t(vm.sim->tickRate())).toInt()));
    t.seq = timers.nextSeq++;
    t.fn = fn;
    t.arg = std::move(arg);
    auto& queue = timers.pending;
    queue.insert(std::upper_bound(queue.begin(), queue.end(), t, ScriptTimer::earlier), std::move(t));
    return 0;
}
// on_field_threshold("fire", 50, function(e) ... end [, "rise" | "fall"]): a grid field cell crosses the value
// (rise: from below to >= value; fall: from >= value to below). e: field, x, z, cx, cz, value, player
[[maybe_unused]] int lOnFieldThreshold(lua_State* L, Vm& vm) {
    const char* id = lua_tostring(L, 1);
    const GridFieldsData* gf = vm.sim ? gridFieldsData(vm.sim->world()) : nullptr;
    const int fi = id && gf ? gridFieldFind(*gf, id) : -1;
    if (fi < 0) return fail(vm, std::string("on_field_threshold: unknown field '") + (id ? id : "?") + "'");
    Real v;
    if (!argFx(L, vm, 2, v, "on_field_threshold: value")) return -1;
    std::string dir = lua_isnoneornil(L, 4) ? "rise" : (lua_tostring(L, 4) ? lua_tostring(L, 4) : "");
    if (dir != "rise" && dir != "fall") return fail(vm, "on_field_threshold: direction \"rise\" or \"fall\"");
    if (!vm.loading) return fail(vm, "handlers are registered while the script files load (at the top level of a file)");
    const int hook = gridFieldAddHook(vm.sim->world(), fi, gf->defs[size_t(fi)].raw(v), dir == "fall");
    return addHandler(L, vm, EvFieldThreshold, 3, 0, hook);
}
int lStrictIndex(lua_State* L, Vm& vm) {
    const char* k = lua_tostring(L, 2);
    return fail(vm, std::string("undefined global '") + (k ? k : "?") + "'");
}
int lStrictNewIndex(lua_State* L, Vm& vm) {
    const char* k = lua_tostring(L, 2);
    return fail(vm, std::string("can't create global '") + (k ? k : "?") + "' while the game runs: keep data in state." +
                    (k ? std::string(k) : std::string("x")) + " (globals are read-only after loading)");
}
} // namespace

// ================================================================= engine

ScriptEngine::ScriptEngine(GameCore& module) : impl_(std::make_unique<Impl>(*this, module)) {}
ScriptEngine::~ScriptEngine() = default;

void ScriptEngine::load(Simulation& sim, const Json& rules, const Json& map) {
    Impl& im = *impl_;
    if constexpr (!kUserScriptDispatch) {
        bool required=userScriptsModuleUsed(rules)||userScriptsModuleUsed(map);
        for(const auto& list:im.m.rules().payloads)
            for(const auto& effect:list)required|=effect.kind==EffectKind::Script;
        for(const auto& trigger:im.m.triggers().defs){
            for(const auto& condition:trigger.conditions)required|=condition.kind==TrigCondition::Script;
            for(const auto& action:trigger.actions)required|=action.kind==TrigAction::Script;
        }
        if(required)throw std::runtime_error("Project scripts require the user-scripts module; add user-scripts (or auto) to packaging.engineModules");
    }
    Vm& vm = im.vm;
    vm.log = [&im](bool e, const std::string& t) { im.logLine(e, t); };
    vm.owner = &im;
    vm.module = &im.m;
    vm.sim = &sim; vm.spatialOk = false;
    ScriptStore& st = sim.world().setResource<ScriptStore>();
    if (!vm.open(Mode::Sim, size_t(256) << 20)) { im.logLine(true, "cannot create the Lua state"); return; }
    lua_State* L = vm.L;
    if constexpr (kUserScriptDispatch)
        for (auto& [path, text] : rules["$scriptSources"].members()) vm.sources[path] = text.str();
    vm.budget = std::max<int64_t>(10000, rules.getInt("scriptBudget", 1000000));
    im.cmdBudget = std::max<int64_t>(1000, rules.getInt("commandBudget", 200000));
    if constexpr (kUserScriptDispatch) {
        std::vector<std::string> errs;
        commands_ = std::make_shared<const ScriptCommands>(parseScriptCommands(rules, im.m.rules(), &errs));
        sim.world().setResource<ScriptCommandsConfig>(ScriptCommandsConfig{commands_});
        for (auto& e : errs) im.logLine(true, "rules " + e);
    }

    vm.pushData = [&im](Entity e) { im.pushData(*im.vm.sim, e); };
    vm.dataHas = [&im](Entity e, const char* k) { return im.dataHas(*im.vm.sim, e, k); };
    openGameApi(vm);
    openStdApi(vm);
    openNativeLua(L, rules, im.m.nativeDefinitions());   // Lua functions of the game's C++ modules (Native.h)
    lua_newtable(L);
    lua_newtable(L);
    lua_setfield(L, -2, "period");
    lua_setglobal(L, "std");
    if constexpr (kUserScriptDispatch) {
    lua_getglobal(L, "game");
    lua_pushcfunction(L, bind<lAfter>); lua_setfield(L, -2, "after");
    lua_pop(L, 1);
    lua_pushcfunction(L, bind<lOn>); lua_setglobal(L, "on");
    lua_pushcfunction(L, bind<lEvery>); lua_setglobal(L, "every");
    lua_pushcfunction(L, bind<lOnArea>); lua_setglobal(L, "on_area");
    lua_pushcfunction(L, bind<lOnFieldThreshold>); lua_setglobal(L, "on_field_threshold");
    }
    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, "game.data");
    lua_newtable(L);
    lua_pushvalue(L, -1); lua_setfield(L, LUA_REGISTRYINDEX, "game.state");
    lua_setglobal(L, "state");

    const auto files = scriptFiles(rules, map);
    if (!files.empty() || !vm.sources.empty()) {
        st.scheduleSeat = sim.playerEntity(1);
        if (st.scheduleSeat.valid()) {
            sim.world().add<ScriptTimers>(st.scheduleSeat);
            sim.world().add<ScriptAreaMembership>(st.scheduleSeat);
        } else {
            sim.world().setResource<ScriptTimers>();
            sim.world().setResource<ScriptAreaMembership>();
        }
    }

    // the standard library first (engine code: no budget); scripts/std/<name>.lua of the game replaces a module
    vm.loading = true;
    lua_sethook(L, nullptr, 0, 0);
    for (const stdlua::File* f = stdlua::kFiles; f->name; ++f) {
        const std::string over = std::string("scripts/std/") + f->name + ".lua";
        auto it = vm.sources.find(over);
        const bool own = it != vm.sources.end();
        const std::string name = own ? over : std::string("std/") + f->name + ".lua";
        const std::string text = own ? it->second : std::string(reinterpret_cast<const char*>(f->data), f->size);
        std::string err;
        if (!loadChunk(vm, name, text, err) || lua_pcall(L, 0, 0, 0) != LUA_OK) {
            if (err.empty()) { err = lua_tostring(L, -1) ? lua_tostring(L, -1) : "error"; lua_pop(L, 1); }
            im.logLine(true, err);
        }
    }
    static const char* const kStdNames[] = {"victory", "waves", "triggers", "auto_build", "sell"};
    static_assert(sizeof(kStdNames) / sizeof(kStdNames[0]) == size_t(StdFn::Count));
    // modules schedule themselves: std.period.<name> = N (every N ticks, 0 = not needed by this game)
    lua_getglobal(L, "std");
    lua_getfield(L, -1, "period");
    const bool hasPeriods = lua_istable(L, -1);
    for (size_t k = 0; k < size_t(StdFn::Count); ++k) {
        im.stdPeriod[k] = 1;
        if (hasPeriods) {
            lua_getfield(L, -1, kStdNames[k]);
            if (lua_isinteger(L, -1)) im.stdPeriod[k] = uint32_t(std::max<lua_Integer>(0, lua_tointeger(L, -1)));
            lua_pop(L, 1);
        }
        if (lua_getfield(L, -2, kStdNames[k]) == LUA_TFUNCTION) im.stdRefs[k] = luaL_ref(L, LUA_REGISTRYINDEX);
        else { lua_pop(L, 1); im.logLine(true, std::string("standard library: std.") + kStdNames[k] + " is missing"); }
    }
    lua_pop(L, 2);
    // the game's files (a larger budget: setup work)
    const int64_t tickBudget = vm.budget;
    vm.budget = tickBudget * 20;
    vm.used = 0;
    if constexpr (kUserScriptDispatch) {
    for (const std::string& f : files) {
        if (f.rfind("scripts/std/", 0) == 0) continue;   // standard library overrides: loaded above
        userScripts_ = true;
        auto it = vm.sources.find(f);
        if (it == vm.sources.end()) { im.logLine(true, f + ": script source not loaded (the loader must call embedScripts)"); continue; }
        std::string err;
        if (!loadChunk(vm, f, it->second, err)) { im.logLine(true, err); continue; }
        if (!protectedCall(vm, 0, 0, &err)) im.logLine(true, err);
    }
    // global on_<event> functions are handlers too (unless also registered with on())
    for (int k = 0; k < kNamedEvents; ++k) {
        const std::string g = std::string("on_") + kEvNames[k];
        lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
        lua_getfield(L, -1, g.c_str());
        bool dup = false;
        if (lua_isfunction(L, -1))
            for (auto& h : im.handlers) {
                lua_rawgeti(L, LUA_REGISTRYINDEX, h.ref);
                dup |= lua_rawequal(L, -1, -2) != 0;
                lua_pop(L, 1);
            }
        if (lua_isfunction(L, -1) && !dup) addHandler(L, vm, Ev(k), lua_gettop(L), 0, -1);
        lua_pop(L, 2);
    }
    }
    vm.loading = false;
    vm.budget = tickBudget;
    hooks_ = 0;   // before-hooks of the game's own scripts
    if (userScripts_) {
        const std::pair<const char*, uint8_t> hk[] = {{"before_damage", kHookDamage}, {"before_command", kHookCommand},
                                                      {"can_build", kHookBuild}, {"can_train", kHookTrain}, {"can_cast", kHookCast}};
        for (auto& [n, bit] : hk) if (hasFunction(n)) hooks_ |= bit;
    }
    // strict, read-only globals from now on
    lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
    lua_createtable(L, 0, 2);
    lua_pushcfunction(L, bind<lStrictIndex>); lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, bind<lStrictNewIndex>); lua_setfield(L, -2, "__newindex");
    lua_pushboolean(L, 1); lua_setfield(L, -2, "__metatable");
    lua_setmetatable(L, -2);
    lua_pop(L, 1);

    // references from data
    const Rules& r = im.m.rules();
    for (auto& list : r.payloads)
        for (auto& e : list)
            if (e.kind == EffectKind::Script && !hasFunction(e.scriptFn)) im.logLine(true, "effect 'script': function '" + e.scriptFn + "' is not defined");
    for (auto& d : im.m.triggers().defs) {
        for (auto& c : d.conditions)
            if (c.kind == TrigCondition::Script && !hasFunction(c.name)) im.logLine(true, "trigger '" + d.id + "': script function '" + c.name + "' is not defined");
        for (auto& a : d.actions)
            if (a.kind == TrigAction::Script && !hasFunction(a.name)) im.logLine(true, "trigger '" + d.id + "': script function '" + a.name + "' is not defined");
    }
    st.userScripts = userScripts_;
    st.disabled.assign(im.handlers.size(), 0);
    if (userScripts_) scriptPart<ScriptAreaMembership>(sim.world(), st).inside.resize(im.handlers.size());
    im.stateDirty = true;
    im.flushState(sim);
    im.flushData(sim);
    st.serial = im.lastEpoch = ++im.epochCounter;
}

void ScriptEngine::flush(Simulation& sim) {
    if (!impl_->vm.L || !userScripts_) return;
    // A disk load checks the restored world before entering Lua again. Never write
    // the old VM's dirty tables over it, even when validating a rejected save.
    const auto* st = sim.world().resourceConst<ScriptStore>();
    if (!st || st->serial != impl_->lastEpoch) return;
    impl_->flushState(sim);
    impl_->flushData(sim);
}

bool ScriptEngine::peekData(Simulation& sim, Entity e, std::string& blob) {
    const auto* sd = sim.world().tryGetConst<ScriptData>(e);
    if (!sd) return false;
    Impl& im = *impl_;
    auto it = im.dataCache.find(e.packed());
    const auto* st = sim.world().resourceConst<ScriptStore>();
    if (!im.vm.L || !st || st->serial != im.lastEpoch || it == im.dataCache.end() || !it->second.dirty) {
        blob = sd->blob;
        return true;
    }
    blob.clear();
    im.dataTable(e.packed());
    std::string where;
    if (lua_istable(im.vm.L, -1)) serialize(im.vm.L, -1, blob, where, 0, true);
    lua_pop(im.vm.L, 1);
    return true;
}

bool ScriptEngine::hasFunction(const std::string& name) const {
    lua_State* L = impl_->vm.L;
    if (!L) return false;
    lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
    lua_pushlstring(L, name.data(), name.size());
    lua_rawget(L, -2);
    bool ok = lua_isfunction(L, -1);
    lua_pop(L, 2);
    return ok;
}

void ScriptEngine::tick(Simulation& sim) {
    if constexpr (!kUserScriptDispatch) return;
    Impl& im = *impl_;
    if (!im.vm.L || !userScripts_) return;
    lua_State* L = im.vm.L;
    im.enter(sim);
    ScriptStore& st = im.store(sim);
    const uint32_t tick = sim.tick();
    auto active = [&](size_t hi, Ev ev) { return im.handlers[hi].ev == ev && !im.store(sim).disabled[hi]; };

    if (!st.started) {
        st.started = true;
        for (size_t hi = 0; hi < im.handlers.size(); ++hi) if (active(hi, EvStart)) im.callHandler(sim, hi, 0);
    }
    // Pop before calling Lua. A callback may enqueue further timers.
    const World& world = sim.world();
    while (true) {
        const auto& pending = scriptPart<ScriptTimers>(world, st).pending;
        if (pending.empty() || pending.front().tick > tick) break;
        auto& queue = scriptPart<ScriptTimers>(sim.world(), st).pending;
        ScriptTimer t = std::move(queue.front());
        queue.erase(queue.begin());
        if (t.arg.empty()) lua_pushnil(L); else deserialize(L, t.arg);
        im.callGlobal(sim, t.fn, 0);
    }
    if (im.evMask & (1u << EvEvery))
        for (size_t hi = 0; hi < im.handlers.size(); ++hi)
            if (active(hi, EvEvery) && tick > 0 && tick % im.handlers[hi].period == 0) { lua_pushinteger(L, tick); im.callHandler(sim, hi, 1); }
    if (im.evMask & (1u << EvTick))
        for (size_t hi = 0; hi < im.handlers.size(); ++hi)
            if (active(hi, EvTick)) { lua_pushinteger(L, tick); im.callHandler(sim, hi, 1); }
    // simulation events of this tick
    const uint32_t eventBits = im.evMask & ~((1u << EvStart) | (1u << EvTick) | (1u << EvEvery) | (1u << EvEnterArea) | (1u << EvLeaveArea) | (1u << EvFieldThreshold));
    if (eventBits) {
        const std::vector<SimEvent> evs = sim.events();
        for (size_t eventIndex=0;eventIndex<evs.size();++eventIndex) {
            const SimEvent& ev=evs[eventIndex];
            int k = evFromSim(ev.type);
            if (k < 0 || !(eventBits & (1u << k))) continue;
            for (size_t hi = 0; hi < im.handlers.size(); ++hi) {
                if (!active(hi, Ev(k))) continue;
                im.pushEvent(sim, ev, k);
                sim.deliverEvent(eventIndex,[&]{im.callHandler(sim, hi, 1);});
            }
        }
    }
    if (im.evMask & (1u << EvSim)) {   // on("<any event>", fn): generic tables
        const std::vector<SimEvent> evs = sim.events();
        for (size_t eventIndex=0;eventIndex<evs.size();++eventIndex) {
            const SimEvent& ev=evs[eventIndex];
            if (ev.type >= im.simWanted.size() || !im.simWanted[ev.type]) continue;
            for (size_t hi = 0; hi < im.handlers.size(); ++hi) {
                if (!active(hi, EvSim) || im.handlers[hi].simType != ev.type) continue;
                im.pushSimEvent(sim, ev);
                sim.deliverEvent(eventIndex,[&]{im.callHandler(sim, hi, 1);});
            }
        }
    }
    if ((im.evMask & ((1u << EvEnterArea) | (1u << EvLeaveArea))) && tick % 5 == 0) im.tickAreas(sim);
    if (im.evMask & (1u << EvFieldThreshold)) im.tickFieldHooks(sim);
    // ability effects queued during this tick
    std::vector<PendingEffect> fx;
    fx.swap(im.effects);
    for (auto& p : fx) {
        World& w = sim.world();
        lua_createtable(L, 0, 10);
        setEnt(L, "caster", w.alive(p.ctx.caster) ? p.ctx.caster : kNullEntity);
        setInt(L, "owner", p.ctx.owner);
        setEnt(L, "target", w.alive(p.ctx.target) ? p.ctx.target : kNullEntity);
        setFx(L, "x", p.ctx.point.x);
        setFx(L, "z", p.ctx.point.z);
        setFx(L, "scale", p.ctx.scale);
        if (p.ctx.sourceType < im.m.rules().types.size()) setStr(L, "source_type", im.m.rules().types[p.ctx.sourceType].id);
        lua_createtable(L, int(p.targets.size()), 0);
        int n = 0;
        for (Entity e : p.targets) if (w.alive(e)) { pushEntity(L, e); lua_rawseti(L, -2, ++n); }
        lua_setfield(L, -2, "targets");
        if (p.args) { pushJson(L, *p.args); lua_setfield(L, -2, "args"); }
        im.callGlobal(sim, p.fn, 0);
    }
}

void ScriptEngine::callStd(Simulation& sim, StdFn fn, std::initializer_list<int64_t> args) {
    Impl& im = *impl_;
    const int ref = im.stdRefs[size_t(fn)];
    const uint32_t period = im.stdPeriod[size_t(fn)];
    if (ref == LUA_NOREF || period == 0 || (period > 1 && sim.tick() % period != 0)) return;
    lua_State* L = im.vm.L;
    im.enter(sim);
    lua_sethook(L, nullptr, 0, 0);   // engine code: no instruction budget (user calls set it again)
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    lua_pushinteger(L, sim.tick());
    for (int64_t a : args) lua_pushinteger(L, a);
    if (pulse::sourcePcall(L, 1 + int(args.size()), 0, pulse::SourceScopes::Kind::SimLua) != LUA_OK) {
        if (!im.stdFailed[size_t(fn)]) {
            im.stdFailed[size_t(fn)] = true;
            im.logLine(true, std::string("standard library: ") + (lua_tostring(L, -1) ? lua_tostring(L, -1) : "error"));
        }
        lua_pop(L, 1);
    }
}

bool ScriptEngine::callCondition(Simulation& sim, const std::string& fn, const Json& args, uint8_t player, Entity unit, Vec3 at) {
    if constexpr (!kUserScriptDispatch) return false;
    Impl& im = *impl_;
    if (!im.vm.L) return false;
    im.enter(sim);
    im.pushCtx(sim, player, unit, at, &args);
    if (!im.callGlobal(sim, fn, 1)) return false;
    bool r = lua_toboolean(im.vm.L, -1);
    lua_pop(im.vm.L, 1);
    return r;
}

void ScriptEngine::callAction(Simulation& sim, const std::string& fn, const Json& args, uint8_t player, Entity unit, Vec3 at, const std::string& trigger) {
    if constexpr (!kUserScriptDispatch) return;
    Impl& im = *impl_;
    if (!im.vm.L) return;
    im.enter(sim);
    im.pushCtx(sim, player, unit, at, &args);
    setStr(im.vm.L, "trigger", trigger);
    im.callGlobal(sim, fn, 0);
}

void ScriptEngine::queueEffect(const EffectDef& e, const EffectCtx& ctx, std::vector<Entity> targets) {
    if constexpr (!kUserScriptDispatch) return;
    impl_->effects.push_back({e.scriptFn, &e.scriptArgs, ctx, std::move(targets)});
}

Real ScriptEngine::beforeDamage(Simulation& sim, Entity target, Entity source, uint8_t sourceOwner, Real amount, uint16_t dmgType) {
    if constexpr (!kUserScriptDispatch) return amount;
    Impl& im = *impl_;
    if (!im.vm.L || im.hookDepth > 0) return amount;
    lua_State* L = im.vm.L;
    lua_createtable(L, 0, 6);
    setEnt(L, "unit", target);
    setEnt(L, "source", sim.world().alive(source) ? source : kNullEntity);
    setInt(L, "player", sourceOwner);
    setFx(L, "amount", amount);
    const auto& dts = im.m.rules().damageTypes;
    if (dmgType < dts.size()) setStr(L, "damage_type", dts[dmgType]);
    if (!im.hookCall(sim, "before_damage", 1, 1)) return amount;
    Real out = amount;
    if (Real* f = testFx(L, -1)) out = *f;
    else if (lua_isinteger(L, -1)) out = Real::fromInt(lua_tointeger(L, -1));
    lua_pop(L, 1);
    return fxMax(Real{}, out);
}

bool ScriptEngine::allowCommand(Simulation& sim, const Command& c) {
    if constexpr (!kUserScriptDispatch) return true;
    Impl& im = *impl_;
    if (!im.vm.L || im.hookDepth > 0) return true;
    lua_State* L = im.vm.L;
    lua_pushinteger(L, c.player);
    lua_createtable(L, 0, 8);
    setStr(L, "type", commandName(c.type));
    lua_createtable(L, int(c.units.size()), 0);
    for (size_t i = 0; i < c.units.size(); ++i) { pushEntity(L, c.units[i]); lua_rawseti(L, -2, lua_Integer(i + 1)); }
    lua_setfield(L, -2, "units");
    setEnt(L, "target", c.target);
    setFx(L, "x", c.point.x);
    setFx(L, "z", c.point.z);
    setInt(L, "param", c.param);
    lua_pushboolean(L, (c.flags & kCmdQueue) != 0); lua_setfield(L, -2, "queue");
    return im.hookAllows(sim, "before_command", 2, c.player);
}

bool ScriptEngine::allowBuild(Simulation& sim, uint8_t player, uint16_t type, Vec3 at, Entity builder) {
    if constexpr (!kUserScriptDispatch) return true;
    Impl& im = *impl_;
    if (!im.vm.L || im.hookDepth > 0) return true;
    lua_State* L = im.vm.L;
    lua_pushinteger(L, player);
    lua_pushstring(L, im.m.rules().types[type].id.c_str());
    pushFx(L, at.x); pushFx(L, at.z);
    if (builder.valid()) pushEntity(L, builder); else lua_pushnil(L);
    return im.hookAllows(sim, "can_build", 5, player);
}

bool ScriptEngine::allowTrain(Simulation& sim, uint8_t player, uint16_t type, Entity producer) {
    if constexpr (!kUserScriptDispatch) return true;
    Impl& im = *impl_;
    if (!im.vm.L || im.hookDepth > 0) return true;
    lua_State* L = im.vm.L;
    lua_pushinteger(L, player);
    lua_pushstring(L, im.m.rules().types[type].id.c_str());
    if (producer.valid()) pushEntity(L, producer); else lua_pushnil(L);
    return im.hookAllows(sim, "can_train", 3, player);
}

bool ScriptEngine::allowNamed(Simulation& sim, const std::string& fn, uint8_t player, const std::string& arg) {
    if constexpr (!kUserScriptDispatch) return true;
    Impl& im = *impl_;
    if (!im.vm.L || !userScripts_ || im.hookDepth > 0 || !hasFunction(fn)) return true;
    lua_State* L = im.vm.L;
    lua_pushinteger(L, player);
    lua_pushlstring(L, arg.data(), arg.size());
    return im.hookAllows(sim, fn.c_str(), 2, player);
}

bool ScriptEngine::allowCast(Simulation& sim, Entity caster, int index, Entity target, Vec3 at) {
    if constexpr (!kUserScriptDispatch) return true;
    Impl& im = *impl_;
    if (!im.vm.L || im.hookDepth > 0) return true;
    lua_State* L = im.vm.L;
    World& w = sim.world();
    const uint8_t owner = w.get<Owner>(caster).player;
    pushEntity(L, caster);
    lua_pushstring(L, im.m.abilityFor(sim, caster, index).id.c_str());
    if (target.valid() && w.alive(target)) pushEntity(L, target); else lua_pushnil(L);
    pushFx(L, at.x); pushFx(L, at.z);
    return im.hookAllows(sim, "can_cast", 5, owner);
}

const ScriptCommands& scriptCommands(const World& world) {
    static const ScriptCommands empty;
    const auto* config = world.resourceConst<ScriptCommandsConfig>();
    return config && config->definitions ? *config->definitions : empty;
}

int scriptCommandIndex(const ScriptCommands& commands, const std::string& id) {
    for (size_t i = 0; i < commands.size(); ++i) if (commands[i].id == id) return int(i);
    return -1;
}

int ScriptEngine::findCommand(const std::string& id) const {
    return scriptCommandIndex(commands(), id);
}

Real scriptCommandCooldown(const World& world, uint32_t tick, uint32_t rate, uint8_t player, int index) {
    const auto* roster = world.resourceConst<PlayerRoster>();
    if (!roster || !player || player > roster->bySlot.size() || !rate || index < 0 ||
        size_t(index) >= scriptCommands(world).size()) return Real{};
    const auto* row = world.tryGetConst<ScriptCooldowns>(roster->bySlot[player - 1]);
    if (!row || size_t(index) >= row->ready.size() || row->ready[index] <= tick) return Real{};
    return Real::fromRatio(int64_t(row->ready[index] - tick), int64_t(rate));
}

Real ScriptEngine::commandCooldown(Simulation& sim, uint8_t player, int index) const {
    return scriptCommandCooldown(sim.world(), sim.tick(), sim.tickRate(), player, index);
}

// kCmdScript: validate, cooldown, cost, then the handler fn(player, id, args) with the player's own
// instruction budget; it may refuse with `return false` (nothing is paid). Bad input is dropped silently.
void ScriptEngine::runCommand(Simulation& sim, const Command& in) {
    if constexpr (!kUserScriptDispatch) return;
    Impl& im = *impl_;
    if (!im.vm.L || in.param < 0 || size_t(in.param) >= commands().size() || in.player == 0 || in.player > sim.players().size()) return;
    const ScriptCommandDef& d = commands()[size_t(in.param)];
    Command c = in;
    if (!validateScriptCommand(im.m, sim, d, c)) return;
    const auto* row = sim.world().tryGetConst<ScriptCooldowns>(sim.playerEntity(c.player));
    if (row && size_t(c.param) < row->ready.size() && row->ready[c.param] > sim.tick()) return;
    if (c.player >= sideEconomySlots(sim.world())) return;
    auto& stock = sideEconomy(sim.world(), c.player).stock;
    for (auto& [r, a] : d.cost) if (r >= stock.size() || stock[r] < a) return;
    if (!d.native.empty()) {   // handled by a project C++ module (rules nativeModules, NativeModule::scriptCommand)
        if (!im.m.native().scriptCommand(im.m, sim, d.native, d, c)) return;
        payScriptCommand(sim, d, c);
        return;
    }
    im.enter(sim);
    lua_State* L = im.vm.L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
    lua_pushlstring(L, d.fn.data(), d.fn.size());
    lua_rawget(L, -2);
    lua_remove(L, -2);
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        if (!im.noCmdHandlerLogged) { im.noCmdHandlerLogged = true; im.logLine(true, "script command '" + d.id + "': no function " + d.fn); }
        return;
    }
    lua_pushinteger(L, c.player);
    lua_pushstring(L, d.id.c_str());
    pushScriptArgs(L, d, c);
    // the issuing player's budget (other players' commands and the scripts phase keep theirs)
    const int64_t used = im.vm.used, budget = im.vm.budget;
    const bool exceeded = im.vm.exceeded;
    int64_t& mine = im.cmdUsed[c.player];
    im.vm.used = mine; im.vm.budget = im.cmdBudget; im.vm.exceeded = false;
    std::string err;
    bool ok = mine <= im.cmdBudget && protectedCall(im.vm, 3, 1, &err);
    if (mine > im.cmdBudget) lua_pop(L, 4);
    mine = im.vm.used;
    im.vm.used = used; im.vm.budget = budget; im.vm.exceeded = exceeded;
    if (!ok) {
        if (!err.empty()) im.logLine(true, err + " [command " + d.id + ", player " + std::to_string(c.player) + "]");
        return;
    }
    const bool accepted = !(lua_isboolean(L, -1) && !lua_toboolean(L, -1));
    lua_pop(L, 1);
    if (!accepted) return;
    payScriptCommand(sim, d, c);
}

// An accepted script command (Lua or native handler): its cost is paid and its cooldown starts.
void ScriptEngine::payScriptCommand(Simulation& sim, const ScriptCommandDef& d, const Command& c) {
    auto& stock = sideEconomy(sim.world(), c.player).stock;
    for (auto& [r, a] : d.cost) stock[r] -= a;
    if (d.cooldown > Real{}) {
        // The legacy stream cannot distinguish absent seats from all-zero rows.
        // Install all rows together so disk, replay and snapshots agree on membership.
        if (!sim.world().countExisting<ScriptCooldowns>())
            for (Entity seat : sim.world().resourceConst<PlayerRoster>()->bySlot)
                sim.world().add<ScriptCooldowns>(seat).ready.resize(commands().size());
        auto& row = sim.world().get<ScriptCooldowns>(sim.playerEntity(c.player));
        const int64_t ticks = (q16((d.cooldown * int64_t(sim.tickRate()))) + (q16(Real::fromInt(1)) - 1)) >> kQ16FracBits;
        row.ready[c.param] = sim.tick() + uint32_t(std::max<int64_t>(1, ticks));
    }
}

// GPU-TWIN: exempt — ordered archive hash. SIMD: exempt — each hash update depends on the previous one.
static void hashCooldowns(const World& world, Hasher& h) {
    if (!world.countExisting<ScriptCooldowns>()) return;
    const auto& seats = world.resourceConst<PlayerRoster>()->bySlot;
    const size_t count = scriptCommands(world).size();
    for (size_t i = 0; i < count; ++i) h.u32(0); // legacy slot zero
    for (Entity seat : seats) {
        const auto* row = world.tryGetConst<ScriptCooldowns>(seat);
        for (size_t i = 0; i < count; ++i) h.u32(row && i < row->ready.size() ? row->ready[i] : 0);
    }
}

void ScriptStore::hash(const World& world, Hasher& h) const {
    if (!userScripts) return hashCooldowns(world, h);
    h.str(state);
    h.u32(started);
    for (auto d : disabled) h.u32(d);
    for (auto& f : disabledFns) h.str(f);
    const auto& inside = scriptPart<ScriptAreaMembership>(world, *this).inside;
    const auto& queue = scriptPart<ScriptTimers>(world, *this);
    const auto& timers = queue.pending;
    for (const auto& in : inside) { h.u32(uint32_t(in.size())); for (auto e : in) h.u64(e); }
    h.u32(uint32_t(timers.size()));
    for (auto& t : timers) { h.u32(t.tick); h.u32(t.seq); h.str(t.fn); h.str(t.arg); }
    h.u32(queue.nextSeq);
    hashCooldowns(world, h);
}

// The module owns the engine (unique_ptr of an incomplete type in GameCore.h).
GameCore::GameCore() : nativeDefinitions_(compiledNativeModules()) {}
GameCore::GameCore(std::vector<NativeDefinition> definitions) : nativeDefinitions_(std::move(definitions)) {}
GameCore::~GameCore() = default;

} // namespace aiverse::game
