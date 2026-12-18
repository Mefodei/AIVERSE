// Fidelity mechanics: what the sample games need to play like their originals.
//   damage     the damage pipeline of every game: weapon bonuses vs tags, melee / pierce armor,
//              armor models subtract / percent / classes, shields
//   heroes     skill points and learned levels, hero limit and tiers, free first hero, revive with level
//   economy    gatherers per node, upkeep per resource / on income,
//              power fields (pylons), parallel queues (reactor), territory income per cell (DK mana),
//              cost growing with the number owned (DK imps)
//   units      crews: snipers kill drivers, any robot mans an empty vehicle ; infection;
//              eaters that submerge and resurface (Dune sandworm); death payloads (TA commander)
//   garrisons  upgrades paid with units, losing a level when captured, units staying home, clashes on the
//              road, forge-like player mods, resources gained on kills / captures / upgrades
// Everything runs only when the rules use one of these blocks (Rules::originals), so other games keep
// their exact checksums.
#include "Internal.h"
#include <algorithm>

namespace aiverse::game {
using namespace detail;

namespace {
int heroCount(const Rules& rules, const PlayerEconomy& eco) {
    int n = 0;
    for (size_t k = 0; k < rules.types.size(); ++k) if (rules.types[k].hero && k < eco.typeCountAll.size()) n += eco.typeCountAll[k];
    return n;
}
int maxSkill(const UnitType& t, int index) {
    const AbilityDef& a = t.abilities[size_t(index)];
    if (size_t(index) < t.learnAt.size() && !t.learnAt[size_t(index)].empty()) return int(t.learnAt[size_t(index)].size());
    return 1 + int(a.levels.size());
}
int learnLevel(const UnitType& t, int index, int skill) {   // hero level needed for skill level skill + 1
    if (size_t(index) < t.learnAt.size() && size_t(skill) < t.learnAt[size_t(index)].size()) return t.learnAt[size_t(index)][size_t(skill)];
    return 1 + 2 * skill;   // 1, 3, 5
}
} // namespace

// ================================================================= damage

// The damage pipeline of every game (dealDamage): bonuses vs tags, shields, then the armor model.
//   subtract  damage - armor, at least max(minShare x damage, minDamage) (or raw / 5)
//   percent   armor a cuts a*k / (1 + a*k); negative armor amplifies
//   classes   class attacks against class armors, computed when the weapon fires (classDamage); the damage
//             arrives as kDamagePure with armor already applied
Real GameCore::mitigate(Simulation& sim, Entity target, Real raw, const WeaponDef* wd, uint16_t dmgType) {
    World& w = sim.world();
    const UnitType& t = rules_->types[w.get<Unit>(target).type];
    if (wd) for (auto& [tags, add] : wd->bonus) if (t.tags & tags) raw += add;
    const ArmorRules& ar = rules_->armor;
    auto floorOf = [&](Real r) {
        Real m = ar.minShare == Real::fromRatio(1, 5) ? r / 5 : r * ar.minShare;
        return ar.plainFloor ? m : fxMax(m, ar.minDamage);
    };
    if (auto* sh = w.tryGet<Shield>(target); sh && sh->value > Real{}) {
        // shields soak first with their own armor; what breaks through goes on to the hull
        Real onShield = fxMax(raw - t.shieldArmor, floorOf(raw));
        sh->lastHit = sim.tick();
        if (sh->value >= onShield) { sh->value -= onShield; return Real{}; }
        Real left = onShield - sh->value;
        sh->value = Real{};
        raw = onShield > Real{} ? raw * left / onShield : Real{};
    }
    if (dmgType == kDamagePure && ar.model == ArmorModel::Classes) return raw;
    Real armor = stat(sim, target, wd && wd->armorClass == 1 ? Stat::Armor2 : Stat::Armor);
    if (ar.model == ArmorModel::Percent) {
        if (armor >= Real{}) {
            Real ak = armor * ar.perPoint;
            return raw - raw * ak / (kOne + ak);
        }
        if (ar.negativeExp) {
            // damage x (2 - (1 - k)^-a), by whole steps and a linear remainder
            Real n = -armor, k = kOne - ar.perPoint, p = kOne;
            int64_t whole = n.floorInt();
            for (int64_t i = 0; i < whole && i < 100; ++i) p = p * k;
            Real frac = n - Real::fromInt(whole);
            p = p * (kOne - (kOne - k) * frac);
            return raw * (Real::fromInt(2) - p);
        }
        return raw * (kOne + fxMin(-armor * ar.perPoint, Real::fromRatio(71, 100)));
    }
    return fxMax(raw - armor, floorOf(raw));
}

// Classes model: damage = max(minDamage, sum over the weapon's class attacks of max(0, attack - armor
// of that class)); base classes always count (armor upgrades raise them), bonus classes only against types that have them.
void GameCore::classDamage(Simulation& sim, Entity attacker, size_t weapon, Entity target, Real& dmg, uint16_t& dmgType) const {
    World& w = sim.world();
    if (!w.alive(target) || !w.has<Unit>(target)) return;
    const UnitType& at = rules_->types[w.get<Unit>(attacker).type];
    const UnitType& tt = rules_->types[w.get<Unit>(target).type];
    if (weapon >= at.weapons.size()) return;
    const WeaponDef& wd = at.weapons[weapon];
    const Real base = wd.damage;
    const Real scale = base > Real{} ? dmg / base : kOne;   // techs, buffs, squads, height
    const Real armorBonus = stat(sim, target, Stat::Armor) - tt.armor;
    Real total{};
    auto one = [&](uint16_t cls, Real amount) {
        const bool isBase = int(cls) < rules_->armor.baseClasses;
        if (!isBase && !(tt.classMask & (uint64_t(1) << cls))) return;   // bonus vs a class it doesn't have
        Real armor = cls < tt.classArmors.size() ? tt.classArmors[cls] : Real{};
        if (isBase) armor += armorBonus;
        total += fxMax(Real{}, amount * scale - armor);
    };
    if (wd.attacks.empty()) one(0, base);
    else for (auto& a : wd.attacks) one(a.cls, a.amount);
    dmg = fxMax(rules_->armor.minDamage, total);
    dmgType = kDamagePure;
}

void GameCore::afterHit(Simulation& sim, Entity target, Entity source, const WeaponDef* wd, bool killed) {
    World& w = sim.world();
    Unit& u = w.get<Unit>(target);
    const UnitType& t = rules_->types[u.type];
    const bool src = w.alive(source) && w.has<Unit>(source);
    if (!killed && wd && wd->killsCrew > Real{} && t.crewed) {
        Owner& o = w.get<Owner>(target);
        if (o.player != 0 && sim.rng().unit() < wd->killsCrew) {
            if (o.player < sideEconomySlots(w) && sideEconomy(w, o.player).typeCountAll[u.type] > 0) sideEconomy(w, o.player).typeCountAll[u.type]--;
            o.player = 0;   // empty: anyone may man it
            if (auto* ord = w.tryGet<Orders>(target)) ord->queue.clear();
            if (w.has<Mobile>(target)) stopMoving(sim, target);
            if (auto* c = w.tryGet<Combat>(target)) c->target = kNullEntity;
            if (auto* p = w.tryGet<Production>(target)) p->queue.clear();
            sim.emit({kEvCrewKilled, 0, target, source, u.type, w.get<Transform>(target).pos});
        }
    }
    if (!killed || !src) return;
    const UnitType& st = rules_->types[w.get<Unit>(source).type];
    if (t.infectSpawn != kNoType && (st.tags & t.infectBy)) u.flags |= kUnitInfected;
    if (auto* eater = w.tryGet<Eater>(source)) ++eater->kills;
}

// ================================================================= death

void GameCore::onDeathOriginals(Simulation& sim, Entity e, uint8_t owner, Vec3 pos, bool silent) {
    World& w = sim.world();
    GameState& gs = state(sim);
    const Unit& u = w.get<Unit>(e);
    const UnitType& t = rules_->types[u.type];
    if (!silent && t.onDeath >= 0) {
        EffectCtx ctx;
        ctx.owner = owner; ctx.sourceType = u.type; ctx.point = flat(pos); ctx.origin = ctx.point;
        applyPayload(sim, t.onDeath, ctx);
    }
    if (t.deathFieldRes >= 0) {
        // a spice bloom bursts into a field around it
        MapGrid& g = gs.grid;
        const int r = int(t.deathFieldRadius.floorInt()) + 1;
        const int cx = g.cellX(pos.x), cy = g.cellY(pos.z);
        const Real cap = rules_->resources[size_t(t.deathFieldRes)].fieldCellMax;
        for (int y = cy - r; y <= cy + r; ++y)
            for (int x = cx - r; x <= cx + r; ++x) {
                if (!g.inside(x, y)) continue;
                Real d = Vec2{Real::fromInt(x - cx), Real::fromInt(y - cy)}.length();
                if (d > t.deathFieldRadius) continue;
                size_t i = size_t(g.index(x, y));
                if (!(g.flags[i] & kCellGround) || (g.fieldRes[i] >= 0 && g.fieldRes[i] != t.deathFieldRes)) continue;
                g.fieldRes[i] = t.deathFieldRes;
                g.fieldAmt[i] = fxMin(cap, g.fieldAmt[i] + t.deathFieldAmount * (kOne - d / (t.deathFieldRadius + kOne)));
            }
        gs.fieldsDirty = true;
    }
    if ((u.flags & kUnitInfected) && t.infectSpawn != kNoType) {
        coreScratch(sim.world()).deathSpawns.push_back({t.infectSpawn, u.lastAttacker, pos, t.infectCount});
        sim.emit({kEvInfected, u.lastAttacker, e, kNullEntity, t.infectSpawn, pos});
    }
    if (t.hero && rules_->heroes.revive && owner != 0 && owner < sideEconomySlots(w) && !silent) {
        if (auto* h = w.tryGet<Hero>(e)) {
            auto& dead = sideEconomy(w, owner).deadHeroes;
            dead.erase(std::remove_if(dead.begin(), dead.end(), [&](const PlayerEconomy::DeadHero& d) { return d.type == u.type; }), dead.end());
            PlayerEconomy::DeadHero d{u.type, h->level, h->xp, {}};
            std::copy(std::begin(h->skill), std::end(h->skill), d.skill);
            dead.push_back(d);
        }
    }
}

void GameCore::flushDeathSpawns(Simulation& sim) {
    if (coreScratch(sim.world()).deathSpawns.empty()) return;
    World& w = sim.world();
    auto spawns = std::move(coreScratch(sim.world()).deathSpawns);
    coreScratch(sim.world()).deathSpawns.clear();
    for (auto& d : spawns)
        for (int k = 0; k < d.count; ++k) {
            Vec3 p = d.pos + Vec3{Real::fromRatio((k % 3) - 1, 2), Real{}, Real::fromRatio((k / 3) % 3 - 1, 2)};
            Entity n = spawn(sim, d.type, d.owner, p);
            if (!w.has<Orders>(n)) continue;
            // the risen go for the nearest enemy structure
            Entity best; Real bd{};
            w.each<Unit, Owner, Transform>([&](Entity s, Unit& su, Owner& so, Transform& st) {
                if (!rules_->types[su.type].structure || !hostile(sim, d.owner, so.player) || rules_->types[su.type].invulnerable) return;
                Real dd = dist2D(st.pos, p);
                if (!best.valid() || dd < bd) { best = s; bd = dd; }
            });
            if (!best.valid()) continue;
            Order o; o.type = OrderType::AttackMove; o.point = flat(w.get<Transform>(best).pos); o.param = 1;
            issue(sim, n, o, false);
        }
}

// ================================================================= heroes

void GameCore::onHeroSpawn(Simulation& sim, Entity e, uint8_t owner) {
    World& w = sim.world();
    auto* h = w.tryGet<Hero>(e);
    if (!h || owner == 0 || owner >= sideEconomySlots(w)) return;
    auto& eco = sideEconomy(w, owner);
    Unit& u = w.get<Unit>(e);
    if (rules_->heroes.skills) h->points = 1;
    auto& dead = eco.deadHeroes;
    for (size_t k = 0; k < dead.size(); ++k) {
        if (dead[k].type != u.type) continue;
        h->level = dead[k].level;
        h->xp = dead[k].xp;
        std::copy(std::begin(dead[k].skill), std::end(dead[k].skill), h->skill);
        int spent = 0;
        for (auto s : h->skill) spent += s;
        h->points = uint8_t(std::max(0, (rules_->heroes.skills ? h->level : 0) - spent));
        u.hp = stat(sim, e, Stat::MaxHp);
        dead.erase(dead.begin() + long(k));
        break;
    }
    eco.heroesMade++;
}

bool GameCore::heroAllowed(Simulation& sim, uint8_t player, uint16_t type) const {
    if (player == 0 || player >= sideEconomySlots(sim.world()) || !rules_->types[type].hero) return true;
    const auto& eco = sideEconomy(sim.world(), player);
    int have = heroCount(*rules_, eco);
    if (rules_->heroes.max > 0 && have >= rules_->heroes.max) return false;
    const auto& tiers = rules_->heroes.tiers;
    if (!tiers.empty() && size_t(have) < tiers.size()) {
        bool ok = false;
        for (size_t k = size_t(have); k < tiers.size(); ++k) if (eco.typeCount[tiers[k]] > 0) ok = true;
        if (!ok) return false;
    }
    return true;
}

std::vector<Amount> GameCore::trainCost(Simulation& sim, uint8_t player, uint16_t type, Real* timeMult) const {
    const UnitType& t = rules_->types[type];
    std::vector<Amount> cost = t.cost;
    if (timeMult) *timeMult = kOne;
    if (player == 0 || player >= sideEconomySlots(sim.world())) return cost;
    const auto& eco = sideEconomy(sim.world(), player);
    if (t.costGrowth != Real{}) {
        int owned = eco.typeCountAll[type];
        for (auto& c : cost) c.value = c.value + c.value * t.costGrowth * owned;
    }
    if (!t.hero) return cost;
    for (auto& d : eco.deadHeroes) {
        if (d.type != type || !rules_->heroes.revive) continue;
        Real f = rules_->heroes.reviveShare + rules_->heroes.revivePerLevel * (d.level - 1);
        for (auto& c : cost) {
            c.value = c.value * f;
            for (auto& m : rules_->heroes.reviveMaxCost) if (m.res == c.res) c.value = fxMin(c.value, m.value);
        }
        if (timeMult) {
            Real tm = rules_->heroes.reviveTimeShare * f;
            if (rules_->heroes.reviveMaxTime > Real{} && t.buildTime > Real{}) tm = fxMin(tm, rules_->heroes.reviveMaxTime / t.buildTime);
            *timeMult = tm;
        }
        return cost;
    }
    if (rules_->heroes.freeFirst && eco.heroesMade == 0 && heroCount(*rules_, eco) == 0) cost.clear();
    return cost;
}

bool GameCore::skillLearned(Simulation& sim, Entity e, int index) const {
    auto* h = sim.world().tryGet<Hero>(e);
    return !h || index < 0 || index >= 8 || h->skill[index] > 0;
}

bool GameCore::canLearn(Simulation& sim, Entity e, int index) const {
    World& w = sim.world();
    auto* h = w.tryGet<Hero>(e);
    if (!h || h->points == 0 || index < 0 || index >= 8) return false;
    const UnitType& t = rules_->types[w.get<Unit>(e).type];
    if (size_t(index) >= t.abilities.size()) return false;
    int s = h->skill[index];
    if (s >= maxSkill(t, index)) return false;
    return h->level >= learnLevel(t, index, s);
}

void GameCore::applyLearn(Simulation& sim, Entity e, int index) {
    if (!canLearn(sim, e, index)) return;
    World& w = sim.world();
    Hero& h = w.get<Hero>(e);
    h.skill[index]++;
    h.points--;
    sim.emit({kEvLearned, w.get<Owner>(e).player, e, kNullEntity, int64_t(index | (h.skill[index] << 8)), w.get<Transform>(e).pos});
}

// ================================================================= economy

// Gather multiplier (upkeep) of a player for a resource: per resource when tiers name resources (economyOriginals).
Real GameCore::gatherMultFor(Simulation& sim, uint8_t player, int res) const {
    if (player >= sideEconomySlots(sim.world())) return kOne;
    const auto& p = sideEconomy(sim.world(), player);
    if (rules_->originals && res >= 0 && size_t(res) < p.gatherMultRes.size()) return p.gatherMultRes[size_t(res)];
    return p.gatherMult;
}

int GameCore::gatherersAt(Simulation& sim, Entity node) const {
    CoreScratch& cs = coreScratch(sim.world());
    if (cs.gatherCountTick != sim.tick() || cs.gatherRestoreSerial != sim.stateRestoreSerial()) {
        cs.gatherCount.clear();
        sim.world().eachExistingConst<Orders>([&](Entity, const Orders& ord) {
            if (ord.queue.empty() || ord.queue.front().type != OrderType::Gather || ord.queue.front().state != 2) return;
            const Entity target = ord.queue.front().target;
            if (sim.world().alive(target)) cs.noteGatherer(target);
        });
        cs.gatherCountTick = sim.tick();
        cs.gatherRestoreSerial = sim.stateRestoreSerial();
    }
    return cs.gatherCount.hasEntity(node) ? int(cs.gatherCount.get(node.index)) : 0;
}

bool GameCore::inField(Simulation& sim, uint8_t player, int16_t field, Vec3 centre, const UnitType&) const {
    bool in = false;
    sim.world().each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& tr) {
        if (in || o.player != player || (u.flags & kUnitUnderConstruction) || u.hp <= Real{}) return;
        const UnitType& pt = rules_->types[u.type];
        if (pt.fieldId == field && dist2D(tr.pos, centre) <= pt.fieldRadius) in = true;
    });
    return in;
}

