// Arsenal (rules "arsenal", Arsenal.h): weapon slots and ammo of the directly controlled hero, free fire along the aim
// (projectile programs launched at a point, hit-scan for speed 0), crates on the map (ammo, money, health, gun shop),
// money for kills and the price of dying. Fixed maths only; every loop runs in player-slot or entity-index order.
#include "Arsenal.h"
#include "engine/mechanics/WeaponCadence.h"
#include "Systems.h"
#include "../core/Archive.h"
#include "../core/FixedMath.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::game {
using namespace detail;

namespace {
Real nonNegative(const Json& j, const char* key, Real def, const std::string& where) {
    Real v = j.getFx(key, def);
    if (v < Real{}) throw std::runtime_error(where + "." + key + ": must not be negative");
    return v;
}
int32_t ammoOf(const Json& j, const char* key, int32_t def, const std::string& where) {
    if (!j.has(key)) return def;
    const int64_t v = j.getInt(key, def);
    if (v < -1 || v > 1000000) throw std::runtime_error(where + "." + key + ": -1 (unlimited) or 0..1000000");
    return int32_t(v);
}
Vec3 dirOf(int32_t angle) { return directControlDirection(angle); }
} // namespace

// ================================================================= data

namespace {
const ArsenalRules kNoArsenal{};
const ArsenalRules& rulesOf(const World& w) { const ArsenalRules* r = arsenalRules(w); return r ? *r : kNoArsenal; }
} // namespace
static bool selectable(const ArsenalHand& h, size_t slot);
static void fallBack(ArsenalHand& h);
static void loadout(Simulation& sim, GameCore& m, ArsenalHand& h, Entity hero, uint8_t player, bool died);
static void adoptCrates(Simulation& sim, ArsenalStore& st);
static bool take(Simulation& sim, GameCore& m, ArsenalHand& h, Entity hero, uint8_t player, const ArsenalPickupType& p);
static void crates(Simulation& sim, GameCore& m, ArsenalStore& st);
static Vec3 snap(Simulation& sim, GameCore& m, Entity hero, uint8_t player, Vec3 dir, Real range);
static void hitscan(Simulation& sim, GameCore& m, Entity hero, uint8_t player, size_t weapon, Vec3 from, Vec3 dir, Real damage);
static void fire(Simulation& sim, GameCore& m, ArsenalHand& h, Entity hero, uint8_t player);

const ArsenalRules* arsenalRules(const World& w) { return w.resourceConst<ArsenalRules>(); }
const ArsenalStore* arsenalStore(const World& w) { return arsenalRules(w) ? w.resourceConst<ArsenalStore>() : nullptr; }

