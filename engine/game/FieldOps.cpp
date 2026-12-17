// Field operations (FieldOps.h): repair / reclaim / assist / patrol work, self-destruct, stockpiles and
// interceptors, ambient income (wind, tide), aircraft attack runs, repair pads.
#include "FieldOps.h"
#include <algorithm>
#include <stdexcept>
#include "../core/Archive.h"
#include "../core/Hash.h"
#include "Systems.h"

namespace aiverse::game {
using namespace detail;

namespace {
[[noreturn]] void bad(const std::string& where, const std::string& what) { throw std::runtime_error(where + ": " + what); }

void amounts(const Rules& R, const std::string& where, const Json& j, std::vector<Amount>& out) {
    if (j.isNull()) return;
    if (!j.isObject()) bad(where, "expected an object {\"resource\": amount}");
    for (const auto& [id, v] : j.members()) {
        const int r = R.findResource(id);
        if (r < 0) bad(where, "unknown resource '" + id + "'");
        out.push_back({uint16_t(r), v.fx()});
    }
}

} // namespace

namespace {
const FieldOpsRules kNoFieldOps{};
const FieldOpsRules& rulesOf(const World& w) { const FieldOpsRules* r = fieldOpsRules(w); return r ? *r : kNoFieldOps; }
} // namespace
static bool builder(const GameCore& m, uint16_t type);
static Real payStep(Simulation& sim, GameCore& m, uint8_t player, const std::vector<Amount>& cost, Real step);
static void interceptors(Simulation& sim, GameCore& m, FieldOpsStore& st);
static void patrolWork(Simulation& sim, GameCore& m);
static void attackRuns(Simulation& sim, GameCore& m, FieldOpsStore& st);
static void pads(Simulation& sim, GameCore& m);

const FieldOpsRules* fieldOpsRules(const World& w) { return w.resourceConst<FieldOpsRules>(); }
const FieldOpsStore* fieldOpsStore(const World& w) { return fieldOpsRules(w) ? w.resourceConst<FieldOpsStore>() : nullptr; }
const FieldOpsTypeDef* fieldOpsDef(const World& w, uint16_t type) {
    const FieldOpsRules* r = fieldOpsRules(w);
    return r && type < r->types.size() ? &r->types[type] : nullptr;
}
FieldOpsStore* fieldOpsStore(Simulation& sim) { return fieldOpsRules(sim.world()) ? sim.world().resource<FieldOpsStore>() : nullptr; }

void setupFieldOps(Simulation& sim, GameCore& m, const Json& rulesJson, const Json& map) {
    World& w = sim.world();
    FieldOpsRules F;
    const Rules& R = m.rules();
    F.types.assign(R.types.size(), {});
    bool any = false;
    if (const Json& j = rulesJson["repair"]; !j.isNull()) {
        if (!j.isObject()) bad("rules repair", "expected an object {\"cost\": 0, \"units\": true}");
        F.repairCost = fxMax(Real{}, j.getFx("cost", F.repairCost));
        F.repairUnits = j.getBool("units", false);
        any = true;
    }
    if (const Json& j = rulesJson["reclaim"]; !j.isNull()) {
        if (!j.isObject()) bad("rules reclaim", "expected an object {\"units\": true, \"refund\": 1}");
        F.reclaimUnits = j.getBool("units", true);
        F.reclaimRefund = fxMax(Real{}, j.getFx("refund", F.reclaimRefund));
        any = true;
    }
    if (const Json& j = rulesJson["selfDestruct"]; !j.isNull()) {
        if (j.isObject()) F.selfDestructTime = j.getFx("time", F.selfDestructTime);
        F.selfDestructOn = j.isObject() || j.boolean(false);
        if (F.selfDestructTime < Real{}) bad("rules selfDestruct", "time must be >= 0");
        any = any || F.selfDestructOn;
    }
    // ambient: rules block, map block merged over it key by key
    for (const Json* aj : {&rulesJson["ambient"], &map["ambient"]}) {
        if (aj->isNull()) continue;
        if (!aj->isObject()) bad("ambient", "expected an object {\"wind\": {...}, \"tidal\": n}");
        if (const Json& wj = (*aj)["wind"]; !wj.isNull()) {
            if (!wj.isObject()) bad("ambient wind", "expected an object {\"min\", \"max\", \"every\": [a, b]}");
            F.ambient.wind = true;
            F.ambient.windMin = wj.getFx("min", F.ambient.windMin);
            F.ambient.windMax = wj.getFx("max", F.ambient.windMax);
            if (const Json& ev = wj["every"]; ev.isArray() && ev.size() == 2) { F.ambient.everyMin = ev[size_t(0)].fx(); F.ambient.everyMax = ev[size_t(1)].fx(); }
            else if (ev.isNumber()) F.ambient.everyMin = F.ambient.everyMax = ev.fx();
            if (F.ambient.windMax < F.ambient.windMin || F.ambient.everyMin <= Real{} || F.ambient.everyMax < F.ambient.everyMin)
                bad("ambient wind", "needs min <= max and 0 < every[0] <= every[1]");
        }
        F.ambient.tidal = aj->getFx("tidal", F.ambient.tidal);
        any = true;
    }
    for (const auto& [id, tj] : rulesJson["types"].members()) {
        if (!tj.isObject()) continue;
        const int ti = R.findType(id);
        if (ti < 0) continue;
        FieldOpsTypeDef& d = F.types[size_t(ti)];
        const UnitType& ut = R.types[size_t(ti)];
        const std::string where = "type '" + id + "'";
        d.assist = tj.getBool("assist", false);
        d.patrolWork = tj.getBool("patrolWork", false);
        if (const Json& sj = tj["stockpile"]; !sj.isNull()) {
            if (!sj.isObject()) bad(where + " stockpile", "expected an object {\"max\", \"time\", \"cost\", \"abilities\"}");
            d.stockpile.max = int(sj.getInt("max", 1));
            d.stockpile.time = sj.getFx("time", d.stockpile.time);
            if (d.stockpile.max <= 0 || d.stockpile.time <= Real{}) bad(where + " stockpile", "max and time must be > 0");
            amounts(R, where + " stockpile cost", sj["cost"], d.stockpile.cost);
            if (const Json& ab = sj["abilities"]; ab.isArray()) {
                d.stockpile.abilities = 0;
                for (const Json& a : ab.items()) {
                    int k = -1;
                    for (size_t i = 0; i < ut.abilities.size() && i < 8; ++i) if (ut.abilities[i].id == a.str()) k = int(i);
                    if (k < 0) bad(where + " stockpile abilities", "unknown ability '" + a.str() + "' of this type");
                    d.stockpile.abilities |= uint8_t(1u << k);
                }
            }
            F.anyStock = true;
        }
        if (const Json& ij = tj["intercept"]; !ij.isNull()) {
            if (!ij.isObject()) bad(where + " intercept", "expected an object {\"radius\", \"tags\": [...]}");
            d.intercept.radius = ij.getFx("radius");
            if (d.intercept.radius <= Real{}) bad(where + " intercept", "radius must be > 0");
            for (const Json& tg : ij["tags"].items()) {
                const uint64_t bit = R.tagMask(tg.str());
                if (!bit) bad(where + " intercept tags", "no type has the tag '" + tg.str() + "'");
                d.intercept.tags |= bit;
            }
            if (!d.intercept.tags) bad(where + " intercept", "needs \"tags\": the shooters whose projectiles it stops");
            F.anyIntercept = true;
        }
        if (const Json& aj = tj["ambientIncome"]; !aj.isNull()) {
            if (!aj.isObject()) bad(where + " ambientIncome", "expected an object {\"wind\": {\"energy\": 1}, \"tidal\": {...}}");
            for (const auto& [src, rj] : aj.members()) {
                const uint8_t s = src == "wind" ? 0 : src == "tidal" ? 1 : 0xFF;
                if (s == 0xFF) bad(where + " ambientIncome", "unknown source '" + src + "' (wind, tidal)");
                std::vector<Amount> am;
                amounts(R, where + " ambientIncome " + src, rj, am);
                for (auto& a : am) d.ambient.push_back({s, a.res, a.value});
            }
        }
        if (const Json& rj = tj["attackRun"]; !rj.isNull()) {
            d.overshoot = rj.isObject() ? rj.getFx("overshoot", Real::fromInt(4)) : Real::fromInt(4);
            if (d.overshoot <= Real{}) bad(where + " attackRun", "overshoot must be > 0");
            F.anyRun = true;
        }
        if (const Json& pj = tj["repairPad"]; !pj.isNull()) {
            if (!pj.isObject()) bad(where + " repairPad", "expected an object {\"heal\", \"radius\"}");
            d.padHeal = pj.getFx("heal");
            d.padRadius = pj.getFx("radius", d.padRadius);
            if (d.padHeal <= Real{}) bad(where + " repairPad", "heal must be > 0");
            F.anyPad = true;
        }
        d.seekRepair = tj.getFx("seekRepair");
        F.anyPatrol = F.anyPatrol || d.patrolWork;
        F.anyAssist = F.anyAssist || d.assist;
        any = any || d.assist || d.patrolWork || d.stockpile.max > 0 || d.intercept.radius > Real{} || !d.ambient.empty() ||
              d.overshoot > Real{} || d.padHeal > Real{} || d.seekRepair > Real{};
    }
    F.enabled = any;
    if (!F.enabled) { w.eraseResource<FieldOpsRules>(); w.eraseResource<FieldOpsStore>(); return; }
    const Real windMin = F.ambient.windMin;
    w.setResource<FieldOpsRules>(std::move(F));
    w.setResource<FieldOpsStore>().wind = windMin;
}

static bool builder(const GameCore& m, uint16_t type) { return !m.rules().types[type].builds.empty(); }

Real fieldOpsWind(Simulation& sim) { auto* st = fieldOpsStore(sim); return st ? st->wind : Real{}; }

// Progressive payment: pays `cost * step`, less when short (the ratio of the scarcest resource). Returns the step paid.
static Real payStep(Simulation& sim, GameCore& m, uint8_t player, const std::vector<Amount>& cost, Real step) {
    if (step <= Real{} || player >= sideEconomySlots(sim.world())) return Real{};
    PlayerEconomy& eco = sideEconomy(sim.world(), player);
    const Rules& R = m.rules();
    Real ratio = kOne;
    for (auto& c : cost) {
        if (R.resources[c.res].kind == ResourceKind::Capacity || c.value <= Real{}) continue;
        const Real need = c.value * step;
        if (need > Real{} && eco.stock[c.res] < need) ratio = fxMin(ratio, fxMax(Real{}, eco.stock[c.res]) / need);
    }
    if (ratio <= Real{}) return Real{};
    for (auto& c : cost)
        if (R.resources[c.res].kind != ResourceKind::Capacity && c.value > Real{}) eco.stock[c.res] -= c.value * step * ratio;
    return step * ratio;
}

// ---------------------------------------------------------------- commands

bool fieldOpsCommand(Simulation& sim, GameCore& m, const Command& cmd) {
    const FieldOpsRules& F = rulesOf(sim.world());
    if (cmd.type != kCmdRepair && cmd.type != kCmdReclaim && cmd.type != kCmdSelfDestruct) return false;
    if (!F.enabled) return true;
    World& w = sim.world();
    const Rules& R = m.rules();
    const bool queue = cmd.flags & kCmdQueue;
    for (Entity e : cmd.units) {
        auto* o = w.tryGet<Owner>(e);
        auto* u = w.tryGet<Unit>(e);
        if (!o || !u || o->player != cmd.player || u->hp <= Real{} || (u->flags & (kUnitOffMap | kUnitPossessed))) continue;
        const UnitType& t = R.types[u->type];
        if (cmd.type == kCmdSelfDestruct) {
            if (!F.selfDestructOn || (u->flags & kUnitUnderConstruction)) continue;
            if (w.has<FieldSelfDestruct>(e)) {
                w.remove<FieldSelfDestruct>(e);
                sim.emit({kEvFieldOp, cmd.player, e, kNullEntity, kFieldOpDisarmed, w.get<Transform>(e).pos});
                continue;
            }
            const uint32_t ticks = uint32_t(std::max<int64_t>(1, (F.selfDestructTime * int64_t(sim.tickRate())).toInt()));
            w.add<FieldSelfDestruct>(e, FieldSelfDestruct{sim.tick() + ticks});
            sim.emit({kEvFieldOp, cmd.player, e, kNullEntity, kFieldOpArmed | int64_t(ticks) << 8, w.get<Transform>(e).pos});
            continue;
        }
        if (!w.alive(cmd.target) || cmd.target == e || !w.has<Unit>(cmd.target) || !w.has<Orders>(e) || !builder(m, u->type)) continue;
        const Unit& tu = w.get<Unit>(cmd.target);
        const UnitType& tt = R.types[tu.type];
        const uint8_t towner = w.get<Owner>(cmd.target).player;
        Order ord;
        ord.target = cmd.target;
        ord.point = flat(w.get<Transform>(cmd.target).pos);
        if (cmd.type == kCmdRepair) {
            if (towner == 0 || m.hostile(sim, cmd.player, towner) || w.has<Construction>(cmd.target)) continue;
            if (!tt.structure && !F.repairUnits) continue;
            if (tu.hp >= m.stat(sim, cmd.target, Stat::MaxHp)) continue;
            ord.type = OrderType::Repair;
        } else {
            if (auto* rs = w.tryGet<ResourceStock>(cmd.target)) {   // a wreck / rock / tree: gather it
                bool can = false;
                for (auto& gd : t.gathers) if (gd.res == rs->res) can = true;
                if (!can) continue;
                ord.type = OrderType::Gather;
            } else {
                if (!F.reclaimUnits || tt.invulnerable || towner == 0 || tt.cost.empty()) continue;
                ord.type = OrderType::Reclaim;
            }
        }
        m.issue(sim, e, ord, queue);
    }
    return true;
}

// ---------------------------------------------------------------- reclaim order

bool fieldOpsRunReclaim(Simulation& sim, GameCore& m, Entity e, Order& o) {
    const FieldOpsRules& F = rulesOf(sim.world());
    World& w = sim.world();
    if (!F.enabled || !w.alive(o.target) || !w.has<Unit>(o.target)) return true;
    Unit& tu = w.get<Unit>(o.target);
    if (tu.hp <= Real{} || (tu.flags & kUnitOffMap)) return true;
    const Rules& R = m.rules();
    const UnitType& t = R.types[w.get<Unit>(e).type];
    const UnitType& tt = R.types[tu.type];
    auto* mob = w.tryGet<Mobile>(e);
    if (m.contactDistance(sim, e, o.target) > Real::fromRatio(8, 10)) {
        if (!mob) return true;
        if (!mob->moving) m.moveTo(sim, e, w.get<Transform>(o.target).pos, tt.radius + t.radius + Real::fromRatio(3, 10));
        return false;
    }
    if (mob && mob->moving) m.stopMoving(sim, e);
    // taking apart runs at the builder's speed over the target's build time, scaled by its health left
    const Real maxHp = fxMax(m.stat(sim, o.target, Stat::MaxHp), kOne);
    const Real share = fxMin(tu.hp / maxHp, t.buildPower * sim.dt() / fxMax(tt.buildTime, kOne));
    tu.hp -= maxHp * share;
    const uint8_t owner = w.get<Owner>(e).player;
    for (auto& c : tt.cost)
        if (R.resources[c.res].kind != ResourceKind::Capacity) m.addResource(sim, owner, c.res, c.value * share * F.reclaimRefund);
    if (tu.hp <= Real{}) { tu.hp = Real{}; tu.flags |= kUnitSilent; return true; }   // gone: no wreck, no death blast
    return false;
}

// ---------------------------------------------------------------- hooks

Real fieldOpsAssistMult(Simulation& sim, GameCore& m, Entity producer) {
    const FieldOpsRules& F = rulesOf(sim.world());
    if (!F.anyAssist) return kOne;
    World& w = sim.world();
    GameState& gs = m.state(sim);
    const Rules& R = m.rules();
    const Unit& pu = w.get<Unit>(producer);
    const UnitType& pt = R.types[pu.type];
    const uint8_t owner = w.get<Owner>(producer).player;
    const Vec3 pos = w.get<Transform>(producer).pos;
    Real add{};
    const Real reach = pt.radius + Real::fromInt(6);
    gs.hash.query(pos, reach, [&](Entity b) {
        auto* bu = w.tryGet<Unit>(b);
        if (!bu || bu->hp <= Real{} || bu->type >= F.types.size() || !F.types[bu->type].assist) return;
        if (w.get<Owner>(b).player != owner || (bu->flags & (kUnitUnderConstruction | kUnitDisabled | kUnitOffMap))) return;
        auto* ord = w.tryGet<Orders>(b);
        if (!ord || ord->queue.empty()) return;
        const Order& f = ord->queue.front();
        if (f.type != OrderType::Follow || f.param != 1 || f.target != producer) return;
        if (m.contactDistance(sim, b, producer) > Real::fromInt(5)) return;
        add += R.types[bu->type].buildPower;
    });
    return kOne + add / fxMax(pt.buildPower, Real::fromRatio(1, 10));
}

int fieldOpsStockpile(Simulation& sim, Entity e) {
    const FieldOpsRules& F = rulesOf(sim.world());
    auto* st = fieldOpsStore(sim);
    if (!st) return -1;
    auto* u = sim.world().tryGet<Unit>(e);
    if (!u || u->type >= F.types.size() || F.types[u->type].stockpile.max <= 0) return -1;
    const auto* sp = sim.world().tryGetConst<FieldStockpile>(e);
    return sp ? sp->count : 0;
}

bool fieldOpsCastReady(Simulation& sim, Entity caster, int ability) {
    const FieldOpsRules& F = rulesOf(sim.world());
    if (!F.anyStock || ability < 0 || ability >= 8) return true;
    auto* u = sim.world().tryGet<Unit>(caster);
    if (!u || u->type >= F.types.size()) return true;
    const StockpileDef& sd = F.types[u->type].stockpile;
    if (sd.max <= 0 || !(sd.abilities & (1u << ability))) return true;
    return fieldOpsStockpile(sim, caster) > 0;
}

void fieldOpsOnCast(Simulation& sim, Entity caster, int ability) {
    const FieldOpsRules& F = rulesOf(sim.world());
    if (!F.anyStock || ability < 0 || ability >= 8) return;
    auto* u = sim.world().tryGet<Unit>(caster);
    if (!u || u->type >= F.types.size()) return;
    const StockpileDef& sd = F.types[u->type].stockpile;
    if (sd.max <= 0 || !(sd.abilities & (1u << ability))) return;
    if (auto* sp = sim.world().tryGet<FieldStockpile>(caster); sp && sp->count > 0) --sp->count;
}

uint32_t fieldOpsSelfDestructAt(Simulation& sim, Entity e) {
    auto* st = fieldOpsStore(sim);
    if (!st) return 0;
    const auto* sd = sim.world().tryGetConst<FieldSelfDestruct>(e);
    return sd ? sd->at : 0;
}

void fieldOpsEconomy(Simulation& sim) {
    const FieldOpsRules& F = rulesOf(sim.world());
    if (!F.enabled) return;
    World& w = sim.world();
    const Real wnd = fieldOpsWind(sim);
    w.each<Unit, Owner>([&](Entity, Unit& u, Owner& o) {
        if (u.type >= F.types.size() || F.types[u.type].ambient.empty() || o.player == 0 || o.player >= sideEconomySlots(w)) return;
        if (u.hp <= Real{} || (u.flags & (kUnitUnderConstruction | kUnitDisabled))) return;
        for (const AmbientIncome& a : F.types[u.type].ambient) sideEconomy(w, o.player).income[a.res] += a.amount * (a.source == 0 ? wnd : F.ambient.tidal);
    });
}

// ---------------------------------------------------------------- tick

void tickFieldOps(Simulation& sim, GameCore& m) {
    const FieldOpsRules& F = rulesOf(sim.world());
    if (!F.enabled) return;
    World& w = sim.world();
    FieldOpsStore& st = *fieldOpsStore(sim);
    const uint32_t now = sim.tick();
    // wind: a new strength every few seconds (sim.rng, only in games with ambient wind)
    if (F.ambient.wind && now >= st.nextWind) {
        st.wind = F.ambient.windMin + (F.ambient.windMax - F.ambient.windMin) * sim.rng().unit();
        const Real secs = F.ambient.everyMin + (F.ambient.everyMax - F.ambient.everyMin) * sim.rng().unit();
        st.nextWind = now + uint32_t(std::max<int64_t>(1, (secs * int64_t(sim.tickRate())).toInt()));
        sim.emit({kEvFieldOp, 0, kNullEntity, kNullEntity, kFieldOpWind | int64_t(st.wind.toInt()) << 8, {}});
    }
    // self-destruct countdowns
    for (Entity e : entitiesByIndex<FieldSelfDestruct>(w)) {
        if (w.get<FieldSelfDestruct>(e).at > now) continue;
        if (auto* u = w.tryGet<Unit>(e); u && u->hp > Real{}) { u->hp = Real{}; u->lastAttacker = 0; }
        w.remove<FieldSelfDestruct>(e);
    }
    // stockpiles: build charges while paying for them
    if (F.anyStock) {
        const Rules& R = m.rules();
        std::vector<Entity> fresh;
        w.each<Unit, Owner>([&](Entity e, Unit& u, Owner& o) {
            if (u.type >= F.types.size()) return;
            const StockpileDef& sd = F.types[u.type].stockpile;
            if (sd.max <= 0 || o.player == 0 || u.hp <= Real{} || (u.flags & (kUnitUnderConstruction | kUnitDisabled))) return;
            auto* it = w.tryGet<FieldStockpile>(e);
            if (!it) { fresh.push_back(e); return; }
            if (it->count >= sd.max) return;
            const Real mult = sideEconomy(w, o.player).productionMult;
            Real step = fxMin(kOne - it->progress, sim.dt() * mult / sd.time);
            step = sd.cost.empty() ? step : payStep(sim, m, o.player, sd.cost, step);
            it->progress += step;
            if (it->progress >= kOne) {
                it->progress = Real{};
                ++it->count;
                sim.emit({kEvFieldOp, o.player, e, kNullEntity, kFieldOpStockpiled | int64_t(it->count) << 8, w.get<Transform>(e).pos});
            }
            (void)R;
        });
        for (Entity f : fresh) w.add<FieldStockpile>(f);
    }
    if (F.anyIntercept) interceptors(sim, m, st);
    if (F.anyPatrol && now % 8 == 0) patrolWork(sim, m);
    if (F.anyRun) attackRuns(sim, m, st);
    if (F.anyPad) pads(sim, m);
}

static void interceptors(Simulation& sim, GameCore& m, FieldOpsStore& st) {
    const FieldOpsRules& F = rulesOf(sim.world());
    (void)st;
    World& w = sim.world();
    const Rules& R = m.rules();
    struct Guard { Entity e; Vec3 pos; Real radius; uint64_t tags; uint8_t owner; bool stock; };
    std::vector<Guard> guards;
    w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& tr) {
        if (u.type >= F.types.size() || F.types[u.type].intercept.radius <= Real{} || o.player == 0) return;
        if (u.hp <= Real{} || (u.flags & (kUnitUnderConstruction | kUnitDisabled))) return;
        guards.push_back({e, tr.pos, F.types[u.type].intercept.radius, F.types[u.type].intercept.tags, o.player, F.types[u.type].stockpile.max > 0});
    });
    if (guards.empty()) return;
    std::vector<std::pair<Entity, Entity>> hits;   // projectile, interceptor
    w.each<Projectile, Transform>([&](Entity p, Projectile& pr, Transform& tr) {
        if (pr.sourceType >= R.types.size() || pr.owner == 0) return;
        const uint64_t tags = R.types[pr.sourceType].tags;
        for (Guard& g : guards) {
            if (!(tags & g.tags) || !m.hostile(sim, g.owner, pr.owner) || dist2D(g.pos, tr.pos) > g.radius) continue;
            if (g.stock) {
                auto* it = w.tryGet<FieldStockpile>(g.e);
                if (!it || it->count <= 0) continue;
                --it->count;
            }
            hits.push_back({p, g.e});
            break;
        }
    });
    for (auto& [p, g] : hits) {
        sim.emit({kEvFieldOp, w.get<Owner>(g).player, g, p, kFieldOpIntercepted, w.get<Transform>(p).pos});
        w.destroyLater(p);
    }
}

