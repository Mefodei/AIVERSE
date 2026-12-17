#pragma once
// Hard-asserted scripted --smoke-scenario director for the Schism Showcase Range.
// Supports legacy aliases (default, holes, cavity, leg-ik, leg-ragdoll) AND all 6 QA scenarios
// (armory-weapons, humanoid-wounds-front-back, humanoid-dismember-ragdoll, mech-dismember,
// spider-locomotion, prop-mesh-split), returning non-zero on ANY failed invariant.

#include "DemoSceneRenderer.h"
#include "DemoSceneState.h"
#include "RangeTargetSpawner.h"
#include "SpasArmoryController.h"
#include "SpasBallistics.h"
#include "engine/platform/Platform.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>

namespace aiverse::demo::anatomy_fps {

struct SmokeHostHooks {
    gfx::Device& device;
    DemoSceneRenderer& sceneRenderer;
    const SofArenaLevel& level;
    SchismPhysicsWorld& physWorld;
    SchismGpuRetirementManager& retirement;
    SchismProfileSet& profiles;
    const DemoCliOptions& cli;
    DemoWorldConfig& cfg;
    SpasArmoryController& armory;
    RangeWorldEntities& world;
    Random& rng;
    DemoRuntimeTelemetry& telemetry;
    render::float3& playerPos;
    float& playerYaw;
    float& playerPitch;
    std::function<void(bool)> setGameplayMode;
    std::function<void(ArmoryWeaponKind)> fireWeapon;
    std::function<void(bool)> throwGrenade;
};

class SpasSmokeRunner final {
public:
    static uint32_t defaultExitFrameForScenario(const std::string& scenario) noexcept {
        if (scenario == "holes" || scenario == "cavity") return 14u;
        if (scenario == "armory-weapons") return 22u;
        if (scenario == "humanoid-wounds-front-back") return 26u;
        if (scenario == "humanoid-dismember-ragdoll" || scenario == "leg-ik" || scenario == "leg-ragdoll") return 46u;
        if (scenario == "mech-dismember") return 46u;
        if (scenario == "spider-locomotion") return 50u;
        if (scenario == "prop-mesh-split") return 44u;
        return 20u;
    }

    bool done() const noexcept { return done_; }
    bool passed() const noexcept { return passed_; }
    const std::string& failureReason() const noexcept { return failReason_; }

    void step(SmokeHostHooks& h) {
        if (done_) return;
        const uint32_t f = h.telemetry.frameIndex;
        const std::string& sc = h.cli.smokeScenario;

        if (sc == "armory-weapons") stepArmoryWeapons(h, f);
        else if (sc == "holes" || sc == "humanoid-wounds-front-back") stepHumanoidWounds(h, f, sc);
        else if (sc == "cavity") stepCavity(h, f);
        else if (sc == "leg-ik" || sc == "leg-ragdoll" || sc == "humanoid-dismember-ragdoll") stepHumanoidDismember(h, f, sc);
        else if (sc == "mech-dismember") stepMechDismember(h, f);
        else if (sc == "spider-locomotion") stepSpiderLocomotion(h, f);
        else if (sc == "prop-mesh-split") stepPropMeshSplit(h, f);
        else stepDefault(h, f);

        if (f >= h.cli.smokeExitFrame) {
            evaluateAndReport(h);
            done_ = true;
            platform::requestQuit();
        }
    }

private:
    static void aimAt(SmokeHostHooks& h, const render::float3& target) noexcept {
        const render::float3 eye{h.playerPos.x, h.playerPos.y + 1.62f, h.playerPos.z};
        const render::float3 d = target - eye;
        h.playerYaw = std::atan2(-d.x, -d.z);
        h.playerPitch = std::atan2(d.y, std::hypot(d.x, d.z));
    }

    static void resetAndSpawn(SmokeHostHooks& h, RangeTargetKind kind, const render::float3* explicitPos = nullptr) {
        RangeTargetSpawner::clearAllTargets(h.device, &h.sceneRenderer.renderer(), h.physWorld, h.retirement, h.world);
        RangeTargetSpawner::spawnTarget(
            kind, h.device, h.sceneRenderer.materialBank(), h.physWorld, h.retirement,
            h.level, h.profiles, h.cli, h.cfg, h.playerPos, h.world, h.rng, h.telemetry, true, explicitPos);
    }

    static void aimAndFire(SmokeHostHooks& h, const render::float3& target, ArmoryWeaponKind w) {
        aimAt(h, target);
        h.armory.forceReadyForSmoke(w);
        h.fireWeapon(w);
    }

