// Boss encounters at run time (rules "encounters", Encounters.h): parsing into the boss-encounters library
// definitions, unit discovery, boss brains, mob behaviour -> unit orders, telegraph resolution -> damage + statuses,
// the encounter schedule, hashing and saving. Integer / Fixed maths only; loops in entity order or sorted vectors.
#include "Encounters.h"
#include "EncounterCastArchive.h"
#include "engine/mechanics/EncounterPacing.h"
#include "Systems.h"
#include "engine/mechanics/EncounterPersistence.h"
#include "../core/Archive.h"
#include "../core/FixedMath.h"
#include <algorithm>
#include <stdexcept>
#include <limits>

namespace aiverse::game {
using namespace detail;

namespace {

[[noreturn]] void fail(const std::string& where, const std::string& what) { throw std::runtime_error(where + ": " + what); }

uint32_t ticksOf(Real s, uint32_t rate) { return s <= Real{} ? 0 : uint32_t(((s * int64_t(rate)) + kHalf).floorInt()); }
Real nonNeg(const Json& j, const char* key, Real def, const std::string& where) {
    Real v = j.getFx(key, def);
    if (v < Real{}) fail(where + "." + key, "must not be negative");
    return v;
}
uint32_t secs(const Json& j, const char* key, uint32_t defTicks, uint32_t rate, const std::string& where, uint32_t maxTicks = 36000) {
    if (!j.has(key)) return defTicks;
    uint32_t t = ticksOf(nonNeg(j, key, Real{}, where), rate);
    if (t > maxTicks) fail(where + "." + key, "too long");
    return t;
}
// multiplier (1 = unchanged) -> milli
int64_t milliOf(const Json& j, const char* key, int64_t def, const std::string& where, int64_t high = 100000) {
    if (!j.has(key)) return def;
    int64_t v = (nonNeg(j, key, Real{}, where) * 1000 + kHalf).floorInt();
    if (v > high) fail(where + "." + key, "too large");
    return v;
}
int typeIdx(const Rules& r, const std::string& id, const std::string& where) {
    int t = r.findType(id);
    if (t < 0) fail(where, "unknown unit type '" + id + "'");
    return t;
}
int statusIdx(const Rules& r, const std::string& id, const std::string& where) {
    int s = r.findStatus(id);
    if (s < 0 || size_t(s) >= r.userStatuses) fail(where, "unknown status '" + id + "' (rules \"statuses\")");
    return s;
}
Vec2 forwardOf(Real turns) { return {fxSinTurns(turns), fxCosTurns(turns)}; }
Real yawOf(Vec3 facing) { return (facing.x == Real{} && facing.z == Real{}) ? Real{} : fxAtan2Turns(facing.x, facing.z); }
int64_t idOf(Entity e) { return int64_t(e.packed()) + 1; }
Entity entityOf(int64_t id) { return id > 0 ? Entity::fromPacked(uint64_t(id - 1)) : kNullEntity; }
bool liveUnit(World& w, Entity e) {
    if (!w.alive(e)) return false;
    auto* u = w.tryGet<Unit>(e);
    return u && u->hp > Real{} && !(u->flags & kUnitOffMap);
}
Real areaExtent(const lg::TelegraphDef& d) {
    Real off = fxAbs(d.offset.x) + fxAbs(d.offset.y);
    return (d.area.shape == lg::AreaShape::Line ? d.area.length : d.area.radius) + off;
}

// ---- persistence of the store (save + hash use the same bytes)
// The boss / add / mob components in packed-handle order (the former sorted store lists): count, then the packed
// entity and the fields of each. Loading replaces all of them.
template <class T, class Fn> void ioUnits(Archive& a, World& w, Fn&& fields) {
    if (a.writing()) {
        const auto list = entitiesByPacked<T>(w);
        uint32_t n = uint32_t(list.size());
        a(n);
        for (Entity e : list) { uint64_t key = e.packed(); a(key); fields(w.get<T>(e)); }
        return;
    }
    for (Entity e : entitiesByPacked<T>(w)) w.remove<T>(e);
    uint32_t n = 0;
    a(n);
    for (uint32_t i = 0; i < n && a.ok(); ++i) {
        uint64_t key = 0;
        a(key);
        T c{};
        fields(c);
        const Entity e = Entity::fromPacked(key);
        if (!a.ok() || !w.alive(e) || w.has<T>(e)) { a.fail(); return; }
        w.add<T>(e, std::move(c));
    }
}

void ioStore(Archive& a, World& w, EncounterStore& s) {
    using lg::io;
    ioUnits<EncBossState>(a, w, [&](EncBossState& b) { io(a, b.brain); a(b.target, b.participant, b.window, b.engaged, b.defeated, b.damageMilli, b.speedMilli, b.goal); });
    ioUnits<EncAdd>(a, w, [&](EncAdd& x) { a(x.boss, x.phase, x.wave); });
    ioUnits<EncMobState>(a, w, [&](EncMobState& m) { io(a, m.brain); a(m.priority, m.home, m.goal, m.order, m.readyAt); });
    auto& casts = *w.resource<EncounterCasts>();
    ioEncounterCasts(a, casts, encounterConfig(w)->rules.attacks.size());
    a(s.nextCast);
    if (!a.writing() && (!a.ok() || s.nextCast <= 0 ||
        (!casts.order.empty() && s.nextCast <= casts.world.get<EncCast>(casts.order.back()).t.id))) {
        a.fail();
        return;
    }
    io(a, s.schedule);
}

} // namespace


// ================================================================= data

EncounterRules parseEncounters(const Json& j, const Rules& rules, uint32_t rate) {
    EncounterRules R;
    if (!j.isObject()) return R;
    R.enabled = true;
    if (j.has("wavePacing")) {
        const auto& p=j["wavePacing"];
        if (!p.isObject() || p.size()!=1 || !p["maxRestTicks"].isNumber()) fail("encounters.wavePacing","expected maxRestTicks");
        const auto n=p.getInt("maxRestTicks");
        if (n<1 || n>lg::waveRestMaxTicks || p["maxRestTicks"].fx()!=Real::fromInt(n))
            fail("encounters.wavePacing.maxRestTicks","expected integer 1..36000");
        R.maxWaveRestTicks=static_cast<uint32_t>(n);
    }
    if (rate == 0) rate = 20;
    const size_t ntypes = rules.types.size();
    R.bossOfType.assign(ntypes, -1);
    R.mobOfType.assign(ntypes, -1);

    // ---- attacks
    for (auto& [id, a] : j["attacks"].members()) {
        const std::string w = "encounters.attacks." + id;
        if (!a.isObject()) fail(w, "expected an object");
        EncAttack ea; ea.id = id;
        lg::TelegraphDef d; d.id = int64_t(R.attacks.size()) + 1;
        const std::string shape = a.getStr("shape", "");
        if (shape == "circle") d.area.shape = lg::AreaShape::Circle;
        else if (shape == "cone") d.area.shape = lg::AreaShape::Cone;
        else if (shape == "line") d.area.shape = lg::AreaShape::Line;
        else if (shape == "ring") d.area.shape = lg::AreaShape::Ring;
        else fail(w + ".shape", "circle, cone, line or ring");
        auto positive = [&](const char* key, Real def) {
            Real v = nonNeg(a, key, def, w);
            if (v <= Real{}) fail(w + "." + key, "must be positive (" + shape + ")");
            return v;
        };
        if (d.area.shape == lg::AreaShape::Line) {
            d.area.length = positive("length", Real::fromInt(6));
            d.area.halfWidth = positive("width", Real::fromInt(2)) / 2;
        } else {
            d.area.radius = positive("radius", Real::fromInt(3));
        }
        if (d.area.shape == lg::AreaShape::Ring) d.area.inner = nonNeg(a, "inner", d.area.radius / 2, w);
        if (d.area.shape == lg::AreaShape::Cone) {
            Real deg = nonNeg(a, "angle", Real::fromInt(90), w);
            if (deg <= Real{} || deg > Real::fromInt(360)) fail(w + ".angle", "0 < angle <= 360 degrees (full opening)");
            d.area.halfAngle = deg / 720;
        }
        const std::string anchor = a.getStr("anchor", "source");
        if (anchor == "aim") d.anchor = lg::AreaAnchor::Aim;
        else if (anchor != "source") fail(w + ".anchor", "'source' (at the caster, facing the aim) or 'aim' (centred on the aimed point)");
        if (const Json& o = a["offset"]; o.isArray()) {
            if (o.size() != 2) fail(w + ".offset", "expected [right, forward]");
            d.offset = {o[0].fx(), o[1].fx()};
        }
        d.windup = secs(a, "windup", ticksOf(Real::fromRatio(3, 4), rate), rate, w);
        d.active = std::max<uint32_t>(1, secs(a, "active", 1, rate, w));
        d.recovery = secs(a, "recovery", ticksOf(Real::fromRatio(1, 2), rate), rate, w);
        d.interval = secs(a, "interval", 0, rate, w);
        d.cooldown = secs(a, "cooldown", 0, rate, w);
        const Real dmg = nonNeg(a, "damage", Real{}, w);
        d.damage = (dmg * 1000).floorInt();                      // milli damage: hits keep fractions
        d.damageMin = (nonNeg(a, "damageMin", dmg, w) * 1000).floorInt();
        if (d.damageMin > d.damage) fail(w + ".damageMin", "must not exceed damage");
        d.falloff = a.getBool("falloff", false);
        d.oncePerTarget = a.getBool("oncePerTarget", true);
        d.trackAim = a.getBool("trackAim", false);
        d.sweep = a.getBool("sweep", false);
        d.cancelOnSourceDeath = a.getBool("cancelOnDeath", true);
        d.friendlyFire = a.getBool("friendlyFire", false);
        d.minRange = nonNeg(a, "minRange", Real{}, w);
        d.maxRange = nonNeg(a, "maxRange", Real{}, w);
        if (d.interval > d.active) fail(w + ".interval", "must not exceed active");
        if (d.sweep && d.area.shape != lg::AreaShape::Line) fail(w + ".sweep", "only line attacks sweep");
        if (d.maxRange > Real{} && d.minRange > d.maxRange) fail(w + ".minRange", "above maxRange");
        const Real statusDur = nonNeg(a, "statusDuration", Real::fromInt(2), w);
        for (auto& s : a["statuses"].items()) {
            EncStatusHit h;
            if (s.isString()) { h.status = int16_t(statusIdx(rules, s.str(), w + ".statuses")); h.duration = statusDur; }
            else if (s.isObject()) { h.status = int16_t(statusIdx(rules, s.getStr("status", ""), w + ".statuses")); h.duration = nonNeg(s, "duration", statusDur, w + ".statuses"); }
            else fail(w + ".statuses", "status id or {\"status\": id, \"duration\": seconds}");
            ea.statuses.push_back(h);
        }
        if (ea.statuses.size() > lg::kTelegraphMaxStatuses) fail(w + ".statuses", "too many");
        for (size_t k = 0; k < ea.statuses.size(); ++k) d.statuses.push_back(int64_t(k) + 1);   // per-attack slot ids (the hit reports them)
        if (a.has("damageType")) {
            const std::string dt = a.getStr("damageType", "");
            auto it = std::find(rules.damageTypes.begin(), rules.damageTypes.end(), dt);
            if (it == rules.damageTypes.end()) fail(w + ".damageType", "unknown damage type '" + dt + "'");
            ea.damageType = uint16_t(it - rules.damageTypes.begin());
        }
        ea.ability = a.getStr("ability", "");
        ea.decal = a.getBool("decal", true);
        ea.reach = d.maxRange > Real{} ? d.maxRange : areaExtent(d);
        if (!lg::valid(d)) fail(w, "invalid attack (sizes, ranges or times out of bounds)");
        R.telegraphs[d.id] = d;
        R.attacks.push_back(std::move(ea));
    }
    auto attackRef = [&](const std::string& id, const std::string& where) {
        int k = R.findAttack(id);
        if (k < 0) fail(where, "unknown attack '" + id + "' (encounters.attacks)");
        return int64_t(k) + 1;
    };

    // ---- bosses (by unit type)
    for (auto& [tid, b] : j["bosses"].members()) {
        const std::string w = "encounters.bosses." + tid;
        if (!b.isObject()) fail(w, "expected an object");
        if (R.attacks.empty()) fail(w, "bosses need encounters.attacks");
        EncBossDef ed; ed.type = uint16_t(typeIdx(rules, tid, w));
        if (rules.types[ed.type].structure) fail(w, "a boss must be a mobile unit");
        ed.engage = nonNeg(b, "engageRange", ed.engage, w);
        ed.lose = fxMax(ed.engage, nonNeg(b, "loseRange", fxMax(ed.lose, ed.engage), w));
        ed.approach = nonNeg(b, "approach", ed.approach, w);
        ed.weaponDamage = b.getBool("weaponDamage", true);
        for (auto& s : b["immune"].items()) ed.immune.push_back(int16_t(statusIdx(rules, s.str(), w + ".immune")));
        std::sort(ed.immune.begin(), ed.immune.end());
        lg::BossDef bd; bd.id = int64_t(ed.type) + 1;
        bd.archetype = uint8_t(std::clamp<int64_t>(b.getInt("archetype", 0), 0, 8));
        const Json& phases = b["phases"];
        if (!phases.isArray() || phases.size() == 0) fail(w + ".phases", "list at least one phase");
        if (phases.size() > lg::kBossMaxPhases) fail(w + ".phases", "at most 16 phases");
        for (size_t i = 0; i < phases.size(); ++i) {
            const Json& p = phases[i];
            const std::string pw = w + ".phases[" + std::to_string(i) + "]";
            lg::BossPhaseDef pd; pd.id = int64_t(i) + 1;
            pd.hpBelowMilli = milliOf(p, "hpBelow", 1000, pw, 1000);
            pd.afterTicks = secs(p, "after", 0, rate, pw, 3600000);
            if (i > 0 && pd.hpBelowMilli >= 1000 && pd.afterTicks == 0) fail(pw, "needs \"hpBelow\" < 1 or \"after\" seconds");
            pd.damageMilli = milliOf(p, "damage", 1000, pw);
            pd.speedMilli = milliOf(p, "speed", 1000, pw);
            pd.cooldownMilli = milliOf(p, "cooldown", 1000, pw);
            if (pd.speedMilli != 1000) R.speedMods = true;
            pd.globalCooldown = secs(p, "globalCooldown", 0, rate, pw);
            pd.transitionTicks = secs(p, "transition", 0, rate, pw);
            const std::string mode = p.getStr("mode", "byRange");
            if (mode == "byRange") pd.mode = lg::PatternMode::ByRange;
            else if (mode == "sequence") pd.mode = lg::PatternMode::Sequence;
            else if (mode == "weighted") pd.mode = lg::PatternMode::Weighted;
            else fail(pw + ".mode", "byRange, sequence or weighted");
            for (auto& e : p["pattern"].items()) {
                lg::BossPatternEntry pe;
                if (e.isString()) pe.attack = attackRef(e.str(), pw + ".pattern");
                else {
                    pe.attack = attackRef(e.getStr("attack", ""), pw + ".pattern");
                    if (e.has("alternate")) pe.alternate = attackRef(e.getStr("alternate", ""), pw + ".pattern");
                    pe.minRange = nonNeg(e, "minRange", Real{}, pw + ".pattern");
                    pe.maxRange = nonNeg(e, "maxRange", Real{}, pw + ".pattern");
                    pe.weight = uint32_t(std::clamp<int64_t>(e.getInt("weight", 1), 1, 1000000));
                }
                pd.pattern.push_back(pe);
            }
            if (pd.pattern.size() > lg::kBossMaxPattern) fail(pw + ".pattern", "at most 32 entries");
            for (auto& a : p["adds"].items()) {
                const std::string aw = pw + ".adds";
                lg::AddWaveDef wd;
                wd.unit = int64_t(typeIdx(rules, a.getStr("unit", ""), aw)) + 1;
                wd.count = uint32_t(std::clamp<int64_t>(a.getInt("count", 1), 1, 256));
                wd.maxAlive = uint32_t(std::clamp<int64_t>(a.getInt("maxAlive", 0), 0, 4096));
                wd.every = secs(a, "every", 0, rate, aw, 3600000);
                wd.minRadius = nonNeg(a, "minRadius", wd.minRadius, aw);
                wd.maxRadius = fxMax(wd.minRadius, nonNeg(a, "maxRadius", fxMax(wd.maxRadius, wd.minRadius), aw));
                pd.adds.push_back(wd);
            }
            if (pd.adds.size() > lg::kBossMaxAdds) fail(pw + ".adds", "at most 8 waves");
            bd.phases.push_back(std::move(pd));
        }
        if (const Json& e = b["enrage"]; e.isObject()) {
            const std::string ew = w + ".enrage";
            bd.enrage.afterTicks = secs(e, "after", 0, rate, ew, 3600000);
            bd.enrage.hpBelowMilli = milliOf(e, "hpBelow", 0, ew, 1000);
            bd.enrage.damageMilli = milliOf(e, "damage", 1000, ew);
            bd.enrage.speedMilli = milliOf(e, "speed", 1000, ew);
            bd.enrage.cooldownMilli = milliOf(e, "cooldown", 1000, ew);
            if (bd.enrage.speedMilli != 1000) R.speedMods = true;
        }
        if (!lg::valid(bd, R.telegraphs)) fail(w, "invalid boss (phases, ranges or multipliers out of bounds)");
        if (ed.weaponDamage) {
            bool scaled = bd.enrage.damageMilli != 1000;
            for (auto& pd : bd.phases) scaled = scaled || pd.damageMilli != 1000;
            if (scaled) R.damageMods = true;
        }
        R.bossOfType[ed.type] = int16_t(R.bosses.size());
        R.bossSet[bd.id] = std::move(bd);
        R.bosses.push_back(std::move(ed));
    }

    // ---- mobs (by unit type)
    auto tagsOf = [&](const Json& list, const std::string& where) {
        uint64_t mask = 0;
        if (!list.isArray()) fail(where, "expected a list of unit type tags");
        for (auto& t : list.items()) {
            const uint64_t bit = rules.tagMask(t.str());
            if (!bit) fail(where, "unknown tag '" + t.str() + "' (no unit type has it)");
            mask |= bit;
        }
        return mask;
    };
    const uint64_t preferAll = j.has("preferTags") ? tagsOf(j["preferTags"], "encounters.preferTags") : 0;
    const Real preferRangeAll = nonNeg(j, "preferRange", Real{}, "encounters");
    for (auto& [tid, m] : j["mobs"].members()) {
        const std::string w = "encounters.mobs." + tid;
        if (!m.isObject()) fail(w, "expected an object");
        EncMobDef md; md.type = uint16_t(typeIdx(rules, tid, w));
        if (rules.types[md.type].structure) fail(w, "a mob must be a mobile unit");
        auto& c = md.cfg;
        c.aggroRange = nonNeg(m, "aggroRange", c.aggroRange, w);
        c.loseRange = nonNeg(m, "loseRange", fxMax(c.loseRange, c.aggroRange), w);
        if (c.loseRange < c.aggroRange) fail(w + ".loseRange", "must be at least aggroRange");
        c.stopDistance = nonNeg(m, "stopDistance", c.stopDistance, w);
        c.switchMargin = nonNeg(m, "switchMargin", c.switchMargin, w);
        c.wanderMin = nonNeg(m, "wanderMin", c.wanderMin, w);
        c.wanderMax = nonNeg(m, "wanderMax", fxMax(c.wanderMax, c.wanderMin), w);
        if (c.wanderMax < c.wanderMin) fail(w + ".wanderMax", "must be at least wanderMin");
        c.arriveRadius = nonNeg(m, "arriveRadius", c.arriveRadius, w);
        if (c.arriveRadius <= Real{}) fail(w + ".arriveRadius", "must be positive");
        c.leashRadius = nonNeg(m, "leash", Real{}, w);
        c.wanderDelay = secs(m, "wanderDelay", ticksOf(Real::fromInt(1), rate), rate, w);
        c.wanderLegTicks = std::max<uint32_t>(1, secs(m, "wanderLeg", ticksOf(Real::fromInt(5), rate), rate, w));
        c.wanderAttempts = uint32_t(std::clamp<int64_t>(m.getInt("wanderAttempts", 10), 1, 32));
        c.fleeBelowMilli = milliOf(m, "fleeBelow", 0, w, 1000);
        c.fleeRecoverMilli = milliOf(m, "fleeRecover", c.fleeBelowMilli, w, 1000);
        if (c.fleeRecoverMilli < c.fleeBelowMilli) fail(w + ".fleeRecover", "must be at least fleeBelow");
        c.fleeRange = nonNeg(m, "fleeRange", c.fleeRange, w);
        c.fleeTicks = secs(m, "fleeTime", ticksOf(Real::fromInt(3), rate), rate, w);
        c.wander = m.getBool("wander", true);
        c.spacingMilli = std::max<int64_t>(1, milliOf(m, "spacing", c.spacingMilli, w, 10000));
        c.correctionMilli = milliOf(m, "correction", c.correctionMilli, w, 1000);
        c.lookAhead = nonNeg(m, "lookAhead", c.lookAhead, w);
        c.maxNeighbours = uint32_t(std::clamp<int64_t>(m.getInt("neighbours", c.maxNeighbours), 0, int64_t(lg::kMobMaxNeighbours)));
        if (m.has("attack")) md.attack = int16_t(attackRef(m.getStr("attack", ""), w + ".attack") - 1);
        md.think = std::max<uint32_t>(1, secs(m, "think", ticksOf(Real::fromRatio(1, 5), rate), rate, w));
        md.flowDistance = nonNeg(m, "flowDistance", md.flowDistance, w);
        md.preferTags = m.has("preferTags") ? tagsOf(m["preferTags"], w + ".preferTags") : preferAll;
        md.preferRange = nonNeg(m, "preferRange", preferRangeAll, w);
        R.preferAny |= md.preferTags;
        if (!lg::valid(c)) fail(w, "invalid behaviour (ranges or times out of bounds)");
        R.mobOfType[md.type] = int16_t(R.mobs.size());
        R.mobs.push_back(md);
    }

    // ---- schedule
    if (const Json& s = j["schedule"]; s.isObject()) {
        const std::string w = "encounters.schedule";
        auto& d = R.schedule;
        d.personal = s.getBool("personal", true);
        d.rotation = s.getBool("rotation", false);
        d.archetypes = uint8_t(std::clamp<int64_t>(s.getInt("archetypes", 0), 0, 8));
        if (d.rotation && d.archetypes == 0) fail(w + ".archetypes", "rotation needs 1..8 archetypes");
        if (const Json& sd = s["spawnDistance"]; sd.isArray()) {
            if (sd.size() != 2) fail(w + ".spawnDistance", "expected [min, max]");
            R.spawnMin = sd[0].fx(); R.spawnMax = sd[1].fx();
            if (R.spawnMin < Real{} || R.spawnMax < R.spawnMin) fail(w + ".spawnDistance", "0 <= min <= max");
        }
        const Json& wins = s["windows"];
        if (wins.size() > lg::kScheduleMaxWindows) fail(w + ".windows", "at most 64 windows");
        for (size_t i = 0; i < wins.size(); ++i) {
            const Json& x = wins[i];
            const std::string ww = w + ".windows[" + std::to_string(i) + "]";
            lg::EncounterWindowDef wd; wd.id = int64_t(i) + 1;
            wd.start = secs(x, "start", 0, rate, ww, 3600000);
            wd.end = secs(x, "end", 0, rate, ww, 3600000);
            if (wd.end <= wd.start) fail(ww + ".end", "must be after start");
            if (!d.windows.empty() && wd.start < d.windows.back().start) fail(ww + ".start", "windows must be in start order");
            wd.breather = secs(x, "breather", 0, rate, ww, 3600000);
            wd.excludePrevious = x.getBool("excludePrevious", false);
            wd.pauseWaves = x.getBool("pauseWaves", true);
            for (auto& v : x["variants"].items()) {
                lg::BossVariant bv;
                const std::string bid = v.isString() ? v.str() : v.getStr("boss", "");
                const int t = typeIdx(R.bosses.empty() ? rules : rules, bid, ww + ".variants");
                if (R.bossOfType[size_t(t)] < 0) fail(ww + ".variants", "'" + bid + "' is not in encounters.bosses");
                bv.boss = int64_t(t) + 1;
                bv.archetype = R.bossSet.at(bv.boss).archetype;
                if (v.isObject()) {
                    bv.weight = uint32_t(std::clamp<int64_t>(v.getInt("weight", 1), 1, 1000000));
                    bv.archetype = uint8_t(std::clamp<int64_t>(v.getInt("archetype", bv.archetype), 0, 8));
                }
                if (d.rotation && bv.archetype > d.archetypes) fail(ww + ".variants", "archetype above schedule.archetypes");
                wd.variants.push_back(bv);
            }
            if (wd.variants.empty()) fail(ww + ".variants", "list at least one boss");
            d.windows.push_back(std::move(wd));
        }
        if (!lg::valid(d)) fail(w, "invalid schedule");
    }
    for (auto& a : R.attacks)
        if (!a.ability.empty()) {
            bool any = false;
            for (auto& t : rules.types) for (auto& ab : t.abilities) if (ab.id == a.ability) any = true;
            if (!any) fail("encounters.attacks." + a.id + ".ability", "no unit type has an ability '" + a.ability + "'");
        }
    return R;
}

// ================================================================= setup / state

namespace {
const EncounterConfig kNoEncounters{};
const EncounterConfig& rulesOf(const World& w) { const EncounterConfig* r = encounterConfig(w); return r ? *r : kNoEncounters; }
} // namespace
static Entity anchorOf(Simulation& sim, GameCore& m, uint8_t player);
static Entity nearestHostile(Simulation& sim, GameCore& m, Entity self, Real range);
static bool castBusy(const EncounterConfig& EC, const EncounterCasts& casts, uint64_t caster, uint32_t tick, bool* locked, uint64_t* target);
static void discover(Simulation& sim, EncounterStore& /*st*/);
static void tickSchedule(Simulation& sim, GameCore& m, EncounterStore& st);
static void spawnAdds(Simulation& sim, GameCore& m, EncounterStore& st, Entity boss, EncBossState& b, const lg::BossEvent& ev);
static void tickBoss(Simulation& sim, GameCore& m, EncounterStore& st, Entity e, EncBossState& b);
static void order(Simulation& sim, GameCore& m, Entity e, EncMobState& ms, uint8_t kind, Vec3 goal, Entity target, bool flow);
static void tickMob(Simulation& sim, GameCore& m, Entity e, EncMobState& ms, const EncMobDef& d);
static void tickCasts(Simulation& sim, GameCore& m, EncounterCasts& casts);

const EncounterConfig* encounterConfig(const World& w) { return w.resourceConst<EncounterConfig>(); }
bool encDrives(const World& w, uint8_t owner, uint16_t type) {
    const EncounterConfig* ec = encounterConfig(w);
    return ec && type < ec->rules.mobOfType.size() && (ec->rules.bossOfType[type] >= 0 || ec->rules.mobOfType[type] >= 0) && encMonsterPlayer(w, owner);
}
EncStatusKind encStatusKind(const World& w, int status) {
    const EncounterConfig* ec = encounterConfig(w);
    return ec && status >= 0 && size_t(status) < ec->statusKinds.size() ? ec->statusKinds[size_t(status)] : EncStatusKind::Other;
}
EncounterStore* encounterStore(Simulation& sim) { return encounterConfig(sim.world()) ? sim.world().resource<EncounterStore>() : nullptr; }

// Hostile creeps (owner 255) are always monsters: no computer player owns them.
bool encMonsterPlayer(const World& w, uint8_t slot) {
    const EncounterConfig& EC = rulesOf(w); return slot == kHostileNeutral || std::binary_search(EC.monsters.begin(), EC.monsters.end(), slot); }

int64_t encTeamKey(Simulation& sim, GameCore& m, uint8_t owner) {
    if (owner == 0) return 0;                       // passive neutral: unaffiliated
    if (owner == kHostileNeutral) return 256;       // creeps: one side of their own (never hit each other)
    return int64_t(m.teamOf(sim, owner));
}

void setupEncounters(Simulation& sim, GameCore& m, const Json& rulesJson, const Json& map) {
    World& w = sim.world();
    EncounterConfig EC;
    EC.rules = parseEncounters(rulesJson["encounters"], m.rules(), sim.tickRate());
    if (!EC.rules.enabled) { w.eraseResource<EncounterConfig>(); w.eraseResource<EncounterStore>(); w.eraseResource<EncounterCasts>(); w.eraseResource<EncPreferred>(); return; }
    if (m.state(sim).grid.surf) throw std::runtime_error("encounters: planet maps are not supported (flat maps only)");
    const Rules& r = m.rules();
    EC.statusKinds.assign(r.statuses.size(), EncStatusKind::Other);
    for (size_t i = 0; i < r.statuses.size(); ++i) {
        const StatusDef& s = r.statuses[i];
        EncStatusKind k = EncStatusKind::Other;
        if (s.flags & kStStun) k = EncStatusKind::Stun;
        else if (s.flags & kStRoot) k = EncStatusKind::Root;
        else if (s.tickAmount > Real{}) k = EncStatusKind::Burn;
        else for (auto& md : s.mods) if (md.stat == Stat::Speed && (md.mul < kOne || md.add < Real{})) k = EncStatusKind::Slow;
        EC.statusKinds[i] = k;
    }
    EC.monsters.clear();
    const Json& players = map["players"];
    for (size_t p = 0; p < players.size() && p < 255; ++p)
        if (players[p].getBool("monsters", false)) EC.monsters.push_back(uint8_t(p + 1));
    w.setResource<EncounterConfig>(EC);
    w.setResource<EncPreferred>();
    sim.world().setResource<EncounterStore>();
    sim.world().setResource<EncounterCasts>();
    if (EC.rules.maxWaveRestTicks) {
        sim.registerPersistentResource<lg::WavePacingState>("game.encounter.wave-pacing",1);
        sim.world().setResource<lg::WavePacingState>(lg::WavePacingState{EC.rules.maxWaveRestTicks,{}});
        sim.addPersistentLoadValidator("game.encounter.wave-pacing.config",
            [max=EC.rules.maxWaveRestTicks](const World& world,std::string& reason){
                const auto* p=world.resourceConst<lg::WavePacingState>();
                if (!p || p->maxRestTicks!=max || !lg::validWavePacing(*p)) {
                    reason="Encounter wave pacing configuration differs";return false;
                }
                return true;
            });
    }
}

void hashEncounters(Simulation& sim, Hasher& h) {
    EncounterStore* st = encounterStore(sim);
    if (!st) return;
    std::string bytes;
    Archive a(&bytes);
    ioStore(a, sim.world(), *st);   // writing never changes the store
    h.str(bytes);
}

void ioEncounters(Simulation& sim, Archive& a) {
    EncounterStore* st = encounterStore(sim);
    if (!st) return;
    ioStore(a, sim.world(), *st);
}

Real encSpeedMul(Simulation& sim, Entity e) {
    EncounterStore* st = encounterStore(sim);
    if (!st) return kOne;
    const EncBossState* b = sim.world().tryGetConst<EncBossState>(e);
    return b && b->speedMilli != 1000 ? Real::fromRatio(b->speedMilli, 1000) : kOne;
}

Real encDamageMul(Simulation& sim, Entity e) {
    const EncounterConfig& EC = rulesOf(sim.world());
    EncounterStore* st = encounterStore(sim);
    if (!st) return Real::fromInt(1);
    const EncBossState* b = sim.world().tryGetConst<EncBossState>(e);
    if (!b || b->damageMilli == 1000) return Real::fromInt(1);
    const auto* u = sim.world().tryGet<Unit>(e);
    if (!u || u->type >= EC.rules.bossOfType.size() || EC.rules.bossOfType[u->type] < 0) return Real::fromInt(1);
    if (!EC.rules.bosses[size_t(EC.rules.bossOfType[u->type])].weaponDamage) return Real::fromInt(1);
    return Real::fromRatio(b->damageMilli, 1000);
}

bool encWavesAllowed(Simulation& sim, uint8_t player) {
    const EncounterConfig& EC = rulesOf(sim.world());
    if (!encounterConfig(sim.world())) return true;
    const World& read=sim.world();
    const auto* st=read.resourceConst<EncounterStore>();
    if (st && !lg::ordinaryWavesAllowed(EC.rules.schedule,st->schedule,sim.tick(),player)) return false;
    if (!EC.rules.maxWaveRestTicks) return true;
    const auto* pacing=read.resourceConst<lg::WavePacingState>();
    return pacing && pacing->maxRestTicks==EC.rules.maxWaveRestTicks &&
        !lg::waveRestActive(*pacing,player,sim.tick());
}
bool encRequestWaveRest(Simulation& sim,uint8_t player,uint32_t duration) {
    const EncounterConfig& EC = rulesOf(sim.world());
    const auto* seat=sim.player(player);
    if (!encounterConfig(sim.world()) || !EC.rules.maxWaveRestTicks || !seat || !seat->alive || seat->controller==SeatController::Empty || encMonsterPlayer(sim.world(), player)) return false;
    const World& read=sim.world();
    const auto* pacing=read.resourceConst<lg::WavePacingState>();
    if (!pacing || pacing->maxRestTicks!=EC.rules.maxWaveRestTicks) return false;
    auto* write=sim.world().resource<lg::WavePacingState>();
    return write && lg::beginWaveRest(*write,player,sim.tick(),duration);
}
bool encWaveChallengeAllowed(Simulation& sim,uint8_t player) {
    const EncounterConfig& EC = rulesOf(sim.world());
    const auto* seat=sim.player(player);
    if (!encounterConfig(sim.world()) || !EC.rules.maxWaveRestTicks || !seat || !seat->alive || seat->controller==SeatController::Empty || encMonsterPlayer(sim.world(), player)) return false;
    const World& read=sim.world();
    const auto* pacing=read.resourceConst<lg::WavePacingState>();
    return pacing && pacing->maxRestTicks==EC.rules.maxWaveRestTicks &&
        !lg::waveRestPendingOrActive(*pacing,player,sim.tick()) && encWavesAllowed(sim,player);
}

lg::TelegraphView encView(const World& w, const EncCast& c, uint32_t tick) {
    const EncounterConfig& EC = rulesOf(w); return lg::telegraphView(EC.rules.telegraphs, c.t, tick); }

// ================================================================= queries

static Entity anchorOf(Simulation& sim, GameCore&, uint8_t player) {
    if (player == 0) return kNullEntity;
    if (const auto* td = directControlRules(sim.world()); td) {
        Entity h = directControlHeroOf(sim, player);
        if (liveUnit(sim.world(), h)) return h;
    }
    World& w = sim.world();
    Entity found;
    w.each<Unit, Owner>([&](Entity e, Unit& u, Owner& o) {
        if (found.valid() || o.player != player || u.hp <= Real{} || (u.flags & kUnitOffMap) || !w.has<Mobile>(e)) return;
        found = e;
    });
    return found;
}

static Entity nearestHostile(Simulation& sim, GameCore& m, Entity self, Real range) {
    World& w = sim.world();
    const Vec3 p = w.get<Transform>(self).pos;
    const uint8_t owner = w.get<Owner>(self).player;
    Entity best; Real bestD{};
    m.state(sim).hash.query(p, range, [&](Entity c) {
        if (c == self || !liveUnit(w, c) || !m.hostile(sim, owner, w.get<Owner>(c).player)) return;
        if (m.rules().types[w.get<Unit>(c).type].invulnerable) return;
        const Real d = dist2D(w.get<Transform>(c).pos, p);
        if (d > range) return;
        if (!best.valid() || d < bestD || (d == bestD && c.packed() < best.packed())) { best = c; bestD = d; }
    });
    return best;
}

static bool castBusy(const EncounterConfig& EC, const EncounterCasts& casts, uint64_t caster, uint32_t tick, bool* locked, uint64_t* target) {
    bool busy = false;
    for (Entity id : casts.order) {
        const auto& c = *casts.world.tryGetConst<EncCast>(id);
        if (c.caster != caster || !c.t.live) continue;
        busy = true;
        if (locked && lg::telegraphLocksMovement(EC.rules.telegraphs, c.t, tick)) *locked = true;
        if (target && c.t.target > 0) *target = uint64_t(c.t.target - 1);
    }
    return busy;
}

// ================================================================= casting

bool encCast(Simulation& sim, GameCore& m, Entity caster, int attack, Vec3 aim, Entity target, int64_t damageMilli) {
    const EncounterConfig& EC = rulesOf(sim.world());
    EncounterStore* st = encounterStore(sim);
    World& w = sim.world();
    if (!st || st->nextCast == std::numeric_limits<int64_t>::max() || attack < 0 || size_t(attack) >= EC.rules.attacks.size() || !liveUnit(w, caster)) return false;
    Unit& u = w.get<Unit>(caster);
    const Vec3 p = w.get<Transform>(caster).pos;
    const uint8_t owner = w.get<Owner>(caster).player;
    lg::CasterPose pose{p.xz(), yawOf(u.facing), true};
    const int64_t team = encTeamKey(sim, m, owner);
    auto inst = lg::beginTelegraph(EC.rules.telegraphs, int64_t(attack) + 1, st->nextCast, sim.tick(), idOf(caster), team, pose, aim.xz(),
                                   w.alive(target) ? idOf(target) : 0);
    if (!inst) return false;
    EncCast c; c.t = std::move(*inst); c.caster = caster.packed(); c.owner = owner; c.attack = uint16_t(attack);
    c.damageMilli = std::clamp<int64_t>(damageMilli, 0, 100000);
    appendEncounterCast(*w.resource<EncounterCasts>(), std::move(c));
    ++st->nextCast;
    const Vec3 d = aim - p;
    if (d.x != Real{} || d.z != Real{}) { Vec2 f = forwardOf(yawOf(Vec3{d.x, Real{}, d.z})); u.facing = {f.x, Real{}, f.y}; }
    return true;
}

void encOnAbility(Simulation& sim, GameCore& m, Entity caster, int index, Entity target, Vec3 point) {
    const EncounterConfig& EC = rulesOf(sim.world());
    if (!encounterConfig(sim.world()) || !sim.world().alive(caster)) return;
    const UnitType& t = m.rules().types[sim.world().get<Unit>(caster).type];
    if (index < 0 || size_t(index) >= t.abilities.size()) return;
    const std::string& id = t.abilities[size_t(index)].id;
    for (size_t a = 0; a < EC.rules.attacks.size(); ++a)
        if (EC.rules.attacks[a].ability == id) encCast(sim, m, caster, int(a), point, target == caster ? kNullEntity : target);
}

// ================================================================= the system

void tickEncounters(Simulation& sim, GameCore& m) {
    const EncounterConfig& EC = rulesOf(sim.world());
    EncounterStore* st = encounterStore(sim);
    if (!st) return;
    discover(sim, *st);
    sim.world().resource<EncPreferred>()->list.clear();
    if (EC.rules.preferAny) {   // preferred targets of mobs (preferTags): few units, collected once per tick
        const Rules& rules = m.rules();
        sim.world().each<Unit>([&](Entity e, Unit& u) {
            if (u.hp > Real{} && !(u.flags & kUnitOffMap) && (rules.types[u.type].tags & EC.rules.preferAny)) sim.world().resource<EncPreferred>()->list.push_back(e);
        });
    }
    tickSchedule(sim, m, *st);
    for (Entity e : entitiesByPacked<EncBossState>(sim.world()))
        if (auto* b = sim.world().tryGet<EncBossState>(e)) tickBoss(sim, m, *st, e, *b);
    const uint32_t tick = sim.tick();
    for (Entity e : entitiesByPacked<EncMobState>(sim.world())) {
        if (!liveUnit(sim.world(), e) || !sim.world().has<EncMobState>(e)) continue;
        const int16_t k = EC.rules.mobOfType[sim.world().get<Unit>(e).type];
        if (k < 0) continue;
        const EncMobDef& d = EC.rules.mobs[size_t(k)];
        if ((tick + e.index) % d.think != 0) continue;
        tickMob(sim, m, e, sim.world().get<EncMobState>(e), d);
    }
    tickCasts(sim, m, *sim.world().resource<EncounterCasts>());
    // forget the dead (adds: also those that left), keep the order
    World& w = sim.world();
    for (Entity e : entitiesByPacked<EncBossState>(w)) if (w.get<EncBossState>(e).defeated && !liveUnit(w, e)) w.remove<EncBossState>(e);
    for (Entity e : entitiesByPacked<EncMobState>(w)) if (!liveUnit(w, e)) w.remove<EncMobState>(e);
    for (Entity e : entitiesByPacked<EncAdd>(w)) if (!liveUnit(w, e)) w.remove<EncAdd>(e);
}

static void discover(Simulation& sim, EncounterStore& /*st*/) {
    const EncounterConfig& EC = rulesOf(sim.world());
    if (EC.rules.bosses.empty() && EC.rules.mobs.empty()) return;
    World& w = sim.world();
    std::vector<Entity> found;
    w.each<Unit, Owner>([&](Entity e, Unit& u, Owner& o) {
        if (u.hp <= Real{} || (u.flags & kUnitOffMap) || !encMonsterPlayer(sim.world(), o.player)) return;
        if (EC.rules.bossOfType[u.type] >= 0 || EC.rules.mobOfType[u.type] >= 0) found.push_back(e);
    });
    for (Entity e : found) {
        const uint16_t type = w.get<Unit>(e).type;
        if (EC.rules.bossOfType[type] >= 0) {
            if (w.has<EncBossState>(e)) continue;
            EncBossState b; b.brain.boss = int64_t(type) + 1;
            w.add<EncBossState>(e, std::move(b));
        } else if (!w.has<EncMobState>(e)) {
            EncMobState m; m.home = w.get<Transform>(e).pos;
            w.add<EncMobState>(e, std::move(m));
        }
    }
}

static void tickSchedule(Simulation& sim, GameCore& m, EncounterStore& st) {
    const EncounterConfig& EC = rulesOf(sim.world());
    if (EC.rules.schedule.windows.empty()) return;
    World& w = sim.world();
    std::vector<int64_t> participants;
    for (auto& p : sim.players())
        if (p.alive && !encMonsterPlayer(sim.world(), p.slot) && anchorOf(sim, m, p.slot).valid()) participants.push_back(p.slot);
    std::sort(participants.begin(), participants.end());
    auto evs = lg::stepSchedule(EC.rules.schedule, st.schedule, sim.tick(), participants, sim.rng());
    if (!evs) return;
    for (auto& ev : *evs) {
        const int64_t wi = ev.window - 1;
        if (ev.kind == lg::ScheduleEventKind::WindowOpened) {
            sim.emit({kEvBossWindow, 0, kNullEntity, kNullEntity, wi, {}});
            continue;
        }
        if (ev.kind == lg::ScheduleEventKind::Expired) {
            sim.emit({kEvBossWindow, uint8_t(ev.participant), kNullEntity, kNullEntity, wi | int64_t(2) << 16, {}});
            continue;
        }
        // Pending: try to place the boss on a free cell of the ring around the participant (shared: the first one)
        const uint8_t who = uint8_t(ev.participant ? ev.participant : (participants.empty() ? 0 : participants[0]));
        const Entity anchor = anchorOf(sim, m, who);
        if (!anchor.valid()) continue;
        const uint16_t type = uint16_t(ev.boss - 1);
        const UnitType& t = m.rules().types[type];
        const MapGrid& g = m.state(sim).grid;
        const Vec3 at = w.get<Transform>(anchor).pos;
        Vec3 spot; bool ok = false;
        for (int attempt = 0; attempt < 8 && !ok; ++attempt) {
            const Vec2 f = forwardOf(sim.rng().unit());
            const Real d = EC.rules.spawnMin + (EC.rules.spawnMax - EC.rules.spawnMin) * sim.rng().unit();
            spot = {at.x + f.x * d, Real{}, at.z + f.y * d};
            const int cx = g.cellX(spot.x), cy = g.cellY(spot.z);
            ok = g.inside(cx, cy) && g.passable(cx, cy, t.pathLayer);
        }
        if (!ok) continue;   // try again next tick
        const Entity e = m.spawn(sim, type, EC.monsters.empty() ? kHostileNeutral : EC.monsters[0], spot);
        if (!e.valid()) continue;
        lg::markBossSpawned(st.schedule, ev.window, ev.participant, idOf(e), sim.tick());
        EncBossState b; b.brain.boss = ev.boss; b.participant = who; b.window = ev.window;
        w.add<EncBossState>(e, std::move(b));
        sim.emit({kEvBossWindow, who, e, anchor, wi | int64_t(1) << 16, spot});
    }
}

static void spawnAdds(Simulation& sim, GameCore& m, EncounterStore& st, Entity boss, EncBossState& b, const lg::BossEvent& ev) {
    const EncounterConfig& EC = rulesOf(sim.world());
    World& w = sim.world();
    (void)st;
    const Vec3 at = w.get<Transform>(boss).pos;
    const uint8_t owner = w.get<Owner>(boss).player;
    const uint16_t type = uint16_t(ev.unit - 1);
    if (type >= m.rules().types.size()) return;
    const MapGrid& g = m.state(sim).grid;
    const uint8_t layer = m.rules().types[type].pathLayer;
    int made = 0;
    for (uint32_t i = 0; i < ev.count; ++i) {
        const Vec2 f = forwardOf(sim.rng().unit());
        const Real d = ev.minRadius + (ev.maxRadius - ev.minRadius) * sim.rng().unit();
        Vec3 p{at.x + f.x * d, Real{}, at.z + f.y * d};
        int cx = g.cellX(p.x), cy = g.cellY(p.z);
        if (!g.inside(cx, cy) || !g.passable(cx, cy, layer)) {
            cx = std::clamp(cx, 0, g.w - 1); cy = std::clamp(cy, 0, g.h - 1);
            if (!g.nearestPassable(cx, cy, layer, 6)) continue;
            p = g.cellCenter(cx, cy);
        }
        const Entity e = m.spawn(sim, type, owner, p);
        if (!e.valid()) continue;
        ++made;
        EncAdd a; a.boss = boss.packed(); a.phase = b.brain.phase; a.wave = uint32_t(ev.value);
        w.add<EncAdd>(e, a);
        if (EC.rules.mobOfType[type] >= 0 && encMonsterPlayer(sim.world(), owner) && !w.has<EncMobState>(e)) {
            EncMobState m; m.home = p;
            w.add<EncMobState>(e, std::move(m));
        }
    }
    if (made) sim.emit({kEvBossAdds, owner, boss, kNullEntity, int64_t(type) | int64_t(made) << 16, at});
}

static void tickBoss(Simulation& sim, GameCore& m, EncounterStore& st, Entity e, EncBossState& b) {
    const EncounterConfig& EC = rulesOf(sim.world());
    World& w = sim.world();
    const Unit* initial = w.tryGetConst<Unit>(e);
    if (b.defeated || !initial) return;
    const uint16_t type = initial->type;
    const Real hp = initial->hp;
    const int16_t bi = EC.rules.bossOfType[type];
    if (bi < 0) return;
    const EncBossDef& d = EC.rules.bosses[size_t(bi)];
    const Vec3 pos = w.get<Transform>(e).pos;
    const uint8_t owner = w.get<Owner>(e).player;
    const uint32_t tick = sim.tick();
    // target: the participant's hero (personal boss) > the current one in reach > the nearest hostile
    Entity tgt;
    if (b.participant) { Entity a = anchorOf(sim, m, b.participant); if (a.valid()) tgt = a; }
    if (!tgt.valid()) {
        const Entity cur = b.target ? Entity::fromPacked(b.target) : kNullEntity;
        if (b.engaged && liveUnit(w, cur) && m.hostile(sim, owner, w.get<Owner>(cur).player) && dist2D(w.get<Transform>(cur).pos, pos) <= d.lose) tgt = cur;
        else tgt = nearestHostile(sim, m, e, b.engaged ? d.lose : d.engage);
    }
    b.target = tgt.valid() ? tgt.packed() : 0;
    if (!b.engaged) {
        if (hp <= Real{} || !tgt.valid()) return;
        b.engaged = true;
    }
    bool locked = false;
    uint64_t castTarget = 0;
    const uint32_t flags = m.statusFlags(sim, e);
    const bool stunned = (flags & kStStun) != 0;
    const bool busy = castBusy(rulesOf(sim.world()), *sim.world().resourceConst<EncounterCasts>(), e.packed(), tick, &locked, &castTarget) || stunned;
    const lg::BossDef& bd = EC.rules.bossSet.at(b.brain.boss);
    std::vector<uint32_t> alive;
    if (b.brain.initialized && b.brain.phase < bd.phases.size()) {
        alive.assign(bd.phases[b.brain.phase].adds.size(), 0);
        for (Entity ae : entitiesByPacked<EncAdd>(w)) {
            const EncAdd& a = w.get<EncAdd>(ae);
            if (a.boss == e.packed() && a.phase == b.brain.phase && a.wave < alive.size() && liveUnit(w, ae)) ++alive[a.wave];
        }
    }
    lg::BossInput in;
    in.maxHp = std::max<int64_t>(1, q16(m.stat(sim, e, Stat::MaxHp)));
    in.hp = std::clamp<int64_t>(q16(hp), 0, in.maxHp);
    const Vec3 tpos = tgt.valid() ? w.get<Transform>(tgt).pos : pos;
    if (tgt.valid()) in.targetDistance = fxMin(dist2D(tpos, pos), lg::kCombatCoordLimit);
    in.busy = busy;
    in.aliveAdds = alive;
    auto step = lg::stepBoss(EC.rules.bossSet, EC.rules.telegraphs, b.brain, tick, in, sim.rng());
    if (!step) return;
    b.damageMilli = step->damageMilli;
    b.speedMilli = step->speedMilli;
    for (auto& ev : step->events) {
        switch (ev.kind) {
        case lg::BossEventKind::Engaged: sim.emit({kEvBossEngaged, owner, e, tgt, int64_t(type), pos}); break;
        case lg::BossEventKind::PhaseEntered: sim.emit({kEvBossPhase, owner, e, tgt, ev.value - 1, pos}); break;
        case lg::BossEventKind::Enraged: sim.emit({kEvBossEnraged, owner, e, tgt, int64_t(type), pos}); break;
        case lg::BossEventKind::Attack: encCast(sim, m, e, int(ev.value - 1), tpos, tgt, step->damageMilli); break;
        case lg::BossEventKind::SpawnAdds: spawnAdds(sim, m, st, e, b, ev); break;
        case lg::BossEventKind::Defeated: {
            b.defeated = true;
            if (b.window) lg::markBossDefeated(EC.rules.schedule, st.schedule, idOf(e), tick);
            sim.emit({kEvBossDefeated, w.get<Unit>(e).lastAttacker, e, kNullEntity, int64_t(type), pos});
            break;
        }
        }
    }
    // Spawning adds may have relocated the ECS unit pool.
    if (b.defeated || w.get<Unit>(e).hp <= Real{}) return;
    // movement: hold still while an attack winds up / recovers, during a phase transition and while stunned.
    // Walking uses a move order: the weapon system neither stops nor redirects a unit with orders, so a boss whose
    // weapons outrange its pattern bands still closes in; in reach the queue is empty and its weapons fight as usual.
    auto* mob = w.tryGet<Mobile>(e);
    auto* ord = w.tryGet<Orders>(e);
    if (!mob) return;
    auto hold = [&]() {
        if (ord && !ord->queue.empty()) ord->queue.clear();
        if (mob->moving) m.stopMoving(sim, e);
    };
    if (locked || stunned || step->transitioning || busy) { hold(); return; }
    if (!tgt.valid()) return;
    const Real dist = dist2D(tpos, pos);
    if (dist > d.approach) {
        if (!mob->moving || !ord || ord->queue.empty() || dist2D(b.goal, tpos) > kOne) {
            Order o; o.type = OrderType::Move; o.point = tpos;
            m.issue(sim, e, o, false);
            b.goal = tpos;
        }
    } else {
        hold();
        const Vec3 dir = tpos - pos;
        if (dir.x != Real{} || dir.z != Real{}) { Vec2 f = forwardOf(yawOf(dir)); w.get<Unit>(e).facing = {f.x, Real{}, f.y}; }
    }
}

static void order(Simulation& sim, GameCore& m, Entity e, EncMobState& ms, uint8_t kind, Vec3 goal, Entity target, bool flow) {
    Order o;
    o.type = kind == 3 ? OrderType::Attack : kind == 2 ? OrderType::AttackMove : OrderType::Move;
    o.point = goal;
    o.target = kind == 3 ? target : kNullEntity;
    o.flow = flow;
    m.issue(sim, e, o, false);
    ms.order = kind;
    ms.goal = goal;
}

static void tickMob(Simulation& sim, GameCore& m, Entity e, EncMobState& ms, const EncMobDef& d) {
    const EncounterConfig& EC = rulesOf(sim.world());
    World& w = sim.world();
    Unit& u = w.get<Unit>(e);
    const UnitType& t = m.rules().types[u.type];
    const Vec3 pos = w.get<Transform>(e).pos;
    const uint8_t owner = w.get<Owner>(e).player;
    const uint32_t tick = sim.tick();
    auto& gs = m.state(sim);
    bool locked = false;
    uint64_t committed = 0;
    const bool busy = castBusy(rulesOf(sim.world()), *sim.world().resourceConst<EncounterCasts>(), e.packed(), tick, &locked, &committed);
    const uint32_t flags = m.statusFlags(sim, e);
    // priority: the participant hero of the personal boss whose add this is
    ms.priority = 0;
    if (const EncAdd* a = w.tryGetConst<EncAdd>(e))
        if (const EncBossState* b = w.tryGetConst<EncBossState>(Entity::fromPacked(a->boss)); b && b->participant) { Entity h = anchorOf(sim, m, b->participant); if (h.valid()) ms.priority = h.packed(); }
    lg::MobSelf self;
    self.id = idOf(e);
    self.position = pos.xz();
    self.home = ms.home.xz();
    self.anchor = ms.home.xz();
    self.radius = fxMin(t.radius, lg::kCombatSizeLimit);
    const Real maxHp = m.stat(sim, e, Stat::MaxHp);
    self.hpMilli = maxHp > Real{} ? std::clamp<int64_t>(q16(u.hp) * 1000 / q16(maxHp), 0, 1000) : 1000;
    self.committed = committed ? int64_t(committed) + 1 : 0;
    self.movementLocked = locked || (flags & (kStStun | kStRoot));
    std::vector<lg::MobCandidate> cands;
    std::vector<lg::MobNeighbour> neigh;
    const Real look = fxMax(fxMax(d.cfg.loseRange, d.cfg.fleeRange), d.cfg.aggroRange);
    // bite reach: its telegraph attack, else its weapons (preferTags yield to a hostile this close)
    const Real bite = d.attack >= 0 ? EC.rules.attacks[size_t(d.attack)].reach : (t.weapons.empty() ? t.radius : maxWeaponRange(t)) + t.radius;
    bool inBite = false;
    gs.hash.query(pos, look, [&](Entity c) {
        if (c == e || !liveUnit(w, c) || cands.size() >= lg::kMobMaxCandidates) return;
        if (!m.hostile(sim, owner, w.get<Owner>(c).player)) return;
        const Vec3 cp = w.get<Transform>(c).pos;
        if (dist2D(cp, pos) > look) return;
        const UnitType& ct = m.rules().types[w.get<Unit>(c).type];
        cands.push_back({idOf(c), cp.xz(), true, !ct.invulnerable});
        inBite |= !ct.invulnerable && dist2D(cp, pos) - ct.radius <= bite;
    });
    // preferred target (rules preferTags): the nearest hostile unit with such a tag, unless a hostile is in bite reach
    if (!ms.priority && d.preferTags && !inBite) {
        Entity best;
        Real bd{};
        for (Entity c : sim.world().resource<EncPreferred>()->list) {
            if (!liveUnit(w, c) || !(m.rules().types[w.get<Unit>(c).type].tags & d.preferTags) || !m.hostile(sim, owner, w.get<Owner>(c).player)) continue;
            const Real dd = dist2D(w.get<Transform>(c).pos, pos);
            if ((d.preferRange > Real{} && dd > d.preferRange) || dd >= lg::kCombatCoordLimit) continue;
            if (!best.valid() || dd < bd) { best = c; bd = dd; }
        }
        if (best.valid()) ms.priority = best.packed();
    }
    self.priority = ms.priority ? int64_t(ms.priority) + 1 : 0;
    // priority / committed targets count even beyond the query radius
    for (int64_t id : {self.priority, self.committed}) {
        const Entity c = entityOf(id);
        if (!id || !liveUnit(w, c) || std::any_of(cands.begin(), cands.end(), [&](const lg::MobCandidate& x) { return x.id == id; })) continue;
        const Vec3 cp = w.get<Transform>(c).pos;
        if (dist2D(cp, pos) < lg::kCombatCoordLimit) cands.push_back({id, cp.xz(), m.hostile(sim, owner, w.get<Owner>(c).player), true});
    }
    std::sort(cands.begin(), cands.end(), [](auto& a, auto& b) { return a.id < b.id; });
    const Real near = (self.radius * 2 + kOne) * Real::fromRatio(d.cfg.spacingMilli, 1000) + d.cfg.lookAhead;
    gs.hash.query(pos, near, [&](Entity c) {
        if (c == e || neigh.size() >= lg::kMobMaxNeighbours || !liveUnit(w, c) || w.get<Owner>(c).player != owner || !w.has<Mobile>(c)) return;
        const Vec3 cp = w.get<Transform>(c).pos;
        if (dist2D(cp, pos) > near) return;
        neigh.push_back({idOf(c), cp.xz(), fxMin(m.rules().types[w.get<Unit>(c).type].radius, lg::kCombatSizeLimit)});
    });
    std::sort(neigh.begin(), neigh.end(), [](auto& a, auto& b) { return a.id < b.id; });
    const MapGrid& g = gs.grid;
    auto walkable = [&](Vec2 from, Vec2 to) {
        const int x1 = g.cellX(to.x), y1 = g.cellY(to.y);
        return g.inside(x1, y1) && g.passable(x1, y1, t.pathLayer) && g.lineWalkable(g.cellX(from.x), g.cellY(from.y), x1, y1, t.pathLayer);
    };
    auto dec = lg::stepMob(d.cfg, ms.brain, tick, self, cands, neigh, sim.rng(), walkable);
    if (!dec || self.movementLocked) return;
    const Entity tgt = entityOf(dec->target);
    const bool tgtOk = liveUnit(w, tgt);
    const Vec3 tpos = tgtOk ? w.get<Transform>(tgt).pos : pos;
    const bool flowOn = m.rules().movement.flow.enabled() && !(t.layer & kLayerAir);
    auto* ord = w.tryGet<Orders>(e);
    auto stop = [&]() { if (ord && !ord->queue.empty()) ord->queue.clear(); if (auto* mb = w.tryGet<Mobile>(e); mb && mb->moving) m.stopMoving(sim, e); ms.order = 0; };
    switch (dec->mode) {
    case lg::MobMode::Hunt: {
        if (!tgtOk) break;
        const Real edge = dist2D(tpos, pos) - m.rules().types[w.get<Unit>(tgt).type].radius;
        if (d.attack >= 0 && !busy && tick >= ms.readyAt && edge <= EC.rules.attacks[size_t(d.attack)].reach) {
            if (encCast(sim, m, e, d.attack, tpos, tgt)) {
                const auto& td = EC.rules.telegraphs.at(int64_t(d.attack) + 1);
                ms.readyAt = tick + lg::telegraphLength(td) + td.cooldown;
                stop();
                break;
            }
        }
        const bool armed = !t.weapons.empty() && w.has<Combat>(e);
        if (!dec->approach) { if (!armed) stop(); else if (ms.order != 3 || !ord || ord->queue.empty() || ord->queue.front().target != tgt) order(sim, m, e, ms, 3, tpos, tgt, false); break; }
        Vec3 goal = tpos;
        if (dec->correction.x != Real{} || dec->correction.y != Real{}) {   // swarm pressure: shift the goal around the crowd
            const Real s = t.radius * 2 + kOne;
            goal = {goal.x + dec->correction.x * s, goal.y, goal.z + dec->correction.y * s};
        }
        const Real dist = dist2D(tpos, pos);
        if (flowOn && dist > d.flowDistance) {
            if (ms.order != 2 || !ord || ord->queue.empty() || dist2D(ms.goal, goal) > Real::fromInt(2)) order(sim, m, e, ms, 2, goal, kNullEntity, true);
        } else if (armed) {
            if (ms.order != 3 || !ord || ord->queue.empty() || ord->queue.front().target != tgt) order(sim, m, e, ms, 3, tpos, tgt, false);
        } else if (ms.order != 1 || !ord || ord->queue.empty() || dist2D(ms.goal, goal) > kHalf) {
            order(sim, m, e, ms, 1, goal, kNullEntity, false);
        }
        break;
    }
    case lg::MobMode::Wander:
    case lg::MobMode::Return:
    case lg::MobMode::Flee: {
        const Vec3 goal{dec->goal.x, Real{}, dec->goal.y};
        if (!dec->approach) { stop(); break; }
        if (ms.order != 1 || !ord || ord->queue.empty() || dist2D(ms.goal, goal) > kHalf) order(sim, m, e, ms, 1, goal, kNullEntity, false);
        break;
    }
    case lg::MobMode::Idle:
        if (ms.order == 1 || ms.order == 2) stop();
        break;
    }
}

static void tickCasts(Simulation& sim, GameCore& m, EncounterCasts& casts) {
    const EncounterConfig& EC = rulesOf(sim.world());
    World& w = sim.world();
    auto& gs = m.state(sim);
    const uint32_t tick = sim.tick();
    const Rules& rules = m.rules();
    for (size_t i = 0, count = casts.order.size(); i < count; ++i) {
        const Entity castId = casts.order[i];
        auto& c = casts.world.get<EncCast>(castId);
        if (!c.t.live) continue;
        const lg::TelegraphDef& def = EC.rules.telegraphs.at(int64_t(c.attack) + 1);
        const Entity ce = Entity::fromPacked(c.caster);
        const bool alive = liveUnit(w, ce);
        lg::CasterPose pose{c.t.caster, c.t.pose.yaw, alive};
        if (alive) { pose.position = w.get<Transform>(ce).pos.xz(); pose.yaw = yawOf(w.get<Unit>(ce).facing); }
        std::optional<Vec2> aim;
        if (def.trackAim) { const Entity te = entityOf(c.t.target); if (liveUnit(w, te)) aim = w.get<Transform>(te).pos.xz(); }
        std::vector<lg::TelegraphTarget> targets;
        const Vec3 origin{c.t.pose.origin.x, Real{}, c.t.pose.origin.y};
        gs.hash.query(origin, areaExtent(def) + Real::fromInt(2), [&](Entity x) {
            if (!w.alive(x) || !w.has<Unit>(x) || targets.size() >= lg::kTelegraphMaxTargets) return;
            const Unit& xu = w.get<Unit>(x);
            if (xu.flags & kUnitOffMap) return;
            const UnitType& xt = rules.types[xu.type];
            const uint8_t xo = w.get<Owner>(x).player;
            lg::TelegraphTarget tt;
            tt.id = idOf(x); tt.team = encTeamKey(sim, m, xo); tt.position = w.get<Transform>(x).pos.xz();
            tt.radius = fxMin(xt.radius, lg::kCombatSizeLimit); tt.targetable = xu.hp > Real{} && !xt.invulnerable;
            targets.push_back(tt);
        });
        std::sort(targets.begin(), targets.end(), [](auto& a, auto& b) { return a.id < b.id; });
        auto step = lg::stepTelegraph(EC.rules.telegraphs, c.t, tick, pose, aim, targets);
        if (!step) { c.t.live = false; continue; }
        const Entity aimTarget = entityOf(c.t.target);
        for (auto ev : step->events) {
            if (ev == lg::TelegraphEvent::Started) sim.emit({kEvTelegraphStart, c.owner, ce, aimTarget, int64_t(c.attack), origin});
            else if (ev == lg::TelegraphEvent::Ended || ev == lg::TelegraphEvent::Cancelled)
                sim.emit({kEvTelegraphEnd, c.owner, ce, aimTarget, int64_t(c.attack) | int64_t(ev == lg::TelegraphEvent::Cancelled) << 16, origin});
        }
        const EncAttack& at = EC.rules.attacks[c.attack];
        // A hit can run a script that starts another cast and grows the pool.
        const auto owner = c.owner;
        const auto attack = c.attack;
        const auto damageMilli = c.damageMilli;
        for (auto& h : step->hits) {
            const Entity te = entityOf(h.target);
            if (!liveUnit(w, te)) continue;
            const Real dmg = Real::fromRatio(h.damage * damageMilli / 1000, 1000);
            const Vec3 tp = w.get<Transform>(te).pos;
            if (dmg > Real{}) m.dealDamage(sim, te, dmg, at.damageType, alive ? ce : kNullEntity, owner);
            sim.emit({kEvTelegraphStrike, owner, ce, te, int64_t(attack) | (dmg.floorInt() << 16), tp});
            if (!w.alive(te) || at.statuses.empty()) continue;
            const EncBossState* tb = w.tryGetConst<EncBossState>(te);
            const EncBossDef* tdef = nullptr;
            if (tb) if (int16_t k = EC.rules.bossOfType[w.get<Unit>(te).type]; k >= 0) tdef = &EC.rules.bosses[size_t(k)];
            EffectCtx ctx; ctx.caster = alive ? ce : kNullEntity; ctx.owner = owner; ctx.target = te; ctx.point = tp; ctx.origin = origin;
            if (alive) ctx.sourceType = w.get<Unit>(ce).type;
            for (int64_t slot : h.statuses) {
                const EncStatusHit& sh = at.statuses[size_t(slot - 1)];
                if (tdef && std::binary_search(tdef->immune.begin(), tdef->immune.end(), sh.status)) continue;
                m.addStatus(sim, te, sh.status, sh.duration, ctx);
            }
        }
        if (alive) {
            const auto& current = casts.world.get<EncCast>(castId);
            // charges: the caster rides the sweeping line; otherwise windup / recovery pin it
            if (def.sweep && current.t.released && current.t.live) {
                const Real reach = lg::sweepReach(EC.rules.telegraphs, current.t, tick);
                const Vec2 f = forwardOf(current.t.pose.yaw);
                const Vec3 to{current.t.pose.origin.x + f.x * reach, w.get<Transform>(ce).pos.y, current.t.pose.origin.y + f.y * reach};
                const int cx = gs.grid.cellX(to.x), cy = gs.grid.cellY(to.z);
                if (gs.grid.inside(cx, cy) && gs.grid.passable(cx, cy, rules.types[w.get<Unit>(ce).type].pathLayer)) w.get<Transform>(ce).pos = to;
            }
            if (lg::telegraphLocksMovement(EC.rules.telegraphs, current.t, tick)) if (auto* mb = w.tryGet<Mobile>(ce); mb && mb->moving) m.stopMoving(sim, ce);
        }
    }
    retireFinishedCasts(casts);
}

} // namespace aiverse::game