void GameCore::economyOriginals(Simulation& sim) {
    World& w = sim.world();
    GameState& gs = state(sim);
    const size_t nr = rules_->resources.size();
    for (size_t pi = 1; pi < sideEconomySlots(w); ++pi) {
        auto& p = sideEconomy(w, pi);
        // upkeep: per resource and on per-second income
        p.gatherMultRes.assign(nr, kOne);
        std::vector<Real> incMult(nr, kOne);
        for (auto& tier : rules_->upkeep) {
            if (p.supplyUsed < tier.supply) continue;
            for (size_t r = 0; r < nr; ++r) if (tier.resMask & (1u << r)) { p.gatherMultRes[r] = tier.gatherMult; incMult[r] = tier.incomeMult; }
        }
        for (size_t r = 0; r < nr; ++r) if (p.income[r] > Real{}) p.income[r] = p.income[r] * incMult[r];
        // territory income (e.g. mana per claimed tile)
        if (pi < game::sideCount<game::SideTerritory>(w))
            for (auto& a : rules_->territory.incomePerCell) p.income[a.res] += a.value * game::sideOf<game::SideTerritory>(w, pi).cells;
    }
    // supply lines: a captured point pays only while its sector is linked to the sector of
    // an own key structure (the headquarters) through own sectors
    if (rules_->regions.supplyLines && !gs.regions.empty()) {
        std::vector<std::vector<uint8_t>> linked(sideEconomySlots(w));
        for (size_t pi = 1; pi < sideEconomySlots(w); ++pi) {
            auto& lk = linked[pi];
            lk.assign(gs.regions.size(), 0);
            std::vector<int> q;
            w.each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& tr) {
                if (o.player != pi || !rules_->types[u.type].key) return;
                int ri = regionAt(sim, tr.pos);
                if (ri >= 0 && !lk[size_t(ri)]) { lk[size_t(ri)] = 1; q.push_back(ri); }
            });
            for (size_t k = 0; k < q.size(); ++k)
                for (uint16_t n : mapRegion(w, gs, size_t(q[k])).adjacent)
                    if (!lk[n] && mapRegion(w, gs, n).owner == pi) { lk[n] = 1; q.push_back(int(n)); }
        }
        w.each<Capture, Unit, Owner, Transform>([&](Entity, Capture&, Unit& u, Owner& o, Transform& tr) {
            if (o.player == 0 || o.player >= sideEconomySlots(w) || (u.flags & kUnitUnderConstruction)) return;
            int ri = regionAt(sim, tr.pos);
            if (ri < 0 || linked[o.player][size_t(ri)]) return;
            for (auto& a : rules_->types[u.type].income) sideEconomy(w, o.player).income[a.res] -= a.value;   // cut off
        });
    }
    // power fields: structures that need one switch off outside every own field (pylons)
    bool anyField = false;
    for (auto& t : rules_->types) if (t.needsField >= 0) anyField = true;
    if (!anyField) return;
    struct Src { uint8_t owner; int16_t id; Vec3 pos; Real r; };
    std::vector<Src> srcs;
    w.each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& tr) {
        const UnitType& t = rules_->types[u.type];
        if (t.fieldId >= 0 && !(u.flags & kUnitUnderConstruction) && u.hp > Real{}) srcs.push_back({o.player, t.fieldId, tr.pos, t.fieldRadius});
    });
    w.each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& tr) {
        const UnitType& t = rules_->types[u.type];
        if (t.needsField < 0 || (u.flags & kUnitUnderConstruction)) return;
        bool powered = false;
        for (auto& s : srcs) if (s.owner == o.player && s.id == t.needsField && dist2D(s.pos, tr.pos) <= s.r) powered = true;
        if (!powered) u.flags |= kUnitDisabled;
    });
}