    void stepArmoryWeapons(SmokeHostHooks& h, uint32_t f) {
        if (f == 1u) {
            h.playerPos = {0.0f, 0.0f, -2.8f};
            h.setGameplayMode(true);
            h.armory.selectWeapon(ArmoryWeaponKind::TacticalCarbine);
            h.cfg.activeWeapon = ArmoryWeaponKind::TacticalCarbine;
            armoryVisitedMask_ |= (1u << 0);
        } else if (f == 3u && !h.world.humanoids.empty()) {
            aimAt(h, h.world.humanoids[0]->animatedZoneCenterWorld(3));
            const int before = h.armory.currentAmmo();
            h.fireWeapon(ArmoryWeaponKind::TacticalCarbine);
            if (h.armory.currentAmmo() < before) carbineDecremented_ = true;
        } else if (f == 6u) {
            h.armory.selectWeapon(ArmoryWeaponKind::SpasBuckshot);
            h.armory.forceReadyForSmoke(ArmoryWeaponKind::SpasBuckshot);
            h.cfg.activeWeapon = ArmoryWeaponKind::SpasBuckshot;
            armoryVisitedMask_ |= (1u << 1);
            if (!h.world.humanoids.empty()) {
                aimAt(h, h.world.humanoids[0]->animatedZoneCenterWorld(2));
                const int before = h.armory.currentAmmo();
                h.fireWeapon(ArmoryWeaponKind::SpasBuckshot);
                if (h.armory.currentAmmo() < before) spasDecremented_ = true;
            }
        } else if (f == 10u) {
            h.armory.selectWeapon(ArmoryWeaponKind::SpasSlug);
            h.cfg.activeWeapon = ArmoryWeaponKind::SpasSlug;
            armoryVisitedMask_ |= (1u << 2);
        } else if (f == 14u) {
            h.armory.selectWeapon(ArmoryWeaponKind::FragGrenade);
            h.cfg.activeWeapon = ArmoryWeaponKind::FragGrenade;
            armoryVisitedMask_ |= (1u << 3);
            h.throwGrenade(false);
        } else if (f == 18u) {
            h.armory.selectWeapon(ArmoryWeaponKind::SchismSlicer);
            h.cfg.activeWeapon = ArmoryWeaponKind::SchismSlicer;
            h.armory.snapSlicerAngle45();
            armoryVisitedMask_ |= (1u << 4);
            if (!h.world.humanoids.empty()) aimAt(h, h.world.humanoids[0]->animatedZoneCenterWorld(3));
        }
    }

    static void stepHumanoidWounds(SmokeHostHooks& h, uint32_t f, const std::string& sc) {
        if (f == 1u) {
            h.playerPos = {0.0f, 0.0f, -1.65f};
            RangeTargetSpawner::applyPresetDefaults(DamageRealismPreset::RealisticTactical, h.cfg.gore, h.profiles);
            if (!h.world.humanoids.empty()) h.world.humanoids[0]->resetAnatomy(h.profiles.humanoidEffective, 701u, &h.device);
            h.armory.selectWeapon(ArmoryWeaponKind::TacticalCarbine);
            h.cfg.activeWeapon = ArmoryWeaponKind::TacticalCarbine;
            h.setGameplayMode(true);
        } else if (f == 2u && !h.world.humanoids.empty()) {
            aimAndFire(h, h.world.humanoids[0]->animatedZoneCenterWorld(3) + render::float3{0.05f, 0.02f, 0.0f}, ArmoryWeaponKind::TacticalCarbine);
        } else if (f == 4u && !h.world.humanoids.empty()) {
            aimAndFire(h, h.world.humanoids[0]->animatedZoneCenterWorld(2) + render::float3{-0.05f, 0.01f, 0.0f}, ArmoryWeaponKind::TacticalCarbine);
        } else if (f == 6u && !h.world.humanoids.empty()) {
            aimAndFire(h, h.world.humanoids[0]->animatedZoneCenterWorld(5), ArmoryWeaponKind::TacticalCarbine);
            aimAt(h, h.world.humanoids[0]->animatedZoneCenterWorld(3));
        } else if (sc == "humanoid-wounds-front-back" && f == 12u && !h.world.humanoids.empty()) {
            const render::float3 p = h.world.humanoids[0]->worldPos();
            h.playerPos = {p.x, 0.0f, p.z + 1.85f};
            aimAt(h, h.world.humanoids[0]->animatedZoneCenterWorld(3));
        }
    }

