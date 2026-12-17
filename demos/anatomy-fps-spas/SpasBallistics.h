#pragma once
// Unified Schism Ballistics & Plane-Slicer dispatch across ALL 5 weapons
// (5.56 Carbine, SPAS-12 Buckshot, SPAS-12 Slug, M67 Frag Grenade, Schism Slicer)
// and ALL 5 range target archetypes (Humanoid VIVID, Combat Mech, 8-Legged Spider,
// Tempered Glass Pane, Destructible Concrete Wall).

#include "SpasProjectileSim.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct BallisticLoadout {
    int pelletCount = 1;
    float spreadAngle = 0.0f;
    int32_t basePower = 210;
    int32_t caliberMm = 11;
    int32_t impulseMilli = 820;
    uint32_t penetrations = 1u;
    bool isCarbine = false;
    bool isSlug = false;
    bool isBuckshot = false;
    bool isArcade = false;
};

struct PelletRay {
    render::float3 dir{};
    float maxDist = 36.0f;
    RaySolidHit solidHit{};
};

struct ShotOutcomeAccumulator {
    int zonesHit = 0;
    int wounds = 0;
    int fractures = 0;
    int severed = 0;
    int gibs = 0;
    int propShardsNew = 0;
    int boxShardsKicked = 0;
    int floorLimbsShredded = 0;
    int floorChunksKicked = 0;
    bool anyArmorShattered = false;
    std::string hitZoneNames;
    std::string exposedLayerLabel;
    std::string propSummary;
};

struct SpasBallistics final {
    static constexpr float kPlayerEyeHeight = 1.62f;
    static constexpr float kMaxBallisticRange = 36.0f;
    static constexpr float kTwoPi = 6.2831853f;

    static void spawnSparks(std::vector<SparkParticle>& sparks, Random& rng,
                            const render::float3& pos, const render::float3& normal, int count) {
        SpasProjectileSim::spawnSparks(sparks, rng, pos, normal, count);
    }
    static void detonateGrenade(SpasBallisticsWorld& w, const render::float3& center) {
        SpasProjectileSim::detonateGrenade(w, center);
    }
    static void updateGrenades(SpasBallisticsWorld& w, float dt) {
        SpasProjectileSim::updateGrenades(w, dt);
    }
    static void updatePiecesAndParticles(SpasBallisticsWorld& w, float dt) {
        SpasProjectileSim::updatePiecesAndParticles(w, dt);
    }

    static bool raySphereHit(render::float3 ro, render::float3 rd, float maxT,
                             render::float3 center, float radius, float& outT) noexcept {
        const render::float3 oc = ro - center;
        const float b = render::dot(oc, rd);
        const float c = render::dot(oc, oc) - radius * radius;
        const float disc = b * b - c;
        if (disc < 0.0f) return false;
        const float sq = std::sqrt(disc);
        float t = -b - sq;
        if (t < 0.0f) t = -b + sq;
        if (t < 0.0f || t > maxT) return false;
        outT = t;
        return true;
    }

    static const char* layerKindName(lib::mechanics::AnatomyLayerKind k) noexcept {
        using namespace lib::mechanics;
        switch (k) {
            case AnatomyLayerKind::Armor:      return "Armor";
            case AnatomyLayerKind::Skin:       return "Skin";
            case AnatomyLayerKind::Flesh:      return "Flesh";
            case AnatomyLayerKind::Bone:       return "Bone";
            case AnatomyLayerKind::Internal:   return "Internal";
            case AnatomyLayerKind::Shell:      return "Shell";
            case AnatomyLayerKind::Mechanical: return "Mech";
        }
        return "Tissue";
    }

