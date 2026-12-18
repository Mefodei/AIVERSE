// agent-mech stage 3, society: buildings run by their staff (workers inside), population growth, power fields
// (pylons), autonomous heroes and bounties (Majesty), rounds (auto-battlers: prepare / fight / reset).
#include "Internal.h"
#include <algorithm>

namespace aiverse::game {
using namespace detail;

Real GameCore::staffFraction(Simulation& sim, Entity e) const {
    World& w = sim.world();
    const int need = rules_->types[w.get<Unit>(e).type].mech.staff;
    if (need <= 0) return kOne;
    auto* tp = w.tryGet<Transport>(e);
    const int have = tp ? int(tp->cargo.size()) : 0;
    return Real::fromInt(std::min(have, need)) / need;
}

bool GameCore::mechPowered(Simulation& sim, uint8_t player, Vec3 at) const {
    World& w = sim.world();
    bool ok = false;
    w.each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& t) {
        if (ok || o.player != player || u.hp <= Real{} || (u.flags & kUnitUnderConstruction)) return;
        const Real r = rules_->types[u.type].mech.powerField;
        if (r > Real{} && dist2D(t.pos, at) <= r) ok = true;
    });
    return ok;
}

bool GameCore::mechSwitchedOff(Simulation& sim, Entity e) const {
    World& w = sim.world();
    const MechType& mt = rules_->types[w.get<Unit>(e).type].mech;
    if (mt.needsPower && !mechPowered(sim, w.get<Owner>(e).player, w.get<Transform>(e).pos)) return true;
    if (mt.staff > 0 && staffFraction(sim, e) == Real{}) return true;
    return false;
}

Real GameCore::mechIncomeMult(Simulation& sim, Entity e) const {
    return rules_->types[sim.world().get<Unit>(e).type].mech.staff > 0 ? staffFraction(sim, e) : kOne;
}

