// Environment runtime (Environment.h): setup, weather, wind, zones, trample fields, per-unit state, auto skills on
// splines, speed hook, hash and saves, fog options.
#include "Environment.h"
#include "engine/core/CurveKernels.h"
#include "Systems.h"
#include "../core/FixedMath.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::game {

using namespace detail;

void loadEnvironment(EnvDef& d, const Rules& r, const Json& rulesJ, const Json& mapJ);   // EnvironmentData.cpp

// ================================================================= geometry

void EnvSpline::build(const std::vector<Vec3>& pts, bool lp, int smooth) {
    points = pts; loop = lp;
    nodes.clear(); cum.clear(); length = Real{};
    const size_t n = pts.size();
    if (n == 0) return;
    if (n == 1) { nodes = pts; cum = {Real{}}; return; }
    // uniform Catmull-Rom through every control point; open splines clamp the end tangents
    auto P = [&](long i) -> Vec3 {
        if (loop) return pts[size_t(((i % long(n)) + long(n)) % long(n))];
        return pts[size_t(std::clamp<long>(i, 0, long(n) - 1))];
    };
    const long segs = loop ? long(n) : long(n) - 1;
    const Real half = Real::fromRatio(1, 2);
    for (long sgm = 0; sgm < segs; ++sgm) {
        Vec3 p0 = P(sgm - 1), p1 = P(sgm), p2 = P(sgm + 1), p3 = P(sgm + 2);
        for (int k = 0; k < smooth; ++k) {
            Real t = Real::fromInt(k) / smooth, t2 = t * t, t3 = t2 * t;
            auto f = [&](Real a, Real b, Real c, Real dd) {
                return half * curveCatmullRomPoly2(a, b, c, dd, t, t2, t3);
            };
            nodes.push_back({f(p0.x, p1.x, p2.x, p3.x), Real{}, f(p0.z, p1.z, p2.z, p3.z)});
        }
    }
    nodes.push_back(loop ? pts[0] : pts[n - 1]);
    cum.assign(nodes.size(), Real{});
    for (size_t i = 1; i < nodes.size(); ++i) cum[i] = cum[i - 1] + (nodes[i] - nodes[i - 1]).xz().length();
    length = cum.back();
}

Vec3 EnvSpline::at(Real d) const {
    if (nodes.empty()) return {};
    if (d <= Real{} || nodes.size() == 1) return nodes.front();
    if (d >= length) return nodes.back();
    size_t i = size_t(std::upper_bound(cum.begin(), cum.end(), d) - cum.begin());
    i = std::clamp<size_t>(i, 1, nodes.size() - 1);
    Real seg = cum[i] - cum[i - 1];
    if (seg <= Real{}) return nodes[i];
    return nodes[i - 1] + (nodes[i] - nodes[i - 1]) * ((d - cum[i - 1]) / seg);
}

bool EnvZone::contains(Vec3 p) const {
    if (radius > Real{}) return (p - center).xz().lengthSq() <= radius * radius;
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const Vec3& a = poly[i]; const Vec3& b = poly[j];
        if ((a.z > p.z) != (b.z > p.z)) {
            Real x = a.x + (b.x - a.x) * ((p.z - a.z) / (b.z - a.z));
            if (p.x < x) in = !in;
        }
    }
    return in;
}

// ================================================================= setup

namespace {
const EnvDef& rulesOf(const World& w) {
    static const EnvDef kNone{};
    const EnvDef* d = environmentDef(w);
    return d ? *d : kNone;
}
} // namespace

static Real envRange(Simulation& sim, Real lo, Real hi);
static std::vector<Entity> envUnits(Simulation& sim, GameCore& m);
static void envKill(Simulation& sim, GameCore& m, EnvState& st, Entity e, bool weather);
static void envWeatherStep(Simulation& sim, GameCore& m, EnvState& st);
static void envWindStep(Simulation& sim, EnvState& st);
static void envUnitsStep(Simulation& sim, GameCore& m, EnvState& st);
static void envTrampleStep(Simulation& sim, GameCore& m, EnvState& st);
static void envAutosStep(Simulation& sim, GameCore& m, EnvState& st);

const EnvironmentConfig* environmentConfig(const World& w) { return w.resourceConst<EnvironmentConfig>(); }
const EnvDef* environmentDef(const World& w) {
    const EnvironmentConfig* c = environmentConfig(w);
    return c && c->def ? c->def.get() : nullptr;
}

