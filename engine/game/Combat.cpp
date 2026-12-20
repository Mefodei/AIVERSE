#include "DeformationCollision.h"
#include "ProjectileEvents.h"
// Combat: target acquisition, weapons (height advantage, misses, squads), projectiles, damage,
// abilities (autocast, auras, buffs, stuns, summons, blink), hero experience, death (bounty, score,
// wrecks, depleted extractors).
#include "Damage.h"
#include "CampaignFight.h"
#include "Internal.h"
#include "engine/mechanics/EcsKinematicProjectileSystems.h"
#include "engine/mechanics/EcsOrderedImpactSystems.h"
#include "engine/mechanics/WeaponCadence.h"
#include "engine/mechanics/MultiTargetSelection.h"
#include <algorithm>
#include <map>
#include <limits>
#include <tuple>

namespace aiverse::game {
using namespace detail;

// ================================================================= targeting

void sysTargeting(Simulation& sim) {
    GameCore& core = hostOf(sim);
    World& w = sim.world();
    const Rules& rules = *gameRules(w);
    GameState& gs = *w.resource<GameState>();
    // targeting.overkill: damage already flying at each unit (projectiles in flight, by entity index)
    std::map<uint32_t, Real> incoming;
    if (rules.overkill)
        w.each<Projectile>([&](Entity, Projectile& p) { if (p.target.valid() && p.effList < 0) incoming[p.target.index] += p.damage; });
    auto doomed = [&](Entity t) {
        if (!rules.overkill) return false;
        auto it = incoming.find(t.index);
        if (it == incoming.end()) return false;
        const Unit& tu = w.get<Unit>(t);
        Real left = tu.hp;
        if (auto* sh = w.tryGet<Shield>(t)) left += sh->value;
        return it->second >= left;
    };
    // radar targeting (rules radar.targeting, Sensors.cpp): acquire up to weapon range what the side sees or tracks
    const bool sensorsOn = sensorRules(w) != nullptr;
    const bool radarAcq = radarTargeting(w);
    if (radarAcq) beginRadarTargeting(sim);
    w.each<Combat, Unit, Owner, Transform>([&](Entity e, Combat& c, Unit& u, Owner& o, Transform& tr) {
        if (o.player == 0 || (u.flags & (kUnitUnderConstruction | kUnitDisabled | kUnitInHand | kUnitPossessed))) return;
        if (core.mechOn(sim) && !core.mechCanAcquire(sim, e)) { if (c.autoTarget && w.alive(c.target)) { c.target = kNullEntity; if (!w.has<Orders>(e) || w.get<Orders>(e).queue.empty()) core.stopMoving(sim, e); } return; }   // agent-mech
        if (w.alive(c.target) && !core.campaignGuardCanTarget(w, e, c.target)) c.target = kNullEntity;
        if (++c.acquireTimer < 4) return;
        if (rules.advancedEffects && (core.statusFlags(sim, e) & (kStBlind | kStStun | kStDisarm))) return;
        c.acquireTimer = 0;
        const UnitType& t = rules.types[u.type];
        auto* ord = w.tryGet<Orders>(e);
        if (ord && !ord->queue.empty()) {
            OrderType ot = ord->queue.front().type;
            if (ot != OrderType::AttackMove && ot != OrderType::Patrol) return;
        }
        if (auto* gd = w.tryGet<Guard>(e); gd && gd->returning) return;
        if (w.alive(c.target) && w.has<Unit>(c.target)) {
            if (!c.autoTarget) return;
            const Real keep = radarAcq ? fxMax(core.stat(sim, e, Stat::Sight), maxWeaponRange(rules.types[u.type]) + core.stat(sim, e, Stat::Range)) : core.stat(sim, e, Stat::Sight);
            if (dist2D(w.get<Transform>(c.target).pos, tr.pos) <= keep + kOne && !doomed(c.target)) {
                if (rules.overkill && !t.weapons.empty()) incoming[c.target.index] += t.weapons[0].damage;   // its next shot is spoken for
                return;
            }
        }
        Real sight = core.stat(sim, e, Stat::Sight);
        const Real ownSight = sight;
        if (radarAcq) sight = fxMax(sight, maxWeaponRange(t) + core.stat(sim, e, Stat::Range));   // beyond sight: seen by allies or on radar
        int myLevel = core.levelAt(sim, tr.pos);
        const bool hf = gs.grid.hf;
        Entity best;
        Real bestD{};
        std::tuple<bool, int, uint64_t> bestScanKey;
        // elliptical range (weapon rangeAspect): the sight ellipse squashed along z
        const Real aspect = t.weapons.empty() ? kOne : t.weapons[0].rangeAspect;
        gs.hash.query(tr.pos, sight, [&](Entity cand) {
            if (cand == e || !core.campaignGuardCanTarget(w, e, cand)) return;
            auto* cu = w.tryGet<Unit>(cand);
            if (!cu || cu->hp <= Real{}) return;
            const UnitType& ct = rules.types[cu->type];
            if (ct.invulnerable || std::none_of(t.weapons.begin(), t.weapons.end(), [&](const WeaponDef& wd) { return weaponTargetMatches(wd, ct.layer, ct.tags); })) return;
            if (sensorsOn && !anyWeaponHitsTarget(w, u.type, cu->type)) return;   // underwater: torpedoes only
            if (!core.hostile(sim, o.player, w.get<Owner>(cand).player)) return;
            if (rules.advancedEffects) { uint32_t fl = core.statusFlags(sim, cand); if (fl & kStUntargetable) return; if ((fl & kStInvisible) && !(fl & kStRevealed) && !(rules.mech.detection && core.detected(sim, cand, o.player))) return; }
            Vec3 cp = w.get<Transform>(cand).pos;
            Real d = dist2D(cp, tr.pos);
            if (d > sight) return;
            if (radarAcq && d > ownSight && !radarTracked(sim, core, cand, o.player)) return;
            if (aspect != kOne && !inRangeEllipse(tr.pos, cp, sight, aspect)) return;
            // high ground hides units from those below unless revealed (any ally vision of that cell)
            // (heightfield: vision already follows line of sight, so the target must simply be in sight)
            if (rules.heights.blockVision && !(ct.layer & kLayerAir) && (hf || core.levelAt(sim, cp) > myLevel) && !core.isVisible(sim, o.player, cp) &&
                !(radarAcq && radarTracked(sim, core, cand, o.player))) return;
            if (doomed(cand)) return;   // targeting.overkill: shots in flight already kill it
            if (rules.acquisitionOrder == AcquisitionOrder::RowMajor) {
                // Compare map cells, independent of spatial-hash bucket size and traversal.
                const int cell = gs.grid.cellOf(cp);
                const auto key = std::make_tuple(ct.weapons.empty(), cell < 0 ? std::numeric_limits<int>::max() : cell, cand.packed());
                if (!best.valid() || key < bestScanKey) { best = cand; bestScanKey = key; }
                return;
            }
            if (ct.weapons.empty()) d += Real::fromInt(4); // prefer things that can shoot back
            if (!best.valid() || d < bestD) { best = cand; bestD = d; }
        });
        c.target = best;
        c.autoTarget = true;
        if (rules.overkill && best.valid() && !t.weapons.empty()) incoming[best.index] += t.weapons[0].damage;   // later choosers this pass see it
    });
}

// ================================================================= damage

// Damage from game-independent engine hazards (PHYSIS tornadoes call it through GameModule::environmentDamage).
// Units off the map (carried, in cargo) are not reached; invulnerable types (trees) are skipped by dealDamage.
void GameCore::environmentDamage(Simulation& sim, Entity target, Real amount, Entity /*source*/) {
    if (systems_) return;
    const auto* u = sim.world().tryGetConst<Unit>(target);
    if (!u || u->hp <= Real{} || (u->flags & kUnitOffMap) || amount <= Real{}) return;
    dealDamage(sim, target, amount, kDamagePure, kNullEntity, 0);
}

// Open water for PHYSIS tornadoes (waterspouts, weakening over water): map cells that are water and not ground
// ('~' deep water: 2 m, '=' shallow ford: 0.3 m). World units are map cells (PHYSIS metres in the samples).
Real GameCore::environmentWaterDepth(Simulation& sim, Real x, Real z) {
    const auto* gs = sim.world().resourceConst<GameState>();
    if (!gs || gs->grid.sphere() || gs->grid.flags.empty()) return Real{};
    int cx = 0, cy = 0;
    gs->grid.cellXY(Vec3{x, Real{}, z}, cx, cy);
    if (!gs->grid.inside(cx, cy)) return Real{};
    const uint8_t f = gs->grid.flags[size_t(gs->grid.index(cx, cy))];
    if (!(f & kCellWater)) return Real{};
    return (f & kCellGround) ? Real::fromRatio(3, 10) : Real::fromInt(2);
}

void GameCore::dealDamage(Simulation& sim, Entity target, Real dmg, uint16_t dmgType, Entity source, uint8_t sourceOwner, const WeaponDef* wd) {
    struct Hooks {
        GameCore& m; Simulation& sim;
        bool critical = false;
        bool before(Entity t, Entity /*source*/, Real& d) {   // DamageTaken written by game code (docs/native-modules.md)
            if (const auto* taken = sim.world().tryGetConst<DamageTaken>(t)) {   // ECS-only E4.2 (was kHookDamage)
                d = d * taken->mul;
                if (d <= Real{}) return false;
            }
            return true;
        }
        Real mitigate(Entity t, Real raw, const WeaponDef* wd, uint16_t type) { return m.mitigate(sim, t, raw, wd, type); }   // bonuses, shields, armor model (Originals.cpp)
        Real taken(Entity t, Entity s, Real fin) { return m.mechOn(sim) ? fin * m.mechDamageTaken(sim, t, s) : fin; }   // agent-mech (retreat, cover, armor arcs)
        uint32_t statusFlags(Entity t) { return m.statusFlags(sim, t); }
        Real stat(Entity e, Stat s) { return m.stat(sim, e, s); }
        Real finish(Entity t, Entity s, uint8_t owner, uint16_t type, Real fin) {
            if (progressionConfig(sim.world())) fin = progressionDamage(sim, t, s, fin, &critical);   // perks: crits, incoming damage
            if (m.script_ && (m.script_->hooks() & ScriptEngine::kHookDamage)) fin = m.script_->beforeDamage(sim, t, s, owner, fin, type);   // before_damage (G12)
            return fin;
        }
        void hit(Entity t, Entity s, Real fin) {
            if ((m.rules_->mech.veterancy || m.rules_->mech.infection || m.rules_->mech.morale) && sim.world().alive(s)) m.mechOnHit(sim, t, s, fin);   // agent-mech: last hitter, morale
        }
        void afterHit(Entity t, Entity s, const WeaponDef* wd, bool killed) { if (m.rules_->originals) m.afterHit(sim, t, s, wd, killed); }   // crews, infection, eaters
    };
    applyDamage(sim, *rules_, target, dmg, dmgType, source, sourceOwner, wd, Hooks{*this, sim});
}

void sysWeapons(Simulation& sim) {
    GameCore& core = hostOf(sim);
    World& w = sim.world();
    const Rules& rules = *gameRules(w);
    GameState& gs = *w.resource<GameState>();
    const Real dt = sim.dt();
    struct Shot { Projectile pr; Vec3 start; };
    std::vector<Shot> shots;
    struct OnHit { int16_t payload; Entity caster, target; uint8_t owner; uint16_t type; Vec3 at; };
    std::vector<OnHit> onHits;
    // Conservative extent of authored targets for contact-distance broadphase.
    // Computed only on the first opt-in multishot attack this tick.
    Real maxTargetExtent{};
    bool extentReady = false;
    auto statusOnHit = [&](Entity e) -> int16_t {   // first status of the attacker that enchants its weapons
        if (!rules.advancedEffects) return -1;
        if (auto* st = w.tryGet<Statuses>(e)) for (auto& in : st->list) if (rules.statuses[in.def].onHit >= 0) return rules.statuses[in.def].onHit;
        return -1;
    };
    w.each<Combat, Unit, Owner, Transform>([&](Entity e, Combat& c, Unit& u, Owner& o, Transform& tr) {
        const UnitType& t = rules.types[u.type];
        Real atkSpeed = fxMax(core.stat(sim, e, Stat::AttackSpeed), Real::fromRatio(1, 10));
        using namespace lib::mechanics;
        // Scope guard also covers early returns and rejected shots: unused credit
        // must never accumulate across idle, stunned or out-of-range ticks.
        struct CadenceBoundary {
            Combat& combat;
            ~CadenceBoundary() {
                for (auto& remaining : combat.cooldown) remaining = finishWeaponCadence(remaining);
            }
        } boundary{c};
        for (size_t i = 0; i < t.weapons.size() && i < 4; ++i)
            if (!t.weapons[i].preciseCooldown)
                c.cooldown[i] = advanceWeaponCadence(c.cooldown[i], dt * atkSpeed, false);
        bool keepWindup[4]{};
        Real phaseTime[4]{};
        for (size_t i = 0; i < 4; ++i) {
            auto& phase = c.attackTiming[i];
            if (i < t.weapons.size() && t.weapons[i].preciseCooldown &&
                t.weapons[i].hasAttackTiming() && t.weapons[i].chargeTime <= Real{}) {
                phaseTime[i] = fxMax(Real{}, -c.cooldown[i]);
                c.cooldown[i] = fxMax(Real{}, c.cooldown[i]);
                continue; // rest already advanced by the shared pre-movement stage
            }
            if (phase.phase == WeaponAttackPhase::Recovery && advanceAttackPhase(phase, dt * atkSpeed)) {
                sim.emit({kEvAttackRecoveryEnd, o.player, e, phase.target, int64_t(i), tr.pos});
                phase = {};
            }
        }
        auto tryFire = [&] {
        if (u.flags & (kUnitUnderConstruction | kUnitDisabled | kUnitInHand)) return;
        if (auto* b = w.tryGet<Buffs>(e); b && b->stunUntil > sim.tick()) return;
        if (rules.advancedEffects && (core.statusFlags(sim, e) & (kStStun | kStDisarm))) return;
        if (!w.alive(c.target) || !w.has<Unit>(c.target) || (w.get<Unit>(c.target).flags & kUnitOffMap)) { c.target = kNullEntity; return; }
        const Unit& tu = w.get<Unit>(c.target);
        const UnitType& tt = rules.types[tu.type];
        if (tu.hp <= Real{} || !core.campaignGuardCanTarget(w, e, c.target)) return;
        if (std::any_of(t.weapons.begin(), t.weapons.end(), [](const WeaponDef& wd) { return wd.targetTags || wd.ignoreTags; }) &&
            std::none_of(t.weapons.begin(), t.weapons.end(), [&](const WeaponDef& wd) { return weaponTargetMatches(wd, tt.layer, tt.tags); })) { c.target = kNullEntity; return; }
        auto* ord = w.tryGet<Orders>(e);
        auto* m = w.tryGet<Mobile>(e);
        Real dist = core.contactDistance(sim, e, c.target);
        Vec3 tp = w.get<Transform>(c.target).pos;
        // height advantage in levels: whole cliff levels, or height difference / levelHeight on heightfields
        const Real adv = (t.layer & kLayerAir) || (tt.layer & kLayerAir) ? Real{} : core.heightAdvantage(sim, tr.pos, tp);
        Real rangeBonus = core.stat(sim, e, Stat::Range) + (adv > Real{} ? rules.heights.rangePerLevel * adv : Real{});
        Real range = maxWeaponRange(t) + rangeBonus;
        // idle units with an automatic target chase it (unless holding / guarding a structure)
        if (c.autoTarget && ord && ord->queue.empty() && m && !(u.flags & (kUnitHold | kUnitInCargo)) && dist > range) {
            if (dist > core.stat(sim, e, Stat::Sight) + Real::fromInt(2)) { c.target = kNullEntity; return; }
            if (core.mechOn(sim) && !core.mechMayChase(sim, e, tp)) { c.target = kNullEntity; return; }   // defensive stance
            if (!m->moving || (sim.tick() + e.index) % 20 == 0) core.moveTo(sim, e, tp, range);
            return;
        }
        // in range: stop and shoot; top-down squad followers keep walking to their slot while they fire (DirectControl.cpp)
        if (c.autoTarget && ord && ord->queue.empty() && m && m->moving && dist <= range && !(u.flags & kUnitFollower)) core.stopMoving(sim, e);
        Vec3 face = flat(tp - tr.pos);
        if (face.length() > Real{}) u.facing = face / face.length();
        // damage scaling: techs/buffs, squad members alive, height advantage
        Real baseMult = core.stat(sim, e, Stat::Damage);
        if (t.members > 1) baseMult = baseMult * core.membersAlive(sim, e) / t.members;
        Real mult = baseMult;
        if (adv > Real{}) mult = mult * (kOne + rules.heights.damagePerLevel * adv);
        for (size_t i = 0; i < t.weapons.size() && i < 4; ++i) {
            const WeaponDef& wd = t.weapons[i];
            if (!weaponTargetMatches(wd, tt.layer, tt.tags) || c.cooldown[i] > Real{} || dist > wd.range + rangeBonus || dist < wd.minRange) continue;
            if (!weaponHitsTarget(w, u.type, i, tu.type)) continue;   // underwater: torpedoes only
            if (wd.rangeAspect != kOne && !inRangeEllipse(tr.pos, tp, wd.range + rangeBonus, wd.rangeAspect)) continue;
            if (m && m->moving && ord && !ord->queue.empty() && ord->queue.front().type == OrderType::Move) continue;
            auto& phase = c.attackTiming[i];
            if (phase.phase == WeaponAttackPhase::Recovery) continue;
            if (phase.phase == WeaponAttackPhase::Windup && (!wd.hasAttackTiming() || phase.target != c.target)) {
                const Entity previous = phase.target;
                cancelAttackWindup(phase);
                sim.emit({kEvAttackCancelled, o.player, e, previous, int64_t(i), tr.pos});
                continue;
            }
            const bool phased = wd.hasAttackTiming();
            const bool precisePhases = phased && wd.preciseCooldown && wd.chargeTime <= Real{};
            const uint32_t budget = wd.preciseCooldown && wd.chargeTime <= Real{} ? kMaxCadenceShotsPerTick : 1;
            for (uint32_t shot = 0; shot < budget && cadenceReady(c.cooldown[i]); ++shot) {
            if (phased && u.hp <= Real{}) break;
            if ((phased || wd.preciseCooldown) && (!w.alive(c.target) || tu.hp <= Real{})) break;
            if (wd.chargeTime > Real{} && phase.phase != WeaponAttackPhase::Windup) {
                // charging shot: the weapon has to stay on the same target for chargeTime
                if (c.chargeTarget != c.target) { c.chargeTarget = c.target; c.chargeStart = sim.tick(); }
                if (sim.tick() - c.chargeStart < uint32_t((wd.chargeTime * int64_t(sim.tickRate())).toInt())) break;
                c.chargeStart = sim.tick();
            }
            if (wd.windup > Real{}) {
                if (phase.phase != WeaponAttackPhase::Windup) {
                    beginAttackWindup(phase, c.target, wd.windup);
                    keepWindup[i] = true;
                    sim.emit({kEvAttack, o.player, e, c.target, int64_t(i), tr.pos, kAttackStartsWindup});
                    sim.emit({kEvAttackWindup, o.player, e, c.target, int64_t(i), tr.pos});
                    if (!precisePhases) break;
                }
                const auto progress = consumeAttackPhase(phase, precisePhases ? phaseTime[i] : dt * atkSpeed);
                if (precisePhases) phaseTime[i] = progress.unused;
                if (!progress.complete) {
                    keepWindup[i] = true;
                    break;
                }
            }
            keepWindup[i] = false;
            if (core.mechOn(sim) && !core.mechOnFire(sim, e, i, c.target)) break;   // acceptance, including ammo, only at release
            c.cooldown[i] = acceptCadenceShot(c.cooldown[i], wd.cooldown, !phased && wd.preciseCooldown && wd.chargeTime <= Real{});
            if (phased) {
                phase.target = c.target;
                commitAttackRelease(phase, wd.backswing);
            }
            sim.emit({wd.windup > Real{} ? kEvAttackReleased : kEvAttack, o.player, e, c.target, int64_t(i), tr.pos});
            if (rules.possession.firstPerson && w.has<Possessed>(e))
                w.get<CampaignFight>(e).shotNoisePending = true;
            if (phased && wd.backswing == Real{})
                sim.emit({kEvAttackRecoveryEnd, o.player, e, c.target, int64_t(i), tr.pos});
            const bool prog = progressionConfig(sim.world()) != nullptr;
            if (prog) progressionOnShot(sim, e);   // perks that fire on every Nth shot (Progression.cpp)
            const int volley = prog ? progressionFireCount(sim, e) : 1;   // fireCount stat: bullets per shot
            // Select secondary targets before damage mutates the world.
            // Rank by contact distance, then stable entity handle; the primary
            // is never reselected and a volley spends cooldown/ammo only once.
            NearestWeaponTargets secondary(wd.extraTargets);
            if (wd.extraTargets) {
                auto consider = [&](Entity candidate) {
                    if (candidate == e || candidate == c.target || !w.alive(candidate)) return;
                    const auto* cu = w.tryGetConst<Unit>(candidate);
                    const auto* co = w.tryGetConst<Owner>(candidate);
                    const auto* ct = w.tryGetConst<Transform>(candidate);
                    if (!cu || !co || !ct || cu->hp <= Real{} || (cu->flags & kUnitOffMap) ||
                        !core.hostile(sim, o.player, co->player)) return;
                    const auto& targetType = rules.types[cu->type];
                    if (targetType.invulnerable || !weaponTargetMatches(wd, targetType.layer, targetType.tags) ||
                        !targetTagsMatch(targetType.tags, wd.extraTargetTags, wd.extraIgnoreTags)) return;
                    if (gs.grid.surf && gs.grid.surf->bodyAt(tr.pos) != gs.grid.surf->bodyAt(ct->pos)) return;
                    if (!weaponHitsTarget(w, u.type, i, cu->type)) return;
                    if (rules.advancedEffects) {
                        const uint32_t flags = core.statusFlags(sim, candidate);
                        if (flags & kStUntargetable) return;
                        if ((flags & kStInvisible) && !(flags & kStRevealed) &&
                            !(rules.mech.detection && core.detected(sim, candidate, o.player))) return;
                    }
                    const Real d = core.contactDistance(sim, e, candidate);
                    const Real h = (t.layer & kLayerAir) || (targetType.layer & kLayerAir) ?
                        Real{} : core.heightAdvantage(sim, tr.pos, ct->pos);
                    const Real reach = wd.range + core.stat(sim, e, Stat::Range) +
                        (h > Real{} ? rules.heights.rangePerLevel * h : Real{});
                    if (d > reach || d < wd.minRange) return;
                    if (wd.rangeAspect != kOne && !inRangeEllipse(tr.pos, ct->pos, reach, wd.rangeAspect)) return;
                    if (rules.heights.blockVision && !(targetType.layer & kLayerAir) &&
                        (gs.grid.hf || core.levelAt(sim, ct->pos) > core.levelAt(sim, tr.pos)) &&
                        !core.isVisible(sim, o.player, ct->pos)) return;
                    secondary.consider(candidate, d);
                };
                if (rules.heights.rangePerLevel != Real{}) {
                    // Height-dependent range has no fixed local upper bound.
                    w.eachExistingConst<Unit>([&](Entity candidate, const Unit&) { consider(candidate); });
                } else {
                    if (!extentReady) {
                        for (const auto& type : rules.types) {
                            maxTargetExtent = fxMax(maxTargetExtent, type.radius);
                            if (type.structure) maxTargetExtent = fxMax(maxTargetExtent,
                                Real::fromInt(type.footprintW + type.footprintH));
                        }
                        extentReady = true;
                    }
                    const Real queryRange = fxMax(Real{}, wd.range + core.stat(sim, e, Stat::Range)) +
                        t.radius + maxTargetExtent;
                    gs.hash.query(tr.pos, queryRange, consider);
                }
            }
            auto fireAt = [&](Entity victim, Vec3 victimPos, Real victimAdv, Real victimMult,
                              Vec3 victimFace, int bulletCount) {
            // shooting uphill can miss; the roll uses the shared deterministic RNG
            // (a full level or more below: the whole chance; less on a heightfield slope: proportionally less)
            if (victimAdv < Real{} && rules.heights.missUphill > Real{} && sim.rng().unit() < rules.heights.missUphill * fxMin(kOne, -victimAdv)) {
                sim.emit({kEvMiss, o.player, e, victim, 0, victimPos});
                return;
            }
            Real dmg = wd.damage * victimMult;
            uint16_t dtype = wd.damageType;
            if (rules.armor.model == ArmorModel::Classes) core.classDamage(sim, e, i, victim, dmg, dtype);   // class attacks
            const int16_t enchant = statusOnHit(e);
            const bool proc = wd.onHit >= 0 && (wd.onHitChance >= kOne || sim.rng().unit() < wd.onHitChance);
            if (wd.projectileSpeed <= Real{}) {
                for (int k = 1; k < bulletCount && w.alive(victim); ++k) core.dealDamage(sim, victim, dmg, dtype, e, o.player, &wd);   // extra bullets
                core.dealDamage(sim, victim, dmg, dtype, e, o.player, &wd);
                if (proc) onHits.push_back({wd.onHit, e, victim, o.player, u.type, victimPos});
                if (progressionConfig(sim.world())) if (int16_t ph = progressionHitPayload(sim, e); ph >= 0) onHits.push_back({ph, e, victim, o.player, u.type, victimPos});   // perk on-hit (burn, stun)
                if (enchant >= 0) onHits.push_back({enchant, e, victim, o.player, u.type, victimPos});
                if (wd.splash > Real{}) {
                    gs.hash.query(victimPos, wd.splash, [&](Entity s) {
                        if (s == victim || !w.has<Unit>(s)) return;
                        if (!core.hostile(sim, o.player, w.get<Owner>(s).player)) return;
                        if (dist2D(w.get<Transform>(s).pos, victimPos) <= wd.splash) core.dealDamage(sim, s, dmg, dtype, e, o.player, &wd);
                    });
                }
            } else {
                Projectile pr;
                pr.target = victim; pr.source = e; pr.aim = victimPos; pr.speed = wd.projectileSpeed;
                pr.damage = dmg; pr.splash = wd.splash; pr.damageType = dtype; pr.owner = o.player; pr.layers = wd.targets;
                pr.onHit = proc ? wd.onHit : enchant; pr.sourceType = u.type; pr.weapon = int8_t(i);
                if (proc && enchant >= 0) onHits.push_back({enchant, e, victim, o.player, u.type, victimPos});
                Vec3 start = core.lift(sim, tr.pos, Real::fromRatio(6, 10));
                shots.push_back({pr, start});
                if (bulletCount > 1) {   // fireCount: parallel bullets, a quarter cell apart across the line of fire
                    const Vec3 side = victimFace.length() > Real{} ? Vec3{-victimFace.z, Real{}, victimFace.x} / victimFace.length() : Vec3{kOne, Real{}, Real{}};
                    for (int k = 1; k < bulletCount; ++k) {
                        const Real off = Real::fromRatio((k + 1) / 2, 4) * ((k & 1) ? 1 : -1);
                        shots.push_back({pr, start + side * off});
                    }
                }
            }
            };
            fireAt(c.target, tp, adv, mult, face, volley);
            for (const auto& entry : secondary) {
                const Entity victim = entry.entity;
                if (!w.alive(victim) || !w.has<Unit>(victim) || w.get<Unit>(victim).hp <= Real{}) continue;
                const auto& targetType = rules.types[w.get<Unit>(victim).type];
                const Vec3 victimPos = w.get<Transform>(victim).pos;
                const Real victimAdv = (t.layer & kLayerAir) || (targetType.layer & kLayerAir) ?
                    Real{} : core.heightAdvantage(sim, tr.pos, victimPos);
                Real victimMult = baseMult;
                if (victimAdv > Real{}) victimMult = victimMult * (kOne + rules.heights.damagePerLevel * victimAdv);
                fireAt(victim, victimPos, victimAdv, victimMult, flat(victimPos - tr.pos), 1);
            }
            if (precisePhases) {
                const Entity previous = phase.target;
                const auto rest = consumeAttackRest(phase, c.cooldown[i], phaseTime[i]);
                phaseTime[i] = rest.available;
                if (rest.recoveryCompleted)
                    sim.emit({kEvAttackRecoveryEnd, o.player, e, previous, int64_t(i), tr.pos});
                if (phaseTime[i] <= Real{} || phase.phase == WeaponAttackPhase::Recovery) break;
            }
            }
        }
        };
        tryFire();
        // Invalid range, target, status, movement, rejected release, etc.
        // An interrupted windup is never allowed to survive an ineligible tick.
        for (size_t i = 0; i < 4; ++i) {
            auto& phase = c.attackTiming[i];
            if (!keepWindup[i] && phase.phase == WeaponAttackPhase::Windup) {
                const Entity previous = phase.target;
                cancelAttackWindup(phase);
                sim.emit({kEvAttackCancelled, o.player, e, previous, int64_t(i), tr.pos});
            }
        }
    });
    for (auto& s : shots) { // created after the loop: adding components may reallocate pools
        Entity p = w.create();
        w.add<Transform>(p, Transform{s.start, s.start, Real{}});
        const bool perks = progressionConfig(sim.world()) != nullptr;
        if (perks) progressionBeforeShot(sim, s.pr);   // bullet perks (split / ricochet / fly-through), splash, on-hit
        core.initProjectileProgram(sim, s.pr, s.start);
        if (perks) progressionAfterShot(sim, s.pr);
        w.add<Projectile>(p, s.pr);
        w.add<Owner>(p, Owner{s.pr.owner});
    }
    for (auto& h : onHits) {
        if (!w.alive(h.target)) continue;
        EffectCtx ctx; ctx.caster = h.caster; ctx.owner = h.owner; ctx.sourceType = h.type; ctx.target = h.target; ctx.point = h.at;
        ctx.origin = w.alive(h.caster) ? w.get<Transform>(h.caster).pos : h.at;
        core.applyPayload(sim, h.payload, ctx);
    }
}

void sysProjectiles(Simulation& sim) {
    GameCore& core = hostOf(sim);
    World& w = sim.world();
    const Rules& rules = *gameRules(w);
    GameState& gs = *w.resource<GameState>();
    const Real dt = sim.dt();
    std::vector<Entity> impacts, programs;
    struct OnHit { int16_t payload; Entity caster, target; uint8_t owner; uint16_t type; Vec3 at; };
    std::vector<OnHit> onHits;
    w.each<Projectile, Transform>([&](Entity p, Projectile& pr, Transform& tr) {
        if (pr.program.enabled) { programs.push_back(p); return; }
        tr.prevPos = tr.pos;
        if (pr.effList >= 0) {
            // ability projectile: homing / ballistic arc / hits the first enemy on its way
            const EffectDef& e = rules.payloads[size_t(pr.effList)][size_t(pr.effIndex)];
            if (w.alive(pr.target) && w.has<Unit>(pr.target)) { pr.aim = flat(w.get<Transform>(pr.target).pos); }
            Real step = pr.speed * dt;
            if (e.delivery.collide) {
                Entity hit;
                gs.hash.query(tr.pos, contactSpan(w,kOne,Real::fromRatio(1,4)), [&](Entity s) {
                    if (hit.valid() || s == pr.source || !w.has<Unit>(s)) return;
                    const auto center=w.get<Transform>(s).pos;
                    if(gs.grid.surf&&gs.grid.surf->bodyAt(tr.pos)!=gs.grid.surf->bodyAt(center))return;
                    const auto contact=deformationContact(w,rules,s,gs.grid.surf.get());
                    const auto toward=gs.grid.surf?gs.grid.surf->tangent(center,tr.pos-center):flat(tr.pos-center);
                    Real r=contact.radius(toward,rules.types[w.get<Unit>(s).type].radius)+Real::fromRatio(1,4);
                    if ((gs.grid.surf?(tr.pos-center).length():toward.length()) <= r && core.filterOk(sim, e.filter, s, pr.owner, pr.source)) hit = s;
                });
                if (hit.valid()) { pr.target = hit; impacts.push_back(p); return; }
            }
            if (e.delivery.arc && pr.total > Real{}) {
                pr.travel += step;
                Real t = fxMin(kOne, pr.travel / pr.total);
                Vec3 flatPos = pr.start + (pr.aim - pr.start) * t;
                tr.pos = core.lift(sim, flatPos, Real::fromRatio(4, 10) + e.delivery.arcHeight * 4 * t * (kOne - t));
                if (t >= kOne) impacts.push_back(p);
                return;
            }
            Vec3 aim = core.lift(sim, pr.aim, Real::fromRatio(4, 10));
            if (lib::mechanics::advanceKinematicPursuit(tr.pos, aim, step)) impacts.push_back(p);
            return;
        }
        if (w.alive(pr.target) && w.has<Unit>(pr.target)) { pr.aim = core.lift(sim, w.get<Transform>(pr.target).pos, Real::fromRatio(4, 10)); }
        if (!lib::mechanics::advanceKinematicPursuit(tr.pos, pr.aim, pr.speed * dt)) return;
        const WeaponDef* pwd = core.projectileWeapon(pr);
        // Shared ECS impact dispatch retains the old per-projectile ordering:
        // direct damage, queued on-hit payload, then in-order splash damage.
        // unit-specific armor, shields, factions and callbacks remain policies.
        lib::mechanics::resolveOrderedProjectileImpact(
            {p, pr.source, pr.target, pr.aim, pr.damage, pr.splash},
            [&](Entity target) {
                if (w.alive(target) && w.has<Unit>(target))
                    core.dealDamage(sim, target, pr.damage, pr.damageType, pr.source, pr.owner, pwd);
            },
            [&](Entity target) {
                if (pr.onHit >= 0 && w.alive(target))
                    onHits.push_back({pr.onHit, pr.source, target, pr.owner, pr.sourceType, pr.aim});
            },
            [&](Vec3 center, Real radius, auto&& visitor) {
                gs.hash.query(center, radius, [&](Entity candidate) { visitor(candidate); });
            },
            [&](Entity candidate) {
                return w.has<Unit>(candidate) &&
                    core.hostile(sim, pr.owner, w.get<Owner>(candidate).player) &&
                    dist2D(w.get<Transform>(candidate).pos, pr.aim) <= pr.splash;
            },
            [&](Entity target) {
                core.dealDamage(sim, target, pr.damage, pr.damageType, pr.source, pr.owner, pwd);
            });
        sim.emit(projectileFinishedEvent(p, pr, tr.pos));
        w.destroyLater(p);
    });
    sysProjectilePrograms(sim, programs);
    for (Entity p : impacts) core.impactProjectile(sim, p);
    for (auto& h : onHits) {
        if (!w.alive(h.target)) continue;
        EffectCtx ctx; ctx.caster = h.caster; ctx.owner = h.owner; ctx.sourceType = h.type; ctx.target = h.target; ctx.point = flat(h.at); ctx.origin = ctx.point;
        core.applyPayload(sim, h.payload, ctx);
    }
}

// ================================================================= abilities

bool GameCore::canCast(Simulation& sim, Entity caster, int index) const {
    World& w = sim.world();
    auto* u = w.tryGet<Unit>(caster);
    if (!u || u->hp <= Real{} || (u->flags & (kUnitUnderConstruction | kUnitDisabled))) return false;
    const UnitType& t = rules_->types[u->type];
    if (index < 0 || size_t(index) >= t.abilities.size() || index >= 8) return false;
    const AbilityDef& a = rules_->advancedEffects ? abilityFor(sim, caster, index) : t.abilities[size_t(index)];
    if (a.aura) return false;
    if (auto* b = w.tryGet<Buffs>(caster); b && b->stunUntil > sim.tick()) return false;
    if (auto* h = w.tryGet<Hero>(caster); h && h->level < a.requiredLevel) return false;
    if (rules_->heroes.skills && w.has<Hero>(caster) && !skillLearned(sim, caster, index)) return false;
    if (u->energy < a.energyCost) return false;
    auto* st = w.tryGet<AbilityState>(caster);
    if (rules_->advancedEffects) {
        if (statusFlags(sim, caster) & (kStStun | kStSilence)) return false;
        const uint8_t owner = w.get<Owner>(caster).player;
        for (int rq : a.requires_) if (!requirementsMet(sim, owner, {Requirement{(rq & 0x8000) != 0, uint16_t(rq & 0x7FFF)}})) return false;
        if (!canAfford(sim, owner, a.cost)) return false;
        if (st && st->busyUntil > sim.tick()) return false;
        if (st && a.chargesMax > 0) return st->charges[index] > 0;
    }
    if (fieldOpsRules(sim.world()) && !fieldOpsCastReady(sim, caster, index)) return false;   // stockpile charge (FieldOps.cpp)
    return !st || st->readyAt[index] <= sim.tick();
}

void GameCore::castAbility(Simulation& sim, Entity caster, int index, Entity target, Vec3 point) {
    World& w = sim.world();
    if (!canCast(sim, caster, index)) return;
    if (script_ && (script_->hooks() & ScriptEngine::kHookCast) && !script_->allowCast(sim, caster, index, target, point)) return;   // can_cast (G12)
    if (fieldOpsRules(sim.world())) fieldOpsOnCast(sim, caster, index);   // uses a stockpile charge
    Unit& u = w.get<Unit>(caster);
    const uint16_t casterType = u.type;
    const AbilityDef a = rules_->types[casterType].abilities[size_t(index)]; // copy: spawning may move vectors? (rules are stable, but be safe)
    const uint8_t owner = w.get<Owner>(caster).player;
    u.energy -= a.energyCost;
    if (auto* st = w.tryGet<AbilityState>(caster)) st->readyAt[index] = sim.tick() + uint32_t((a.cooldown * int64_t(sim.tickRate())).toInt());
    if (a.target == TargetKind::Self || a.target == TargetKind::None) { target = caster; point = w.get<Transform>(caster).pos; }
    if (w.alive(target) && w.has<Transform>(target)) point = w.get<Transform>(target).pos;
    sim.emit({kEvAbility, owner, caster, target, index, point});
    if (encounterConfig(sim.world())) encOnAbility(sim, *this, caster, index, target, point);   // telegraphed attacks bound to the ability
    if (rules_->mech.toggles && mechToggle(sim, caster, index)) return;   // agent-mech: cloak / burrow / siege mode
    if (!rules_->advancedEffects) { applyEffects(sim, caster, owner, casterType, a.effects, target, point); return; }
    const AbilityDef& al = abilityFor(sim, caster, index);
    pay(sim, owner, al.cost, {}, false);
    if (auto* st = w.tryGet<AbilityState>(caster)) {
        Real rate = fxMax(stat(sim, caster, Stat::CooldownRate), Real::fromRatio(1, 10));
        st->readyAt[index] = sim.tick() + uint32_t((al.cooldown / rate * int64_t(sim.tickRate())).toInt());
        if (al.chargesMax > 0) {
            if (st->charges[index] == al.chargesMax) st->chargeAt[index] = st->readyAt[index];
            if (st->charges[index] > 0) st->charges[index]--;
        }
        st->busyUntil = sim.tick() + uint32_t((al.backswing * int64_t(sim.tickRate())).toInt());
    }
    if (al.channel) {
        Channel ch;
        ch.payload = al.payload; ch.target = w.alive(target) && target != caster ? target : kNullEntity; ch.point = point;
        ch.startPos = w.get<Transform>(caster).pos; ch.nextAt = sim.tick(); ch.ability = index; ch.interval = al.channelInterval;
        ch.endAt = sim.tick() + uint32_t((al.channelTime * int64_t(sim.tickRate())).toInt());
        if (w.has<Channel>(caster)) w.get<Channel>(caster) = ch; else w.add<Channel>(caster, ch);
        sim.emit({kEvChannelStart, owner, caster, ch.target, index, point});
        return;
    }
    EffectCtx ctx;
    ctx.caster = caster; ctx.owner = owner; ctx.sourceType = casterType; ctx.target = w.alive(target) ? target : kNullEntity;
    ctx.point = point; ctx.origin = w.get<Transform>(caster).pos;
    if (w.alive(target)) if (auto* gt = w.tryGet<GroupTag>(target)) ctx.group = gt->id;
    applyPayload(sim, al.payload, ctx);
}

// Shared by unit abilities and player abilities (caster may be null: nukes, air strikes).
void GameCore::applyEffects(Simulation& sim, Entity caster, uint8_t owner, uint16_t casterType, const std::vector<EffectDef>& effects, Entity target, Vec3 point) {
    World& w = sim.world();
    const uint32_t ticks = sim.tickRate();

    struct Summon_ { uint16_t type; int count; uint32_t expire; };
    std::vector<Summon_> summons;
    for (auto& ef : effects) {
        // collect affected entities
        std::vector<Entity> hits;
        if (ef.radius > Real{}) {
            state(sim).hash.query(point, ef.radius, [&](Entity s) {
                auto* su = w.tryGet<Unit>(s);
                if (!su || su->hp <= Real{} || (su->flags & kUnitOffMap) || dist2D(w.get<Transform>(s).pos, point) > ef.radius) return;
                if (!targetTagsMatch(rules_->types[su->type].tags, ef.filter.tags, ef.filter.ignoreTags)) return;
                uint8_t so = w.get<Owner>(s).player;
                bool enemy = hostile(sim, owner, so);
                bool ally = so == owner || (so != 0 && so != kHostileNeutral && owner != kHostileNeutral && sim.allied(so, owner));
                if ((enemy && ef.enemies) || (ally && ef.allies)) hits.push_back(s);
            });
            std::sort(hits.begin(), hits.end(), [](Entity x, Entity y) { return x.packed() < y.packed(); });
        } else if (w.alive(target) && w.has<Unit>(target)) {
            if (targetTagsMatch(rules_->types[w.get<Unit>(target).type].tags, ef.filter.tags, ef.filter.ignoreTags)) hits.push_back(target);
        }
        const uint32_t until = sim.tick() + uint32_t((ef.duration * int64_t(ticks)).toInt());
        Real amount = ef.amount;
        if (ef.useWeaponDamage) {
            const auto damage = currentWeaponDamage(sim, caster, ef.weaponIndex);
            if (!damage) continue;
            amount = *damage * ef.weaponDamage;
            if (amount <= Real{}) continue;
        }
        switch (ef.kind) {
        case EffectKind::Damage:
            for (Entity h : hits) dealDamage(sim, h, amount, ef.damageType, caster, owner);
            break;
        case EffectKind::Heal:
            for (Entity h : hits) { Unit& hu = w.get<Unit>(h); hu.hp = fxMin(stat(sim, h, Stat::MaxHp), hu.hp + amount); }
            break;
        case EffectKind::Stun:
            for (Entity h : hits) if (auto* b = w.tryGet<Buffs>(h)) b->stunUntil = std::max(b->stunUntil, until);
            break;
        case EffectKind::Buff:
            for (Entity h : hits) if (auto* b = w.tryGet<Buffs>(h)) upsertTimedBuff(*b, {ef.mod.stat, ef.mod.add, ef.mod.mul, until, casterType, ef.mod.stackingGroup});
            break;
        case EffectKind::Spawn:
            summons.push_back({ef.spawnType, ef.count, ef.duration > Real{} ? until : 0});
            break;
        case EffectKind::Blink: {
            if (!w.alive(caster)) break;
            auto& g = state(sim).grid;
            int x, y; g.cellXY(point, x, y);
            const UnitType& ct = rules_->types[w.get<Unit>(caster).type];
            if (g.passable(x, y, ct.pathLayer)) {
                Transform& tr = w.get<Transform>(caster);
                tr.pos = flat(point);
                tr.prevPos = tr.pos;
                stopMoving(sim, caster);
            }
            break;
        }
        default: break; // the effect engine (Effects.cpp) handles everything else
        }
    }
    for (auto& s : summons)
        for (int k = 0; k < s.count; ++k) {
            Vec3 p = point + Vec3{Real::fromRatio((k % 3) - 1, 1), Real{}, Real::fromRatio((k / 3) % 3 - 1, 1)};
            Entity n = spawn(sim, s.type, owner, p);
            if (s.expire) w.add<Summon>(n, Summon{s.expire});
        }
}

void sysAbilities(Simulation& sim) {
    GameCore& core = hostOf(sim);
    World& w = sim.world();
    const Rules& rules = *gameRules(w);
    GameState& gs = *w.resource<GameState>();
    const uint32_t tick = sim.tick();
    // expire buffs and summons
    if (tick % 5 == 0) {
        w.each<Buffs>([&](Entity, Buffs& b) {
            b.list.erase(std::remove_if(b.list.begin(), b.list.end(), [&](const Buff& x) { return x.until <= tick; }), b.list.end());
        });
        w.each<Summon, Unit>([&](Entity, Summon& s, Unit& u) {
            if (s.expire && s.expire <= tick) { u.hp = Real{}; u.flags |= kUnitSilent; }
        });
    }
    // auras: refreshed buffs around their owner
    if (tick % 10 == 0) {
        struct AuraHit { Entity target; Buff buff; };
        std::vector<AuraHit> hits;
        w.each<AbilityState, Unit, Owner, Transform>([&](Entity e, AbilityState&, Unit& u, Owner& o, Transform& tr) {
            if (u.hp <= Real{} || (u.flags & kUnitUnderConstruction)) return;
            const UnitType& t = rules.types[u.type];
            for (size_t ai = 0; ai < t.abilities.size(); ++ai) {
                const AbilityDef& a = rules.heroes.skills && w.has<Hero>(e) && rules.advancedEffects ? core.abilityFor(sim, e, int(ai)) : t.abilities[ai];
                if (!a.aura) continue;
                if (auto* h = w.tryGet<Hero>(e); h && h->level < a.requiredLevel) continue;
                if (rules.heroes.skills && w.has<Hero>(e) && !core.skillLearned(sim, e, int(ai))) continue;
                for (auto& ef : a.effects) {
                    if (ef.kind != EffectKind::Buff) continue;
                    gs.hash.query(tr.pos, a.auraRadius, [&](Entity s) {
                        if (!w.has<Unit>(s) || dist2D(w.get<Transform>(s).pos, tr.pos) > a.auraRadius) return;
                        if (!targetTagsMatch(rules.types[w.get<Unit>(s).type].tags, ef.filter.tags, ef.filter.ignoreTags)) return;
                        uint8_t so = w.get<Owner>(s).player;
                        bool enemy = core.hostile(sim, o.player, so);
                        bool ally = so == o.player || (so != 0 && so != kHostileNeutral && o.player != kHostileNeutral && sim.allied(so, o.player));
                        if ((enemy && ef.enemies) || (ally && ef.allies)) hits.push_back({s, {ef.mod.stat, ef.mod.add, ef.mod.mul, tick + 15, u.type, ef.mod.stackingGroup}});
                    });
                }
            }
        });
        for (auto& h : hits) if (auto* b = w.tryGet<Buffs>(h.target)) upsertTimedBuff(*b, h.buff);
    }
    // charges regenerate one per cooldown
    if (rules.advancedEffects)
        w.each<AbilityState, Unit>([&](Entity, AbilityState& st, Unit& u) {
            const UnitType& t = rules.types[u.type];
            for (size_t i = 0; i < t.abilities.size() && i < 8; ++i) {
                const AbilityDef& a = t.abilities[i];
                if (a.chargesMax <= 0 || st.charges[i] >= a.chargesMax || tick < st.chargeAt[i]) continue;
                ++st.charges[i];
                st.chargeAt[i] = tick + uint32_t((a.cooldown * int64_t(sim.tickRate())).toInt());
            }
        });
    // autocast (also what makes AI heroes and casters use their spells)
    if (tick % 8 == 0) {
        struct Cast { Entity caster; int index; Entity target; Vec3 point; };
        std::vector<Cast> casts;
        w.each<AbilityState, Unit, Owner, Transform>([&](Entity e, AbilityState&, Unit& u, Owner& o, Transform& tr) {
            const UnitType& t = rules.types[u.type];
            auto* c = w.tryGet<Combat>(e);
            Entity enemy = c && w.alive(c->target) ? c->target : kNullEntity;
            if (auto* ord = w.tryGet<Orders>(e); ord && !ord->queue.empty() && ord->queue.front().type == OrderType::Cast) return;
            for (size_t i = 0; i < t.abilities.size() && i < 8; ++i) {
                const AbilityDef& a = rules.advancedEffects ? core.abilityFor(sim, e, int(i)) : t.abilities[i];
                if (!a.autocast || a.aura || !core.canCast(sim, e, int(i))) continue;
                if (rules.advancedEffects && (a.smart != SmartRule::Auto || a.target > TargetKind::Point)) {
                    Vec3 pt; Entity tg;
                    if (o.player != 0 && core.smartTarget(sim, o.player, a.payload, a.target, a.smart, pt, tg, tr.pos, a.range)) {
                        if (a.target == TargetKind::Unit && !tg.valid()) continue;
                        casts.push_back({e, int(i), tg, pt});
                        break;
                    }
                    continue;
                }
                bool heal = !a.effects.empty() && a.effects[0].kind == EffectKind::Heal;
                bool helpful = !a.effects.empty() && (heal || (a.effects[0].kind == EffectKind::Buff && !a.effects[0].enemies));
                if (heal) {
                    // most wounded ally in range
                    Entity best; Real bestFrac = Real::fromRatio(7, 10);
                    gs.hash.query(tr.pos, a.range, [&](Entity s) {
                        auto* su = w.tryGet<Unit>(s);
                        if (!su || su->hp <= Real{} || w.get<Owner>(s).player != o.player) return;
                        if (rules.types[su->type].structure || dist2D(w.get<Transform>(s).pos, tr.pos) > a.range) return;
                        Real frac = su->hp / fxMax(core.stat(sim, s, Stat::MaxHp), kOne);
                        if (frac < bestFrac) { bestFrac = frac; best = s; }
                    });
                    if (best.valid()) { casts.push_back({e, int(i), best, w.get<Transform>(best).pos}); break; }
                    continue;
                }
                if (!enemy.valid()) continue;
                Vec3 ep = w.get<Transform>(enemy).pos;
                if (a.target == TargetKind::None || a.target == TargetKind::Self) {
                    if (helpful || dist2D(ep, tr.pos) <= fxMax(a.range, Real::fromInt(4))) { casts.push_back({e, int(i), e, tr.pos}); break; }
                    continue;
                }
                if (dist2D(ep, tr.pos) > a.range) continue;
                casts.push_back({e, int(i), a.target == TargetKind::Unit ? enemy : kNullEntity, ep});
                break;
            }
        });
        for (auto& c : casts) if (w.alive(c.caster)) core.castAbility(sim, c.caster, c.index, c.target, c.point);
    }
}

// ================================================================= experience / death

void GameCore::grantKill(Simulation& sim, Entity victim, uint8_t killer) {
    World& w = sim.world();
    GameState& gs = state(sim);
    const Unit& vu = w.get<Unit>(victim);
    const UnitType& vt = rules_->types[vu.type];
    const Vec3 vp = w.get<Transform>(victim).pos;
    const uint8_t victimOwner = w.get<Owner>(victim).player;
    if (victimOwner == 0 && arsenalRules(sim.world())) { arsenalNeutralKill(sim, *this, victim, killer); return; }   // parked cars (rules arsenal.payNeutral)
    if (killer == 0 || killer == kHostileNeutral || !hostile(sim, killer, victimOwner)) return;
    // bounty
    payUnitBounty(sim, victim, killer);
    if (rules_->originals) gainOn(sim, killer, &ResourceDef::gainKill, kOne);
    // score (lane battlers, arcade modes)
    uint8_t team = teamOf(sim, killer);
    if (team < gs.score.size()) gs.score[team] += vt.score;
    // hero experience, shared by the killer's heroes nearby
    std::vector<Entity> heroes;
    w.each<Hero, Owner, Transform>([&](Entity e, Hero&, Owner& o, Transform& t) {
        if (o.player == killer && dist2D(t.pos, vp) <= Real::fromInt(12)) heroes.push_back(e);
    });
    if (heroes.empty()) return;
    Real share = vt.xpValue / int64_t(heroes.size());
    for (Entity h : heroes) addHeroXp(sim, h, share, killer);
}

void GameCore::addHeroXp(Simulation& sim, Entity h, Real xp, uint8_t player) {
    World& w = sim.world();
    auto* hr = w.tryGet<Hero>(h);
    if (!hr) return;
    Unit& hu = w.get<Unit>(h);
    const UnitType& ht = rules_->types[hu.type];
    hr->xp += xp;
    while (size_t(hr->level - 1) < ht.xpLevels.size() && hr->xp >= Real::fromInt(ht.xpLevels[size_t(hr->level - 1)])) {
        Real before = stat(sim, h, Stat::MaxHp);
        ++hr->level;
        if (rules_->heroes.skills) ++hr->points;
        Real after = stat(sim, h, Stat::MaxHp);
        hu.hp += after - before;
        sim.emit({kEvLevelUp, player, h, kNullEntity, hr->level, w.get<Transform>(h).pos});
    }
}

void sysDeath(Simulation& sim) {
    GameCore& core = hostOf(sim);
    World& w = sim.world();
    const Rules& rules = *gameRules(w);
    GameState& gs = *w.resource<GameState>();
    std::vector<Entity> dead;
    w.each<Unit>([&](Entity e, Unit& u) {
        if (u.hp > Real{}) return;
        const UnitType& t = rules.types[u.type];
        if (t.invulnerable && t.resourceNode < 0 && !(u.flags & kUnitSilent)) { u.hp = t.maxHp; return; }
        dead.push_back(e);
    });
    struct Leftover { uint16_t type; Vec3 pos; int16_t res; Real amount; uint8_t owner = 0; };
    std::vector<std::pair<Entity, Real>> soulTraps;   // areas that turn the dead into units for their owner
    if (rules.advancedEffects && !dead.empty())
        w.each<Area, Transform>([&](Entity a, Area& ar, Transform&) {
            if (ar.effList >= 0 && rules.payloads[size_t(ar.effList)][size_t(ar.effIndex)].delivery.deathSpawn != kNoType && sim.tick() >= ar.fireAt) soulTraps.push_back({a, ar.radius});
        });
    std::vector<Leftover> leftovers;
    const int wreckType = rules.findType("wreck");
    for (Entity e : dead) {
        // Death handlers below can spawn units and move the Unit pool: never keep a Unit& across them.
        const Unit& u = w.get<Unit>(e);
        const UnitType& t = rules.types[u.type];
        const uint8_t owner = w.get<Owner>(e).player;
        const Vec3 pos = w.get<Transform>(e).pos;
        const bool silent = u.flags & kUnitSilent;
        if (auto* f = w.tryGet<Footprint>(e)) gs.grid.block(f->x, f->y, f->w, f->h, -1);
        if (core.mechOn(sim)) core.mechOnDeath(sim, e);   // agent-mech: passengers, veterancy
        if (trafficData(sim.world())) trafficUnitDied(sim, e);   // a traffic car's call is dropped on its next tick
        const uint16_t type = w.get<Unit>(e).type;
        if (owner < sideEconomySlots(w) && !sideEconomy(w, owner).typeCountAll.empty() && sideEconomy(w, owner).typeCountAll[type] > 0)
            sideEconomy(w, owner).typeCountAll[type]--;
        if (auto* ex = w.tryGet<Extractor>(e)) {
            // a destroyed refinery gives the geyser back with what was left in it
            auto* rs = w.tryGet<ResourceStock>(e);
            leftovers.push_back({ex->nodeType, pos, rs ? rs->res : int16_t(-1), rs ? rs->amount : Real{}});
        }
        if (!silent) {
            for (auto& [a, r] : soulTraps) {
                uint8_t ao = w.get<Owner>(a).player;
                if (t.structure || !core.hostile(sim, ao, owner) || dist2D(w.get<Transform>(a).pos, pos) > r) continue;
                const Area& ar = w.get<Area>(a);
                leftovers.push_back({rules.payloads[size_t(ar.effList)][size_t(ar.effIndex)].delivery.deathSpawn, pos, -1, Real{}, ao});
                break;
            }
            if (rules.advancedEffects) core.noteDeathInAreas(sim, e, pos);   // onDeath areas (SkillObjects.cpp)
            if (rules.anyDeathGain) core.payDeathGain(sim, e, owner);
            core.grantKill(sim, e, w.get<Unit>(e).lastAttacker);
            if (!t.wreck.empty() && wreckType >= 0) leftovers.push_back({uint16_t(wreckType), pos, int16_t(t.wreck[0].res), t.wreck[0].value});
            const Unit& now = w.get<Unit>(e);
            SimEvent death{kEvDied, owner, e, now.lastHitBy, now.type, pos};
            death.subjectType = now.type; death.subjectOwner = owner; death.subjectKey = e.packed();
            sim.emit(death);
        } else {
            sim.emit({kEvRemoved, owner, e, kNullEntity, int64_t(w.get<Unit>(e).type), pos});   // ECS-only E4.2 (was kHookDeath)
        }
        if (rules.originals) core.onDeathOriginals(sim, e, owner, pos, silent);   // explosions, infection, dead heroes
        if (rules.fidelity && !silent) core.deathFidelity(sim, e);                // the foundation goes with the structure
        w.destroyLater(e);
    }
    if (!dead.empty()) w.flush(); // free footprints/ids before leftovers are placed
    for (auto& l : leftovers) {
        Entity n = core.spawn(sim, l.type, l.owner, l.pos);
        if (auto* rs = w.tryGet<ResourceStock>(n); rs && l.res >= 0) { rs->res = l.res; rs->amount = l.amount; rs->infinite = l.amount < Real{}; }
    }
    if (rules.originals) core.flushDeathSpawns(sim);
    core.flushAreaDeaths(sim);
}

} // namespace aiverse::game
