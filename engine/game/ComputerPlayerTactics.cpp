// Computer player, agent-ai-terrain: terrain-aware army control on top of ComputerPlayer's economy.
//   - bases: our anchor and the nearest enemy base; terrain routes between them (ComputerPlayerTerrain), recomputed
//     when the enemy base moves or every two minutes;
//   - rally on high ground in front of the base, waves along waypoints of the route (climbing into the enemy
//     and cells overlooked by higher ground cost extra), a siege spot on high ground before the target,
//     holding back instead of charging uphill into a stronger enemy;
//   - defence of the base, a scout on the highest post along the route, towers at the chokepoint;
//   - escalation when nothing breaks for a while: bigger waves, siege / long range units, economy targets,
//     alternate routes, no retreat;
//   - planets: orbit fleets gathered and sent together to the body with enemy structures, fighting there
//     until the body is clear (separate-planet layouts have no other way to win);
//   - build spots chosen by the bot (lanes between dropoffs and resources kept free, random tie-breaks so
//     mirrored starts don't favour one side), stuck builders released.
#include "ComputerPlayerSystem.h"
#include "ComputerPlayerTerrain.h"
#include <algorithm>
#include <limits>

namespace aiverse::game {

namespace {
Real dist(Vec3 a, Vec3 b) { return Surface::onSphere(a) ? (a - b).length() : (a - b).xz().length(); }
bool controllable(World& w, Entity e, const Unit& u) {
    if (u.flags & (kUnitOffMap | kUnitPossessed | kUnitFollower)) return false;   // followers: top-down squads
    auto* n = w.tryGet<Needs>(e);
    return !n || !n->leaving;
}
bool idleOrders(const Orders& ord) {
    return ord.queue.empty() || (ord.queue.front().type == OrderType::Need && (ord.queue.front().param & 0xFF) == kNeedWork);
}
int64_t strengthOf(const UnitType& t, const Unit& u) {
    Real dps{};
    for (auto& wd : t.weapons) dps += wd.damage / fxMax(wd.cooldown, Real::fromRatio(1, 10));
    return (u.hp.toInt() + 1) * (dps.toInt() + 1);
}
Real bestRange(const UnitType& t) {
    Real r{};
    for (auto& wd : t.weapons) r = fxMax(r, wd.range);
    return r;
}
} // namespace


void ComputerPlayerSystem::applyRulesConfig(Simulation& sim, GameCore& m) {
    if (memory.configured) return;
    memory.configured = true;
    const AIRules& a = m.rules().ai;
    if (a.workersPerBase >= 0) memory.cfg.workersPerBase = a.workersPerBase;
    else {
        // slow gatherers (e.g. 10 units of a resource in 32 s) need more of them to pay for an army: about 10 resources a second
        // from the base, up to a quarter of the population cap
        Real rate{};
        for (auto& t : m.rules().types)
            if (t.worker) for (auto& g : t.gathers) if (g.time > Real{}) rate = fxMax(rate, g.carry / g.time);
        if (rate > Real{} && rate < Real::fromRatio(7, 10)) {
            const int64_t want = (Real::fromInt(10) / rate).toInt();
            const int64_t cap = std::min<int64_t>(m.rules().supplyCap.toInt() / 4, std::numeric_limits<int>::max());
            const int64_t upper = std::max<int64_t>(memory.cfg.workersPerBase, cap);
            memory.cfg.workersPerBase = static_cast<int>(std::clamp<int64_t>(want, memory.cfg.workersPerBase, upper));
        }
    }
    if (a.firstAttackArmy >= 0) memory.cfg.firstAttackArmy = a.firstAttackArmy;
    if (a.armyGrowth >= 0) memory.cfg.armyGrowth = a.armyGrowth;
    if (a.maxAttackArmy >= 0) memory.cfg.maxAttackArmy = a.maxAttackArmy;
    if (a.towers >= 0) memory.cfg.towers = a.towers;
    if (a.scouts >= 0) memory.cfg.scouts = a.scouts;
    if (a.invasionSize >= 0) memory.cfg.invasionSize = a.invasionSize;
    if (a.climbWeight >= 0) memory.cfg.climbWeight = a.climbWeight;
    if (a.exposureWeight >= 0) memory.cfg.exposureWeight = a.exposureWeight;
    if (a.escalateSeconds >= 0) memory.cfg.escalateSeconds = uint32_t(a.escalateSeconds);
    if (a.terrain >= 0) memory.cfg.terrain = a.terrain != 0;
    // map players[i].ai (immutable map data, re-applied identically after a load): preset, then the slot's own keys
    if (const AIPlayerRules* s = aiPlayerRules(sim, player_); s && s->set) {
        if (!s->preset.empty()) applyAIPreset(memory.cfg, s->preset);
        const AIRules& k = s->knobs;
        if (k.workersPerBase >= 0) memory.cfg.workersPerBase = k.workersPerBase;
        if (k.firstAttackArmy >= 0) memory.cfg.firstAttackArmy = k.firstAttackArmy;
        if (k.armyGrowth >= 0) memory.cfg.armyGrowth = k.armyGrowth;
        if (k.maxAttackArmy >= 0) memory.cfg.maxAttackArmy = k.maxAttackArmy;
        if (k.towers >= 0) memory.cfg.towers = k.towers;
        if (k.scouts >= 0) memory.cfg.scouts = k.scouts;
        if (k.invasionSize >= 0) memory.cfg.invasionSize = k.invasionSize;
        if (k.climbWeight >= 0) memory.cfg.climbWeight = k.climbWeight;
        if (k.exposureWeight >= 0) memory.cfg.exposureWeight = k.exposureWeight;
        if (k.escalateSeconds >= 0) memory.cfg.escalateSeconds = uint32_t(k.escalateSeconds);
        if (k.terrain >= 0) memory.cfg.terrain = k.terrain != 0;
        if (s->thinkTicks > 0) memory.cfg.thinkTicks = uint32_t(s->thinkTicks);
        if (s->aggressionMilli > 0) memory.cfg.aggression = Real::fromRatio(s->aggressionMilli, 1000);
        memory.cfg.maxAttackArmy = std::max(memory.cfg.maxAttackArmy, memory.cfg.firstAttackArmy);
    }
}

void ComputerPlayerSystem::ensureTerrain(Simulation& sim, GameCore& m) {
    if (memory.terr) return;
    auto t = std::make_shared<AITerrain>();
    t->build(sim, m, memory.savedPass.empty() ? nullptr : &memory.savedPass);
    memory.savedPass.clear();
    memory.terr = t;
}

// Our anchor (key structure, else the first structure) and the nearest enemy base; routes and the posts on them.
void ComputerPlayerSystem::refreshBases(Simulation& sim, GameCore& m) {
    World& w = sim.world();
    const Rules& R = m.rules();
    const MapGrid& g = m.state(sim).grid;
    Entity anchor;
    bool anchorKey = false;
    w.each<Unit, Owner>([&](Entity e, Unit& u, Owner& o) {
        if (o.player != player_ || !R.types[u.type].structure || (u.flags & kUnitOffMap)) return;
        const bool k = R.types[u.type].key;
        if (!anchor.valid() || (k && !anchorKey)) { anchor = e; anchorKey = k; }
    });
    if (!anchor.valid()) {   // no structures (MCV, commander only): the first own unit
        w.each<Unit, Owner>([&](Entity e, Unit& u, Owner& o) { if (o.player == player_ && !anchor.valid() && !(u.flags & kUnitOffMap)) anchor = e; });
    }
    memory.hasHome = anchor.valid();
    if (!memory.hasHome) return;
    memory.home = w.get<Transform>(anchor).pos;
    memory.homeCell = g.cellOf(memory.home);
    // nearest enemy base: their key structure (else any structure) closest to us, same body first
    const Surface* S = m.surface(sim);
    const int hb = S ? S->bodyAt(memory.home) : 0;
    Entity best;
    Real bestD{};
    bool bestSame = false;
    w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& tr) {
        if (o.player == kHostileNeutral || !m.hostile(sim, player_, o.player) || u.hp <= Real{} || (u.flags & kUnitOffMap)) return;
        const UnitType& t = R.types[u.type];
        if (!t.structure && !t.key) return;
        const bool same = !S || S->bodyAt(tr.pos) == hb;
        Real d = dist(tr.pos, memory.home) - (t.key ? Real::fromInt(6) : Real{});
        if (!same) d = Real::fromInt(100000) + (tr.pos - memory.home).length();
        if (!best.valid() || d < bestD) { best = e; bestD = d; bestSame = same; }
    });
    memory.hasEnemy = best.valid();
    memory.enemyOffBody = memory.hasEnemy && !bestSame;
    if (!memory.hasEnemy) return;
    memory.enemyHome = w.get<Transform>(best).pos;
    memory.enemyCell = bestSame ? g.cellOf(memory.enemyHome) : -1;
    if (!memory.cfg.terrain || !memory.terr || memory.enemyCell < 0 || memory.homeCell < 0) { memory.mainRoute.clear(); memory.altRoute.clear(); return; }
    const uint32_t now = sim.tick();
    const bool moved = memory.routeEnemyCell < 0 || dist(g.centerOf(memory.routeEnemyCell), memory.enemyHome) > Real::fromInt(8);
    if (!moved && now < memory.routeTick + 120 * sim.tickRate() && !memory.mainRoute.empty()) return;
    memory.routeTick = now;
    memory.routeEnemyCell = memory.enemyCell;
    const AITerrain& T = *memory.terr;
    T.route(g, memory.homeCell, memory.enemyCell, memory.cfg.climbWeight * 10, memory.cfg.exposureWeight * 10, nullptr, memory.mainRoute);
    // alternate route: the main route's corridor (3 cells around it) costs extra
    memory.altRoute.clear();
    if (!memory.mainRoute.empty()) {
        std::vector<uint16_t> avoid(size_t(T.cells), 0);
        for (size_t i = memory.mainRoute.size() / 5; i + memory.mainRoute.size() / 5 < memory.mainRoute.size(); ++i)
            for (int dy = -3; dy <= 3; ++dy)
                for (int dx = -3; dx <= 3; ++dx) { const int n = g.offsetCell(memory.mainRoute[i], dx, dy); if (n >= 0) avoid[size_t(n)] = 60; }
        T.route(g, memory.homeCell, memory.enemyCell, memory.cfg.climbWeight * 10, memory.cfg.exposureWeight * 10, &avoid, memory.altRoute);
        if (memory.altRoute.size() > memory.mainRoute.size() * 8 / 5) memory.altRoute.clear();   // much longer: not worth it
    }
    // posts along the main route
    memory.hasRally = false; memory.chokeCell = -1; memory.watchCell = -1;
    const int n = int(memory.mainRoute.size());
    if (n < 4) return;
    auto around = [&](int idx, int r, auto&& score) {   // best walkable cell within r of route cell idx
        int bc = -1;
        int64_t bs = 0;
        for (int dy = -r; dy <= r; ++dy)
            for (int dx = -r; dx <= r; ++dx) {
                const int c = g.offsetCell(memory.mainRoute[size_t(idx)], dx, dy);
                if (c < 0 || !T.pass[size_t(c)] || g.blocked[size_t(c)]) continue;
                const int64_t s = score(c) * 8 + int64_t(memory.rng.below(8));
                if (bc < 0 || s > bs) { bc = c; bs = s; }
            }
        return bc;
    };
    // rally: 9..14 steps out of the base, the highest well-covered ground near the route
    {
        int bestC = -1;
        int64_t bestS = 0;
        for (int i = std::min(9, n / 3); i <= std::min(14, n / 3 + 2) && i < n; i += 1) {
            const int c = around(i, 3, [&](int c) { return int64_t(T.elev[size_t(c)]) * 4 - int64_t(T.over[size_t(c)]) * 4 + T.clear[size_t(c)] * 8; });
            if (c < 0) continue;
            const int64_t s = int64_t(T.elev[size_t(c)]) * 4 - int64_t(T.over[size_t(c)]) * 4 + T.clear[size_t(c)] * 8;
            if (bestC < 0 || s > bestS) { bestC = c; bestS = s; }
        }
        if (bestC >= 0) { memory.rally = g.centerOf(bestC); memory.hasRally = true; }
    }
    // chokepoint on our side: the narrowest cell in the first 45% of the route (outside the base)
    {
        int bestW = 99;
        for (int i = 6; i < n * 45 / 100; ++i) {
            const int c = memory.mainRoute[size_t(i)];
            if (T.clear[size_t(c)] < bestW) { bestW = T.clear[size_t(c)]; memory.chokeCell = c; }
        }
        if (bestW > 4) memory.chokeCell = -1;
    }
    // watch post: the most prominent ground in the middle of the route (on flat maps: 40% of the way)
    if (T.relief) {
        int64_t bs = 0;
        for (int i = n / 4; i <= n * 65 / 100; i += 2) {
            const int c = around(i, 5, [&](int c) { return int64_t(T.crest[size_t(c)]) * 4 + T.elev[size_t(c)] - int64_t(T.over[size_t(c)]) * 4; });
            if (c < 0) continue;
            const int64_t s = int64_t(T.crest[size_t(c)]) * 4 + T.elev[size_t(c)] - int64_t(T.over[size_t(c)]) * 4;
            if (memory.watchCell < 0 || s > bs) { memory.watchCell = c; bs = s; }
        }
    } else memory.watchCell = memory.mainRoute[size_t(n * 2 / 5)];
}