ArsenalRules parseArsenal(const Json& j, const std::vector<std::string>& ids, const std::vector<std::string>& resources) {
    ArsenalRules r;
    if (!j.isObject()) return r;
    r.enabled = true;
    auto typeIndex = [&](const std::string& id, const std::string& where) {
        for (size_t i = 0; i < ids.size(); ++i) if (ids[i] == id) return uint16_t(i);
        throw std::runtime_error(where + ": unknown type '" + id + "'");
    };
    const Json& ws = j["weapons"];
    if (!ws.isArray() || ws.size() == 0) throw std::runtime_error("arsenal.weapons: list at least one weapon slot");
    if (ws.size() > 32) throw std::runtime_error("arsenal.weapons: at most 32 slots");
    for (size_t i = 0; i < ws.size(); ++i) {
        const Json& v = ws[i];
        const std::string where = "arsenal.weapons[" + std::to_string(i) + "]";
        ArsenalWeapon a;
        a.weapon = v.isString() ? v.str() : v.getStr("weapon");
        if (a.weapon.empty()) throw std::runtime_error(where + ".weapon: the weapon id of the hero type");
        for (auto& o : r.weapons) if (o.weapon == a.weapon) throw std::runtime_error(where + ": weapon '" + a.weapon + "' listed twice");
        a.name = v.isObject() ? v.getStr("name", a.weapon) : a.weapon;
        if (v.isObject()) a.icon = v.getStr("icon");
        if (v.isObject()) {
            a.start = ammoOf(v, "start", 0, where);
            a.max = ammoOf(v, "max", 999, where);
            if (a.max < 0) throw std::runtime_error(where + ".max: must not be negative");
            if (a.start > a.max) a.start = a.max;
            const int64_t pellets = v.getInt("pellets", 1);
            if (pellets < 1 || pellets > 16) throw std::runtime_error(where + ".pellets: 1..16");
            a.pellets = int(pellets);
            const Real spread = nonNegative(v, "spread", Real{}, where);
            if (spread > Real::fromInt(180)) throw std::runtime_error(where + ".spread: at most 180 degrees");
            a.spread = spread / 360;
            a.windup = v.getBool("windup", true);
        }
        r.weapons.push_back(std::move(a));
    }
    if (j.has("money")) {
        const std::string res = j.getStr("money");
        for (size_t i = 0; i < resources.size(); ++i) if (resources[i] == res) r.money = int16_t(i);
        if (r.money < 0) throw std::runtime_error("arsenal.money: unknown resource '" + res + "'");
    } else if (!resources.empty()) r.money = 0;
    r.loseOnDeath = j.getBool("loseOnDeath", true);
    r.hitsNeutral = j.getBool("hitsNeutral", true);
    r.payNeutral = j.getBool("payNeutral", true);
    r.deathFine = nonNegative(j, "deathFine", Real{}, "arsenal");
    r.pickupReach = nonNegative(j, "pickupReach", r.pickupReach, "arsenal");
    r.aimWindup = j.getBool("aimWindup", false);
    if (const Json& ps = j["pickups"]; ps.isObject()) for (auto& [id, v] : ps.members()) {
        const std::string where = "arsenal.pickups." + id;
        ArsenalPickupType p;
        p.type = typeIndex(id, where);
        if (v.has("weapon")) {
            const std::string wid = v.getStr("weapon");
            for (size_t i = 0; i < r.weapons.size(); ++i) if (r.weapons[i].weapon == wid) p.weapon = int16_t(i);
            if (p.weapon < 0) throw std::runtime_error(where + ".weapon: '" + wid + "' is not an arsenal slot");
            p.ammo = ammoOf(v, "ammo", 10, where);
            if (p.ammo <= 0) throw std::runtime_error(where + ".ammo: must be positive");
        }
        p.money = nonNegative(v, "money", Real{}, where);
        p.heal = nonNegative(v, "heal", Real{}, where);
        p.price = nonNegative(v, "price", Real{}, where);
        p.respawnSeconds = nonNegative(v, "respawn", p.respawnSeconds, where);
        if ((p.money > Real{} || p.price > Real{}) && r.money < 0) throw std::runtime_error(where + ": money needs the 'money' resource");
        if (p.weapon < 0 && p.money == Real{} && p.heal == Real{}) throw std::runtime_error(where + ": gives nothing (weapon, money or heal)");
        r.pickups.push_back(p);
    }
    std::sort(r.pickups.begin(), r.pickups.end(), [](const ArsenalPickupType& a, const ArsenalPickupType& b) { return a.type < b.type; });
    return r;
}

ArsenalStore* arsenalStore(Simulation& sim) { return arsenalRules(sim.world()) ? sim.world().resource<ArsenalStore>() : nullptr; }

const ArsenalHand* arsenalHand(Simulation& sim, uint8_t player) {
    auto* st = arsenalStore(sim);
    return st && player < st->hands.size() ? &st->hands[player] : nullptr;
}

bool arsenalIsCrate(Simulation& sim, Entity e) {
    return arsenalStore(sim) && sim.world().has<ArsenalCrate>(e);
}