EnvState* envState(Simulation& sim) { return sim.world().resource<EnvState>(); }

void setupEnvironment(Simulation& sim, GameCore& m, const Json& rules, const Json& map) {
    sim.world().eraseResource<EnvironmentConfig>();
    auto def = std::make_shared<EnvDef>();
    EnvDef& D = *def;
    loadEnvironment(D, m.rules(), rules, map);
    if (!D.active) return;
    // grid field references (trample, lightning burn)
    const GridFieldsData* gf = gridFieldsData(sim.world());
    auto fieldRef = [&](const std::string& id, const char* where) -> int16_t {
        if (id.empty()) return -1;
        int f = gf ? gridFieldFind(*gf, id) : -1;
        if (f < 0) throw std::runtime_error(std::string("environment.") + where + ": unknown grid field '" + id + "' (rules \"fields\")");
        return int16_t(f);
    };
    D.weather.burnField = fieldRef(D.weather.burnId, "weatherParams.lightningBurn");
    for (auto& t : D.trample) {
        t.field = fieldRef(t.fieldId, "trample"); t.killField = fieldRef(t.killId, "trample.killField");
        // in rain a burning tile lights a neighbour only with the rain factor
        if (D.weather.rain && t.killField >= 0) gridFieldSetSpreadScale(sim.world(), t.killField, D.weather.rainSpread);
    }
    sim.world().setResource<EnvironmentConfig>(EnvironmentConfig{std::move(def)});   // shared: snapshots copy the pointer
    EnvState& st = sim.world().setResource<EnvState>();
    // the puddle cycle starts at 0 filling; no rain = dry ground (puddles 1 = full water slowdown)
    st.puddles = D.weather.rain ? Real{} : Real::fromInt(1);
    st.blizzardState = D.weather.blizzard ? 0 : 1;
    if (D.wind.enabled) { st.windIdle = envRange(sim, D.wind.idleMin, D.wind.idleMax); st.windVisual = -1; }
    assignSides<SideFogSeen>(sim.world(), SideFogSeen{});
    st.autos.assign(D.splines.size(), {});
    for (size_t i = 0; i < D.splines.size(); ++i) {
        const EnvSpline& sp = D.splines[i];
        st.autos[i].timer = sp.firstEmission > Real{} ? sp.firstEmission : sp.emitPeriod;
    }
}

// ================================================================= helpers

static Real envRange(Simulation& sim, Real lo, Real hi) {
    if (hi <= lo) return lo;
    return lo + (hi - lo) * sim.rng().unit();
}

static std::vector<Entity> envUnits(Simulation& sim, GameCore& m) {
    std::vector<Entity> out;
    World& w = sim.world();
    const Rules& R = m.rules();
    w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner&, Transform&) {
        const UnitType& t = R.types[u.type];
        if (u.hp <= Real{} || t.structure || t.speed <= Real{} || (u.flags & kUnitOffMap) || t.invulnerable) return;
        out.push_back(e);
    });
    return out;
}

static void envKill(Simulation& sim, GameCore& m, EnvState& st, Entity e, bool weather) {
    World& w = sim.world();
    if (!w.alive(e)) return;
    Unit& u = w.get<Unit>(e);
    if (u.hp <= Real{}) return;
    if (m.rules().types[u.type].invulnerable || (m.statusFlags(sim, e) & kStInvulnerable)) return;
    u.hp = Real{};
    u.lastAttacker = 0;
    if (weather) st.weatherKilled.push_back(e.packed());
}

void envCast(Simulation& sim, GameCore& m, uint8_t player, int skill, Vec3 point, Entity target, std::vector<Entity>* areas) {
    const Rules& R = m.rules();
    if (skill < 0 || size_t(skill) >= R.playerAbilities.size()) return;
    const size_t ev0 = sim.events().size();
    sim.emit({kEvPlayerAbility, player, kNullEntity, target, skill, flat(point)});
    EffectCtx ctx;
    ctx.owner = player; ctx.point = flat(point); ctx.origin = ctx.point; ctx.target = target;
    m.applyPayload(sim, R.playerAbilities[size_t(skill)].payload, ctx);
    if (areas)
        for (size_t i = ev0; i < sim.events().size(); ++i)
            if (sim.events()[i].type == kEvAreaStart) areas->push_back(sim.events()[i].a);
}