    static void fireSlicer(SpasBallisticsWorld& w, const SlicerPlaneQuery& query) {
        using namespace lib::mechanics;
        ++w.telemetry.simTick;
        w.audio.play2D("slicer_cut", 0.90f);
        if (trySliceNearestProp(w, query)) return;

        const render::float3 rayEnd = query.origin + query.aimDir * query.maxRangeMeters;
        int totalSevered = 0;
        std::string hitSummary;

        applySlashCut(w, w.humanoids, w.profiles.humanoidEffective, query, rayEnd, totalSevered, hitSummary,
            [&](VividEnemyActor& a, const AnatomyStepResult& r) {
                const auto o = a.applyAnatomyOutcome(
                    w.profiles.humanoidEffective, r, w.goreSettings, &w.physWorld, w.level,
                    w.splatters, w.pieces, w.particles, w.bloodPools, w.rng);
                w.audio.play3D((o.anyCleanSever || o.anyGib) ? "dismember" : "flesh_hit", o.mainImpactWorld, 0.95f);
            });
        applySlashCut(w, w.mechs, w.profiles.combatMech, query, rayEnd, totalSevered, hitSummary,
            [&](CombatMechActor& a, const AnatomyStepResult& r) {
                const auto o = a.applyAnatomyOutcome(
                    r, w.device, w.materialBank, &w.physWorld, &w.retirement, w.level, w.splatters, w.rng);
                spawnSparks(w.sparks, w.rng, o.mainImpactWorld, query.aimDir * -1.0f, 16);
                w.audio.play3D((o.anyCleanSever || o.anyArmorBroken) ? "mech_hydraulic_snap" : "armor_hit", o.mainImpactWorld, 1.0f);
            });
        applySlashCut(w, w.spiders, w.profiles.spiderArachnid, query, rayEnd, totalSevered, hitSummary,
            [&](SpiderArachnidActor& a, const AnatomyStepResult& r) {
                const auto o = a.applyAnatomyOutcome(r, &w.physWorld, w.level, w.splatters, w.rng);
                w.audio.play3D(o.anyCleanSever ? "chitin_crack" : "flesh_hit", o.mainImpactWorld, 0.95f);
            });

        w.telemetry.totalSevered += totalSevered;
        w.telemetry.peakPieces = std::max(w.telemetry.peakPieces, w.pieces.size() + w.physWorld.dynamicShardCount());
        w.telemetry.lastHitSummary = hitSummary.empty() ? "Schism Slicer: no target in cut beam" : hitSummary;
    }

    static void fireBallisticWeapon(SpasBallisticsWorld& w,
                                    const render::float3& playerPos,
                                    const render::quat& camRot,
                                    ArmoryWeaponKind weapon) {
        ++w.telemetry.simTick;
        w.audio.play2D(armoryWeaponSpec(weapon).fireAudio, 1.0f);

        const BallisticLoadout lo = makeLoadout(weapon, w.goreSettings.preset);
        const render::float3 eyePos{playerPos.x, playerPos.y + kPlayerEyeHeight, playerPos.z};
        const render::float3 forward = camRot.rotate({0, 0, -1});
        const std::vector<PelletRay> pellets = buildPelletRays(w, eyePos, camRot, lo);

        ShotOutcomeAccumulator acc;
        resolveHumanoidHits(w, playerPos, eyePos, forward, pellets, lo, acc);
        resolveMechHits(w, eyePos, forward, pellets, lo, acc);
        resolveSpiderHits(w, eyePos, pellets, lo, acc);
        if (acc.zonesHit == 0) resolvePropsAndBoxShards(w, eyePos, forward, pellets[0].maxDist, lo, acc);
        resolveFloorLimbHits(w, eyePos, forward, pellets, lo, acc);

        w.telemetry.peakPieces = std::max(w.telemetry.peakPieces, w.pieces.size() + w.physWorld.dynamicShardCount());
        finalizeShotSummary(w, weapon, pellets, lo, acc);
    }

private:
    static BallisticLoadout makeLoadout(ArmoryWeaponKind weapon, DamageRealismPreset preset) noexcept {
        BallisticLoadout lo;
        lo.isCarbine = (weapon == ArmoryWeaponKind::TacticalCarbine);
        lo.isSlug = (weapon == ArmoryWeaponKind::SpasSlug);
        lo.isBuckshot = !lo.isCarbine && !lo.isSlug;
        lo.isArcade = (preset == DamageRealismPreset::ArcadeSof);
        const bool isFlesh = (preset == DamageRealismPreset::DeepWoundsFlesh);
        lo.pelletCount = lo.isBuckshot ? 9 : 1;
        lo.spreadAngle = lo.isBuckshot ? 0.052f : 0.0f;
        lo.basePower = lo.isCarbine ? 210 : (lo.isSlug ? (lo.isArcade ? 980 : 760) : (lo.isArcade ? 210 : 125));
        lo.caliberMm = lo.isCarbine ? 11 : (lo.isSlug ? (isFlesh ? 34 : 24) : (isFlesh ? 16 : 11));
        lo.impulseMilli = lo.isCarbine ? 820 : (lo.isSlug ? 1480 : 1020);
        return lo;
    }