void setupArsenal(Simulation& sim, GameCore& m, const Json& rulesJson) {
    std::vector<std::string> ids, res;
    for (auto& t : m.rules().types) ids.push_back(t.id);
    for (auto& r : m.rules().resources) res.push_back(r.id);
    World& w = sim.world();
    ArsenalRules R = parseArsenal(rulesJson["arsenal"], ids, res);
    if (!R.enabled) { w.eraseResource<ArsenalRules>(); w.eraseResource<ArsenalStore>(); return; }
    if (!directControlRules(sim.world())) throw std::runtime_error("arsenal: needs the 'directControl' block (the hero carries the weapons)");
    const auto& types = m.rules().types;
    for (auto& a : R.weapons) {
        a.index.assign(types.size(), -1);
        for (size_t t = 0; t < types.size(); ++t)
            for (size_t i = 0; i < types[t].weapons.size() && i < 127; ++i)
                if (types[t].weapons[i].id == a.weapon) { a.index[t] = int16_t(i); break; }
        for (uint16_t h : directControlRules(sim.world())->heroTypes) {
            if (a.index[h] < 0) throw std::runtime_error("arsenal.weapons: hero type '" + types[h].id + "' has no weapon '" + a.weapon + "'");
            R.preciseCadence |= types[h].weapons[size_t(a.index[h])].preciseCooldown;
        }
    }
    for (auto& p : R.pickups) p.respawnTicks = uint32_t((p.respawnSeconds * int64_t(sim.tickRate())).toInt());
    w.setResource<ArsenalRules>(std::move(R));
    auto& st = w.setResource<ArsenalStore>();
    st.hands.assign(sim.players().size() + 1, {});
    adoptCrates(sim, st);
}

void hashArsenal(Simulation& sim, Hasher& h, bool includeCadence) {
    const ArsenalRules& R = rulesOf(sim.world());
    auto* st = arsenalStore(sim);
    if (!st) return;
    h.u32(uint32_t(st->hands.size()));
    for (auto& a : st->hands) {
        h.u64(a.hero.packed()); h.i32(a.current); h.u32(a.readyAt);
        if (includeCadence && R.preciseCadence) h.fx(a.preciseRemaining);
        h.u32(uint32_t(a.ammo.size())); for (int32_t n : a.ammo) h.i32(n);
        if (R.aimWindup) { h.u32(a.aimActive); h.u32(a.aimTrigger); h.u32(a.aimPending); h.i32(a.aimSlot); h.u32(a.aimUntil); }
    }
    const World& cw = sim.world();
    const auto crates = entitiesByIndex<ArsenalCrate>(cw);
    h.u32(uint32_t(crates.size()));
    for (Entity e : crates) { const ArsenalCrate& c = *cw.tryGetConst<ArsenalCrate>(e); h.u64(e.packed()); h.u32(c.kind); h.u32(c.respawnAt); }
}

void ioArsenal(Simulation& sim, Archive& a) {
    const ArsenalRules& R = rulesOf(sim.world());
    auto* st = arsenalStore(sim);
    if (!st) return;
    constexpr uint32_t fractionalHeader = 0x41435731u; // ACW1
    uint32_t n = uint32_t(st->hands.size());
    uint32_t header = R.preciseCadence ? fractionalHeader : n;
    a(header);
    const bool storedFractional = header == fractionalHeader;
    if (storedFractional) {
        if (!R.preciseCadence) { a.fail(); return; }
        a(n);
    }
    else n = header; // Legacy saves begin with the hand count and retain the readyAt tick.
    if (!a.writing()) { if (n > 256) { a.fail(); return; } st->hands.assign(n, {}); }
    for (auto& hd : st->hands) {
        uint32_t k = uint32_t(hd.ammo.size());
        a(hd.hero, hd.current, hd.readyAt, k);
        if (!a.writing()) { if (k > 32) { a.fail(); return; } hd.ammo.assign(k, 0); }
        for (auto& x : hd.ammo) a(x);
        a(hd.aimActive, hd.aimTrigger, hd.aimPending, hd.aimSlot, hd.aimUntil);
        if (storedFractional) { a(hd.preciseRemaining); if (hd.preciseRemaining < Real{}) { a.fail(); return; } }
    }
    // crates: ArsenalCrate components (ECS-only E2.4), ascending entity index
    ioByIndex<ArsenalCrate>(a, sim.world(), [&](ArsenalCrate& c) { a(c.kind, c.respawnAt); if (c.kind >= R.pickups.size()) a.fail(); });
}