bool envKilledByWeather(Simulation& sim, Entity e) {
    EnvState* st = envState(sim);
    return st && std::find(st->weatherKilled.begin(), st->weatherKilled.end(), e.packed()) != st->weatherKilled.end();
}

// ================================================================= tick

void tickEnvironment(Simulation& sim, GameCore& m) {
    EnvState* stp = envState(sim);
    if (!stp) return;
    EnvState& st = *stp;
    st.weatherKilled.clear();
    envWeatherStep(sim, m, st);
    envWindStep(sim, st);
    envUnitsStep(sim, m, st);
    envTrampleStep(sim, m, st);
    envAutosStep(sim, m, st);
}

// ================================================================= weather

static void envWeatherStep(Simulation& sim, GameCore& m, EnvState& st) {
    const EnvDef& D = rulesOf(sim.world());
    const EnvWeatherDef& W = D.weather;
    const Real dt = sim.dt(), one = Real::fromInt(1);
    if (W.rain) {
        const uint8_t before = st.puddlesState;
        if (st.puddlesState == 0) { st.puddles += dt / W.puddlesFill; if (st.puddles >= one) st.puddlesState = 1; }
        else if (st.puddlesState == 1) { st.rainTimer += dt / W.rainWait; if (st.rainTimer >= one) { st.rainTimer = Real{}; st.puddlesState = 2; } }
        else if (st.puddlesState == 2) { st.puddles -= dt / W.puddlesDry; if (st.puddles <= Real{}) st.puddlesState = 3; }
        else { st.rainTimer += dt / W.noRainWait; if (st.rainTimer >= one) { st.rainTimer = Real{}; st.puddlesState = 0; } }
        if (before != st.puddlesState) sim.emit({kEvEnv, 0, kNullEntity, kNullEntity, (kEnvWeather << 16) | 1 | (int64_t(st.puddlesState) << 8), {}});
    } else st.puddles = one;
    if (W.winter && W.snow) {
        if (st.snowState == 1) {
            // restoring snow over every trample field that follows the snow phase
            for (auto& t : D.trample)
                if (t.snowRestore && t.field >= 0) {
                    const GridFieldsData* gf = gridFieldsData(sim.world());
                    const GridFieldDef& fd = gf->defs[size_t(t.field)];
                    const auto& f = gridFieldStore(sim)->fields[size_t(t.field)];
                    gridFieldFillRect(sim, m, t.field, 0, 0, f.w - 1, f.h - 1, 0, -fd.raw(dt * W.snowRestore), 1);
                }
            st.snowTimer += dt / st.snowFill;
            if (st.snowTimer >= one) { st.snowTimer = Real{}; st.snowState = 0; sim.emit({kEvEnv, 0, kNullEntity, kNullEntity, (kEnvWeather << 16) | 2, {}}); }
        } else {
            st.snowTimer += dt / W.snowWait;
            if (st.snowTimer >= one) {
                st.snowTimer = Real{};
                if (sim.rng().unit() <= W.snowFillChance) {
                    st.snowFill = fxMax(envRange(sim, W.snowFillMin, W.snowFillMax), Real::fromRatio(1, 10));
                    st.snowState = 1;
                    sim.emit({kEvEnv, 0, kNullEntity, kNullEntity, (kEnvWeather << 16) | 2 | (1 << 8), {}});
                }
            }
        }
    }
    if (W.blizzard) {
        if (st.blizzardState == 0) { st.blizzardTimer += dt / W.blizzardFill; if (st.blizzardTimer >= one) { st.blizzardTimer = Real{}; st.blizzardState = 1; sim.emit({kEvEnv, 0, kNullEntity, kNullEntity, (kEnvWeather << 16) | 4 | (1 << 8), {}}); } }
        else { st.blizzardTimer += dt / W.blizzardWait; if (st.blizzardTimer >= one) { st.blizzardTimer = Real{}; st.blizzardState = 0; sim.emit({kEvEnv, 0, kNullEntity, kNullEntity, (kEnvWeather << 16) | 4, {}}); } }
    } else st.blizzardState = 1;
    if (W.blizzard) {   // bots and scripts read the trigger var
        const Real v = Real::fromInt(st.blizzardState == 0 ? 1 : 0);
        auto& vars = triggerState(sim.world()).vars;
        auto it = vars.find(W.blizzardVar);
        if (it == vars.end() || it->second != v) vars[W.blizzardVar] = v;
    }
    if (W.lightning) {
        if (st.lightningState == 0) {
            st.lightningKill += dt / W.lightningKillTime;
            if (st.lightningKill >= one) {
                st.lightningKill = Real{};
                if (int(sim.rng().below(100)) <= W.lightningKillChance) {
                    World& w = sim.world();
                    std::vector<Entity> objs = envUnits(sim, m);
                    const size_t nUnits = objs.size();
                    w.each<Garrison, Unit>([&](Entity e, Garrison&, Unit& u) { if (u.hp > Real{}) objs.push_back(e); });
                    if (!objs.empty()) {
                        const size_t k = sim.rng().below(uint32_t(objs.size()));
                        Entity obj = objs[k];
                        Vec3 p = w.get<Transform>(obj).pos;
                        if (k < nUnits) {
                            envKill(sim, m, st, obj, true);
                            const Real rx = W.lightningRange, rz = W.lightningRange / 2;   // ellipse (range, range / 2)
                            for (size_t i = 0; i < nUnits; ++i) {
                                Vec3 q = w.get<Transform>(objs[i]).pos - p;
                                if (rx <= Real{} || rz <= Real{}) break;
                                Real a = q.x / rx, b = q.z / rz;
                                if (a * a + b * b <= one) envKill(sim, m, st, objs[i], true);
                            }
                            if (W.burnField >= 0) {
                                gridFieldFillCircle(sim, m, W.burnField, p.x, p.z, W.burnRadius > Real{} ? W.burnRadius : W.lightningRange, 0, W.burnValue, 2);
                            }
                        } else if (auto* g = w.tryGet<Garrison>(obj)) {
                            int n = std::min(g->count, W.lightningStructureKill);
                            g->count -= n; g->lost += n;
                            if (n) sim.emit({kEvGarrisonChanged, w.get<Owner>(obj).player, obj, kNullEntity, -n, p});
                        }
                        st.lightningPos = p;
                        sim.emit({kEvEnv, 0, obj, kNullEntity, kEnvLightning << 16, p});
                    }
                }
            }
            st.lightningTimer += dt / W.lightningTime;
            if (st.lightningTimer >= one) { st.lightningTimer = Real{}; st.lightningState = 1; }
        } else {
            st.lightningTimer += dt / W.lightningWait;
            if (st.lightningTimer >= one) { st.lightningTimer = Real{}; st.lightningState = 0; }
        }
    }
}