void GameCore::gainOn(Simulation& sim, uint8_t player, Real ResourceDef::*field, Real count) {
    if (player == 0 || player >= sideEconomySlots(sim.world())) return;
    for (size_t r = 0; r < rules_->resources.size(); ++r) {
        Real v = rules_->resources[r].*field;
        if (v == Real{}) continue;
        if (v > Real{}) addResource(sim, player, uint16_t(r), v * count);
        else sideEconomy(sim.world(), player).stock[r] = fxMax(rules_->resources[r].min, sideEconomy(sim.world(), player).stock[r] + v * count);
    }
}

Real GameCore::playerModsStat(Simulation& sim, uint8_t player, uint16_t type, Stat s, Real& mul) const {
    Real add{};
    if (player == 0 || player >= sideEconomySlots(sim.world())) return add;
    const auto& eco = sideEconomy(sim.world(), player);
    for (uint16_t src : rules_->playerModTypes) {
        const UnitType& st = rules_->types[src];
        int n = src < eco.typeCount.size() ? eco.typeCount[src] : 0;
        if (st.playerModsMax > 0) n = std::min(n, st.playerModsMax);
        if (n <= 0) continue;
        for (size_t i = 0; i < st.playerMods.size(); ++i) {
            const auto& [target, mod] = st.playerMods[i];
            if (mod.stat != s || !rules_->matches(target, type)) continue;
            add += mod.add * n;
            const auto* table = i < st.playerModsByCount.size() && !st.playerModsByCount[i].empty() ? &st.playerModsByCount[i] : nullptr;
            if (table) mul = mul * (*table)[size_t(std::min(n, int(table->size())) - 1)];
            else for (int k = 0; k < n; ++k) mul = mul * mod.mul;
        }
    }
    for (uint16_t r : rules_->perUnitResources) {
        int n = int(fxMax(Real{}, eco.stock[r]).floorInt());
        if (n <= 0) continue;
        for (auto& [tags, mod] : rules_->resources[r].perUnitMods) {
            if (mod.stat != s || (tags && !(rules_->types[type].tags & tags))) continue;
            add += mod.add * n;
            for (int k = 0; k < n; ++k) mul = mul * mod.mul;
        }
    }
    if (!modes_->levels.empty()) add += modesLevelStat(sim, player, type, s, mul);   // resource levels (Modes.cpp)
    return add;
}