    static void stepCavity(SmokeHostHooks& h, uint32_t f) {
        if (f == 1u) {
            h.playerPos = {0.0f, 0.0f, -1.75f};
            RangeTargetSpawner::applyPresetDefaults(DamageRealismPreset::DeepWoundsFlesh, h.cfg.gore, h.profiles);
            if (!h.world.humanoids.empty()) h.world.humanoids[0]->resetAnatomy(h.profiles.humanoidEffective, 702u, &h.device);
            h.armory.selectWeapon(ArmoryWeaponKind::SpasSlug);
            h.cfg.activeWeapon = ArmoryWeaponKind::SpasSlug;
            h.setGameplayMode(true);
        } else if ((f == 2u || f == 4u) && !h.world.humanoids.empty()) {
            aimAndFire(h, h.world.humanoids[0]->animatedZoneCenterWorld(3), ArmoryWeaponKind::SpasSlug);
        }
    }

    static void stepHumanoidDismember(SmokeHostHooks& h, uint32_t f, const std::string& sc) {
        if (f == 1u) {
            h.playerPos = {0.0f, 0.0f, -2.35f};
            h.cfg.gore.reactionMode = (sc == "leg-ik") ? EnemyReactionMode::BiomechanicalIK : EnemyReactionMode::HybridIkRagdoll;
            RangeTargetSpawner::applyPresetDefaults(DamageRealismPreset::ArcadeSof, h.cfg.gore, h.profiles);
            h.cfg.gore.goreChunkIntensity = 0.20f;
            if (!h.world.humanoids.empty()) h.world.humanoids[0]->resetAnatomy(h.profiles.humanoidEffective, 703u, &h.device);
            h.armory.selectWeapon(ArmoryWeaponKind::SpasSlug);
            h.cfg.activeWeapon = ArmoryWeaponKind::SpasSlug;
            h.setGameplayMode(true);
        } else if (f == 2u && !h.world.humanoids.empty()) {
            aimAndFire(h, h.world.humanoids[0]->animatedZoneCenterWorld(12), ArmoryWeaponKind::SpasSlug);
            aimAt(h, {0.0f, 0.55f, 0.8f});
        }
    }

    static void stepMechDismember(SmokeHostHooks& h, uint32_t f) {
        if (f == 1u) {
            h.playerPos = {0.0f, 0.0f, -4.0f};
            const render::float3 mSpot = RangeBayLayout::kBayACenter;
            resetAndSpawn(h, RangeTargetKind::CombatMech, &mSpot);
            h.armory.selectWeapon(ArmoryWeaponKind::SpasSlug);
            h.cfg.activeWeapon = ArmoryWeaponKind::SpasSlug;
            h.setGameplayMode(true);
        } else if ((f == 3u || f == 5u || f == 7u) && !h.world.mechs.empty()) {
            aimAndFire(h, h.world.mechs[0]->animatedZoneCenterWorld(3), ArmoryWeaponKind::SpasSlug);
        } else if ((f == 10u || f == 12u || f == 14u) && !h.world.mechs.empty()) {
            aimAndFire(h, h.world.mechs[0]->animatedZoneCenterWorld(5), ArmoryWeaponKind::SpasSlug);
            aimAt(h, {0.0f, 1.1f, 0.8f});
        }
    }

    void stepSpiderLocomotion(SmokeHostHooks& h, uint32_t f) {
        if (f == 1u) {
            h.playerPos = {2.2f, 0.0f, 1.8f};
            const render::float3 sSpot = RangeBayLayout::kBayCSpiderPad;
            resetAndSpawn(h, RangeTargetKind::SpiderArachnid, &sSpot);
            h.cfg.enemyBehavior = EnemyBehaviorMode::PatrolYard;
            h.armory.selectWeapon(ArmoryWeaponKind::SpasSlug);
            h.cfg.activeWeapon = ArmoryWeaponKind::SpasSlug;
            h.setGameplayMode(true);
        } else if ((f == 3u || f == 5u) && !h.world.spiders.empty()) {
            aimAndFire(h, h.world.spiders[0]->animatedZoneCenterWorld(f == 3u ? 3 : 4), ArmoryWeaponKind::SpasSlug);
        } else if (f == 14u && !h.world.spiders.empty()) {
            const auto& sp = *h.world.spiders[0];
            spiderLimpObserved_ = (!sp.isCollapsed() && sp.aliveLegCount() <= 6 && sp.limpFactor() > 0.05f);
        } else if ((f == 16u || f == 18u || f == 20u) && !h.world.spiders.empty()) {
            const int64_t zid = (f == 16u) ? 5 : (f == 18u ? 6 : 7);
            aimAndFire(h, h.world.spiders[0]->animatedZoneCenterWorld(zid), ArmoryWeaponKind::SpasSlug);
            aimAt(h, h.world.spiders[0]->worldPos() + render::float3{0.0f, 0.35f, 0.0f});
        }
    }