// ================================================================= wind

static void envWindStep(Simulation& sim, EnvState& st) {
    const EnvDef& D = rulesOf(sim.world());
    const EnvWindDef& N = D.wind;
    if (!N.enabled) return;
    const Real dt = sim.dt();
    if (st.windIdle > Real{}) {
        st.windIdle -= dt;
        if (st.windIdle <= Real{}) {
            st.windBlow = envRange(sim, N.blowMin, N.blowMax);
            st.windDir = (st.windDir + 1) % 8;
            st.windVisual = st.windDir;
            const Real f = envRange(sim, N.forceMin, N.forceMax);
            const Real turns = Real::fromInt(st.windDir) / 8;   // pi * dir / 4
            st.windForce = {f * fxSinTurns(turns), Real{}, f * fxCosTurns(turns)};
            sim.emit({kEvEnv, 0, kNullEntity, kNullEntity, (kEnvWind << 16) | st.windDir, {}});
        }
    } else if (st.windBlow > Real{}) {
        st.windBlow -= dt;
        if (st.windBlow <= Real{}) {
            st.windIdle = envRange(sim, N.idleMin, N.idleMax);
            st.windVisual = -1;
            sim.emit({kEvEnv, 0, kNullEntity, kNullEntity, (kEnvWind << 16) | 0xFF, {}});
        }
    }
}

Real envWindMultiplier(Simulation& sim, Vec3 dir) {
    const EnvDef& D = rulesOf(sim.world());
    EnvState* st = envState(sim);
    if (!st || !D.wind.enabled || st->windBlow <= Real{}) return {};
    Real len = dir.xz().length();
    if (len <= Real{}) return {};
    return (dir.x * st->windForce.x + dir.z * st->windForce.z) / len;
}