// ================================================================= garrisons

void GameCore::assaultOriginals(Simulation& sim, Entity unit, Entity structure) {
    World& w = sim.world();
    gainOn(sim, w.get<Owner>(unit).player, &ResourceDef::gainLost, kOne);
    gainOn(sim, w.get<Owner>(structure).player, &ResourceDef::gainDefended, kOne);
}

void GameCore::captureOriginals(Simulation& sim, Entity s, uint8_t from, uint8_t to) {
    World& w = sim.world();
    gainOn(sim, to, &ResourceDef::gainCapture, kOne);
    gainOn(sim, from, &ResourceDef::gainCaptured, kOne);
    Unit& u = w.get<Unit>(s);
    const uint16_t into = rules_->types[u.type].captureAs;
    if (into == kNoType || into == u.type) return;
    // loses a level: same footprint expected; keep the hp share
    const UnitType& nt = rules_->types[into];
    Real frac = u.hp / fxMax(rules_->types[u.type].maxHp, kOne);
    if (to < sideEconomySlots(w)) { if (sideEconomy(w, to).typeCountAll[u.type] > 0) sideEconomy(w, to).typeCountAll[u.type]--; sideEconomy(w, to).typeCountAll[into]++; }
    u.type = into;
    u.hp = nt.maxHp * frac;
    if (auto* p = w.tryGet<Production>(s)) p->queue.clear();
    sim.emit({kEvUpgraded, to, s, kNullEntity, into, w.get<Transform>(s).pos});
}