    static std::vector<PelletRay> buildPelletRays(SpasBallisticsWorld& w,
                                                  const render::float3& eyePos,
                                                  const render::quat& camRot,
                                                  const BallisticLoadout& lo) {
        const render::float3 fwd = camRot.rotate({0, 0, -1});
        const render::float3 right = camRot.rotate({1, 0, 0});
        const render::float3 up = camRot.rotate({0, 1, 0});
        std::vector<PelletRay> pellets;
        pellets.reserve(static_cast<std::size_t>(lo.pelletCount));
        for (int p = 0; p < lo.pelletCount; ++p) {
            float sx = 0.0f, sy = 0.0f;
            if (lo.isBuckshot && p > 0) {
                const float angle = static_cast<float>(p - 1) * (kTwoPi / static_cast<float>(lo.pelletCount - 1));
                const float jitter = 0.58f + static_cast<float>(w.rng.below(420)) * 0.001f;
                sx = std::cos(angle) * lo.spreadAngle * jitter;
                sy = std::sin(angle) * lo.spreadAngle * jitter;
            }
            const render::float3 dir = render::normalize(fwd + right * sx + up * sy);
            const RaySolidHit sh = w.level.raycastSolids(eyePos, dir, kMaxBallisticRange);
            pellets.push_back({dir, sh.hit ? sh.distance : kMaxBallisticRange, sh});
        }
        return pellets;
    }

    static void appendHitZoneNames(const lib::mechanics::AnatomyProfileDef& prof,
                                   const std::vector<lib::mechanics::AnatomyHitInput>& hits,
                                   std::string& out) {
        for (const auto& h : hits) {
            const auto zIt = prof.zones.find(h.zoneId);
            if (zIt == prof.zones.end() || out.size() >= 44u) continue;
            if (out.find(zIt->second.name) == std::string::npos) {
                if (!out.empty()) out += ", ";
                out += zIt->second.name;
            }
        }
    }

    static bool trySliceNearestProp(SpasBallisticsWorld& w, const SlicerPlaneQuery& query) {
        DestructiblePropActor* bestProp = nullptr;
        float bestDist = query.maxRangeMeters;
        for (auto& prop : w.props) {
            if (!prop || prop->isObliterated()) continue;
            const PropRayHit ph = prop->raycastAnchored(query.origin, query.aimDir, bestDist);
            if (ph.hit && ph.distance < bestDist) { bestDist = ph.distance; bestProp = prop.get(); }
        }
        if (!bestProp) return false;
        const RangePlaneSliceResult sr = bestProp->applyPlaneSliceWithRenderer(query, w.device, w.renderer, w.rng);
        if (!sr.sliced) return false;
        ++w.telemetry.totalHits;
        w.telemetry.totalPropShards += sr.shardsCreated;
        if (bestProp->targetKind() == RangeTargetKind::GlassPaneProp) {
            ++w.telemetry.totalGlassShatters;
            w.audio.play3D("glass_shatter", sr.impactWorld, 0.92f);
        } else {
            ++w.telemetry.totalWallSlices;
            w.audio.play3D("concrete_fracture", sr.impactWorld, 0.92f);
        }
        spawnSparks(w.sparks, w.rng, sr.impactWorld, query.aimDir * -1.0f, 12);
        w.telemetry.lastHitSummary = sr.summary;
        return true;
    }