// ================================================================= loadout and weapon choice

static bool selectable(const ArsenalHand& h, size_t slot) {
    return slot < h.ammo.size() && h.ammo[slot] != 0;
}

static void fallBack(ArsenalHand& h) {
    // the weapon in hand ran dry: the next lower slot with ammo, else the next higher one
    for (int i = h.current - 1; i >= 0; --i) if (selectable(h, size_t(i))) { h.current = int16_t(i); return; }
    for (size_t i = size_t(h.current) + 1; i < h.ammo.size(); ++i) if (selectable(h, i)) { h.current = int16_t(i); return; }
}

static void loadout(Simulation& sim, GameCore& m, ArsenalHand& h, Entity hero, uint8_t player, bool died) {
    const ArsenalRules& R = rulesOf(sim.world());
    const bool first = h.ammo.empty();
    if (first || (died && R.loseOnDeath)) {
        h.ammo.assign(R.weapons.size(), 0);
        for (size_t i = 0; i < R.weapons.size(); ++i) h.ammo[i] = R.weapons[i].start;
        h.current = 0;
        for (size_t i = R.weapons.size(); i-- > 0;) if (selectable(h, i)) { h.current = int16_t(i); break; }   // best weapon held
    }
    if (died && R.deathFine > Real{} && R.money >= 0) {
        auto& eco = sideEconomy(sim.world(), player);
        const Real fine = fxMin(R.deathFine, fxMax(Real{}, eco.stock[size_t(R.money)]));
        if (fine > Real{}) m.addResource(sim, player, uint16_t(R.money), -fine);
    }
    h.hero = hero;
    h.readyAt = sim.tick();
    h.preciseRemaining = Real{};
}

bool arsenalCommand(Simulation& sim, const Command& cmd) {
    if (cmd.type != kCmdDirectControlWeapon) return false;
    auto* st = arsenalStore(sim);
    if (!st || cmd.player == 0 || cmd.player >= st->hands.size()) return true;
    ArsenalHand& h = st->hands[cmd.player];
    const int n = int(h.ammo.size());
    if (n == 0) return true;
    if (cmd.param == kWeaponNext || cmd.param == kWeaponPrev) {
        const int step = cmd.param == kWeaponNext ? 1 : n - 1;
        for (int k = 1, i = (h.current + step) % n; k < n; ++k, i = (i + step) % n)
            if (selectable(h, size_t(i))) { h.current = int16_t(i); break; }
    } else if (cmd.param >= kWeaponSlot && cmd.param < kWeaponSlot + n && selectable(h, size_t(cmd.param - kWeaponSlot))) {
        h.current = int16_t(cmd.param - kWeaponSlot);
    }
    return true;
}

// ================================================================= crates

static void adoptCrates(Simulation& sim, ArsenalStore& st) {
    const ArsenalRules& R = rulesOf(sim.world());
    World& w = sim.world();
    (void)st;   // crates are components on the pickup units: they leave with them
    if (R.pickups.empty()) return;
    std::vector<std::pair<Entity, ArsenalCrate>> fresh;
    w.each<Unit, Transform>([&](Entity e, Unit& u, Transform&) {
        auto it = std::lower_bound(R.pickups.begin(), R.pickups.end(), u.type, [](const ArsenalPickupType& p, uint16_t t) { return p.type < t; });
        if (it == R.pickups.end() || it->type != u.type || w.has<ArsenalCrate>(e)) return;
        fresh.push_back({e, ArsenalCrate{uint16_t(it - R.pickups.begin()), 0}});
    });
    for (auto& [e, c] : fresh) w.add<ArsenalCrate>(e, c);   // after the walk: adding may move the pool
}