// ================================================================= per-unit state (blizzard), trample

static void envUnitsStep(Simulation& sim, GameCore& m, EnvState& st) {
    const EnvDef& D = rulesOf(sim.world());
    const EnvWeatherDef& W = D.weather;
    if (!W.blizzard) return;
    World& w = sim.world();
    const Real delta = (st.blizzardState == 0 ? sim.dt() : Real{}) / W.blizzardKillSpeed;
    for (Entity e : envUnits(sim, m)) {
        EnvBlizzard* found = w.tryGet<EnvBlizzard>(e);
        if (!found) { found = &w.add<EnvBlizzard>(e); found->resist = envRange(sim, W.blizzardResistMin, W.blizzardResistMax); }
        EnvBlizzard& eu = *found;
        if (delta <= Real{} || !w.has<LaneWalker>(e)) continue;   // only units on the way between buildings freeze
        eu.blizzard -= delta / fxMax(eu.resist, Real::fromRatio(1, 100));
        if (eu.blizzard <= Real{}) envKill(sim, m, st, e, true);
    }
}

static void envTrampleStep(Simulation& sim, GameCore& m, EnvState& st) {
    const EnvDef& D = rulesOf(sim.world());
    if (D.trample.empty()) return;
    const GridFieldsData* gf = gridFieldsData(sim.world());
    World& w = sim.world();
    for (auto& t : D.trample) {
        if (t.field < 0) continue;
        const GridFieldDef& fd = gf->defs[size_t(t.field)];
        const int32_t add = fd.raw(t.perSecond * sim.dt());
        for (Entity e : envUnits(sim, m)) {
            const bool moving = w.has<LaneWalker>(e) || (w.has<Mobile>(e) && w.get<Mobile>(e).moving);
            if (!moving || (m.rules().types[w.get<Unit>(e).type].layer & kLayerAir)) continue;
            Vec3 p = w.get<Transform>(e).pos;
            int cx, cz;
            if (add != 0 && gridFieldCellOf(*gf, t.field, p.x, p.z, cx, cz)) gridFieldWrite(sim, m, t.field, cx, cz, 0, add, 1);
            if (t.killField >= 0 && gridFieldCellOf(*gf, t.killField, p.x, p.z, cx, cz) && gridFieldGet(sim, t.killField, cx, cz) >= t.killAbove) envKill(sim, m, st, e, false);
            if (t.hideStatus >= 0 && gridFieldCellOf(*gf, t.field, p.x, p.z, cx, cz) && fd.toFixed(gridFieldGet(sim, t.field, cx, cz)) > t.hideAbove) {
                EffectCtx ctx; ctx.owner = 0;
                m.addStatus(sim, e, t.hideStatus, Real::fromRatio(1, 5), ctx);
            }
        }
    }
}

// ================================================================= auto skills on splines

static void envAutosStep(Simulation& sim, GameCore& m, EnvState& st) {
    const EnvDef& D = rulesOf(sim.world());
    World& w = sim.world();
    const Real dt = sim.dt();
    for (size_t i = 0; i < D.splines.size(); ++i) {
        const EnvSpline& sp = D.splines[i];
        if (sp.skill < 0 || !sp.enabled) continue;
        bool onScreen = true;
        for (auto& p : sp.points) if (!m.onScreen(sim, p)) onScreen = false;   // multiscreen maps: only splines on the screen emit
        if (!onScreen) { st.autos[i].late = true; continue; }
        EnvAuto& au = st.autos[i];
        // emission
        if (!(sp.emitPeriod <= Real{} && au.timer <= Real{} && !au.late)) {
            au.timer -= dt;
            if (au.timer <= Real{}) {
                au.late = false;
                std::vector<Entity> areas;
                envCast(sim, m, 0, sp.skill, sp.points.front(), kNullEntity, &areas);
                if (sp.points.size() > 1) for (Entity a : areas) au.moving.push_back({a, Real{}});
                au.timer += sp.emitPeriod;
            }
        }
        // the emitted areas ride along the spline
        for (size_t k = 0; k < au.moving.size();) {
            auto& mv = au.moving[k];
            if (!w.alive(mv.area)) { au.moving.erase(au.moving.begin() + long(k)); continue; }
            mv.dist += dt * sp.velocity;
            if (sp.loop && sp.emitPeriod <= Real{} && sp.length > Real{}) while (mv.dist >= sp.length) mv.dist -= sp.length;
            Vec3 target = sp.at(mv.dist);
            Transform& t = w.get<Transform>(mv.area);
            Vec3 cur{t.pos.x, Real{}, t.pos.z};
            moveTowards(cur, target, dt * sp.velocity);
            t.pos.x = cur.x; t.pos.z = cur.z;
            if (mv.dist < Real{} || mv.dist > sp.length) { w.destroyLater(mv.area); au.moving.erase(au.moving.begin() + long(k)); continue; }
            ++k;
        }
    }
}