    template <typename ActorVec, typename OutcomeFn>
    static void applySlashCut(SpasBallisticsWorld& w,
                              ActorVec& actors,
                              const lib::mechanics::AnatomyProfileDef& prof,
                              const SlicerPlaneQuery& query,
                              const render::float3& rayEnd,
                              int& totalSevered,
                              std::string& hitSummary,
                              OutcomeFn&& handleOutcome) {
        using namespace lib::mechanics;
        for (auto& actor : actors) {
            if (!actor || actor->isObliterated()) continue;
            const auto resolved = actor->hitboxSync().resolveRayHits(
                *actor->anatomyState(), actor->inverseBodyFrameMatrix(),
                query.origin, rayEnd, AnatomyDamageType::Slash, 1900, 1u, 150, 1400);
            if (!resolved || resolved->empty()) continue;
            auto hits = *resolved;
            const render::float3 localCutN = render::normalize(actor->inverseBodyFrameMatrix().transformDir(query.planeNormal));
            for (auto& h : hits) { h.cutNormal = ActorHitboxSync::toFixedMillimeters(localCutN); h.caliberRadiusMilli = 32; }
            const auto stepRes = stepAnatomy(prof, *actor->anatomyState(), w.telemetry.simTick, hits);
            if (!stepRes) continue;
            handleOutcome(*actor, *stepRes);
            ++w.telemetry.totalHits;
            w.telemetry.totalWoundsRecorded += static_cast<int>(stepRes->wounds.size());
            for (const auto& f : stepRes->severedFragments) if (!f.isGib) ++totalSevered;
            if (hitSummary.empty()) {
                hitSummary = "Schism Slicer | " + actor->hudStatus().displayName +
                             " | sever=" + std::to_string(stepRes->severedFragments.size());
            }
        }
    }