// ================================================================= crews

bool GameCore::canCrew(Simulation& sim, Entity unit, Entity vehicle) const {
    World& w = sim.world();
    if (!w.alive(unit) || !w.alive(vehicle) || unit == vehicle || !w.has<Unit>(vehicle)) return false;
    const UnitType& ut = rules_->types[w.get<Unit>(unit).type];
    const UnitType& vt = rules_->types[w.get<Unit>(vehicle).type];
    if (!vt.crewed || w.get<Owner>(vehicle).player != 0 || w.get<Unit>(vehicle).hp <= Real{}) return false;
    if (ut.crews) return true;
    return vt.crewOpen && !ut.structure && !ut.crewed && w.has<Mobile>(unit) && (!vt.crewAccepts || (ut.tags & vt.crewAccepts));
}

bool GameCore::crewEnter(Simulation& sim, Entity unit, Entity vehicle) {
    if (!canCrew(sim, unit, vehicle)) return false;
    World& w = sim.world();
    const uint8_t me = w.get<Owner>(unit).player;
    Unit& vu = w.get<Unit>(vehicle);
    w.get<Owner>(vehicle).player = me;
    if (me < sideEconomySlots(w)) sideEconomy(w, me).typeCountAll[vu.type]++;
    Unit& uu = w.get<Unit>(unit);
    uu.hp = Real{};
    uu.flags |= kUnitSilent;
    sim.emit({kEvCrewed, me, vehicle, unit, vu.type, w.get<Transform>(vehicle).pos});
    return true;
}