// Build spot near `near`: valid placement with a one-cell gap, off the lanes between dropoffs and resources,
// close to `near` (behind it, away from the enemy, unless defensive: then on high ground), random tie-breaks.
bool ComputerPlayerSystem::findSpot(Simulation& sim, GameCore& m, uint16_t type, Vec3 near, int radius, Vec3& out, bool defensive) {
    World& w = sim.world();
    const Rules& R = m.rules();
    MapGrid& g = m.state(sim).grid;
    const Surface* S = m.surface(sim);
    const UnitType& t = R.types[type];
    const int c0 = g.cellOf(near);
    if (c0 < 0) return false;
    // lanes: straight lines from own dropoffs to resource nodes within 14 cells of them
    std::vector<int> laneCells;
    if (!defensive && !S) {
        std::vector<Vec3> drops, nodes;
        w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& tr) {
            const UnitType& ut = R.types[u.type];
            if (o.player == player_ && ut.structure && ut.dropoffMask && dist(tr.pos, near) < Real::fromInt(radius + 16)) drops.push_back(tr.pos);
            if (w.has<ResourceStock>(e) && dist(tr.pos, near) < Real::fromInt(radius + 20)) nodes.push_back(tr.pos);
        });
        for (Vec3 d : drops)
            for (Vec3 nd : nodes) {
                if (dist(d, nd) > Real::fromInt(14)) continue;
                int x0 = g.cellX(d.x), y0 = g.cellY(d.z), x1 = g.cellX(nd.x), y1 = g.cellY(nd.z);
                const int steps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
                for (int s = 0; s <= steps; ++s) {
                    const int x = x0 + (steps ? (x1 - x0) * s / steps : 0), y = y0 + (steps ? (y1 - y0) * s / steps : 0);
                    for (int oy = -1; oy <= 1; ++oy)   // workers need a corridor, not a line
                        for (int ox = -1; ox <= 1; ++ox)
                            if (g.inside(x + ox, y + oy)) laneCells.push_back(g.index(x + ox, y + oy));
                }
            }
        std::sort(laneCells.begin(), laneCells.end());
        laneCells.erase(std::unique(laneCells.begin(), laneCells.end()), laneCells.end());
    }
    auto onLane = [&](int x0, int y0) {
        int hits = 0;
        for (int y = y0 - 1; y <= y0 + t.footprintH; ++y)
            for (int x = x0 - 1; x <= x0 + t.footprintW; ++x)
                if (g.inside(x, y) && std::binary_search(laneCells.begin(), laneCells.end(), g.index(x, y))) ++hits;
        return hits;
    };
    Vec2 away{};
    if (memory.hasEnemy && !memory.enemyOffBody) {
        away = S ? S->toPlane(near, near - memory.enemyHome).xz() : (near - memory.enemyHome).xz();
        const Real al = away.length();
        if (al > Real{}) away = away / al;
    }
    const uint32_t now = sim.tick();
    bool found = false;
    int64_t bestScore = 0;
    for (int dy = -radius; dy <= radius; ++dy)
        for (int dx = -radius; dx <= radius; ++dx) {
            Vec3 p;
            if (S) {
                const int n = S->offset(c0, dx, dy);
                if (n < 0) continue;
                p = GameCore::snapToFootprint(t, S->cellCenter(n), S);
            } else {
                int cx, cy; g.cellXY(near, cx, cy);
                p = GameCore::snapToFootprint(t, {Real::fromInt(cx + dx) + Real::fromRatio(1, 2), Real{}, Real::fromInt(cy + dy) + Real::fromRatio(1, 2)});
            }
            int x0, y0;
            GameCore::footprintAt(t, p, x0, y0, S);
            if (x0 < 0 && S) continue;
            const int gap = defensive ? 0 : 1;   // towers / outposts may stand close to trees and cliffs
            if (!g.areaBuildable(x0 - gap, y0 - gap, t.footprintW + 2 * gap, t.footprintH + 2 * gap)) continue;
            const int pc = g.cellOf(p);
            bool bad = false;
            for (auto& [c, until] : memory.badSpots) if (until > now && c == pc) bad = true;
            if (bad || !m.canPlace(sim, player_, type, p)) continue;
            if (!defensive && memory.hasRally && dist(p, memory.rally) < Real::fromInt(5)) continue;   // the army gathers there
            const Vec2 d = S ? S->toPlane(near, p - near).xz() : (p - near).xz();
            int64_t score = (d.length() * 16).toInt();
            if (defensive) {
                if (memory.terr && pc >= 0) score -= int64_t(memory.terr->elev[size_t(pc)]) * 16 / AITerrain::kUnit;   // a level up = one cell closer
            } else {
                score -= (d.dot(away) * 8).toInt();   // behind the core
                if (!laneCells.empty()) score += int64_t(onLane(x0, y0)) * 40;
            }
            score = score * 8 + int64_t(memory.rng.below(8));
            if (!found || score < bestScore) { bestScore = score; out = p; found = true; }
        }
    return found;
}