    static void stepPropMeshSplit(SmokeHostHooks& h, uint32_t f) {
        if (f == 1u) {
            h.playerPos = {-2.2f, 0.0f, -1.0f};
            RangeTargetSpawner::clearAllTargets(h.device, &h.sceneRenderer.renderer(), h.physWorld, h.retirement, h.world);
            RangeTargetSpawner::spawnTarget(RangeTargetKind::GlassPaneProp, h.device, h.sceneRenderer.materialBank(),
                h.physWorld, h.retirement, h.level, h.profiles, h.cli, h.cfg, h.playerPos, h.world, h.rng, h.telemetry, false);
            RangeTargetSpawner::spawnTarget(RangeTargetKind::ConcreteWallProp, h.device, h.sceneRenderer.materialBank(),
                h.physWorld, h.retirement, h.level, h.profiles, h.cli, h.cfg, h.playerPos, h.world, h.rng, h.telemetry, false);
            h.armory.selectWeapon(ArmoryWeaponKind::SpasSlug);
            h.cfg.activeWeapon = ArmoryWeaponKind::SpasSlug;
            h.setGameplayMode(true);
        } else if (f == 4u) {
            aimAndFire(h, RangeBayLayout::kBayBGlassCenter, ArmoryWeaponKind::SpasSlug);
        } else if (f == 10u) {
            h.playerPos = {-2.4f, 0.0f, 2.2f};
            h.armory.selectWeapon(ArmoryWeaponKind::SchismSlicer);
            h.cfg.activeWeapon = ArmoryWeaponKind::SchismSlicer;
            h.armory.snapSlicerAngle45();
            aimAndFire(h, RangeBayLayout::kBayBWallCenter + render::float3{0.0f, 0.15f, 0.0f}, ArmoryWeaponKind::SchismSlicer);
        }
    }

    static void stepDefault(SmokeHostHooks& h, uint32_t f) {
        if (f == 2u && !h.world.humanoids.empty()) {
            aimAndFire(h, h.world.humanoids[0]->animatedZoneCenterWorld(3), ArmoryWeaponKind::TacticalCarbine);
        } else if (f == 4u && !h.world.humanoids.empty()) {
            aimAndFire(h, h.world.humanoids[0]->animatedZoneCenterWorld(12), ArmoryWeaponKind::SpasSlug);
            aimAndFire(h, h.world.humanoids[0]->animatedZoneCenterWorld(12), ArmoryWeaponKind::SpasSlug);
        } else if (f == 6u) {
            h.cfg.enemyBehavior = EnemyBehaviorMode::PatrolYard;
            RangeTargetSpawner::spawnTarget(RangeTargetKind::HumanoidVivid, h.device, h.sceneRenderer.materialBank(),
                h.physWorld, h.retirement, h.level, h.profiles, h.cli, h.cfg, h.playerPos, h.world, h.rng, h.telemetry, false);
            if (h.world.humanoids.size() >= 2u) {
                aimAndFire(h, h.world.humanoids[1]->animatedZoneCenterWorld(2), ArmoryWeaponKind::TacticalCarbine);
            }
            h.playerYaw = 3.14159265f;
            h.playerPitch = -0.10f;
        }
    }