    static void resolveHumanoidHits(SpasBallisticsWorld& w,
                                    const render::float3& playerPos,
                                    const render::float3& eyePos,
                                    const render::float3& forward,
                                    const std::vector<PelletRay>& pellets,
                                    const BallisticLoadout& lo,
                                    ShotOutcomeAccumulator& acc) {
        using namespace lib::mechanics;
        for (auto& enemy : w.humanoids) {
            if (!enemy || enemy->isObliterated()) continue;
            const float targetDist = render::length(enemy->worldPos() - playerPos);
            const int32_t distPower = (lo.isBuckshot && !lo.isArcade && targetDist < 3.2f) ? (lo.basePower + 55) : lo.basePower;

            std::vector<AnatomyHitInput> rawHits;
            for (const auto& pr : pellets) {
                if (const auto res = enemy->hitboxSync().resolveRayHits(
                        *enemy->anatomyState(), enemy->inverseBodyFrameMatrix(),
                        eyePos, eyePos + pr.dir * pr.maxDist, AnatomyDamageType::Ballistic,
                        distPower, lo.penetrations, 300, lo.impulseMilli)) {
                    for (auto h : *res) { h.caliberRadiusMilli = lo.caliberMm; rawHits.push_back(h); }
                }
            }
            std::vector<AnatomyHitInput> hits;
            if (lo.isBuckshot && !lo.isArcade && targetDist >= 3.2f) {
                std::map<int64_t, int> perZone;
                for (const auto& h : rawHits) if (perZone[h.zoneId]++ < 4) hits.push_back(h);
            } else {
                for (const auto& h : rawHits) {
                    auto it = std::find_if(hits.begin(), hits.end(), [&](const AnatomyHitInput& e) {
                        return e.zoneId == h.zoneId && e.damageType == h.damageType;
                    });
                    if (it == hits.end()) hits.push_back(h);
                    else {
                        it->amount = static_cast<int32_t>(std::min<int64_t>(int64_t(it->amount) + h.amount, kAnatomyMaxLayerIntegrity));
                        it->caliberRadiusMilli = std::min<int32_t>(42, it->caliberRadiusMilli + 4);
                        it->impulseScaleMilli = static_cast<int32_t>(std::min<int64_t>(int64_t(it->impulseScaleMilli) + h.impulseScaleMilli / 2, 3200));
                        it->traumaAmountMilli = static_cast<int32_t>(std::min<int64_t>(int64_t(it->traumaAmountMilli) + h.traumaAmountMilli / 2, 1000));
                    }
                }
            }
            if (w.goreSettings.pointBlankBlast && lo.isBuckshot && !hits.empty() && targetDist < 3.5f) {
                if (const auto blast = enemy->hitboxSync().resolveBlastHits(
                        *enemy->anatomyState(), enemy->inverseBodyFrameMatrix(),
                        eyePos + forward * (targetDist * 0.92f), policyMilli(450), AnatomyDamageType::Explosive, 920, 1500)) {
                    for (auto bh : *blast) { bh.caliberRadiusMilli = 44; hits.push_back(bh); }
                }
            }
            if (hits.empty()) continue;
            const auto res = stepAnatomy(w.profiles.humanoidEffective, *enemy->anatomyState(), w.telemetry.simTick, hits);
            if (!res) continue;

            const auto o = enemy->applyAnatomyOutcome(
                w.profiles.humanoidEffective, *res, w.goreSettings, &w.physWorld, w.level,
                w.splatters, w.pieces, w.particles, w.bloodPools, w.rng);
            if (o.armorShattered) {
                acc.anyArmorShattered = true;
                w.audio.play3D("armor_hit", o.mainImpactWorld, 1.0f);
                spawnSparks(w.sparks, w.rng, o.mainImpactWorld, forward * -1.0f, 12);
            }
            if (o.anyGib) w.audio.play3D("gib_splat", o.mainImpactWorld, 1.0f);
            else if (o.anyCleanSever) w.audio.play3D("dismember", o.mainImpactWorld, 1.0f);
            else if (o.anyFracture) w.audio.play3D("bone_crack", o.mainImpactWorld, 0.95f);
            else if (o.hitArmorOnly) {
                w.audio.play3D("armor_hit", o.mainImpactWorld, 0.90f);
                spawnSparks(w.sparks, w.rng, o.mainImpactWorld, forward * -1.0f, 6);
            } else if (!o.armorShattered) {
                w.audio.play3D("flesh_hit", o.mainImpactWorld, 0.85f);
            }

            acc.zonesHit += static_cast<int>(rawHits.size());
            acc.wounds += static_cast<int>(res->wounds.size());
            acc.fractures += static_cast<int>(res->fractures.size());
            if (!res->surfaceCues.empty()) acc.exposedLayerLabel = layerKindName(res->surfaceCues.back().exposedKind);
            std::set<int64_t> gibZones;
            for (const auto& f : res->severedFragments) {
                if (f.isGib) { if (gibZones.insert(f.rootZoneId).second) ++acc.gibs; }
                else ++acc.severed;
            }
            appendHitZoneNames(w.profiles.humanoidEffective, hits, acc.hitZoneNames);
        }
    }