static bool take(Simulation& sim, GameCore& m, ArsenalHand& h, Entity hero, uint8_t player, const ArsenalPickupType& p) {
    const ArsenalRules& R = rulesOf(sim.world());
    World& w = sim.world();
    Unit& hu = w.get<Unit>(hero);
    const Real maxHp = m.stat(sim, hero, Stat::MaxHp);
    bool useful = p.money > Real{};
    if (p.heal > Real{} && hu.hp < maxHp) useful = true;
    if (p.weapon >= 0) {
        const int32_t have = h.ammo[size_t(p.weapon)];
        if (have >= 0 && have < R.weapons[size_t(p.weapon)].max) useful = true;
    }
    if (!useful) return false;   // full: the crate stays for later
    if (p.price > Real{}) {
        auto& eco = sideEconomy(w, player);
        if (eco.stock[size_t(R.money)] < p.price) {
            if (sim.tick() % std::max<uint32_t>(1, sim.tickRate()) == 0) sim.emit({kEvNotEnough, player, hero, kNullEntity, R.money, w.get<Transform>(hero).pos});
            return false;
        }
        m.addResource(sim, player, uint16_t(R.money), -p.price);
    }
    if (p.money > Real{}) m.addResource(sim, player, uint16_t(R.money), p.money);
    if (p.heal > Real{}) hu.hp = fxMin(maxHp, hu.hp + p.heal);
    if (p.weapon >= 0) {
        int32_t& have = h.ammo[size_t(p.weapon)];
        const bool fresh = have == 0;
        if (have >= 0) have = std::min(R.weapons[size_t(p.weapon)].max, have + p.ammo);
        if (fresh) h.current = p.weapon;   // a weapon you did not have goes into your hand
    }
    return true;
}

static void crates(Simulation& sim, GameCore& m, ArsenalStore& st) {
    const ArsenalRules& R = rulesOf(sim.world());
    World& w = sim.world();
    const uint32_t now = sim.tick();
    const auto& types = m.rules().types;
    // collectors: heroes on foot, heroes at the wheel (the car body collects)
    struct Taker { uint8_t player; Entity hero; Vec3 pos; Real radius; };
    std::vector<Taker> takers;
    for (size_t pl = 1; pl < st.hands.size(); ++pl) {
        const Entity hero = directControlHeroOf(sim, uint8_t(pl));
        if (!w.alive(hero) || w.get<Unit>(hero).hp <= Real{}) continue;
        Entity body = hero;
        if (drivingData(sim.world()) && drivingData(sim.world())->rules.enabled)
            if (const Entity car = drivingVehicleOf(sim, hero); car.valid()) body = car;
        if (!w.alive(body)) continue;
        Real radius = types[w.get<Unit>(body).type].radius;
        if (body != hero)   // a car collects with its whole length
            for (auto& v : drivingData(sim.world())->rules.vehicles) if (v.type == w.get<Unit>(body).type) radius = fxMax(radius, v.length / 2);
        takers.push_back({uint8_t(pl), hero, w.get<Transform>(body).pos, radius});
    }
    for (Entity ce : entitiesByIndex<ArsenalCrate>(w)) {   // ascending entity index, as the former list
        ArsenalCrate& c = w.get<ArsenalCrate>(ce);
        Unit& cu = w.get<Unit>(ce);
        if (c.respawnAt != 0) {
            if (c.respawnAt == UINT32_MAX || now < c.respawnAt) continue;
            c.respawnAt = 0;
            cu.flags = uint16_t(cu.flags & ~kUnitInCargo);
            sim.emit({kEvSpawned, w.get<Owner>(ce).player, ce, kNullEntity, int64_t(cu.type), w.get<Transform>(ce).pos});
        }
        const ArsenalPickupType& p = R.pickups[c.kind];
        const Vec3 cp = w.get<Transform>(ce).pos;
        for (auto& t : takers) {
            if (dist2D(t.pos, cp) > t.radius + types[cu.type].radius + R.pickupReach) continue;
            if (!take(sim, m, st.hands[t.player], t.hero, t.player, p)) continue;
            cu.flags |= kUnitInCargo;   // off the map until it comes back
            c.respawnAt = p.respawnTicks > 0 ? now + p.respawnTicks : UINT32_MAX;
            sim.emit({kEvItem, t.player, t.hero, ce, int64_t(c.kind), cp});
            break;
        }
    }
}