// Builders that walk to a site for too long (unreachable, blocked) are stopped and the spot is avoided.
void ComputerPlayerSystem::watchBuilders(Simulation& sim, GameCore& m) {
    World& w = sim.world();
    const uint32_t now = sim.tick(), limit = 40 * sim.tickRate();
    std::vector<StuckBuild> next;
    w.each<Unit, Owner, Orders>([&](Entity e, Unit&, Owner& o, Orders& ord) {
        if (o.player != player_ || ord.queue.empty()) return;
        const Order& f = ord.queue.front();
        if (f.type != OrderType::Build) return;
        if (f.target.valid()) {
            // building but no progress (the builder can't get to the site, our own idle units stand around it):
            // clear the idle units off after 15 s, give up on the site after 60 s
            auto* cs = w.tryGet<Construction>(f.target);
            if (!cs || !w.alive(f.target)) return;
            StuckBuild sb{e.packed(), now, w.get<Transform>(f.target).pos, cs->progress};
            for (auto& old : memory.buildWatch)
                if (old.entity == sb.entity && old.point == sb.point && old.progress == sb.progress) sb.since = old.since;
            if (now > sb.since + 15 * sim.tickRate() && now <= sb.since + 15 * sim.tickRate() + memory.cfg.thinkTicks * 2) {
                std::vector<Entity> off;
                w.each<Unit, Owner, Transform, Orders>([&](Entity u, Unit& uu, Owner& uo, Transform& ut, Orders& uord) {
                    if (uo.player != player_ || u == e || m.rules().types[uu.type].structure || !uord.queue.empty()) return;
                    if (dist(ut.pos, sb.point) < Real::fromInt(4)) off.push_back(u);
                });
                if (!off.empty()) {
                    Vec3 away = memory.hasRally && dist(memory.rally, sb.point) > Real::fromInt(6) ? memory.rally : memory.home;
                    Command c; c.type = kCmdMove; c.units = off; c.point = away; send(sim, c);
                }
            }
            if (now > sb.since + 60 * sim.tickRate()) {
                Command c; c.type = kCmdStop; c.units = {e}; send(sim, c);
                return;
            }
            next.push_back(sb);
            return;
        }
        if (f.state > 1) return;
        StuckBuild sb{e.packed(), now, f.point, Real{}};
        for (auto& old : memory.buildWatch)
            if (old.entity == sb.entity && old.point == f.point && old.progress == Real{}) sb.since = old.since;
        if (now > sb.since + limit) {
            Command c; c.type = kCmdStop; c.units = {e}; send(sim, c);
            memory.badSpots.push_back({m.state(sim).grid.cellOf(f.point), now + 180 * sim.tickRate()});
            return;
        }
        next.push_back(sb);
    });
    memory.buildWatch = next;
    memory.badSpots.erase(std::remove_if(memory.badSpots.begin(), memory.badSpots.end(), [&](auto& b) { return b.second <= now; }), memory.badSpots.end());
}