// ================================================================= speed hook

void envSpeed(Simulation& sim, const GameCore& m, Entity e, Real& add, Real& mul) {
    const EnvDef& D = rulesOf(sim.world());
    EnvState* st = envState(sim);
    if (!st) return;
    World& w = sim.world();
    const Unit& u = w.get<Unit>(e);
    const UnitType& t = m.rules().types[u.type];
    if (t.structure) return;
    const Vec3 p = w.get<Transform>(e).pos;
    const bool air = t.layer & kLayerAir;
    const Real one = Real::fromInt(1);
    // blizzard health: lerp(blizzardSpeed * speed, speed, health)
    const EnvBlizzard* bz = D.weather.blizzard ? w.tryGetConst<EnvBlizzard>(e) : nullptr;
    if (bz) {
        const Real hb = fxClamp(bz->blizzard, Real{}, one);
        mul *= D.weather.blizzardSpeed + (one - D.weather.blizzardSpeed) * hb;
    }
    // zones (ground only): speed / slowdown; water zones dry out with the puddles (summer rain)
    bool road = false;
    if (!air)
        for (auto& z : D.zones) {
            if (!z.contains(p)) continue;
            if (z.kind == EnvZoneKind::Road) road = true;
            Real slow = z.slowdown;
            if (z.kind == EnvZoneKind::Water && !D.weather.winter) slow = slow + (one - slow) * (one - st->puddles);
            if (slow > Real{}) mul = mul / slow;
            break;   // the first zone containing the point
        }
    // trample fields: winter speed table / grass lerp
    if (!air && !D.trample.empty()) {
        const GridFieldsData* gf = gridFieldsData(sim.world());
        for (auto& tr : D.trample) {
            int cx, cz;
            if (tr.field < 0 || !gridFieldCellOf(*gf, tr.field, p.x, p.z, cx, cz)) continue;
            const Real v = gf->defs[size_t(tr.field)].toFixed(gridFieldGet(sim, tr.field, cx, cz));
            if (!tr.speed.empty() && !(road && tr.skipRoads)) {
                Real m = one;
                for (auto& row : tr.speed) if (v <= row.first) m = row.second;
                mul *= m;
            }
            if (tr.lerpSpeed >= Real{} && v > Real{}) mul *= one + (tr.lerpSpeed - one) * fxClamp(v, Real{}, one);
        }
    }
    // wind: distance per second along the movement direction
    if (D.wind.enabled && st->windBlow > Real{}) add += envWindMultiplier(sim, u.facing);
}

// ================================================================= hash / saves

void hashEnvironment(Simulation& sim, Hasher& h) {
    EnvState* st = envState(sim);
    if (!st) return;
    h.u32(st->puddlesState | st->snowState << 8 | st->blizzardState << 16 | st->lightningState << 24);
    h.fx(st->puddles); h.fx(st->rainTimer); h.fx(st->snowTimer); h.fx(st->blizzardTimer); h.fx(st->lightningTimer); h.fx(st->lightningKill);
    h.v3(st->windForce); h.fx(st->windBlow); h.fx(st->windIdle); h.i32(st->windDir);
    for (auto& a : st->autos) { h.fx(a.timer); h.u32(uint32_t(a.moving.size())); for (auto& mv : a.moving) h.fx(mv.dist); }
    const World& cw = sim.world();
    for (Entity e : entitiesByIndex<EnvBlizzard>(cw)) { const EnvBlizzard& u = *cw.tryGetConst<EnvBlizzard>(e); h.u32(e.index); h.fx(u.blizzard); }
}