// ================================================================= firing

static Vec3 snap(Simulation& sim, GameCore& m, Entity hero, uint8_t player, Vec3 dir, Real range) {
    const DirectControlRules& tr = (*directControlRules(sim.world()));
    if (!tr.snapOn || tr.snapCos < Real::fromInt(-1)) return dir;
    World& w = sim.world();
    const Vec3 pos = w.get<Transform>(hero).pos;
    Entity best; Real bestD;
    m.state(sim).hash.query(pos, range + Real::fromInt(2), [&](Entity c) {
        if (c == hero || !w.alive(c)) return;
        const Unit* cu = w.tryGet<Unit>(c);
        const Owner* co = w.tryGet<Owner>(c);
        if (!cu || !co || cu->hp <= Real{} || (cu->flags & kUnitOffMap)) return;
        if (m.rules().types[cu->type].invulnerable || !m.hostile(sim, player, co->player)) return;
        const Vec3 cp = w.get<Transform>(c).pos;
        if (!m.isVisible(sim, player, cp)) return;
        Vec3 off = flat(cp - pos);
        const Real l = off.length();
        if (l <= Real{} || l > range || off.dot(dir) < tr.snapCos * l) return;
        if (!best.valid() || l < bestD || (l == bestD && c.index < best.index)) { best = c; bestD = l; }
    });
    if (!best.valid()) return dir;
    return fxNormalize(flat(w.get<Transform>(best).pos - pos));
}

static void hitscan(Simulation& sim, GameCore& m, Entity hero, uint8_t player, size_t weapon, Vec3 from, Vec3 dir, Real damage) {
    const ArsenalRules& R = rulesOf(sim.world());
    World& w = sim.world();
    const MapGrid& g = m.state(sim).grid;
    const UnitType& ht = m.rules().types[w.get<Unit>(hero).type];
    const WeaponDef& wd = ht.weapons[weapon];
    // walls: the first cell along the ray no ground unit can enter
    Real reach = wd.range;
    const Real step = Real::fromRatio(1, 8);
    for (Real d = step; d <= wd.range; d += step) {
        const Vec3 q = from + dir * d;
        if (!g.passable(g.cellX(q.x), g.cellY(q.z), kLayerGround)) { reach = d; break; }
    }
    Entity best; Real bestAlong;
    m.state(sim).hash.query(from + dir * (reach / 2), reach / 2 + Real::fromInt(2), [&](Entity c) {
        if (c == hero || !w.alive(c)) return;
        const Unit* cu = w.tryGet<Unit>(c);
        const Owner* co = w.tryGet<Owner>(c);
        if (!cu || !co || cu->hp <= Real{} || (cu->flags & kUnitOffMap)) return;
        const UnitType& ct = m.rules().types[cu->type];
        if (ct.invulnerable || !weaponTargetMatches(wd, ct.layer, ct.tags)) return;
        if (!m.hostile(sim, player, co->player) && !(R.hitsNeutral && co->player == 0)) return;
        const Vec3 off = flat(w.get<Transform>(c).pos - from);
        const Real along = off.dot(dir);
        if (along < Real{} || along > reach + ct.radius) return;
        const Real side2 = off.dot(off) - along * along;
        if (side2 > ct.radius * ct.radius) return;
        if (!best.valid() || along < bestAlong || (along == bestAlong && c.index < best.index)) { best = c; bestAlong = along; }
    });
    if (best.valid()) m.dealDamage(sim, best, damage, wd.damageType, hero, player, &wd);
}