// Towers: a defensive structure or two at the chokepoint toward the enemy (or in front of the base); on
// planets whose enemies come only from orbit, next to the base with weapons that reach the orbit.
bool ComputerPlayerSystem::buildTowers(Simulation& sim, GameCore& m) {
    if (memory.cfg.towers <= 0 || !memory.hasHome || !memory.hasEnemy) return false;
    World& w = sim.world();
    const Rules& R = m.rules();
    const MapGrid& g = m.state(sim).grid;
    int towers = 0;
    std::vector<uint8_t> canBuild(R.types.size(), 0);
    w.each<Unit, Owner>([&](Entity, Unit& u, Owner& o) {
        if (o.player != player_) return;
        const UnitType& t = R.types[u.type];
        if (t.structure && !t.weapons.empty() && t.produces.empty()) ++towers;
        for (uint16_t b : t.builds) canBuild[b] = 1;
    });
    // only after the enemy came to our base, and not in a stalemate (towers there only make it last)
    if (towers >= memory.cfg.towers || !memory.raided || memory.escalation > 0) return false;
    const uint8_t want = memory.enemyOffBody ? kLayerOrbit : kLayerGround;
    int pick = -1;
    int64_t bestCost = 0;
    for (size_t ti = 0; ti < R.types.size(); ++ti) {
        const UnitType& t = R.types[ti];
        if (!canBuild[ti] || !t.structure || t.weapons.empty() || !t.produces.empty() || t.placeOn != kNoType) continue;
        bool hits = false;
        for (auto& wd : t.weapons) if (wd.targets & want) hits = true;
        if (!hits || !m.canTrain(sim, player_, uint16_t(ti))) continue;
        int64_t cost = 0;
        for (auto& a : t.cost) cost += a.value.toInt();
        if (pick < 0 || cost < bestCost) { pick = int(ti); bestCost = cost; }
    }
    if (pick < 0) return false;
    Vec3 at = memory.home;
    if (!memory.enemyOffBody) {
        if (memory.chokeCell >= 0 && dist(g.centerOf(memory.chokeCell), memory.home) < Real::fromInt(24)) at = g.centerOf(memory.chokeCell);
        else if (memory.mainRoute.size() > 12) at = g.centerOf(memory.mainRoute[std::min<size_t>(8, memory.mainRoute.size() / 3)]);
    }
    Vec3 spot;
    if (!findSpot(sim, m, uint16_t(pick), at, 5, spot, true) && !findSpot(sim, m, uint16_t(pick), memory.home, 8, spot, true)) return false;
    return build(sim, m, uint16_t(pick), 0, &spot);
}

// Weighted choice among trainable combat units: long range / siege when escalating, orbit units when the
// enemy can only be reached through orbit.
int ComputerPlayerSystem::pickUnit(Simulation& sim, GameCore& m, const std::vector<uint16_t>& opts) {
    const Rules& R = m.rules();
    std::vector<int64_t> wt(opts.size(), 4);
    bool anyOrbit = false;
    for (uint16_t o : opts) if (R.types[o].layer & kLayerOrbit) anyOrbit = true;
    // stalemate: units that break buildings (vs the enemy's toughest one), a little more reach
    int target = -1;
    if (memory.escalation > 0)
        sim.world().each<Unit, Owner>([&](Entity, Unit& u, Owner& o) {
            const UnitType& t = R.types[u.type];
            if (o.player == kHostileNeutral || !m.hostile(sim, player_, o.player) || !t.structure || !t.countsForVictory || t.invulnerable) return;
            if (target < 0 || t.maxHp > R.types[size_t(target)].maxHp) target = int(u.type);
        });
    Real topDps{};
    if (target >= 0) for (uint16_t o : opts) topDps = fxMax(topDps, structureDps(R, R.types[o], R.types[size_t(target)]));
    for (size_t i = 0; i < opts.size(); ++i) {
        const UnitType& t = R.types[opts[i]];
        if (memory.escalation > 0 && !t.structure) wt[i] += bestRange(t).toInt() / 2;
        if (topDps > Real{}) wt[i] += (structureDps(R, t, R.types[size_t(target)]) * 8 / topDps).toInt();
        if (memory.enemyOffBody && anyOrbit) wt[i] = (t.layer & kLayerOrbit) ? wt[i] * 12 : 1;
    }
    int64_t total = 0;
    for (auto v : wt) total += v;
    int64_t r = int64_t(memory.rng.below(uint32_t(std::max<int64_t>(1, total))));
    for (size_t i = 0; i < opts.size(); ++i) { if (r < wt[i]) return opts[i]; r -= wt[i]; }
    return opts.back();
}

// Planets: orbit fleets invade other bodies. Returns true when it used units.
bool ComputerPlayerSystem::planetOps(Simulation& sim, GameCore& m, std::vector<Entity>& idleArmy) {
    const Surface* S = m.surface(sim);
    if (!S || !memory.hasHome) return false;
    World& w = sim.world();
    const Rules& R = m.rules();
    const uint32_t now = sim.tick();
    const int nb = int(S->bodies.size());
    std::vector<int> enemyStructs(size_t(nb), 0);
    std::vector<uint8_t> hasAny(size_t(nb), 0);
    w.each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& tr) {
        if (o.player == kHostileNeutral || !m.hostile(sim, player_, o.player) || u.hp <= Real{} || (u.flags & kUnitOffMap)) return;
        const int b = S->bodyAt(tr.pos);
        if (b < 0 || b >= nb) return;
        if (R.types[u.type].structure) enemyStructs[size_t(b)]++;
        hasAny[size_t(b)] = 1;
    });
    const int hb = S->bodyAt(memory.home);
    bool used = false;
    // keep invaders busy: in transit -> wait; on the target body -> attack the nearest enemy there; body clear -> next
    if (!memory.invaders.empty()) {
        if (memory.invadeBody >= 0 && memory.invadeBody < nb && !hasAny[size_t(memory.invadeBody)]) {
            int next = -1;
            for (int b = 0; b < nb; ++b) if (enemyStructs[size_t(b)] > 0 && (next < 0 || enemyStructs[size_t(b)] > enemyStructs[size_t(next)])) next = b;
            memory.invadeBody = next >= 0 ? next : hb;
        }
        std::vector<Entity> transit;
        for (Entity e : memory.invaders) {
            const Unit& u = w.get<Unit>(e);
            if (u.flags & kUnitInTransit) continue;
            auto* ord = w.tryGet<Orders>(e);
            if (!ord || !idleOrders(*ord)) continue;
            const Vec3 p = w.get<Transform>(e).pos;
            const int b = S->bodyAt(p);
            if (b != memory.invadeBody) { if (m.canTransit(sim, e, memory.invadeBody)) transit.push_back(e); continue; }
            if (!hasAny[size_t(b)]) continue;
            // nearest enemy structure on this body (else any enemy)
            Entity best; Real bd{};
            w.each<Unit, Owner, Transform>([&](Entity t, Unit& tu, Owner& o, Transform& tr) {
                if (o.player == kHostileNeutral || !m.hostile(sim, player_, o.player) || tu.hp <= Real{} || (tu.flags & kUnitOffMap)) return;
                if (S->bodyAt(tr.pos) != b) return;
                const Real d = dist(tr.pos, p) - (R.types[tu.type].structure ? Real::fromInt(4) : Real{});
                if (!best.valid() || d < bd) { best = t; bd = d; }
            });
            if (best.valid()) { Command c; c.type = kCmdAttack; c.units = {e}; c.point = w.get<Transform>(best).pos; send(sim, c); }
        }
        if (!transit.empty()) { Command t; t.type = kCmdTransit; t.units = transit; t.param = memory.invadeBody; send(sim, t); }
        if (memory.invadeBody == hb) memory.invaders.clear();   // nothing left elsewhere: they become home units again
    }
    // launch: enough idle orbit units at home and a body with enemy structures elsewhere
    int target = -1;
    for (int b = 0; b < nb; ++b) {
        if (b == hb || enemyStructs[size_t(b)] == 0) continue;
        if (target < 0 || (memory.escalation % 2 ? enemyStructs[size_t(b)] < enemyStructs[size_t(target)] : enemyStructs[size_t(b)] > enemyStructs[size_t(target)])) target = b;
    }
    if (target < 0) return used;
    std::vector<Entity> fleet;
    for (Entity e : idleArmy)
        if ((R.types[w.get<Unit>(e).type].layer & kLayerOrbit) && S->bodyAt(w.get<Transform>(e).pos) == hb && m.canTransit(sim, e, target)) fleet.push_back(e);
    const int need = std::min(memory.cfg.invasionSize + 2 * std::min(memory.invasions, 6) + (enemyStructs[size_t(hb)] > 0 ? 4 : 0), 30);
    const bool maxed = sideEconomy(w, player_).supplyUsed * 10 >= sideEconomy(w, player_).supplyCap * 9 && sideEconomy(w, player_).supplyCap > Real{};
    if (int(fleet.size()) < need && !(maxed && fleet.size() >= 3)) return used;
    Command t; t.type = kCmdTransit; t.units = fleet; t.param = target; send(sim, t);
    for (Entity e : fleet) {
        memory.invaders.push_back(e);
        idleArmy.erase(std::remove(idleArmy.begin(), idleArmy.end(), e), idleArmy.end());
    }
    memory.invadeBody = target;
    memory.invadeTick = now;
    ++memory.invasions;
    return true;
}