    template <typename ActorVec, typename OutcomeFn>
    static void resolveAggregateTargetHits(SpasBallisticsWorld& w,
                                           ActorVec& actors,
                                           const lib::mechanics::AnatomyProfileDef& prof,
                                           const render::float3& eyePos,
                                           const std::vector<PelletRay>& pellets,
                                           const BallisticLoadout& lo,
                                           int32_t traumaMilli,
                                           ShotOutcomeAccumulator& acc,
                                           OutcomeFn&& onOutcome) {
        using namespace lib::mechanics;
        for (auto& actor : actors) {
            if (!actor || actor->isObliterated()) continue;
            std::vector<AnatomyHitInput> hits;
            for (const auto& pr : pellets) {
                if (const auto res = actor->hitboxSync().resolveRayHits(
                        *actor->anatomyState(), actor->inverseBodyFrameMatrix(),
                        eyePos, eyePos + pr.dir * pr.maxDist, AnatomyDamageType::Ballistic,
                        lo.basePower, lo.penetrations, traumaMilli, lo.impulseMilli)) {
                    for (const auto& h : *res) {
                        auto it = std::find_if(hits.begin(), hits.end(),
                            [&](const AnatomyHitInput& e) { return e.zoneId == h.zoneId; });
                        if (it == hits.end()) hits.push_back(h);
                        else it->amount = static_cast<int32_t>(std::min<int64_t>(int64_t(it->amount) + h.amount, kAnatomyMaxLayerIntegrity));
                    }
                }
            }
            if (hits.empty()) continue;
            const auto res = stepAnatomy(prof, *actor->anatomyState(), w.telemetry.simTick, hits);
            if (!res) continue;
            onOutcome(*actor, *res);
            acc.zonesHit += static_cast<int>(hits.size());
            acc.wounds += static_cast<int>(res->wounds.size());
            acc.fractures += static_cast<int>(res->fractures.size());
            for (const auto& f : res->severedFragments) if (f.isGib) ++acc.gibs; else ++acc.severed;
            appendHitZoneNames(prof, hits, acc.hitZoneNames);
        }
    }

    static void resolveMechHits(SpasBallisticsWorld& w, const render::float3& eyePos,
                                const render::float3& forward, const std::vector<PelletRay>& pellets,
                                const BallisticLoadout& lo, ShotOutcomeAccumulator& acc) {
        resolveAggregateTargetHits(w, w.mechs, w.profiles.combatMech, eyePos, pellets, lo, 220, acc,
            [&](CombatMechActor& m, const lib::mechanics::AnatomyStepResult& r) {
                const auto o = m.applyAnatomyOutcome(
                    r, w.device, w.materialBank, &w.physWorld, &w.retirement, w.level, w.splatters, w.rng);
                spawnSparks(w.sparks, w.rng, o.mainImpactWorld, forward * -1.0f, o.anyArmorBroken ? 18 : 10);
                if (o.anyArmorBroken) acc.anyArmorShattered = true;
                w.audio.play3D((o.anyCleanSever || o.anyGib || o.anyArmorBroken) ? "mech_hydraulic_snap" : "armor_hit",
                               o.mainImpactWorld, 0.98f);
            });
    }

    static void resolveSpiderHits(SpasBallisticsWorld& w, const render::float3& eyePos,
                                  const std::vector<PelletRay>& pellets, const BallisticLoadout& lo,
                                  ShotOutcomeAccumulator& acc) {
        resolveAggregateTargetHits(w, w.spiders, w.profiles.spiderArachnid, eyePos, pellets, lo, 260, acc,
            [&](SpiderArachnidActor& s, const lib::mechanics::AnatomyStepResult& r) {
                const auto o = s.applyAnatomyOutcome(r, &w.physWorld, w.level, w.splatters, w.rng);
                w.audio.play3D((o.anyCleanSever || o.anyGib || o.anyFracture) ? "chitin_crack" : "flesh_hit",
                               o.mainImpactWorld, 0.92f);
            });
    }