    void evaluateAndReport(const SmokeHostHooks& h) {
        const std::string& sc = h.cli.smokeScenario;
        const bool anyRealVivid = std::any_of(h.world.humanoids.begin(), h.world.humanoids.end(),
            [](const auto& e) { return e && e->isSkinnedActor(); });
        const bool anyRealMocap = std::any_of(h.world.humanoids.begin(), h.world.humanoids.end(),
            [](const auto& e) { return e && e->hasMocapWalk(); });
        bool anyRagdoll = false;
        for (const auto& e : h.world.humanoids) if (e && e->isRagdollActive()) anyRagdoll = true;
        for (const auto& m : h.world.mechs) if (m && m->isRagdollActive()) anyRagdoll = true;
        for (const auto& s : h.world.spiders) if (s && s->isRagdollActive()) anyRagdoll = true;

        std::size_t totalWounds = 0, armorShardPieces = 0;
        for (const auto& e : h.world.humanoids) if (e) totalWounds += e->woundPatchCount();
        for (const auto& pc : h.world.pieces) if (pc.pieceKind == 2) ++armorShardPieces;

        bool ok = true;
        auto require = [&](bool cond, const char* msg) { if (!cond && ok) { ok = false; failReason_ = msg; } };
        require(h.armory.hasPbrModels(), "PBR armory models failed to upload");
        require(h.telemetry.totalHits > 0, "zero hits recorded");

        if (sc == "armory-weapons") {
            require(armoryVisitedMask_ == 0x1Fu, "did not cycle all 5 weapons");
            require(carbineDecremented_ && spasDecremented_, "ammo magazines did not decrement on fire");
        } else if (sc == "holes" || sc == "humanoid-wounds-front-back" || sc == "cavity") {
            require(totalWounds >= 1u, "expected >=1 persistent wound patch");
            require(armorShardPieces == 0u, "phantom armor shards emitted without armor vest");
        } else if (sc == "leg-ragdoll" || sc == "humanoid-dismember-ragdoll") {
            require(h.telemetry.totalSevered >= 1, "expected >=1 severed limb");
            require(anyRagdoll, "expected Box3D ragdoll activation");
        } else if (sc == "mech-dismember") {
            require(h.telemetry.totalSevered >= 1, "expected >=1 detached mech part");
            require(!h.world.mechs.empty() && h.world.mechs[0]->isToppling(), "expected Combat Mech Box3D topple");
        } else if (sc == "spider-locomotion") {
            require(spiderLimpObserved_, "expected intermediate 2-leg SurfaceLocomotion limp before collapse");
            require(!h.world.spiders.empty() && h.world.spiders[0]->isCollapsed() && anyRagdoll, "expected SupportLost Box3D spider collapse");
        } else if (sc == "prop-mesh-split") {
            bool anyCaps = false;
            for (const auto& p : h.world.props) if (p && p->hasCapTriangles()) anyCaps = true;
            const auto shatterStats = h.physWorld.shatter().stats();
            require(h.telemetry.totalGlassShatters >= 1, "expected glass radial Voronoi shatter");
            require(h.telemetry.totalWallSlices >= 1, "expected concrete wall Slicer plane cut");
            require(h.telemetry.totalPropShards >= 4, "expected >=4 fractured prop shards");
            require(anyCaps, "expected interior cap triangles on fractured prop");
            require(shatterStats.destructibles >= 2u, "expected >=2 SHATTER destructibles for Bay B props");
            require(shatterStats.debrisBodies >= 1u, "expected SHATTER debris bodies via DestructionDebrisBridge");
        } else if (sc == "default") {
            require(h.telemetry.totalSevered >= 1, "expected >=1 severed limb in default smoke");
            require(h.telemetry.peakPieces >= 1u, "expected >=1 persistent floor piece");
        }

        passed_ = ok;
        const std::size_t totalTargets = h.world.humanoids.size() + h.world.mechs.size() + h.world.spiders.size();
        std::cout << "[anatomy-fps-spas] smoke " << (ok ? "PASS" : "FAIL")
                  << ": scenario=" << sc << " targets=" << totalTargets << " props=" << h.world.props.size()
                  << " hits=" << h.telemetry.totalHits << " wounds=" << totalWounds
                  << " severCount=" << h.telemetry.totalSevered << " propShards=" << h.telemetry.totalPropShards
                  << " shatterDebris=" << h.physWorld.shatter().debrisBodyCount()
                  << " persistentPieces=" << (h.world.pieces.size() + h.physWorld.dynamicShardCount())
                  << " bloodPools=" << h.world.bloodPools.size() << " splatters=" << h.world.splatters.count()
                  << " ragdoll=" << (anyRagdoll ? 1 : 0) << " skyEncoded=" << (h.telemetry.skyEncoded ? 1 : 0)
                  << " realVivid=" << (anyRealVivid ? 1 : 0) << " realWeapon=" << (h.armory.hasPbrModels() ? 1 : 0)
                  << " realMocap=" << (anyRealMocap ? 1 : 0) << " externalPresets=" << (h.profiles.loadedExternalHumanoid ? 1 : 0)
                  << std::fixed << std::setprecision(2)
                  << " warmupMs=" << h.sceneRenderer.warmupCpuMs()
                  << " postWarmupMedianMs=" << h.sceneRenderer.postWarmupMedianMs()
                  << " postWarmupP95Ms=" << h.sceneRenderer.postWarmupP95Ms()
                  << " postWarmupSamples=" << h.sceneRenderer.postWarmupSampleCount();
        if (!ok) std::cout << " reason=\"" << failReason_ << "\"";
        std::cout << "\n";
    }

    bool done_ = false;
    bool passed_ = false;
    std::string failReason_;
    uint32_t armoryVisitedMask_ = 0u;
    bool carbineDecremented_ = false;
    bool spasDecremented_ = false;
    bool spiderLimpObserved_ = false;
};

} // namespace aiverse::demo::anatomy_fps