void ComputerPlayerSystem::tactics(Simulation& sim, GameCore& m, std::vector<Entity>& idleArmy, std::vector<Entity>& army, bool defend) {
    World& w = sim.world();
    const Rules& R = m.rules();
    GameState& gs = m.state(sim);
    const MapGrid& g = gs.grid;
    const Surface* S = m.surface(sim);
    const uint32_t now = sim.tick(), rate = sim.tickRate();
    if (memory.cfg.terrain) ensureTerrain(sim, m);
    refreshBases(sim, m);
    if (!memory.hasHome) return;
    auto usable = [&](Entity e) {
        if (!w.alive(e) || !w.has<Unit>(e) || !w.has<Owner>(e) || w.get<Owner>(e).player != player_) return false;
        const Unit& u = w.get<Unit>(e);
        return u.hp > Real{} && (controllable(w, e, u) || (u.flags & kUnitInTransit));
    };
    auto prune = [&](std::vector<Entity>& v) { v.erase(std::remove_if(v.begin(), v.end(), [&](Entity e) { return !usable(e); }), v.end()); };
    prune(memory.wave_units); prune(memory.scouts); prune(memory.invaders);
    auto inList = [](const std::vector<Entity>& v, Entity e) { return std::find(v.begin(), v.end(), e) != v.end(); };
    auto attack = [&](const std::vector<Entity>& units, Vec3 p) {
        if (units.empty()) return;
        Command c; c.type = kCmdAttack; c.units = units; c.point = p; send(sim, c);
    };
    // enemy structures: kills reset the stalemate clock
    int enemyStructs = 0;
    w.each<Unit, Owner>([&](Entity, Unit& u, Owner& o) {
        if (o.player != kHostileNeutral && m.hostile(sim, player_, o.player) && u.hp > Real{} && R.types[u.type].structure) ++enemyStructs;
    });
    if (memory.enemyStructsSeen >= 0 && enemyStructs < memory.enemyStructsSeen) memory.lastKillTick = now;
    memory.enemyStructsSeen = enemyStructs;
    const uint32_t calm = std::max(memory.lastKillTick, memory.lastEscalateTick);
    if (now > 480 * rate && now > calm + memory.cfg.escalateSeconds * rate && memory.escalation < 3) { ++memory.escalation; memory.lastEscalateTick = now; }

    // nothing left to defend: every unit attacks (a hidden survivor would only drag the match out)
    {
        bool anyStructure = false;
        w.each<Unit, Owner>([&](Entity, Unit& u, Owner& o) { if (o.player == player_ && R.types[u.type].structure) anyStructure = true; });
        std::vector<Entity> all;
        w.each<Unit, Owner, Orders>([&](Entity e, Unit& u, Owner& o, Orders&) {
            if (o.player == player_ && !R.types[u.type].structure && !R.types[u.type].weapons.empty() && u.hp > Real{} && controllable(w, e, u) && !(u.flags & kUnitInTransit)) all.push_back(e);
        });
        if (anyStructure) memory.hadStructure = true;
        if (!anyStructure && memory.hadStructure && !all.empty()) {   // (not before the first base: MCVs, commanders)
            if (now < memory.allInTick) return;
            memory.allInTick = now + 20 * rate;   // also units stuck in other orders (walking into a lost garrison...)
            const Vec3 from = w.get<Transform>(all[0]).pos;
            Entity best; Real bd{};
            w.each<Unit, Owner, Transform>([&](Entity t, Unit& u, Owner& o, Transform& tr) {
                if (!m.hostile(sim, player_, o.player) || o.player == kHostileNeutral || u.hp <= Real{} || (u.flags & kUnitOffMap)) return;
                if (S && S->bodyAt(tr.pos) != S->bodyAt(from)) return;
                const Real d = dist(tr.pos, from) + (R.types[u.type].structure ? Real{} : Real::fromInt(4));
                if (!best.valid() || d < bd) { best = t; bd = d; }
            });
            if (best.valid()) {
                std::vector<Entity> armed, bare;
                for (Entity e : all) (R.types[w.get<Unit>(e).type].weapons.empty() ? bare : armed).push_back(e);
                attack(armed, w.get<Transform>(best).pos);   // units without weapons (garrison walkers) are left alone
            }
            return;
        }
    }
    if (S) planetOps(sim, m, idleArmy);
    std::vector<Entity> home, homeIdle;
    for (Entity e : army) if (!inList(memory.wave_units, e) && !inList(memory.scouts, e) && !inList(memory.invaders, e)) home.push_back(e);
    for (Entity e : idleArmy) if (!inList(memory.wave_units, e) && !inList(memory.scouts, e) && !inList(memory.invaders, e)) homeIdle.push_back(e);
    const int hb = S ? S->bodyAt(memory.home) : 0;
    // scripted wave sides (heroes from the surface) are everybody's enemy, not the opponent to beat: they don't stop
    // finishing the opponent and are second choice as a target
    auto waveSide = [&](uint8_t pl) { return std::find(gs.wavePlayers.begin(), gs.wavePlayers.end(), pl) != gs.wavePlayers.end(); };
    auto bodyOk = [&](Entity e, Vec3 p) { return !S || S->bodyAt(w.get<Transform>(e).pos) == S->bodyAt(p); };
    // can our ground army get there at all? (a sealed cave of heroes in the middle of a dungeon map kept the army
    // attack-moving at it forever: never idle, never a wave). Flat maps only, computed on first use this think.
    std::vector<uint8_t> reach;
    auto reachable = [&](Vec3 p, const UnitType& t) {
        if (S || (t.layer & kLayerAir)) return true;
        if (reach.empty()) {
            reach.assign(g.flags.size(), 0);
            int hx, hy; g.cellXY(memory.home, hx, hy);
            g.nearestPassable(hx, hy, kLayerGround, 6);
            if (!g.inside(hx, hy)) { reach.assign(g.flags.size(), 1); return true; }
            std::vector<int> q{g.index(hx, hy)};
            reach[size_t(q[0])] = 1;
            static const int dx4[4] = {1, -1, 0, 0}, dy4[4] = {0, 0, 1, -1};
            for (size_t qi = 0; qi < q.size(); ++qi) {
                const int x = q[qi] % g.w, y = q[qi] / g.w;
                for (int k = 0; k < 4; ++k) {
                    const int nx = x + dx4[k], ny = y + dy4[k];
                    if (!g.inside(nx, ny) || reach[size_t(g.index(nx, ny))] || !g.canStep(x, y, nx, ny, kLayerGround)) continue;
                    reach[size_t(g.index(nx, ny))] = 1;
                    q.push_back(g.index(nx, ny));
                }
            }
        }
        // a structure stands on blocked cells: any reachable cell next to it will do
        int cx, cy; g.cellXY(p, cx, cy);
        const int r = t.structure ? std::max(t.footprintW, t.footprintH) / 2 + 1 : 1;
        for (int y = cy - r; y <= cy + r; ++y)
            for (int x = cx - r; x <= cx + r; ++x) if (g.inside(x, y) && reach[size_t(g.index(x, y))]) return true;
        return false;
    };

    // ---- defence: hostile units close to our structures
    {
        Vec3 sum{};
        int n = 0;
        int64_t threat = 0;
        std::vector<Vec3> mine;
        w.each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& tr) {
            if (o.player == player_ && R.types[u.type].structure) mine.push_back(tr.pos);
        });
        w.each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& tr) {
            if (o.player == kHostileNeutral || !m.hostile(sim, player_, o.player) || u.hp <= Real{} || (u.flags & kUnitOffMap)) return;
            const UnitType& t = R.types[u.type];
            if (t.structure || t.weapons.empty()) return;
            if (!reachable(tr.pos, t)) return;
            for (Vec3 p : mine)
                if (dist(p, tr.pos) < Real::fromInt(14)) { sum += tr.pos; ++n; threat += strengthOf(t, u); return; }
        });
        if (n > 0) {
            if (n >= 3) memory.raided = true;
            const Vec3 at = sum / Real::fromInt(n);
            // enough defenders to beat it twice over, nearest first (the rest stay free for waves: a war of skirmishes
            // at the border kept every unit of both keepers busy defending and no wave ever left)
            std::vector<std::pair<Real, Entity>> cand;
            int64_t ours = 0, engaged = 0;
            for (Entity e : home) {
                if (!bodyOk(e, at)) continue;
                const int64_t st = strengthOf(R.types[w.get<Unit>(e).type], w.get<Unit>(e));
                ours += st;
                auto* ord = w.tryGet<Orders>(e);
                if (ord && (idleOrders(*ord) || ord->queue.front().type == OrderType::Move)) cand.push_back({dist(w.get<Transform>(e).pos, at), e});
                else if (ord && !ord->queue.empty() && (ord->queue.front().type == OrderType::AttackMove || ord->queue.front().type == OrderType::Attack)) engaged += st;
            }
            std::sort(cand.begin(), cand.end(), [](auto& a, auto& b) { return a.first != b.first ? a.first < b.first : a.second.index < b.second.index; });
            std::vector<Entity> go;
            for (auto& [d, e] : cand) {
                if (engaged > threat * 2) break;
                go.push_back(e);
                engaged += strengthOf(R.types[w.get<Unit>(e).type], w.get<Unit>(e));
            }
            attack(go, at);
            for (Entity e : go) homeIdle.erase(std::remove(homeIdle.begin(), homeIdle.end(), e), homeIdle.end());
            // overwhelmed at home while a wave is away: call it back
            if (threat > ours * 3 / 2 && !memory.wave_units.empty() && memory.escalation < 3) {
                attack(memory.wave_units, at);
                memory.wave_units.clear(); memory.waypoints.clear();
            }
        }
    }

    // ---- finish: the enemy fields no armed unit any more -> the whole army (not only the units that happen to be
    //      idle: trickling waves of three never finish a base) goes for their weakest structure that still counts
    bool finishing = false;
    if (!defend && memory.hasEnemy && !memory.enemyOffBody && enemyStructs > 0 && now > 180 * rate) {
        bool armed = false;
        Entity tgt;
        Real tgtHp{};
        w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& tr) {
            if (o.player == kHostileNeutral || waveSide(o.player) || !m.hostile(sim, player_, o.player) || u.hp <= Real{} || (u.flags & kUnitOffMap)) return;
            if (S && S->bodyAt(tr.pos) != hb) return;
            const UnitType& t = R.types[u.type];
            if (!t.structure) { if (!t.weapons.empty() && !t.worker) armed = true; return; }
            if (!t.countsForVictory || t.invulnerable) return;
            if (!tgt.valid() || u.hp < tgtHp) { tgt = e; tgtHp = u.hp; }
        });
        if (!armed && tgt.valid()) {
            finishing = true;
            const Vec3 tp = w.get<Transform>(tgt).pos;
            std::vector<Entity> near, far;
            for (Entity e : army) {
                if (inList(memory.scouts, e) || inList(memory.invaders, e) || !bodyOk(e, tp)) continue;
                auto* ord = w.tryGet<Orders>(e);
                if (!ord) continue;
                const bool busy = !idleOrders(*ord) && ord->queue.front().type != OrderType::Move &&
                                  !(ord->queue.front().type == OrderType::AttackMove && dist(ord->queue.front().point, tp) > Real::fromInt(4));
                if (busy) continue;
                (dist(w.get<Transform>(e).pos, tp) < Real::fromInt(12) ? near : far).push_back(e);
            }
            if (!near.empty()) { Command a; a.type = kCmdAttack; a.units = near; a.target = tgt; send(sim, a); }
            attack(far, tp);
            memory.wave_units.clear(); memory.waypoints.clear();
        }
    }

    // ---- waves
    int needed = finishing ? 1 << 20 : defend ? 1 : std::min(memory.cfg.firstAttackArmy + memory.wave * memory.cfg.armyGrowth, memory.cfg.maxAttackArmy + memory.escalation * 4);
    auto& eco = sideEconomy(w, player_);
    const bool maxed = eco.supplyCap > Real{} && eco.supplyUsed * 10 >= eco.supplyCap * 9 && eco.supplyCap * 10 >= R.supplyCap * 8;
    if (maxed && !finishing) needed = std::min(needed, std::max(4, int(home.size()) * 3 / 4));
    // long stalemate: an army that stopped growing (upkeep eats the income) never reaches a growing wave size
    if (memory.escalation >= 2 && !finishing && !defend) needed = std::min(needed, std::max({4, memory.cfg.firstAttackArmy * 3 / 4, int(home.size()) * 3 / 4}));
    // clearly stronger than everything the enemy fields: go now with what we have
    if (!defend && memory.hasEnemy && int(homeIdle.size()) >= 3 && now > 180 * rate) {   // (not with the start kit)
        int64_t ours = 0, theirs = 0;
        for (Entity e : army) ours += strengthOf(R.types[w.get<Unit>(e).type], w.get<Unit>(e));
        w.each<Unit, Owner>([&](Entity, Unit& u, Owner& o) {
            const UnitType& t = R.types[u.type];
            if (o.player == kHostileNeutral || waveSide(o.player) || !m.hostile(sim, player_, o.player) || u.hp <= Real{} || t.weapons.empty() || t.worker) return;
            theirs += strengthOf(t, u);   // towers count too
        });
        // escalating (nothing broke for minutes): a smaller edge is enough - escalation also asks for bigger waves,
        // which a starved economy never fields, and two equal armies waiting at home is the stalemate itself
        const int64_t edge = memory.escalation >= 2 ? 11 : memory.escalation == 1 ? 15 : 20;   // tenths
        if (ours * 10 >= theirs * edge + 1 && !finishing) needed = std::min(needed, int(homeIdle.size()));
        memory.enemyDefenceless = theirs == 0;
    }
    if (!memory.wave_units.empty()) {
        // ---------- manage the wave in flight
        Vec3 c{};
        int n = 0, idle = 0;
        int64_t ours = 0;
        for (Entity e : memory.wave_units) {
            if (w.get<Unit>(e).flags & kUnitInTransit) continue;
            c += w.get<Transform>(e).pos; ++n;
            ours += strengthOf(R.types[w.get<Unit>(e).type], w.get<Unit>(e));
            auto* ord = w.tryGet<Orders>(e);
            if (ord && idleOrders(*ord)) ++idle;
        }
        if (n > 0) c = c / Real::fromInt(n);
        const bool killed = memory.lastKillTick > memory.waveTick;
        // stuck watchdog: the wave's centre hasn't moved for 30 s (blocked crowd, unreachable point) -> next step
        if (n > 0 && dist(c, memory.waveCentre) > Real::fromInt(2)) { memory.waveCentre = c; memory.waveMoveTick = now; }
        const bool stuck = n > 0 && now > memory.waveMoveTick + 30 * rate;
        if (stuck) memory.waveMoveTick = now;
        if (now > memory.waveTick + 240 * rate) {   // a fresh wave (all idle units, a new target) after 4 min
            memory.wave_units.clear(); memory.waypoints.clear();
        } else if (n * 100 < memory.waveStart * memory.retreatPct && memory.escalation < 3 && !killed) {
            // beaten: back to the rally point, bigger next time
            Command mv; mv.type = kCmdMove; mv.units = memory.wave_units; mv.point = memory.hasRally ? memory.rally : memory.home; send(sim, mv);
            memory.wave_units.clear(); memory.waypoints.clear();
            ++memory.failedWaves;
        } else if (n > 0 && memory.wp < memory.waypoints.size()) {
            const Vec3 wp = memory.waypoints[memory.wp];
            const Real nearR = Real::fromInt(5) + fxSqrt(Real::fromInt(n));
            int near = 0;
            for (Entity e : memory.wave_units) if (!(w.get<Unit>(e).flags & kUnitInTransit) && dist(w.get<Transform>(e).pos, wp) < nearR) ++near;
            const bool last = memory.wp + 1 >= memory.waypoints.size();
            bool advance = near * 10 >= n * 6 || (idle * 10 >= n * 8 && now > memory.wpTick + 5 * rate) || now > memory.wpTick + 45 * rate || stuck;
            if (advance && !last && memory.terr && memory.cfg.terrain) {
                // don't charge uphill into a stronger enemy: wait (and gather reinforcements) for up to 30 s
                const Vec3 nx = memory.waypoints[memory.wp + 1];
                int64_t theirs = 0, theirElev = 0, ourElev = 0;
                int tn = 0;
                w.each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& tr) {
                    if (o.player == kHostileNeutral || !m.hostile(sim, player_, o.player) || u.hp <= Real{} || (u.flags & kUnitOffMap)) return;
                    const UnitType& t = R.types[u.type];
                    if (t.weapons.empty() || dist(tr.pos, nx) > Real::fromInt(10)) return;
                    theirs += strengthOf(t, u);
                    const int cc = g.cellOf(tr.pos);
                    if (cc >= 0) theirElev += memory.terr->elev[size_t(cc)];
                    ++tn;
                });
                const int cc = g.cellOf(c);
                if (cc >= 0) ourElev = memory.terr->elev[size_t(cc)];
                if (tn > 0 && theirElev / tn > ourElev + AITerrain::kUnit / 2 && theirs * 13 / 10 > ours && memory.escalation < 3) {
                    if (memory.holdUntil == 0) memory.holdUntil = now + uint32_t(memory.holdSec) * rate;
                    if (now < memory.holdUntil) {
                        advance = false;
                        // reinforce from home
                        std::vector<Entity> join;
                        for (Entity e : homeIdle) if (bodyOk(e, wp)) join.push_back(e);
                        if (join.size() >= 2) {
                            attack(join, wp);
                            for (Entity e : join) memory.wave_units.push_back(e);
                            homeIdle.clear();
                        }
                    }
                }
            }
            if (advance && !last) {
                ++memory.wp; memory.wpTick = now; memory.holdUntil = 0;
                std::vector<Entity> go;
                for (Entity e : memory.wave_units) if (!(w.get<Unit>(e).flags & kUnitInTransit)) go.push_back(e);
                attack(go, memory.waypoints[memory.wp]);
            } else if (last && (stuck || (idle * 10 >= n * 5 && (now > memory.wpTick + 8 * rate || !w.alive(memory.waveTarget) || w.get<Unit>(memory.waveTarget).hp <= Real{})))) {
                // target gone: the next enemy structure close to the wave (else any enemy), straight there
                Entity best; Real bd{};
                w.each<Unit, Owner, Transform>([&](Entity t, Unit& u, Owner& o, Transform& tr) {
                    if (!m.hostile(sim, player_, o.player) || u.hp <= Real{} || (u.flags & kUnitOffMap)) return;
                    if (S && S->bodyAt(tr.pos) != S->bodyAt(c)) return;
                    Real d = dist(tr.pos, c) + (R.types[u.type].structure ? Real{} : Real::fromInt(8));
                    if (o.player == kHostileNeutral || waveSide(o.player)) d += Real::fromInt(20);
                    if (!best.valid() || d < bd) { best = t; bd = d; }
                });
                if (best.valid()) {
                    memory.waveTarget = best;
                    memory.waypoints.push_back(w.get<Transform>(best).pos);
                    ++memory.wp; memory.wpTick = now;
                    if (dist(memory.waypoints[memory.wp], c) < Real::fromInt(10)) {
                        // close: attack it by name (attack-moves skip what they don't pick up by themselves,
                        // e.g. unfinished construction sites)
                        Command a; a.type = kCmdAttack; a.units = memory.wave_units; a.target = best; send(sim, a);
                    } else attack(memory.wave_units, memory.waypoints[memory.wp]);
                } else { memory.wave_units.clear(); memory.waypoints.clear(); }
            } else {
                // stragglers and units done fighting catch up
                std::vector<Entity> go;
                for (Entity e : memory.wave_units) {
                    auto* ord = w.tryGet<Orders>(e);
                    if (!(w.get<Unit>(e).flags & kUnitInTransit) && ord && idleOrders(*ord) && dist(w.get<Transform>(e).pos, wp) > nearR) go.push_back(e);
                }
                attack(go, wp);
            }
            // reinforcements while the wave is short of its start size
            if (!memory.wave_units.empty() && int(homeIdle.size()) >= std::max(4, needed / 3) && int(memory.wave_units.size()) < memory.waveStart) {
                std::vector<Entity> join;
                for (Entity e : homeIdle) if (bodyOk(e, memory.waypoints[memory.wp])) join.push_back(e);
                attack(join, memory.waypoints[memory.wp]);
                for (Entity e : join) { memory.wave_units.push_back(e); homeIdle.erase(std::remove(homeIdle.begin(), homeIdle.end(), e), homeIdle.end()); }
            }
        } else if (n == 0 && memory.invaders.empty()) {
            // all in transit or gone
            bool anyTransit = false;
            for (Entity e : memory.wave_units) if (w.get<Unit>(e).flags & kUnitInTransit) anyTransit = true;
            if (!anyTransit) { memory.wave_units.clear(); memory.waypoints.clear(); }
        }
    } else if (int(homeIdle.size()) >= needed && memory.hasEnemy) {
        // ---------- launch a wave
        Vec3 c{};
        for (Entity e : homeIdle) c += w.get<Transform>(e).pos;
        c = c / Real::fromInt(int64_t(homeIdle.size()));
        Entity best;
        Real bestD{};
        w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& t) {
            if (!m.hostile(sim, player_, o.player) || u.hp <= Real{} || (u.flags & kUnitOffMap)) return;
            if (defend && dist(t.pos, memory.home) > Real::fromInt(25)) return;
            if (S && S->bodyAt(t.pos) != hb) return;   // other bodies: invasions (planetOps)
            const UnitType& ut = R.types[u.type];
            if (!reachable(t.pos, ut)) return;
            // the nearest enemy, structures a little preferred: their army in the field is a fine target too
            Real d = dist(t.pos, c) - (ut.structure ? Real::fromInt(5) : Real{});
            if (o.player == kHostileNeutral || waveSide(o.player)) d += Real::fromInt(10);
            if (memory.escalation >= 2 && (ut.worker || ut.dropoffMask || !ut.income.empty())) d -= Real::fromInt(8);   // the economy
            d += Real::fromRatio(int64_t(memory.rng.below(64)), 32);   // up to 2 cells: no fixed preference
            if (!best.valid() || d < bestD) { best = e; bestD = d; }
        });
        if (best.valid()) {
            const Vec3 goal = w.get<Transform>(best).pos;
            memory.waypoints.clear();
            std::vector<int> routeCells;
            if (memory.terr && memory.cfg.terrain && !memory.enemyDefenceless) {   // nothing left to fight: straight there
                const bool toBase = !memory.mainRoute.empty() && memory.enemyCell >= 0 && dist(goal, memory.enemyHome) < Real::fromInt(14);
                const bool alt = memory.escalation >= 1 && (memory.wave % 2) && !memory.altRoute.empty();
                if (toBase) routeCells = alt ? memory.altRoute : memory.mainRoute;
                else memory.terr->route(g, g.cellOf(c), g.cellOf(goal), memory.cfg.climbWeight * 10, memory.cfg.exposureWeight * 10, nullptr, routeCells, 1 << 18);
            }
            if (routeCells.size() > 8) {
                // waypoints every 12 cells, a siege spot on high ground short of the target, then the target
                const size_t n = routeCells.size();
                size_t siege = n - 1;
                while (siege > 0 && dist(g.centerOf(routeCells[siege]), goal) < Real::fromInt(8)) --siege;
                for (size_t i = 12; i + 6 < siege; i += 12) memory.waypoints.push_back(g.centerOf(routeCells[i]));
                int sc = routeCells[siege];
                int64_t bs = 0;
                for (int dy = -3; dy <= 3; ++dy)
                    for (int dx = -3; dx <= 3; ++dx) {
                        const int cc = g.offsetCell(routeCells[siege], dx, dy);
                        if (cc < 0 || !memory.terr->pass[size_t(cc)] || g.blocked[size_t(cc)]) continue;
                        const int64_t s = (int64_t(memory.terr->elev[size_t(cc)]) - memory.terr->over[size_t(cc)]) * 8 + int64_t(memory.rng.below(8));
                        if (s > bs || cc == routeCells[siege]) { if (s >= bs) { bs = s; sc = cc; } }
                    }
                memory.waypoints.push_back(g.centerOf(sc));
            }
            memory.waypoints.push_back(goal);
            std::vector<Entity> go;
            for (Entity e : homeIdle) if (bodyOk(e, goal)) go.push_back(e);
            if (!go.empty()) {
                // planets: orbit units elsewhere take a transfer first (as before)
                attack(go, memory.waypoints[0]);
                memory.wave_units = go;
                memory.wp = 0; memory.wpTick = now; memory.waveTick = now; memory.holdUntil = 0; memory.waveMoveTick = now; memory.waveCentre = c;
                memory.waveStart = int(go.size());
                memory.waveEnemyStructs = enemyStructs;
                memory.waveTarget = best;
                for (Entity e : go) homeIdle.erase(std::remove(homeIdle.begin(), homeIdle.end(), e), homeIdle.end());
                if (!defend) ++memory.wave;
            }
        }
    }

    // ---- scout on the watch post
    if (memory.cfg.scouts > 0 && memory.watchCell >= 0 && int(memory.scouts.size()) < memory.cfg.scouts && now > memory.scoutTick && int(home.size()) >= 6 && !defend) {
        Entity pick;
        Real best{};
        for (Entity e : homeIdle) {
            const UnitType& t = R.types[w.get<Unit>(e).type];
            if (t.hero || !bodyOk(e, g.centerOf(memory.watchCell))) continue;
            const Real s = t.speed * 4 + t.sight - t.maxHp / 100;
            if (!pick.valid() || s > best) { pick = e; best = s; }
        }
        if (pick.valid()) {
            Command c; c.type = kCmdMove; c.units = {pick}; c.point = g.centerOf(memory.watchCell); send(sim, c);
            memory.scouts.push_back(pick);
            memory.scoutTick = now + 90 * rate;
            homeIdle.erase(std::remove(homeIdle.begin(), homeIdle.end(), pick), homeIdle.end());
        }
    }
    for (Entity e : memory.scouts) {
        auto* ord = w.tryGet<Orders>(e);
        if (ord && idleOrders(*ord) && dist(w.get<Transform>(e).pos, g.centerOf(memory.watchCell >= 0 ? memory.watchCell : memory.homeCell)) > Real::fromInt(3)) {
            Command c; c.type = kCmdMove; c.units = {e}; c.point = g.centerOf(memory.watchCell >= 0 ? memory.watchCell : memory.homeCell); send(sim, c);
        }
    }
    // ---- producers' rally points: workers come out on the side of their nearest resource, the army on the
    //      side of the rally point (the sim spawns on the side facing the rally: mirrored bases play alike)
    if (now >= memory.rallyTick && !S) {
        memory.rallyTick = now + 20 * rate;
        w.each<Production, Unit, Owner, Transform>([&](Entity e, Production& pr, Unit& u, Owner& o, Transform& tr) {
            if (o.player != player_ || (u.flags & kUnitUnderConstruction)) return;
            const UnitType& pt = R.types[u.type];
            bool workers = false, fighters = false;
            uint32_t gathers = 0;
            for (uint16_t k : pt.produces) {
                const UnitType& ut = R.types[k];
                if (ut.structure) continue;
                if (ut.worker) { workers = true; for (auto& gd : ut.gathers) gathers |= 1u << gd.res; }
                else if (!ut.weapons.empty()) fighters = true;
            }
            Vec3 to{};
            if (workers) {
                Real bd{};
                bool f = false;
                w.each<ResourceStock, Transform>([&](Entity, ResourceStock& rs, Transform& nt) {
                    if (!(gathers & (1u << rs.res)) || (!rs.infinite && rs.amount <= Real{})) return;
                    const Real d = dist(nt.pos, tr.pos);
                    if (!f || d < bd) { f = true; bd = d; to = nt.pos; }
                });
                if (!f) return;
            } else if (fighters && memory.hasRally) to = memory.rally;
            else return;
            // a point just outside the structure toward `to` (workers stay idle there and get a job)
            const Vec2 d = (to - tr.pos).xz();
            const Real l = d.length();
            if (l <= Real{}) return;
            const Real out = Real::fromInt(std::max(pt.footprintW, pt.footprintH)) / 2 + Real::fromRatio(3, 2);
            const Vec3 p = workers ? tr.pos + Vec3{d.x * out / l, Real{}, d.y * out / l} : to;
            if (pr.hasRally && dist(pr.rally, p) < Real::fromInt(1) && !w.alive(pr.rallyTarget)) return;
            Command c; c.type = kCmdRally; c.units = {e}; c.point = p; send(sim, c);
        });
    }
    // (the army gathers on the rally point through the producers' rally; idle units are not re-sent there, a unit
    //  walking back would not count as ready for the next wave)
}

} // namespace aiverse::game