    static void resolvePropsAndBoxShards(SpasBallisticsWorld& w, const render::float3& eyePos,
                                         const render::float3& forward, float maxDist,
                                         const BallisticLoadout& lo, ShotOutcomeAccumulator& acc) {
        const float propImpulse = lo.isSlug ? 5.6f : (lo.isBuckshot ? 4.4f : 3.4f);
        DestructiblePropActor* bestProp = nullptr;
        PropRayHit bestHit;
        bestHit.distance = maxDist;
        for (auto& prop : w.props) {
            if (!prop || prop->isObliterated()) continue;
            const PropRayHit ph = prop->raycastAnchored(eyePos, forward, bestHit.distance);
            if (ph.hit && ph.distance < bestHit.distance) { bestHit = ph; bestProp = prop.get(); }
        }
        if (bestProp) {
            const PropImpactResult pir = bestProp->applyBallisticImpact(bestHit, forward, propImpulse, w.device, w.renderer, w.rng);
            if (pir.fractured) {
                acc.propShardsNew += pir.newDynamicShards;
                ++w.telemetry.totalHits;
                w.telemetry.totalPropShards += pir.newDynamicShards;
                if (bestProp->targetKind() == RangeTargetKind::GlassPaneProp) {
                    ++w.telemetry.totalGlassShatters;
                    w.audio.play3D("glass_shatter", pir.impactWorld, 1.0f);
                } else {
                    ++w.telemetry.totalWallSlices;
                    w.audio.play3D("concrete_fracture", pir.impactWorld, 1.0f);
                }
                spawnSparks(w.sparks, w.rng, pir.impactWorld, bestHit.normalWorld, 8);
                acc.propSummary = pir.summary;
                return;
            }
        }
        const SchismShardRaycastHit sHit = w.physWorld.raycastShards(eyePos, forward, maxDist);
        if (!sHit.hit) return;
        const float kick = lo.isSlug ? 14.0f : (lo.isCarbine ? 6.0f : 9.5f);
        (void)w.physWorld.applyShardImpulse(sHit.shardId, forward * kick + render::float3{0, 2.2f, 0}, sHit.point);
        ++acc.boxShardsKicked;
        ++w.telemetry.floorPieceHits;
        if (sHit.material == SchismPhysicsMaterial::Glass) w.audio.play3D("glass_shatter", sHit.point, 0.55f, 1.15f);
        else if (sHit.material == SchismPhysicsMaterial::Metal) {
            w.audio.play3D("ricochet", sHit.point, 0.80f);
            spawnSparks(w.sparks, w.rng, sHit.point, sHit.normal, 7);
        } else {
            w.audio.play3D("concrete_fracture", sHit.point, 0.55f);
        }
    }

    static void resolveFloorLimbHits(SpasBallisticsWorld& w, const render::float3& eyePos,
                                     const render::float3& forward, const std::vector<PelletRay>& pellets,
                                     const BallisticLoadout& lo, ShotOutcomeAccumulator& acc) {
        if (w.pieces.empty()) return;
        const bool allowShred = w.goreSettings.goreChunkIntensity >= 0.45f && !lo.isCarbine;
        std::vector<bool> shredLimb(w.pieces.size(), false);
        std::vector<render::float3> shredDir(w.pieces.size(), forward);
        for (const auto& pr : pellets) {
            float bestT = pr.maxDist;
            int bestIdx = -1;
            for (std::size_t i = 0; i < w.pieces.size(); ++i) {
                float hitT = 0.0f;
                if (!shredLimb[i] && raySphereHit(eyePos, pr.dir, bestT, w.pieces[i].pos, w.pieces[i].hitRadius, hitT)) {
                    bestT = hitT;
                    bestIdx = static_cast<int>(i);
                }
            }
            if (bestIdx < 0) continue;
            auto& pc = w.pieces[static_cast<std::size_t>(bestIdx)];
            if (pc.pieceKind == 0 && allowShred) {
                shredLimb[static_cast<std::size_t>(bestIdx)] = true;
                shredDir[static_cast<std::size_t>(bestIdx)] = pr.dir;
                ++acc.floorLimbsShredded;
            } else {
                const float imp = lo.isSlug ? 5.2f : (lo.isCarbine ? 2.4f : 3.2f);
                pc.vel += pr.dir * imp + render::float3{
                    (static_cast<float>(w.rng.below(2001)) - 1000.0f) * 0.0012f,
                    1.1f + static_cast<float>(w.rng.below(1000)) * 0.0010f,
                    (static_cast<float>(w.rng.below(2001)) - 1000.0f) * 0.0012f
                };
                pc.angVel = {
                    (static_cast<float>(w.rng.below(2001)) - 1000.0f) * 0.010f,
                    (static_cast<float>(w.rng.below(2001)) - 1000.0f) * 0.010f,
                    (static_cast<float>(w.rng.below(2001)) - 1000.0f) * 0.010f
                };
                pc.settled = false;
                ++acc.floorChunksKicked;
                if (pc.pieceKind == 2) {
                    spawnSparks(w.sparks, w.rng, pc.pos, {0, 1, 0}, 5);
                    w.audio.play3D("ricochet", pc.pos, 0.7f);
                } else {
                    VividGoreSpawner::spawnBloodBurst(pc.pos, pr.dir * -0.4f + render::float3{0, 0.6f, 0}, 6, w.particles, w.rng);
                    w.audio.play3D("flesh_hit", pc.pos, 0.72f);
                }
            }
        }
        if (acc.floorLimbsShredded > 0) {
            struct ShredJob { SeveredLimbPiece limb; render::float3 dir; };
            std::vector<ShredJob> jobs;
            std::vector<SeveredLimbPiece> remaining;
            remaining.reserve(w.pieces.size());
            for (std::size_t i = 0; i < w.pieces.size(); ++i) {
                if (shredLimb[i]) jobs.push_back({std::move(w.pieces[i]), shredDir[i]});
                else remaining.push_back(std::move(w.pieces[i]));
            }
            w.pieces = std::move(remaining);
            for (const auto& j : jobs) {
                VividGoreSpawner::shredWholeFloorLimb(j.limb, j.dir, w.pieces, w.rng);
                VividGoreSpawner::spawnBloodBurst(j.limb.pos, {0.0f, 1.0f, 0.0f}, 16, w.particles, w.rng);
                VividGoreSpawner::spawnBloodPool(w.bloodPools, {j.limb.pos.x, 0.018f, j.limb.pos.z}, 0.36f, w.rng);
                w.audio.play3D("gib_splat", j.limb.pos, 0.90f);
            }
        }
        w.telemetry.floorPieceHits += acc.floorLimbsShredded + acc.floorChunksKicked;
    }