static void patrolWork(Simulation& sim, GameCore& m) {
    const FieldOpsRules& F = rulesOf(sim.world());
    World& w = sim.world();
    GameState& gs = m.state(sim);
    const Rules& R = m.rules();
    struct Job { Entity e; Order o; };
    std::vector<Job> jobs;
    w.each<Unit, Owner, Orders, Transform>([&](Entity e, Unit& u, Owner& ow, Orders& ord, Transform& tr) {
        if (u.type >= F.types.size() || !F.types[u.type].patrolWork || ord.queue.empty() || ord.queue.front().type != OrderType::Patrol) return;
        if (u.flags & (kUnitUnderConstruction | kUnitDisabled | kUnitOffMap)) return;
        const UnitType& t = R.types[u.type];
        const Real reach = m.stat(sim, e, Stat::Sight);
        Entity best; Real bestD{}; bool repair = false;
        gs.hash.query(tr.pos, reach, [&](Entity x) {
            if (x == e) return;
            auto* xu = w.tryGet<Unit>(x);
            if (!xu || xu->hp <= Real{} || (xu->flags & kUnitOffMap)) return;
            const UnitType& xt = R.types[xu->type];
            const uint8_t xo = w.get<Owner>(x).player;
            const Real d = dist2D(w.get<Transform>(x).pos, tr.pos);
            if (d > reach) return;
            bool fix = false, take = false;
            if (xo != 0 && !m.hostile(sim, ow.player, xo) && (xt.structure || F.repairUnits) && !w.has<Construction>(x) && !t.builds.empty() &&
                xu->hp < m.stat(sim, x, Stat::MaxHp))
                fix = true;
            else if (auto* rs = w.tryGet<ResourceStock>(x); rs && rs->res >= 0 && R.resources[size_t(rs->res)].kind == ResourceKind::Flow &&
                     !w.has<Construction>(x) && (!xt.ownerOnly || xo == ow.player))
                for (auto& gd : t.gathers) if (gd.res == rs->res) take = true;
            if (!fix && !take) return;
            // repairs first, then the nearest
            if (best.valid() && (repair && !fix)) return;
            if (!best.valid() || (fix && !repair) || d < bestD || (d == bestD && x.index < best.index)) { best = x; bestD = d; repair = fix; }
        });
        if (!best.valid()) return;
        Order o;
        o.type = repair ? OrderType::Repair : OrderType::Gather;
        o.target = best;
        o.point = flat(w.get<Transform>(best).pos);
        jobs.push_back({e, o});
    });
    for (auto& j : jobs) {
        auto& q = w.get<Orders>(j.e).queue;
        q.insert(q.begin(), j.o);   // the patrol goes on when the job is done
    }
}