// ================================================================= per tick

void sysOriginals(Simulation& sim) {
    GameCore& core = hostOf(sim);
    World& w = sim.world();
    const Rules& rules = *gameRules(w);
    GameState& gs = *w.resource<GameState>();
    const Real dt = sim.dt();
    const uint32_t tick = sim.tick();
    // shields regenerate after a pause without hits
    w.each<Shield, Unit>([&](Entity, Shield& sh, Unit& u) {
        const UnitType& t = rules.types[u.type];
        if (u.hp <= Real{} || sh.value >= t.shieldMax) return;
        if (tick - sh.lastHit < uint32_t((t.shieldDelay * int64_t(sim.tickRate())).toInt())) return;
        sh.value = fxMin(t.shieldMax, sh.value + t.shieldRegen * dt);
    });
    // clashes: hostile units in transit (sends) that meet on the road destroy each other one for one
    {
        struct Walker { Entity e; uint8_t owner; Vec3 pos; Real r; };
        std::vector<Walker> walkers;
        w.each<Unit, Owner, Transform, Orders>([&](Entity e, Unit& u, Owner& o, Transform& tr, Orders& ord) {
            if (u.hp <= Real{} || !rules.types[u.type].clash || ord.queue.empty() || ord.queue.front().type != OrderType::Enter) return;
            walkers.push_back({e, o.player, tr.pos, rules.types[u.type].radius});
        });
        std::vector<uint8_t> dead(walkers.size(), 0);
        for (size_t i = 0; i < walkers.size(); ++i) {
            if (dead[i]) continue;
            for (size_t j = i + 1; j < walkers.size(); ++j) {
                if (dead[j] || !core.hostile(sim, walkers[i].owner, walkers[j].owner)) continue;
                if (dist2D(walkers[i].pos, walkers[j].pos) > walkers[i].r + walkers[j].r + Real::fromRatio(1, 10)) continue;
                // the stronger side (attack stat) may survive the exchange
                Real a = core.stat(sim, walkers[i].e, Stat::Damage), b = core.stat(sim, walkers[j].e, Stat::Damage);
                dead[i] = 1; dead[j] = 1;
                if (a > b && sim.rng().unit() < (a - b) / a) dead[i] = 0;
                else if (b > a && sim.rng().unit() < (b - a) / b) dead[j] = 0;
                break;
            }
        }
        for (size_t i = 0; i < walkers.size(); ++i)
            if (dead[i]) {
                Unit& u = w.get<Unit>(walkers[i].e);
                u.hp = Real{}; u.flags |= kUnitSilent;
                core.gainOn(sim, walkers[i].owner, &ResourceDef::gainLost, kOne);
            }
    }
    // crushing: vehicles running over infantry (and spice blooms) kill them
    {
        struct Crusher { Entity e; uint8_t owner; Vec3 pos; Real r; uint64_t tags; };
        std::vector<Crusher> crushers;
        w.each<Unit, Owner, Transform, Mobile>([&](Entity e, Unit& u, Owner& o, Transform& tr, Mobile& mb) {
            const UnitType& t = rules.types[u.type];
            if (t.crushTags && mb.moving && u.hp > Real{} && !(u.flags & (kUnitInHand | kUnitUnderConstruction))) crushers.push_back({e, o.player, tr.pos, t.radius, t.crushTags});
        });
        for (auto& c : crushers) {
            std::vector<Entity> victims;
            gs.hash.query(c.pos, c.r + kOne, [&](Entity v) {
                auto* vu = w.tryGet<Unit>(v);
                if (!vu || v == c.e || vu->hp <= Real{} || (vu->flags & kUnitInHand)) return;
                const UnitType& vt = rules.types[vu->type];
                if (!(vt.tags & c.tags) || vt.invulnerable || (vt.layer & kLayerAir)) return;
                const uint8_t vo = w.get<Owner>(v).player;
                if (vo == c.owner || (vo != 0 && !core.hostile(sim, c.owner, vo))) return;
                if (dist2D(w.get<Transform>(v).pos, c.pos) > c.r + vt.radius + Real::fromRatio(15, 100)) return;   // touching: avoidance never lets them overlap
                victims.push_back(v);
            });
            for (Entity v : victims) {
                Unit& vu = w.get<Unit>(v);
                if (vu.hp <= Real{}) continue;
                vu.hp = Real{};
                if (c.owner != 0) vu.lastAttacker = c.owner;
                sim.emit({kEvHit, c.owner, v, c.e, 0, w.get<Transform>(v).pos});
            }
        }
    }
    // states: the land of a region takes the colour of the building that holds it
    if (tick % 10 == 0 && !gs.regions.empty()) {
        std::vector<std::pair<int, uint8_t>> flips;
        w.each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& tr) {
            if (!rules.types[u.type].ownsRegion) return;
            int ri = core.regionAt(sim, tr.pos);
            if (ri >= 0 && mapRegion(w, gs, size_t(ri)).owner != o.player) flips.push_back({ri, o.player});
        });
        for (auto& [ri, owner] : flips) {
            w.get<MapRegion>(gs.regions[size_t(ri)]).owner = owner;
            if (!rules.territory.enabled) continue;
            for (size_t i = 0; i < gs.grid.region.size(); ++i)
                if (gs.grid.region[i] == ri) core.setTerritory(sim, int(i), owner);
        }
    }
    // eaters (sandworms) submerge after enough meals and come back somewhere else later
    std::vector<Entity> sink;
    w.each<Eater, Unit>([&](Entity e, Eater& ea, Unit& u) {
        const UnitType& t = rules.types[u.type];
        if (u.hp > Real{} && t.eats > 0 && ea.kills >= t.eats) sink.push_back(e);
    });
    for (Entity e : sink) {
        Unit& u = w.get<Unit>(e);
        resurfaceQueue(w).resurface.push_back({u.type, w.get<Owner>(e).player, tick + uint32_t((rules.types[u.type].resurface * int64_t(sim.tickRate())).toInt())});
        sim.emit({kEvSubmerged, w.get<Owner>(e).player, e, kNullEntity, u.type, w.get<Transform>(e).pos});
        u.hp = Real{}; u.flags |= kUnitSilent;
    }
    for (size_t k = 0; k < resurfaceQueue(w).resurface.size();) {
        if (resurfaceQueue(w).resurface[k].at > tick) { ++k; continue; }
        const auto rs = resurfaceQueue(w).resurface[k];
        const UnitType& t = rules.types[rs.type];
        MapGrid& g = gs.grid;
        bool placed = false;
        for (int tries = 0; tries < 64 && !placed; ++tries) {
            int x = int(sim.rng().below(uint32_t(g.w))), y = int(sim.rng().below(uint32_t(g.h)));
            if (!g.passable(x, y, t.pathLayer)) continue;
            core.spawn(sim, rs.type, rs.owner, g.cellCenter(x, y));
            placed = true;
        }
        if (placed) resurfaceQueue(w).resurface.erase(resurfaceQueue(w).resurface.begin() + long(k));
        else { resurfaceQueue(w).resurface[k].at = tick + sim.tickRate(); ++k; }
    }
}

void GameCore::hashOriginals(Simulation& sim, Hasher& h) {
    World& w = sim.world();
    GameState& gs = state(sim);
    for (auto& p : sideEconomies(sim.world())) {
        h.i32(p.heroesMade);
        h.u32(uint32_t(p.deadHeroes.size()));
        for (auto& d : p.deadHeroes) { h.u32(d.type); h.i32(d.level); h.fx(d.xp); }
    }
    for (auto& r : resurfaceQueue(std::as_const(w)).resurface) { h.u32(r.type); h.u32(r.owner); h.u32(r.at); }
    w.each<Shield>([&](Entity e, Shield& s) { h.u64(e.packed()); h.fx(s.value); h.u32(s.lastHit); });
    w.each<Eater>([&](Entity e, Eater& ea) { h.u64(e.packed()); h.i32(ea.kills); });
    w.each<Hero>([&](Entity e, Hero& hr) { h.u64(e.packed()); h.u32(hr.points); for (auto s : hr.skill) h.u32(s); });
}

} // namespace aiverse::game