    static void finalizeShotSummary(SpasBallisticsWorld& w, ArmoryWeaponKind weapon,
                                    const std::vector<PelletRay>& pellets,
                                    const BallisticLoadout& lo, const ShotOutcomeAccumulator& acc) {
        const char* wName = armoryWeaponShortName(weapon);
        if (acc.propShardsNew > 0) {
            w.telemetry.lastHitSummary = std::string(wName) + " | " + acc.propSummary;
            return;
        }
        if (acc.zonesHit == 0 && acc.floorLimbsShredded == 0 && acc.floorChunksKicked == 0 && acc.boxShardsKicked == 0) {
            bool played = false;
            for (const auto& pr : pellets) {
                if (!pr.solidHit.hit) continue;
                spawnSparks(w.sparks, w.rng, pr.solidHit.point, pr.solidHit.normal, lo.isSlug ? 7 : 3);
                if (!played) {
                    w.audio.play3D("ricochet", pr.solidHit.point, pr.solidHit.metallic ? 0.85f : 0.45f);
                    played = true;
                }
            }
            w.telemetry.lastHitSummary = std::string(wName) + ": cover/miss";
            return;
        }
        if (acc.zonesHit == 0) {
            w.telemetry.lastHitSummary = std::string(wName) + " | Debris hit (shred=" +
                std::to_string(acc.floorLimbsShredded) + ", kicked=" +
                std::to_string(acc.floorChunksKicked + acc.boxShardsKicked) + ")";
            return;
        }
        w.telemetry.totalHits += acc.zonesHit;
        w.telemetry.totalWoundsRecorded += acc.wounds;
        w.telemetry.totalSevered += acc.severed + acc.gibs;
        w.telemetry.lastHitSummary = std::string(wName) + " | [" + acc.hitZoneNames +
            "] | wounds=" + std::to_string(acc.wounds) +
            (acc.exposedLayerLabel.empty() ? "" : (" | " + acc.exposedLayerLabel)) +
            (acc.anyArmorShattered ? " [ARMOR BROKEN]" : "") +
            (acc.fractures > 0 ? (" | frac=" + std::to_string(acc.fractures)) : "") +
            (acc.severed > 0 ? (" | sev=" + std::to_string(acc.severed)) : "") +
            (acc.gibs > 0 ? (" | gib=" + std::to_string(acc.gibs)) : "");
    }
};

} // namespace aiverse::demo::anatomy_fps
