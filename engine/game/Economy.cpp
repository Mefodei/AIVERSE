// Economy: resources (stock / flow / capacity), supply and upkeep, resource fields, production
// queues (units, research, sidebar structures, larva charges, in-place upgrades), construction,
// squads reinforcement and garrisons.
#include "Internal.h"
#include "engine/mechanics/FixedRegeneration.h"
#include <algorithm>

namespace aiverse::game {
using namespace detail;

namespace {
// Progressive cost: pay `cost * step` now. When short of a resource the step
// shrinks to what can be afforded. Returns the step actually achieved.
Real payProgressive(const Rules& rules, PlayerEconomy& eco, const std::vector<Amount>& cost, Real step) {
    if (step <= Real{}) return Real{};
    Real ratio = kOne;
    for (auto& c : cost) {
        if (rules.resources[c.res].kind == ResourceKind::Capacity || c.value <= Real{}) continue;
        Real need = c.value * step;
        if (need <= Real{}) continue;
        if (eco.stock[c.res] < need) ratio = fxMin(ratio, fxMax(Real{}, eco.stock[c.res]) / need);
    }
    if (ratio <= Real{}) return Real{};
    for (auto& c : cost)
        if (rules.resources[c.res].kind != ResourceKind::Capacity) eco.stock[c.res] -= c.value * step * ratio;
    return step * ratio;
}
} // namespace

// ================================================================= economy

void sysEconomy(Simulation& sim) {
    GameCore& core = hostOf(sim);
    World& w = sim.world();
    const Rules& rules = *gameRules(w);
    GameState& gs = *w.resource<GameState>();
    const Real dt = sim.dt();
    const size_t nr = rules.resources.size();
    for (auto& p : sideEconomies(sim.world())) {
        std::fill(p.income.begin(), p.income.end(), Real{});
        std::fill(p.capProvided.begin(), p.capProvided.end(), Real{});
        std::fill(p.capUsed.begin(), p.capUsed.end(), Real{});
        std::fill(p.typeCount.begin(), p.typeCount.end(), 0);
        for (size_t r = 0; r < nr; ++r) p.cap[r] = rules.resources[r].storage;
        p.supplyUsed = Real{};
        p.supplyCap = Real{};
    }
    w.each<Unit, Owner>([&](Entity e, Unit& u, Owner& o) {
        const UnitType& t = rules.types[u.type];
        const bool building = u.flags & kUnitUnderConstruction;
        if (!building && u.hp > Real{}) {
            if (t.regen > Real{} && u.hp < t.maxHp)
                u.hp = lib::mechanics::stepFixedResourceRegeneration(
                    u.hp, core.stat(sim, e, Stat::MaxHp), t.regen, dt);
            if (t.maxEnergy > Real{})
                u.energy = lib::mechanics::stepFixedResourceRegeneration(
                    u.energy, t.maxEnergy,
                    t.energyRegen * (rules.advancedEffects ? core.stat(sim, e, Stat::EnergyRegen) : kOne), dt);
        }
        if (o.player == 0 || o.player >= sideEconomySlots(w)) return;
        auto& p = sideEconomy(w, o.player);
        p.supplyUsed += t.supplyUsed;
        if (auto* prod = w.tryGet<Production>(e))
            for (auto& it : prod->queue) if (it.item >= 0 && !it.upgrade) p.supplyUsed += rules.types[size_t(it.item)].supplyUsed;
        if (building) return;
        p.typeCount[u.type]++;
        // power deficits switch off tagged objects (defences, radar, factories)
        const bool off = (t.tags & p.disabledTags) != 0 || (core.mechOn(sim) && core.mechSwitchedOff(sim, e));   // + agent-mech: unpowered / unstaffed
        if (off) u.flags |= kUnitDisabled; else u.flags &= kKeepFlags(~kUnitDisabled);
        p.supplyCap += t.supplyProvided;
        for (auto& a : t.storage) p.cap[a.res] += a.value;
        for (auto& a : t.provides) p.capProvided[a.res] += a.value;
        for (auto& a : t.consumes) p.capUsed[a.res] += a.value;
        if (!off) for (auto& a : t.income) p.income[a.res] += core.mechOn(sim) ? a.value * core.mechIncomeMult(sim, e) : a.value;
    });
    if (rules.dungeon) core.roomEconomy(sim); // painted rooms add supply, storage, capacity and income per cell
    if (fieldOpsRules(sim.world())) fieldOpsEconomy(sim);   // ambient income: wind, tide (FieldOps.cpp)
    if (rules.originals) core.economyOriginals(sim); // power fields, upkeep per resource / on income, territory income
    for (size_t pi = 1; pi < sideEconomySlots(w); ++pi) {
        auto& p = sideEconomy(w, pi);
        p.supplyCap = fxMin(p.supplyCap, rules.supplyCap);
        // upkeep: gathering yields less with a large army
        p.gatherMult = kOne;
        for (auto& tier : rules.upkeep) if (p.supplyUsed >= tier.supply) p.gatherMult = tier.gatherMult;
        // capacity (power): shortage slows production and disables tagged objects
        Real mult = kOne;
        uint64_t disabled = 0;
        for (size_t r = 0; r < nr; ++r) {
            const ResourceDef& rd = rules.resources[r];
            if (rd.kind == ResourceKind::Capacity) {
                p.stock[r] = p.capProvided[r] - p.capUsed[r];
                if (p.capUsed[r] > p.capProvided[r]) { mult = fxMin(mult, rd.deficitProductionMult); disabled |= rd.deficitDisableTags; }
                continue;
            }
            if (core.isGood(uint16_t(r))) continue; // goods: income goes through the storehouses (syncStorehouses)
            if (rules.advancedEffects) {
                // player regen (mana, morale) and income multipliers from player statuses (freeze regen, blessings)
                Real regen = (p.statusFlags & kStFreezeRegen) ? Real{} : rd.regen;
                Real mult = kOne;
                for (auto& in : p.statuses) for (auto& a : rules.statuses[in.def].incomeMult) if (a.res == r) mult = mult * a.value;
                p.income[r] = (p.income[r] + regen) * mult;
            }
            p.stock[r] = fxMax(Real{}, p.stock[r] + p.income[r] * dt);
            // a drained flow resource (TA energy stall) also slows everything down
            if (rd.kind == ResourceKind::Flow && p.stock[r] == Real{} && p.income[r] < Real{}) {
                mult = fxMin(mult, rd.deficitProductionMult);
                disabled |= rd.deficitDisableTags;
            }
            bool capped = rd.kind == ResourceKind::Flow || rd.capped;
            if (capped && p.cap[r] > Real{}) p.stock[r] = fxMin(p.stock[r], p.cap[r]);
        }
        if (rules.regions.productionPerRegion > Real{} && !gs.regions.empty()) {
            p.regions = regionsOwned(w, int(pi));
            mult = mult * (kOne + rules.regions.productionPerRegion * std::max(0, p.regions - 1));
        }
        if ((mult < kOne) != (p.productionMult < kOne) && mult < kOne)
            sim.emit({kEvLowPower, uint8_t(pi), kNullEntity, kNullEntity, 0, {}});
        p.productionMult = mult;
        p.disabledTags = disabled;
    }
    if (rules.buildingStorage) core.syncStorehouses(sim);
}

// ================================================================= resource fields

void sysFields(Simulation& sim) {
    constexpr uint32_t kEvery = 10;
    if (sim.tick() % kEvery != 0) return;
    World& w = sim.world();
    GameState& gs = *w.resource<GameState>();
    const Rules& rules = *gameRules(w);
    MapGrid& g = gs.grid;
    const Real dt = sim.dt() * int64_t(kEvery);
    // regrowth of existing fields (ore, spice blooms)
    bool anyRegrow = false;
    for (auto& rd : rules.resources) if (rd.field && rd.fieldRegrow > Real{}) anyRegrow = true;
    if (anyRegrow) {
        for (size_t i = 0; i < g.fieldRes.size(); ++i) {
            int16_t r = g.fieldRes[i];
            if (r < 0) continue;
            const ResourceDef& rd = rules.resources[size_t(r)];
            if (rd.fieldRegrow <= Real{} || g.fieldAmt[i] >= rd.fieldCellMax || g.blocked[i]) continue;
            g.fieldAmt[i] = fxMin(rd.fieldCellMax, g.fieldAmt[i] + rd.fieldRegrow * dt);
            gs.fieldsDirty = true;
        }
    }
    // spawners grow new field cells around them (ore mines)
    w.each<Unit, Transform>([&](Entity, Unit& u, Transform& tr) {
        const UnitType& t = rules.types[u.type];
        if (t.fieldSpawnRes < 0 || (u.flags & kUnitUnderConstruction)) return;
        const ResourceDef& rd = rules.resources[size_t(t.fieldSpawnRes)];
        int r = t.fieldSpawnRadius;
        int cx, cy; g.cellXY(tr.pos, cx, cy);
        int x = cx + sim.rng().range(-r, r), y = cy + sim.rng().range(-r, r);
        if (!g.inside(x, y)) return;
        size_t i = size_t(g.index(x, y));
        if (!(g.flags[i] & kCellGround) || g.blocked[i] || (g.fieldRes[i] >= 0 && g.fieldRes[i] != t.fieldSpawnRes)) return;
        g.fieldRes[i] = t.fieldSpawnRes;
        g.fieldAmt[i] = fxMin(rd.fieldCellMax, g.fieldAmt[i] + t.fieldSpawnRate * dt);
        gs.fieldsDirty = true;
    });
}

// ================================================================= production

namespace {
void ensureTypeComponents(World& w, Entity e, const UnitType& t) {
    if (!t.weapons.empty() && !w.has<Combat>(e)) w.add<Combat>(e, Combat{});
    if ((!t.produces.empty() || !t.researches.empty() || !t.upgrades.empty()) && !w.has<Production>(e)) w.add<Production>(e);
    if ((t.garrisonMax > 0 || t.spawnUnit != kNoType) && !w.has<Garrison>(e)) w.add<Garrison>(e);
    if (!t.abilities.empty() && !w.has<AbilityState>(e)) w.add<AbilityState>(e);
}
} // namespace

void sysProduction(Simulation& sim) {
    GameCore& core = hostOf(sim);
    World& w = sim.world();
    const Rules& rules = *gameRules(w);
    GameState& gs = *w.resource<GameState>();
    const Real dt = sim.dt();
    // Spawning and component changes may reallocate pools: collect, then apply after the loop.
    struct Done { Entity producer; int32_t item; uint8_t owner; bool upgrade; };
    std::vector<Done> done;
    w.each<Production, Unit, Owner>([&](Entity e, Production& p, Unit& u, Owner& o) {
        const UnitType& t = rules.types[u.type];
        if (u.flags & kUnitUnderConstruction) return;
        // larva: charges regenerate up to the maximum
        if (t.chargesMax > 0 && p.charges + int(p.queue.size()) < t.chargesMax) {
            p.chargeTimer += dt;
            if (p.chargeTimer >= t.chargeInterval) { p.chargeTimer = Real{}; ++p.charges; }
        }
        if (p.queue.empty() || (u.flags & kUnitDisabled) || o.player == 0 || o.player >= sideEconomySlots(w)) return;
        auto& eco = sideEconomy(w, o.player);
        const bool parallel = t.chargesMax > 0;
        const size_t n = parallel ? p.queue.size() : std::min(p.queue.size(), size_t(t.queueSlots));
        for (size_t k = 0; k < n; ++k) {
            ProdItem& it = p.queue[k];
            const bool isTech = it.item < 0;
            if (!isTech && !it.upgrade && rules.types[size_t(it.item)].structure && p.ready != kNoType) continue; // place first
            Real time = isTech ? rules.techs[size_t(~it.item)].time : rules.types[size_t(it.item)].buildTime;
            if (it.upgrade && rules.advancedEffects) time = time * core.stat(sim, e, Stat::UpgradeCost);
            time = time * it.timeMult;   // hero revive
            const std::vector<Amount> cost = isTech ? core.techCost(sim, o.player, uint16_t(~it.item)) : rules.types[size_t(it.item)].cost;
            Real step = dt * eco.productionMult * core.stat(sim, e, Stat::ProductionSpeed) / fxMax(time, Real::fromRatio(1, 10));
            if (fieldOpsRules(sim.world())) step = step * fieldOpsAssistMult(sim, core, e);   // builders assisting the factory
            if (rules.costModel == CostModel::Progressive) {
                step = fxMin(step, kOne - it.paid);
                step = payProgressive(rules, eco, cost, step);
                it.paid += step;
            }
            it.progress += step;
            if (it.progress >= kOne) done.push_back({e, it.item, o.player, it.upgrade});
        }
    });
    for (auto& d : done) {
        if (!w.alive(d.producer)) continue;
        auto& p = w.get<Production>(d.producer);
        // remove the finished item (first match with full progress)
        for (size_t k = 0; k < p.queue.size(); ++k)
            if (p.queue[k].item == d.item && p.queue[k].progress >= kOne) { p.queue.erase(p.queue.begin() + long(k)); break; }
        auto& eco = sideEconomy(w, d.owner);
        if (d.item < 0) {
            uint16_t k = uint16_t(~d.item);
            if (eco.researched[k] < 255) eco.researched[k]++;
            eco.researching[k] = 0;
            core.recomputeMods(sim, d.owner);
            sim.emit({kEvResearched, d.owner, d.producer, kNullEntity, k, w.get<Transform>(d.producer).pos});
            continue;
        }
        const uint16_t type = uint16_t(d.item);
        const UnitType& nt = rules.types[type];
        if (d.upgrade) {
            Unit& u = w.get<Unit>(d.producer);
            const UnitType& ot = rules.types[u.type];
            Real frac = u.hp / fxMax(ot.maxHp, kOne);
            eco.typeCountAll[u.type]--;
            eco.typeCountAll[type]++;
            if (auto* f = w.tryGet<Footprint>(d.producer); f && (f->w != nt.footprintW || f->h != nt.footprintH)) {
                gs.grid.block(f->x, f->y, f->w, f->h, -1);
                Vec3 c = w.get<Transform>(d.producer).pos;
                core.footprintAt(nt, c, f->x, f->y);
                f->w = nt.footprintW; f->h = nt.footprintH;
                gs.grid.block(f->x, f->y, f->w, f->h, +1);
            }
            u.type = type;
            u.hp = nt.maxHp * frac;
            ensureTypeComponents(w, d.producer, nt);
            sim.emit({kEvUpgraded, d.owner, d.producer, kNullEntity, type, w.get<Transform>(d.producer).pos});
            if (rules.originals) core.gainOn(sim, d.owner, &ResourceDef::gainUpgrade, kOne);
            continue;
        }
        if (nt.structure) {
            // sidebar construction: the structure waits to be placed
            p.ready = type;
            eco.typeCountAll[type]--; // counted again by core.spawn() when placed
            sim.emit({kEvReadyToPlace, d.owner, d.producer, kNullEntity, type, w.get<Transform>(d.producer).pos});
            continue;
        }
        const auto& pr = w.get<Production>(d.producer);
        const Vec3 rallyAt = w.alive(pr.rallyTarget) ? w.get<Transform>(pr.rallyTarget).pos : pr.rally;
        Vec3 spot = core.freeSpotNear(sim, d.producer, nt.pathLayer, pr.hasRally && !core.surface(sim) ? &rallyAt : nullptr);
        eco.typeCountAll[type]--; // counted while queued; core.spawn() counts the unit itself
        Entity n = core.spawn(sim, type, d.owner, spot);
        sim.emit({kEvTrainDone, d.owner, n, d.producer, type, spot});
        auto& pp = w.get<Production>(d.producer);
        if (pp.hasRally && w.has<Orders>(n)) {
            Command c;
            c.player = d.owner; c.type = kCmdSmart; c.units = {n}; c.point = pp.rally;
            c.target = w.alive(pp.rallyTarget) ? pp.rallyTarget : kNullEntity;
            core.applyCommand(sim, c);
        }
        if (w.has<RallyPath>(d.producer)) core.mechOnSpawn(sim, n, d.producer);   // agent-mech: rally waypoints
    }
    // squad reinforcement: one member at a time
    w.each<Squad, Unit, Owner>([&](Entity e, Squad& sq, Unit& u, Owner&) {
        if (!sq.reinforcing) return;
        sq.reinforceTimer -= dt;
        if (sq.reinforceTimer > Real{}) return;
        const UnitType& t = rules.types[u.type];
        Real per = core.stat(sim, e, Stat::MaxHp) / t.members;
        int alive = core.membersAlive(sim, e);
        u.hp = fxMin(core.stat(sim, e, Stat::MaxHp), per * (alive + 1));
        sq.reinforcing = false;
    });
}

// ================================================================= construction

void sysConstruction(Simulation& sim) {
    GameCore& core = hostOf(sim);
    World& w = sim.world();
    const Rules& rules = *gameRules(w);
    const Real dt = sim.dt();
    // builder power per construction site (Walk mode; several builders add up)
    std::vector<std::pair<uint64_t, Real>> power;
    w.each<Orders, Unit>([&](Entity b, Orders& ord, Unit& bu) {
        if (ord.queue.empty()) return;
        const Order& o = ord.queue.front();
        if (o.type != OrderType::Build || o.state != 2 || !w.alive(o.target)) return;
        if (core.contactDistance(sim, b, o.target) > Real::fromRatio(8, 10)) return;
        Real pw = rules.types[bu.type].buildPower;
        for (auto& pr : power) if (pr.first == o.target.packed()) { pr.second += pw; return; }
        power.push_back({o.target.packed(), pw});
    });
    std::vector<Entity> finished;
    w.each<Construction, Unit, Owner>([&](Entity e, Construction& c, Unit& u, Owner& o) {
        const UnitType& t = rules.types[u.type];
        Real pw = c.selfBuild ? kOne : Real{};
        for (auto& pr : power) if (pr.first == e.packed()) pw += pr.second;
        if (pw <= Real{}) return;
        Real mult = o.player < sideEconomySlots(w) ? sideEconomy(w, o.player).productionMult : kOne;
        Real step = dt * pw * mult / fxMax(t.buildTime, Real::fromRatio(1, 10));
        step = fxMin(step, kOne - c.progress);
        if (auto* inv = w.tryGet<Inventory>(e); inv && rules.buildingStorage) {
            // settlers: progress can't outrun the delivered materials
            Real frac = kOne;
            for (auto& a : t.cost) if (core.isGood(a.res) && a.value > Real{}) frac = fxMin(frac, inv->have[a.res] / a.value);
            step = fxMin(step, frac - c.progress);
            if (step <= Real{}) return;
        }
        if (rules.costModel == CostModel::Progressive && o.player != 0 && o.player < sideEconomySlots(w)) {
            Real want = fxMin(step, kOne - c.paid);
            Real got = payProgressive(rules, sideEconomy(w, o.player), t.cost, want);
            c.paid += got;
            step = fxMin(step, c.paid - c.progress);
            if (step <= Real{}) return;
        }
        c.progress += step;
        u.hp = fxMin(t.maxHp, u.hp + t.maxHp * step * Real::fromRatio(9, 10));
        if (c.progress >= kOne) finished.push_back(e);
    });
    for (Entity e : finished) {
        Unit& u = w.get<Unit>(e);
        u.flags &= kKeepFlags(~kUnitUnderConstruction);
        w.remove<Construction>(e);
        if (auto* inv = w.tryGet<Inventory>(e)) { // materials are used up
            const UnitType& t = rules.types[u.type];
            if (t.storeCapacity > Real{} || t.recipe.enabled) for (auto& x : inv->have) x = Real{};
            else w.remove<Inventory>(e);
        }
        sim.emit({kEvBuildDone, w.get<Owner>(e).player, e, kNullEntity, u.type, w.get<Transform>(e).pos});
        if (rules.fidelity) core.builtFidelity(sim, e);   // slabs pave, the foundation caps hp (Fidelity.cpp)
    }
}

// ================================================================= garrisons

void sysGarrison(Simulation& sim) {
    GameCore& core = hostOf(sim);
    World& w = sim.world();
    const Rules& rules = *gameRules(w);
    const Real dt = sim.dt();
    struct Release { Entity from, target; uint16_t unit; uint8_t owner; Real radius; uint32_t group = 0; };
    std::vector<Release> releases;
    const bool adv = rules.advancedEffects;
    // `collect` statuses: one receiver per player, the newest; the others hand their pool over
    std::vector<std::pair<Entity, StatusInst*>> collector(256, {kNullEntity, nullptr});
    if (adv && rules.anyCollect) {
        std::vector<std::pair<Entity, StatusInst*>> all;
        w.each<Statuses, Garrison, Owner>([&](Entity e, Statuses& st, Garrison&, Owner& o) {
            for (auto& in : st.list)
                if (rules.statuses[in.def].collect && in.owner == o.player && in.owner < collector.size()) all.push_back({e, &in});
        });
        for (auto& c : all) {   // entity order is deterministic; the newest (latest `until`, then highest id) wins
            auto& best = collector[c.second->owner];
            if (!best.second || c.second->until > best.second->until || (c.second->until == best.second->until && c.first.index > best.first.index)) best = c;
        }
        for (auto& c : all)
            if (collector[c.second->owner].second != c.second) { collector[c.second->owner].second->acc += c.second->acc; c.second->acc = Real{}; c.second->until = sim.tick(); }
    }
    // GarrisonGrowthMod written by game code (ECS-only E4.2, was kNativeHookGarrison): rate / cap per garrison
    w.each<Garrison, Unit, Owner>([&](Entity e, Garrison& g, Unit& u, Owner& o) {
        const UnitType& t = rules.types[u.type];
        const GarrisonGrowthMod* growthMod = w.tryGetConst<GarrisonGrowthMod>(e);
        const bool nativeGrowth = growthMod != nullptr;
        if (u.flags & kUnitUnderConstruction) return;
        // multiscreen: points off the screen do not grow
        const bool grows = !routesData(w).screen.enabled || core.onScreen(sim, w.get<Transform>(e).pos);
        if (!grows) {}
        else if (o.player == 0 && nativeGrowth && t.spawnInterval > Real{}) {
            // neutral garrisons do not grow by themselves: game code may give them a rate and a maximum
            const Real rate = growthMod->rate;
            const int mx = growthMod->cap >= 0 ? int(growthMod->cap) : t.garrisonMax;
            if (rate > Real{}) {
                if (g.count < mx) {
                    g.growth += dt * rate / t.spawnInterval;
                    while (g.growth >= kOne && g.count < mx) { ++g.count; g.growth -= kOne; }
                    if (g.count >= mx) g.growth = Real{};
                } else g.growth = Real{};
            }
        }
        else if (adv && o.player != 0 && t.spawnInterval > Real{}) {
            // effects: lock stops production, production speed / cap stats, redirect sends the growth elsewhere
            if (core.statusFlags(sim, e) & kStLock) return;
            int cap = int(core.stat(sim, e, Stat::GarrisonCap).floorInt());
            const Real nativeRate = nativeGrowth ? growthMod->rate : kOne;
            if (nativeGrowth && growthMod->cap >= 0) cap = int(growthMod->cap);
            if (o.player < collector.size() && collector[o.player].second && collector[o.player].first != e) {
                // the normal delta goes to the pool; a growing house adds addUnitsPerSecond instead
                StatusInst& pool = *collector[o.player].second;
                Real rate = core.stat(sim, e, Stat::ProductionSpeed) / t.spawnInterval;
                rate = rate * nativeRate;
                const Real delta = g.count < cap ? dt * rate : Real{};   // HouseModule: 0 when it cannot grow
                pool.acc += delta;
                if (delta > Real{}) {
                    g.growth += dt * rules.statuses[pool.def].collectAdd;
                    while (g.growth >= kOne) { ++g.count; g.growth -= kOne; }
                } else if (g.count > cap) {
                    g.growth -= dt * t.garrisonDecay;
                    while (g.growth <= -kOne && g.count > cap) { --g.count; g.growth += kOne; }
                }
            } else {
            if (o.player < collector.size() && collector[o.player].first == e) {
                // ReceiveUnits: the pool joins the receiver's own production (no cap)
                StatusInst& pool = *collector[o.player].second;
                g.growth += pool.acc; pool.acc = Real{};
                while (g.growth >= kOne) { ++g.count; g.growth -= kOne; }
            }
            Garrison* into = &g;
            if (auto* st = w.tryGet<Statuses>(e))
                for (auto& in : st->list)
                    if (in.def == uint16_t(rules.stRedirect) && w.alive(in.link) && w.has<Garrison>(in.link)) into = &w.get<Garrison>(in.link);
            if (into->count < cap || into != &g) {
                g.growth += nativeGrowth ? dt * core.stat(sim, e, Stat::ProductionSpeed) / t.spawnInterval * nativeRate : dt * core.stat(sim, e, Stat::ProductionSpeed) / t.spawnInterval;
                int made = 0;
                while (g.growth >= kOne && (into != &g || into->count < cap)) { ++into->count; g.growth -= kOne; ++made; }
                if (made) core.notePointProduced(sim, e, made);   // per point produced units (match stats)
                if (into == &g && g.count >= cap) g.growth = Real{};
            } else if (g.count > cap) {
                g.growth -= dt * t.garrisonDecay;
                while (g.growth <= -kOne && g.count > cap) { --g.count; g.growth += kOne; }
            } else g.growth = Real{};
            }
        } else if (o.player != 0 && t.spawnInterval > Real{}) {
            const int cap = nativeGrowth && growthMod->cap >= 0 ? int(growthMod->cap) : t.garrisonMax;
            const Real nativeRate = nativeGrowth ? growthMod->rate : kOne;
            if (g.count < cap) {
                g.growth += nativeGrowth ? dt / t.spawnInterval * nativeRate : dt / t.spawnInterval;
                int made = 0;
                while (g.growth >= kOne && g.count < cap) { ++g.count; g.growth -= kOne; ++made; }
                if (made) core.notePointProduced(sim, e, made);
                if (g.count >= cap) g.growth = Real{};
            } else if (g.count > cap) {
                g.growth -= dt * t.garrisonDecay;
                while (g.growth <= -kOne && g.count > cap) { --g.count; g.growth += kOne; }
            } else {
                g.growth = Real{};
            }
        }
        // release sent units, a few per tick so they stream out
        for (int k = 0; k < 2 && g.pendingOut > 0; ++k) {
            if (!w.alive(g.pendingTarget) || t.spawnUnit == kNoType) { g.count += g.pendingOut; g.pendingOut = 0; break; }
            --g.pendingOut;
            releases.push_back({e, g.pendingTarget, t.spawnUnit, o.player, t.radius, g.pendingGroup});
        }
    });
    for (auto& r : releases) core.releaseUnit(sim, r.from, r.target, r.unit, r.owner, r.group);
    if (rules.routes.groups) sysSendGroups(sim);   // row groups (Routes.cpp)
}

Entity GameCore::releaseUnit(Simulation& sim, Entity from, Entity target, uint16_t unit, uint8_t owner, uint32_t group) {
    World& w = sim.world();
    GameState& gs = state(sim);
    struct Release { Entity from, target; uint16_t unit; uint8_t owner; Real radius; uint32_t group = 0; };
    const Release r{from, target, unit, owner, rules_->types[w.get<Unit>(from).type].radius, group};
    auto tagGroup = [&](Entity n, const Release& r) { tagReleased(sim, n, r.group, r.from, r.target); };
    {
        Vec3 from = w.get<Transform>(r.from).pos, to = w.get<Transform>(r.target).pos;
        if (rules_->lanes.enabled) {
            // lanes: spread over the generated lanes round-robin, follow the lane strictly
            // authored routes: the open route's lines, or a flying route from a flying garrison (Routes.cpp)
            const bool authored = !routesData(sim.world()).defs.empty();
            std::vector<int> lanes = !authored ? lanesBetween(sim, r.from, r.target)
                                   : (rules_->advancedEffects && (statusFlags(sim, r.from) & kStFlying)) ? flyingLanes(sim, r.from, r.target) : routeLanes(sim, r.from, r.target, false);
            if (!lanes.empty()) {
                if (laneNetwork(w).laneRoundRobin.size() <= r.from.index) laneNetwork(w).laneRoundRobin.resize(r.from.index + 1, 0);
                uint32_t& rr = laneNetwork(w).laneRoundRobin[r.from.index];
                // order: main, then alternating outwards (0, -1, +1, -2, +2 ...) is the sorted list
                int lane = lanes[rr++ % lanes.size()];
                const Lane& L = laneNetwork(w).lanes[size_t(lane)];
                bool reverse = L.a != r.from;
                // start at the first lane point outside the source footprint
                uint16_t pos = 0;
                auto& f = w.get<Footprint>(r.from);
                while (!authored && pos + 1u < L.points.size()) {   // authored routes start at the point itself
                    Vec3 p = L.points[reverse ? L.points.size() - 1 - pos : pos];
                    int cx, cy; gs.grid.cellXY(p, cx, cy);
                    if (cx < f.x || cy < f.y || cx >= f.x + f.w || cy >= f.y + f.h) break;
                    ++pos;
                }
                Vec3 start = L.points[reverse ? L.points.size() - 1 - pos : pos];
                Entity n = spawn(sim, r.unit, r.owner, start);
                if (!w.has<Orders>(n)) return n;
                w.add<LaneWalker>(n, LaneWalker{lane, pos, reverse});
                startRouteWalk(sim, n, lane);
                tagGroup(n, r);
                Order ord;
                ord.type = OrderType::Enter; ord.target = r.target; ord.point = flat(to); ord.state = 3; // 3 = lane walk
                issue(sim, n, ord, false);
                return n;
            }
        }
        Vec3 d = flat(to - from);
        Real len = d.length();
        Vec3 start = len > Real{} ? from + d * ((r.radius + Real::fromRatio(3, 10)) / len) : from;
        Entity n = spawn(sim, r.unit, r.owner, start);
        tagGroup(n, r);
        auto* m = w.tryGet<Mobile>(n);
        if (!m) return n;
        int a = settlerRoads(w).roads.nodeOf(r.from), b = settlerRoads(w).roads.nodeOf(r.target);
        if (a >= 0 && b >= 0) m->roadPath = settlerRoads(w).roads.path(w, a, b);
        Order ord;
        ord.type = OrderType::Enter; ord.target = r.target; ord.point = flat(to);
        ord.state = m->roadPath.empty() ? 0 : 2; // 2 = road route prepared
        issue(sim, n, ord, false);
        w.get<Orders>(n).queue.front().state = ord.state;
        return n;
    }
}

// Group tag of a unit sent from a garrison; contagious statuses (plague) travel with it.
void GameCore::tagReleased(Simulation& sim, Entity n, uint32_t group, Entity from, Entity to) {
    if (!rules_->advancedEffects) return;
    World& w = sim.world();
    w.add<GroupTag>(n, GroupTag{group, from, to});
    if (auto* st = w.tryGet<Statuses>(from)) {
        std::vector<StatusInst> carry;
        for (auto& in : st->list) if (rules_->statuses[in.def].flags & kStSpreads) carry.push_back(in);
        for (auto& in : carry) {
            EffectCtx ctx; ctx.owner = in.owner; ctx.caster = in.source; ctx.sourceType = in.sourceType;
            Real left = in.until == UINT32_MAX ? Real{} : Real::fromInt(int64_t(in.until - sim.tick())) / int64_t(sim.tickRate());
            addStatus(sim, n, in.def, left, ctx);
        }
    }
    onUnitReleased(sim, from, n);   // onSpawn payloads, hypnosis (SkillObjects.cpp)
}

} // namespace aiverse::game