void GameCore::mechTickSociety(Simulation& sim) {
    World& w = sim.world();
    GameState& gs = state(sim);
    const MechRules& M = rules_->mech;
    const Real dt = sim.dt();
    // ---- population growth
    if (M.growth) {
        std::vector<Entity> add;
        struct Birth { Entity home; uint16_t type; uint8_t owner; };
        std::vector<Birth> births;
        w.each<Unit, Owner>([&](Entity e, Unit& u, Owner& o) {
            const MechType& mt = rules_->types[u.type].mech;
            if (mt.growUnit == kNoType || u.hp <= Real{} || (u.flags & kUnitUnderConstruction) || o.player == 0) return;
            auto* g = w.tryGet<GrowState>(e);
            if (!g) { add.push_back(e); return; }
            g->timer += dt;
            if (g->timer < mt.growInterval) return;
            const auto& eco = sideEconomy(w, o.player);
            const UnitType& nt = rules_->types[mt.growUnit];
            if (eco.supplyUsed + nt.supplyUsed > eco.supplyCap && nt.supplyUsed > Real{}) return;   // no room: waits
            if (!canAfford(sim, o.player, mt.growCost)) return;
            g->timer = Real{};
            births.push_back({e, mt.growUnit, o.player});
        });
        for (Entity e : add) w.add<GrowState>(e, GrowState{});
        for (auto& b : births) {
            if (!pay(sim, b.owner, rules_->types[w.get<Unit>(b.home).type].mech.growCost, {}, false)) continue;
            Entity n = spawn(sim, b.type, b.owner, freeSpotNear(sim, b.home, rules_->types[b.type].pathLayer));
            sim.emit({kEvTrainDone, b.owner, n, b.home, b.type, w.get<Transform>(n).pos});
        }
    }
    // ---- bounties and autonomous heroes
    if (M.autonomy) {
        auto& bs = gs.mech.bounties;
        for (size_t i = 0; i < bs.size();) {   // claims
            Bounty& b = bs[i];
            bool claimed = false;
            if (b.target.valid()) claimed = !w.alive(b.target) || w.get<Unit>(b.target).hp <= Real{};
            else w.each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& t) {
                if (!claimed && o.player == b.player && rules_->types[u.type].mech.autonomous && dist2D(t.pos, b.pos) <= Real::fromInt(2)) claimed = true;
            });
            if (claimed) {
                auto& st = sideEconomy(w, b.player).stock;
                if (b.res >= 0) st[size_t(b.res)] = fxMax(Real{}, st[size_t(b.res)] - b.reward);
                sim.emit({kEvTraded, b.player, kNullEntity, b.target, b.res, b.pos});
                bs.erase(bs.begin() + ptrdiff_t(i));
            } else ++i;
        }
        if (sim.tick() % 20 == 0) {
            struct Go { Entity e; Order o; };
            std::vector<Go> go;
            w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& t) {
                const UnitType& ut = rules_->types[u.type];
                if (!ut.mech.autonomous || u.hp <= Real{} || (u.flags & kUnitOffMap) || !w.has<Mobile>(e)) return;
                auto* ord = w.tryGet<Orders>(e);
                if (ord && !ord->queue.empty()) return;
                Order od;
                // 1. the richest reachable bounty of its player
                const Bounty* best = nullptr;
                for (auto& b : bs) if (b.player == o.player && (!best || b.reward > best->reward)) best = &b;
                if (best) {
                    if (best->target.valid() && w.alive(best->target)) { od.type = OrderType::Attack; od.target = best->target; }
                    else { od.type = OrderType::Move; od.point = best->pos; od.param = 1; }
                    go.push_back({e, od});
                    return;
                }
                // 2. an enemy it can see, 3. somewhere unexplored
                Entity foe; Real fd{};
                gs.hash.query(t.pos, stat(sim, e, Stat::Sight), [&](Entity x) {
                    if (!w.has<Unit>(x) || w.get<Unit>(x).hp <= Real{} || !hostile(sim, o.player, w.get<Owner>(x).player)) return;
                    Real d = dist2D(w.get<Transform>(x).pos, t.pos);
                    if (!foe.valid() || d < fd || (d == fd && x.index < foe.index)) { foe = x; fd = d; }
                });
                if (foe.valid()) { od.type = OrderType::Attack; od.target = foe; go.push_back({e, od}); return; }
                const MapGrid& g = gs.grid;
                for (int k = 0; k < 8; ++k) {
                    int x = int(sim.rng().below(uint32_t(g.w))), y = int(sim.rng().below(uint32_t(g.h)));
                    if (o.player < game::sideCount<game::SideVision>(w) && game::sideOf<game::SideVision>(w, o.player).cells[size_t(g.index(x, y))] == 0 && g.passable(x, y, ut.pathLayer)) {
                        od.type = OrderType::Move; od.point = g.cellCenter(x, y); od.param = 1;
                        go.push_back({e, od});
                        return;
                    }
                }
            });
            for (auto& g : go) issue(sim, g.e, g.o, false);
        }
    }
    // ---- rounds (auto-battlers)
    if (M.rounds && gs.mech.roundPhase < 2 && sim.tick() >= gs.mech.phaseEnd) {
        MechState& ms = gs.mech;
        const uint32_t rate = sim.tickRate();
        if (ms.roundPhase == 0) {   // prepare -> fight: remember the army, everyone charges the enemy
            ms.roundSnapshot.clear();
            std::vector<std::pair<Entity, Vec3>> charge;
            w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& t) {
                if (u.hp <= Real{} || rules_->types[u.type].structure || o.player == 0 || !w.has<Mobile>(e)) return;
                ms.roundSnapshot.push_back({o.player, u.type, t.pos});
                Vec3 c{}; int n = 0;
                w.each<Unit, Owner, Transform>([&](Entity, Unit& v, Owner& vo, Transform& vt) {
                    if (v.hp > Real{} && hostile(sim, o.player, vo.player) && vo.player != 0) { c += vt.pos; ++n; }
                });
                if (n) charge.push_back({e, c / Real::fromInt(n)});
            });
            for (auto& [e, goal] : charge) { Order o; o.type = OrderType::AttackMove; o.point = flat(goal); o.param = 4; issue(sim, e, o, false); }
            ms.roundPhase = 1;
            ms.phaseEnd = sim.tick() + uint32_t((M.fightTime * int64_t(rate)).floorInt());
        } else {   // fight over: survivors hurt the other players, then reset
            std::vector<int> survivors(sideEconomySlots(w), 0);
            w.each<Unit, Owner>([&](Entity e, Unit& u, Owner& o) {
                if (u.hp > Real{} && !rules_->types[u.type].structure && o.player < survivors.size() && w.has<Mobile>(e)) survivors[o.player]++;
            });
            if (M.livesRes >= 0)
                for (auto& p : sim.players())
                    for (auto& q : sim.players())
                        if (p.slot != q.slot && hostile(sim, p.slot, q.slot) && q.alive) {
                            Real& lives = sideEconomy(w, q.slot).stock[size_t(M.livesRes)];
                            lives = fxMax(Real{}, lives - M.damagePerUnit * survivors[p.slot]);
                        }
            for (auto& p : sim.players()) {
                for (auto& a : M.roundIncome) addResource(sim, p.slot, a.res, a.value);
                if (M.livesRes >= 0 && p.alive && sideEconomy(w, p.slot).stock[size_t(M.livesRes)] <= Real{}) {
                    p.alive = false;
                    sim.emit({kEvPlayerDefeated, p.slot, kNullEntity, kNullEntity, 0, {}});
                }
            }
            if (M.roundReset) {   // the armies come back where they stood before the fight
                std::vector<Entity> kill;
                w.each<Unit>([&](Entity e, Unit& u) { if (!rules_->types[u.type].structure && w.has<Mobile>(e)) kill.push_back(e); });
                for (Entity e : kill) { Unit& u = w.get<Unit>(e); u.hp = Real{}; u.flags |= kUnitSilent; }
                for (auto& r : ms.roundSnapshot) if (auto* pi = sim.player(r.owner); pi && pi->alive) spawn(sim, r.type, r.owner, r.pos);
            }
            ms.roundIndex++;
            triggerState(w).vars["round"] = Real::fromInt(ms.roundIndex);
            if (ms.roundIndex >= M.roundCount) {
                ms.roundPhase = 2;
                if (M.livesRes >= 0) {   // most lives left wins
                    uint8_t best = 0; Real bl = Real::fromInt(-1);
                    for (auto& p : sim.players()) if (p.alive && sideEconomy(w, p.slot).stock[size_t(M.livesRes)] > bl) { bl = sideEconomy(w, p.slot).stock[size_t(M.livesRes)]; best = p.slot; }
                    if (best) gs.winnerTeam = teamOf(sim, best);
                }
            } else {
                ms.roundPhase = 0;
                ms.phaseEnd = sim.tick() + uint32_t((M.prepareTime * int64_t(rate)).floorInt());
            }
        }
        sim.emit({kEvCyclePhase, 0, kNullEntity, kNullEntity, (int64_t(255) << 8) | ms.roundPhase, {}});
    }
}

bool GameCore::applyMechSocietyCommand(Simulation& sim, const Command& cmd) {
    World& w = sim.world();
    GameState& gs = state(sim);
    switch (cmd.type) {
    case kCmdBounty: {
        if (!rules_->mech.autonomy) return true;
        const int res = int(cmd.param & 0xFF);
        const Real reward = Real::fromInt(cmd.param >> 8);
        if (res >= int(rules_->resources.size()) || reward <= Real{} || sideEconomy(w, cmd.player).stock[size_t(res)] < reward) return true;
        Bounty b;
        b.player = cmd.player; b.res = int16_t(res); b.reward = reward; b.pos = flat(cmd.point);
        if (w.alive(cmd.target) && w.has<Unit>(cmd.target) && hostile(sim, cmd.player, w.get<Owner>(cmd.target).player)) { b.target = cmd.target; b.pos = w.get<Transform>(cmd.target).pos; }
        if (gs.mech.bounties.size() < 64) gs.mech.bounties.push_back(b);
        return true;
    }
    default: return false;
    }
}

} // namespace aiverse::game