static void attackRuns(Simulation& sim, GameCore& m, FieldOpsStore& st) {
    const FieldOpsRules& F = rulesOf(sim.world());
    World& w = sim.world();
    const GameState& gs = m.state(sim);
    (void)st;
    std::vector<std::pair<Entity, FieldAttackRun>> keep;
    w.each<Unit, Owner, Combat, Mobile, Transform>([&](Entity e, Unit& u, Owner& o, Combat& c, Mobile& mob, Transform& tr) {
        if (u.type >= F.types.size() || F.types[u.type].overshoot <= Real{} || o.player == 0) return;
        if (u.flags & (kUnitUnderConstruction | kUnitDisabled | kUnitOffMap | kUnitHold)) return;
        if (!w.alive(c.target) || !w.has<Unit>(c.target) || w.get<Unit>(c.target).hp <= Real{}) return;
        if (auto* ord = w.tryGet<Orders>(e); ord && !ord->queue.empty()) {
            const OrderType ot = ord->queue.front().type;
            if (ot != OrderType::Attack && ot != OrderType::AttackMove && ot != OrderType::Patrol) return;
        }
        const Vec3 tp = flat(w.get<Transform>(c.target).pos), me = flat(tr.pos);
        const Real over = F.types[u.type].overshoot;
        FieldAttackRun run{c.target, {}, {}};
        const auto* it = w.tryGetConst<FieldAttackRun>(e);
        const bool fresh = !it || it->target != c.target;
        if (!fresh) run = *it;
        if (fresh || dist2D(me, run.goal) <= kOne) {
            Vec3 d = tp - me;
            const Real len = d.length();
            if (len > kHalf) d = d / len;
            else if (!fresh) d = run.dir * Real::fromInt(-1);
            else d = Vec3{u.facing.x, Real{}, u.facing.z};
            run.dir = d;
            Vec3 g = tp + d * over;
            g.x = std::clamp(g.x, Real{}, Real::fromInt(gs.grid.w) - kHalf);
            g.z = std::clamp(g.z, Real{}, Real::fromInt(gs.grid.h) - kHalf);
            run.goal = g;
        }
        keep.push_back({e, run});
        if (!mob.moving || dist2D(mob.goal, run.goal) > kHalf) m.moveTo(sim, e, run.goal, kHalf);
    });
    for (Entity e : entitiesByIndex<FieldAttackRun>(w)) w.remove<FieldAttackRun>(e);   // runs not continued end
    for (auto& [e, run] : keep) w.add<FieldAttackRun>(e, run);
}