static void fire(Simulation& sim, GameCore& m, ArsenalHand& h, Entity hero, uint8_t player) {
    const ArsenalRules& R = rulesOf(sim.world());
    World& w = sim.world();
    const DirectControlRules* td = directControlRules(sim.world());
    const DirectControlPilot& pilot = sideOf<DirectControlPilot>(sim.world(), player);
    bool trigger = pilot.input.fire || (pilot.input.aim && td->aimFires);
    if (R.aimWindup) {   // rule arsenal.aimWindup: a quarter second with the weapon raised before the first shot
    // Saved first-shot windup: a tap is queued, sustained fire keeps its normal cadence.
    if(size_t(h.current)<R.weapons.size()&&R.weapons[size_t(h.current)].windup){
        const bool aiming=pilot.input.aim||pilot.input.fire;
        if(aiming&&(!h.aimActive||h.aimSlot!=h.current)){
            h.aimUntil=sim.tick()+std::max<uint32_t>(1,(sim.tickRate()+3)/4);
            h.aimSlot=h.current;
        }
        if(trigger&&!h.aimTrigger)h.aimPending=true;
        h.aimTrigger=trigger;h.aimActive=aiming;
        trigger=trigger||h.aimPending;
        if(trigger&&sim.tick()<h.aimUntil)return;
        if(trigger&&sim.tick()>=h.readyAt&&h.preciseRemaining <= Real{})h.aimPending=false;
    }
    }
    if (!trigger || sim.tick() < h.readyAt || h.preciseRemaining > Real{}) return;
    if (size_t(h.current) >= h.ammo.size() || h.ammo[size_t(h.current)] == 0) { fallBack(h); return; }
    Unit& u = w.get<Unit>(hero);
    if (u.flags & (kUnitDisabled | kUnitInHand)) return;
    if (auto* b = w.tryGet<Buffs>(hero); b && b->stunUntil > sim.tick()) return;
    const ArsenalWeapon& aw = R.weapons[size_t(h.current)];
    const int16_t wi = aw.index[u.type];
    if (wi < 0) return;
    const UnitType& t = m.rules().types[u.type];
    const WeaponDef& wd = t.weapons[size_t(wi)];
    const Vec3 pos = w.get<Transform>(hero).pos;
    Vec3 dir = pilot.input.aim ? dirOf(pilot.input.aimAngle) : u.facing;
    dir = fxNormalize(flat(dir));
    if (dir.lengthSq() == Real{}) dir = {Real{}, Real{}, kOne};
    const Real range = wd.range + m.stat(sim, hero, Stat::Range);
    dir = snap(sim, m, hero, player, dir, range);
    u.facing = dir;
    const Real atkSpeed = fxMax(m.stat(sim, hero, Stat::AttackSpeed), Real::fromRatio(1, 10));
    const bool precise = wd.preciseCooldown && R.preciseCadence;
    const bool held = pilot.input.fire || (pilot.input.aim && td->aimFires);
    const uint32_t budget = precise && held ? lib::mechanics::kMaxCadenceShotsPerTick : 1;
    const size_t slot = size_t(h.current);
    for (uint32_t shot = 0; shot < budget && h.ammo[slot] != 0 &&
         (!precise || lib::mechanics::cadenceReady(h.preciseRemaining)); ++shot) {
    if (precise) {
        h.preciseRemaining = lib::mechanics::acceptCadenceShot(h.preciseRemaining, wd.cooldown, true);
        h.readyAt = sim.tick() + 1;
    } else {
        const int64_t cd = ((wd.cooldown / atkSpeed) * int64_t(sim.tickRate())).toInt();
        h.readyAt = sim.tick() + uint32_t(std::max<int64_t>(1, cd));
        h.preciseRemaining = Real{};
    }
    if (h.ammo[slot] > 0) --h.ammo[slot];
    const Real damage = wd.damage * m.stat(sim, hero, Stat::Damage);
    sim.emit({kEvAttack, player, hero, kNullEntity, int64_t(wi), pos + dir * (t.radius + Real::fromRatio(15, 100))});   // at the muzzle: the flash and the sound
    const int32_t base = directControlAngleOf(dir);
    for (int k = 0; k < aw.pellets; ++k) {
        int32_t angle = base;
        if (aw.pellets > 1) angle += int32_t(q16((aw.spread * (2 * k - (aw.pellets - 1)) / (2 * (aw.pellets - 1)))));   // even fan
        const Vec3 d = dirOf(angle);
        if (wd.projectileSpeed <= Real{}) { hitscan(sim, m, hero, player, size_t(wi), pos, d, damage); continue; }
        Projectile pr;
        pr.source = hero; pr.owner = player; pr.speed = wd.projectileSpeed;
        pr.damage = damage; pr.splash = wd.splash; pr.damageType = wd.damageType;
        pr.layers = uint8_t(wd.targets | kLayerFreeFire | (R.hitsNeutral ? kLayerHitsNeutral : 0));
        pr.sourceType = u.type; pr.weapon = int8_t(wi);
        const Vec3 start = m.lift(sim, pos, Real::fromRatio(6, 10));
        pr.aim = wd.flight.enabled ? start + d * range : m.lift(sim, pos + d * range, Real::fromRatio(4, 10));   // no program: lands at full range (grenade)
        m.initProjectileProgram(sim, pr, start);
        Entity p = w.create();
        w.add<Transform>(p, Transform{start, start, Real{}});
        w.add<Projectile>(p, pr);
        w.add<Owner>(p, Owner{player});
    }
    }
    if (h.ammo[slot] == 0) fallBack(h);
}