// save io of the environment state (found by ADL from Archive)
static void io(Archive& a, EnvAuto::Moving& x) { a(x.area, x.dist); }
static void io(Archive& a, EnvAuto& x) { a(x.timer, x.late, x.moving); }
void ioEnvironment(Simulation& sim, Archive& a) {
    EnvState* st = envState(sim);
    if (!st) return;
    a(st->puddlesState, st->snowState, st->blizzardState, st->lightningState, st->puddles, st->rainTimer, st->snowTimer, st->snowFill, st->blizzardTimer,
      st->lightningTimer, st->lightningKill, st->lightningPos, st->windForce, st->windBlow, st->windIdle, st->windDir, st->windVisual);
    // fog-seen cells are SideFogSeen components (ECS-only E1.5); the stream keeps the former slot-ordered list
    auto fogSeen = gatherSides(sim.world(), &SideFogSeen::cells);
    a(st->autos, st->weatherKilled, fogSeen);
    if (!a.writing() && a.ok() && !scatterSides(sim.world(), std::move(fogSeen), &SideFogSeen::cells)) a.fail();
    // blizzard health: EnvBlizzard components (ECS-only E2.3), ascending entity index
    if (a.ok()) ioByIndex<EnvBlizzard>(a, sim.world(), [&](EnvBlizzard& b) { a(b.blizzard, b.resist); });
}

// ================================================================= fog of war

// Runs after the vision system. Without explored memory, cells that went out of sight become unexplored again;
// during the first startDuration seconds every player also sees a disc around its first building that shrinks
// from startFowSize to nothing.
void tickEnvironmentFog(Simulation& sim, GameCore& m) {
    const EnvDef& D = rulesOf(sim.world());
    EnvState* st = envState(sim);
    if (!st || sim.tick() % 5 != 0) return;   // the vision system runs every 5 ticks
    GameState& gs = m.state(sim);
    if (gs.fogMode == uint8_t(FogMode::None)) return;
    const size_t np = std::min(game::sideCount<game::SideVision>(sim.world()), game::sideCount<game::SideVisibleCells>(sim.world()));
    if (sideCount<SideFogSeen>(sim.world()) < np) return;   // set up with the side seats (Environment::setup)
    const Real t = Real::fromInt(int64_t(sim.tick())) / int64_t(std::max<uint32_t>(sim.tickRate(), 1));
    if (D.fog.startTime > Real{} && t < D.fog.startTime) {
        World& w = sim.world();
        const MapGrid& g = gs.grid;
        const Real r = D.fog.startSize * (Real::fromInt(1) - t / D.fog.startTime);
        const int ri = int(r.floorInt()), e = m.rules().fog.ellipse;
        for (size_t p = 1; p < np; ++p) {
            Entity first;
            w.each<Garrison, Owner>([&](Entity en, Garrison&, Owner& o) { if (!first.valid() && o.player == p) first = en; });
            if (!first.valid()) continue;
            int cx, cy; g.cellXY(w.get<Transform>(first).pos, cx, cy);
            for (int y = std::max(0, cy - ri); y <= std::min(g.h - 1, cy + ri); ++y)
                for (int x = std::max(0, cx - ri); x <= std::min(g.w - 1, cx + ri); ++x) {
                    const int dx = x - cx, dy = (y - cy) * e;
                    if (dx * dx + dy * dy > ri * ri) continue;
                    const size_t i = size_t(g.index(x, y));
                    if (game::sideOf<game::SideVision>(w, p).cells[i] != 2) { game::sideOf<game::SideVision>(w, p).cells[i] = 2; game::sideOf<game::SideVisibleCells>(w, p).cells.push_back(int32_t(i)); }
                }
        }
    }
    if (!D.fog.memory)
        for (size_t p = 1; p < np; ++p) {
            auto& seen = sideOf<SideFogSeen>(sim.world(), p).cells;
            for (int32_t i : seen) if (game::sideOf<game::SideVision>(sim.world(), p).cells[size_t(i)] == 1) game::sideOf<game::SideVision>(sim.world(), p).cells[size_t(i)] = 0;
            seen = game::sideOf<game::SideVisibleCells>(sim.world(), p).cells;
        }
}

} // namespace aiverse::game