static void pads(Simulation& sim, GameCore& m) {
    const FieldOpsRules& F = rulesOf(sim.world());
    World& w = sim.world();
    GameState& gs = m.state(sim);
    const Rules& R = m.rules();
    struct Pad { Entity e; Vec3 pos; Real heal, radius; uint8_t owner; };
    std::vector<Pad> list;
    w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& tr) {
        if (u.type >= F.types.size() || F.types[u.type].padHeal <= Real{} || o.player == 0) return;
        if (u.hp <= Real{} || (u.flags & (kUnitUnderConstruction | kUnitDisabled))) return;
        list.push_back({e, tr.pos, F.types[u.type].padHeal, F.types[u.type].padRadius, o.player});
    });
    const Real dt = sim.dt();
    std::vector<std::pair<Entity, Vec3>> seek;
    w.each<Unit, Owner, Transform, Mobile>([&](Entity e, Unit& u, Owner& o, Transform& tr, Mobile& mob) {
        if (u.type >= F.types.size() || o.player == 0 || u.hp <= Real{} || (u.flags & kUnitOffMap)) return;
        const Real maxHp = m.stat(sim, e, Stat::MaxHp);
        if (u.hp >= maxHp) return;
        const Pad* nearest = nullptr; Real nd{};
        for (const Pad& p : list) {
            if (p.owner != o.player && m.hostile(sim, p.owner, o.player)) continue;
            const Real d = dist2D(p.pos, tr.pos);
            if (d <= p.radius && !mob.moving) { u.hp = fxMin(maxHp, u.hp + p.heal * dt); return; }
            if (p.owner == o.player && (!nearest || d < nd)) { nearest = &p; nd = d; }
        }
        const Real seekAt = F.types[u.type].seekRepair;
        if (seekAt <= Real{} || !nearest || u.hp > maxHp * seekAt || mob.moving || (sim.tick() + e.index) % 16 != 0) return;
        if (auto* ord = w.tryGet<Orders>(e); ord && !ord->queue.empty()) return;
        seek.push_back({e, nearest->pos});
    });
    for (auto& [e, p] : seek) {
        Order o; o.type = OrderType::Move; o.point = flat(p); o.param = 1;
        m.issue(sim, e, o, false);
    }
    (void)gs; (void)R;
}