// ================================================================= per tick

void tickArsenal(Simulation& sim, GameCore& m) {
    const ArsenalRules& R = rulesOf(sim.world());
    auto* st = arsenalStore(sim);
    if (!st) return;
    World& w = sim.world();
    if (sim.tick() % std::max<uint32_t>(1, sim.tickRate()) == 0) adoptCrates(sim, *st);   // crates spawned by scripts
    for (size_t pl = 1; pl < st->hands.size(); ++pl) {
        ArsenalHand& h = st->hands[pl];
        const Entity hero = directControlHeroOf(sim, uint8_t(pl));
        if (!w.alive(hero) || w.get<Unit>(hero).hp <= Real{}) continue;
        if (hero != h.hero || h.ammo.empty()) loadout(sim, m, h, hero, uint8_t(pl), h.hero.valid());   // a new hero: respawned
    }
    crates(sim, m, *st);
    for (size_t pl = 1; pl < st->hands.size(); ++pl) {
        ArsenalHand& h = st->hands[pl];
        const Entity hero = h.hero;
        if (!w.alive(hero) || w.get<Unit>(hero).hp <= Real{} || hero != directControlHeroOf(sim, uint8_t(pl))) continue;
        if (auto* c = w.tryGet<Combat>(hero)) { c->target = kNullEntity; c->autoTarget = false; }   // the hand fires, not the unit's weapon system
        if (R.preciseCadence) {
            const Real speed = fxMax(m.stat(sim, hero, Stat::AttackSpeed), Real::fromRatio(1, 10));
            h.preciseRemaining = lib::mechanics::advanceWeaponCadence(h.preciseRemaining, sim.dt() * speed, true);
        }
        if (!drivingData(sim.world()) || !drivingIsDriving(sim, hero))
            fire(sim, m, h, hero, uint8_t(pl)); // at the wheel the fire button is the handbrake
        if (R.preciseCadence) h.preciseRemaining = lib::mechanics::finishWeaponCadence(h.preciseRemaining);
    }
}

void arsenalNeutralKill(Simulation& sim, GameCore& m, Entity victim, uint8_t killer) {
    const ArsenalRules& R = rulesOf(sim.world());
    if (!arsenalRules(sim.world()) || !R.payNeutral || killer == 0 || killer == kHostileNeutral) return;
    m.payUnitBounty(sim, victim, killer);
}

} // namespace aiverse::game