// ---------------------------------------------------------------- hash / save

void hashFieldOps(Simulation& sim, Hasher& h) {
    auto* st = fieldOpsStore(sim);
    if (!st) return;
    h.fx(st->wind); h.u32(st->nextWind);
    const World& w = sim.world();
    const auto sd = entitiesByIndex<FieldSelfDestruct>(w), sp = entitiesByIndex<FieldStockpile>(w), ar = entitiesByIndex<FieldAttackRun>(w);
    h.u32(uint32_t(sd.size())); for (Entity e : sd) { h.u32(e.index); h.u32(w.tryGetConst<FieldSelfDestruct>(e)->at); }
    h.u32(uint32_t(sp.size())); for (Entity e : sp) { const auto& s = *w.tryGetConst<FieldStockpile>(e); h.u32(e.index); h.i32(s.count); h.fx(s.progress); }
    h.u32(uint32_t(ar.size())); for (Entity e : ar) { const auto& r = *w.tryGetConst<FieldAttackRun>(e); h.u32(e.index); h.u32(r.target.index); h.v3(r.goal); h.v3(r.dir); }
}

void ioFieldOps(Simulation& sim, Archive& a) {
    auto* st = fieldOpsStore(sim);
    if (!st) return;
    a(st->wind, st->nextWind);
    // the per-unit components, in entity index order (the former sorted store lists)
    World& w = sim.world();
    ioByIndex<FieldSelfDestruct>(a, w, [&](FieldSelfDestruct& c) { a(c.at); });
    ioByIndex<FieldStockpile>(a, w, [&](FieldStockpile& c) { a(c.count, c.progress); });
    ioByIndex<FieldAttackRun>(a, w, [&](FieldAttackRun& c) { a(c.target, c.goal, c.dir); });
}

} // namespace aiverse::game
