#pragma once
// Unified 4-bay target & prop spawner, profile loader/rebuilder, Showcase Lineup (F9),
// nearest-target HUD query, and nonblocking GPU-fenced VividModelBundle retirement.

#include "CombatMechActor.h"
#include "DemoSceneState.h"
#include "DestructiblePropActor.h"
#include "EmbeddedAnatomyPresets.h"
#include "FractureMeshAdapter.h"
#include "SchismPhysicsWorld.h"
#include "SofArenaLevel.h"
#include "SpasBallistics.h"
#include "SpiderArachnidActor.h"
#include "VividEnemyActor.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct RangeWorldEntities {
    std::vector<std::shared_ptr<VividModelBundle>> bundleRegistry;
    std::map<std::string, std::shared_ptr<VividModelBundle>> bundleCache;
    VividMocapLibrary mocapLib;
    ProjectedSplatterBuffer splatters{256u};
    std::vector<std::unique_ptr<VividEnemyActor>> humanoids;
    std::vector<std::unique_ptr<CombatMechActor>> mechs;
    std::vector<std::unique_ptr<SpiderArachnidActor>> spiders;
    std::vector<std::unique_ptr<DestructiblePropActor>> props;
    std::vector<SeveredLimbPiece> pieces;
    std::vector<BloodParticle> particles;
    std::vector<BloodPool> bloodPools;
    std::vector<SparkParticle> sparks;
    std::vector<ThrownGrenade> grenades;
    std::vector<BlastFlash> blastFlashes;
    std::size_t nextSpawnSlot = 0;
    uint64_t nextTargetId = 1u;
    int spawnCounter = 0;
};

struct NearestTargetSnapshot {
    bool valid = false;
    RangeTargetHudStatus status{};
    const lib::mechanics::AnatomyBodyState* body = nullptr;
    const lib::mechanics::AnatomyProfileDef* profile = nullptr;
};

struct RangeTargetSpawner final {
    static void loadProfilesWithFallback(const std::string& presetsDir, SchismProfileSet& out) {
        using namespace lib::mechanics;
        out.loadedExternalHumanoid = false;
        out.loadedExternalMech = false;
        out.loadedExternalSpider = false;

        if (!presetsDir.empty()) {
            try {
                out.humanoidSof = AnatomyJsonReader::parseFile(presetsDir + "/humanoid_sof.json");
                out.humanoidFlesh = AnatomyJsonReader::parseFile(presetsDir + "/humanoid_flesh.json");
                out.loadedExternalHumanoid = true;
            } catch (const std::exception& ex) {
                std::cerr << "[anatomy-fps-spas] Humanoid preset fallback (" << ex.what() << ")\n";
            }
            try {
                out.combatMech = AnatomyJsonReader::parseFile(presetsDir + "/combat_mech.json");
                out.loadedExternalMech = true;
            } catch (const std::exception& ex) {
                std::cerr << "[anatomy-fps-spas] Mech preset fallback (" << ex.what() << ")\n";
            }
            try {
                out.spiderArachnid = AnatomyJsonReader::parseFile(presetsDir + "/spider_arachnid.json");
                out.loadedExternalSpider = true;
            } catch (const std::exception& ex) {
                std::cerr << "[anatomy-fps-spas] Spider preset fallback (" << ex.what() << ")\n";
            }
        }
        if (!out.loadedExternalHumanoid) {
            out.humanoidSof = buildEmbeddedHumanoidProfile(false);
            out.humanoidFlesh = buildEmbeddedHumanoidProfile(true);
        }
        if (!out.loadedExternalMech) {
            out.combatMech = buildEmbeddedCombatMechProfile();
        }
        if (!out.loadedExternalSpider) {
            out.spiderArachnid = buildEmbeddedSpiderArachnidProfile();
        }
    }

    static void applyPresetDefaults(DamageRealismPreset preset,
                                    DemoGoreSettings& gore,
                                    SchismProfileSet& profiles) {
        gore.preset = preset;
        if (preset == DamageRealismPreset::RealisticTactical) {
            gore.goreChunkIntensity = 0.20f;
            gore.meshCutoutHoles = true;
            gore.exitWounds = true;
            gore.allowDismemberment = true;
            gore.allowGibbing = false;
            gore.chestArmorVest = false;
            gore.pointBlankBlast = false;
        } else if (preset == DamageRealismPreset::DeepWoundsFlesh) {
            gore.goreChunkIntensity = 0.55f;
            gore.meshCutoutHoles = true;
            gore.exitWounds = true;
            gore.allowDismemberment = true;
            gore.allowGibbing = true;
            gore.chestArmorVest = false; // Opt-in toggle so unarmored torso cavities never emit phantom armor shards!
            gore.pointBlankBlast = false;
        } else {
            gore.goreChunkIntensity = 0.85f;
            gore.meshCutoutHoles = true;
            gore.exitWounds = true;
            gore.allowDismemberment = true;
            gore.allowGibbing = true;
            gore.chestArmorVest = false;
            gore.pointBlankBlast = false;
        }
        rebuildEffectiveHumanoidProfile(gore, profiles);
    }

    static void rebuildEffectiveHumanoidProfile(const DemoGoreSettings& gore, SchismProfileSet& profiles) {
        using namespace lib::mechanics;
        profiles.humanoidEffective = (gore.preset == DamageRealismPreset::ArcadeSof)
            ? profiles.humanoidSof
            : profiles.humanoidFlesh;
        profiles.humanoidEffective.maxPersistentWounds = 36u;
        if (!gore.chestArmorVest) {
            if (auto it = profiles.humanoidEffective.zones.find(3); it != profiles.humanoidEffective.zones.end()) {
                auto& layers = it->second.layers;
                if (layers.size() > 1u && layers.front().kind == AnatomyLayerKind::Armor) {
                    layers.erase(layers.begin());
                }
            }
        }
        auto& cfg = profiles.humanoidEffective.damageConfig;
        cfg.allowDismemberment = gore.allowDismemberment;
        cfg.allowGibbing = gore.allowGibbing;
        cfg.allowExitWounds = gore.exitWounds;
        cfg.allowCavityWounds = gore.meshCutoutHoles;

        if (gore.preset == DamageRealismPreset::RealisticTactical) {
            cfg.severThresholdScaleMilli = 1350;
            cfg.gibThresholdScaleMilli = 2000;
            cfg.woundRadiusScaleMilli = 850;
            cfg.maxGibChunksPerZone = 2u;
        } else if (gore.preset == DamageRealismPreset::DeepWoundsFlesh) {
            cfg.severThresholdScaleMilli = 1050;
            cfg.gibThresholdScaleMilli = 1300;
            cfg.woundRadiusScaleMilli = 1350;
            cfg.maxGibChunksPerZone = 3u;
        } else {
            cfg.severThresholdScaleMilli = 1000;
            cfg.gibThresholdScaleMilli = 1000;
            cfg.woundRadiusScaleMilli = 1150;
            cfg.maxGibChunksPerZone = 3u;
        }
    }

    static render::float3 chooseFreeSpawnSpot(const RangeWorldEntities& world,
                                              const render::float3& playerPos,
                                              bool preferCenter) {
        static constexpr std::array<render::float3, 8> kSpots = {{
            RangeBayLayout::kBayACenter,
            RangeBayLayout::kBayALeft,
            RangeBayLayout::kBayARight,
            RangeBayLayout::kBayDPatrolSlots[0],
            RangeBayLayout::kBayDPatrolSlots[1],
            RangeBayLayout::kBayDPatrolSlots[2],
            RangeBayLayout::kBayDPatrolSlots[3],
            {0.0f, 0.0f, 3.6f}
        }};
        if (preferCenter) return kSpots[0];
        auto isOccupied = [&](render::float3 spot) -> bool {
            if (render::length(spot - playerPos) < 2.1f) return true;
            for (const auto& h : world.humanoids) if (render::length(h->worldPos() - spot) < 1.5f) return true;
            for (const auto& m : world.mechs) if (render::length(m->worldPos() - spot) < 2.0f) return true;
            for (const auto& s : world.spiders) if (render::length(s->worldPos() - spot) < 1.5f) return true;
            return false;
        };
        for (std::size_t attempt = 0; attempt < kSpots.size(); ++attempt) {
            const auto& spot = kSpots[(world.nextSpawnSlot + attempt) % kSpots.size()];
            if (!isOccupied(spot)) return spot;
        }
        return kSpots[world.nextSpawnSlot % kSpots.size()];
    }

    static void spawnTarget(RangeTargetKind kind,
                            gfx::Device& device,
                            const SchismMaterialBank& bank,
                            SchismPhysicsWorld& physWorld,
                            SchismGpuRetirementManager& retirement,
                            const SofArenaLevel& level,
                            const SchismProfileSet& profiles,
                            const DemoCliOptions& cli,
                            const DemoWorldConfig& cfg,
                            const render::float3& playerPos,
                            RangeWorldEntities& world,
                            Random& rng,
                            DemoRuntimeTelemetry& telemetry,
                            bool preferCenter,
                            const render::float3* explicitPos = nullptr) {
        const std::size_t activeActors = world.humanoids.size() + world.mechs.size() + world.spiders.size();
        const bool isProp = (kind == RangeTargetKind::GlassPaneProp || kind == RangeTargetKind::ConcreteWallProp);
        if (!isProp && activeActors >= 10u) {
            telemetry.lastHitSummary = "Max 10 active targets reached (press F6 to reset)";
            return;
        }

        const uint64_t seed = 100u + static_cast<uint64_t>(world.spawnCounter++) * 29u + telemetry.simTick;
        const uint64_t id = world.nextTargetId++;

        if (kind == RangeTargetKind::HumanoidVivid) {
            const render::float3 pos = explicitPos ? *explicitPos : chooseFreeSpawnSpot(world, playerPos, preferCenter);
            ++world.nextSpawnSlot;
            const int archetype = (cfg.selectedVividArchetype < 0)
                ? static_cast<int>(rng.below(static_cast<uint32_t>(vividEnemyArchetypes().size())))
                : cfg.selectedVividArchetype;
            const render::float3 toP = playerPos - pos;
            const float yaw = std::atan2(toP.x, toP.z);

            auto actor = std::make_unique<VividEnemyActor>();
            if (actor->init(device, profiles.humanoidEffective, archetype, pos, yaw, seed,
                            world.bundleRegistry, world.bundleCache, cli.vividActorsDir,
                            cli.customActorFile, &world.mocapLib, id)) {
                telemetry.lastHitSummary = "Spawned " + std::string(actor->archetypeName()) +
                                           " (" + actor->sourceLabel() + ")";
                world.humanoids.push_back(std::move(actor));
            }
        } else if (kind == RangeTargetKind::CombatMech) {
            const render::float3 pos = explicitPos ? *explicitPos
                : (preferCenter ? RangeBayLayout::kBayACenter : RangeBayLayout::kBayCMechPad);
            const render::float3 toP = playerPos - pos;
            const float yaw = std::atan2(toP.x, toP.z);

            auto mech = std::make_unique<CombatMechActor>();
            if (mech->init(device, bank, profiles.combatMech, pos, yaw, seed, id)) {
                world.mechs.push_back(std::move(mech));
                telemetry.lastHitSummary = "Spawned Combat Mech (6-zone armored hydraulics + Box3D topple)";
            }
        } else if (kind == RangeTargetKind::SpiderArachnid) {
            const render::float3 pos = explicitPos ? *explicitPos
                : (preferCenter ? RangeBayLayout::kBayACenter : RangeBayLayout::kBayCSpiderPad);
            const render::float3 toP = playerPos - pos;
            const float yaw = std::atan2(toP.x, toP.z);

            auto spider = std::make_unique<SpiderArachnidActor>();
            if (spider->init(device, bank, profiles.spiderArachnid, &level, pos, yaw, seed, id)) {
                world.spiders.push_back(std::move(spider));
                telemetry.lastHitSummary = "Spawned 8-Legged Spider (SurfaceLocomotion + leg-loss collapse)";
            }
        } else {
            // Replace any existing prop of the same kind in Bay B so repeated F5 refreshes cleanly!
            for (auto it = world.props.begin(); it != world.props.end();) {
                if ((*it)->targetKind() == kind) {
                    (*it)->shutdownGpu(device);
                    it = world.props.erase(it);
                } else {
                    ++it;
                }
            }
            const render::float3 defaultPos = (kind == RangeTargetKind::GlassPaneProp)
                ? RangeBayLayout::kBayBGlassCenter
                : RangeBayLayout::kBayBWallCenter;
            const render::float3 pos = explicitPos ? *explicitPos : defaultPos;
            auto prop = std::make_unique<DestructiblePropActor>();
            if (prop->init(device, bank, &physWorld, &retirement, kind, pos, 0.0f, seed, id)) {
                world.props.push_back(std::move(prop));
                telemetry.lastHitSummary = std::string("Spawned ") + rangeTargetKindLabel(kind) + " in Bay B";
            }
        }
    }

    // F9 Showcase Lineup: Humanoid (Bay A) + Glass & Concrete Wall (Bay B) + Mech & Spider (Bay C).
    static void spawnShowcaseLineup(gfx::Device& device,
                                    render::Renderer3D* renderer,
                                    const SchismMaterialBank& bank,
                                    SchismPhysicsWorld& physWorld,
                                    SchismGpuRetirementManager& retirement,
                                    const SofArenaLevel& level,
                                    const SchismProfileSet& profiles,
                                    const DemoCliOptions& cli,
                                    const DemoWorldConfig& cfg,
                                    const render::float3& playerPos,
                                    RangeWorldEntities& world,
                                    Random& rng,
                                    DemoRuntimeTelemetry& telemetry) {
        clearAllTargets(device, renderer, physWorld, retirement, world);
        const render::float3 hPos = RangeBayLayout::kShowcaseHumanoid;
        const render::float3 mPos = RangeBayLayout::kShowcaseMech;
        const render::float3 sPos = RangeBayLayout::kShowcaseSpider;
        spawnTarget(RangeTargetKind::HumanoidVivid, device, bank, physWorld, retirement, level,
                    profiles, cli, cfg, playerPos, world, rng, telemetry, true, &hPos);
        spawnTarget(RangeTargetKind::CombatMech, device, bank, physWorld, retirement, level,
                    profiles, cli, cfg, playerPos, world, rng, telemetry, false, &mPos);
        spawnTarget(RangeTargetKind::SpiderArachnid, device, bank, physWorld, retirement, level,
                    profiles, cli, cfg, playerPos, world, rng, telemetry, false, &sPos);
        spawnTarget(RangeTargetKind::GlassPaneProp, device, bank, physWorld, retirement, level,
                    profiles, cli, cfg, playerPos, world, rng, telemetry, false, nullptr);
        spawnTarget(RangeTargetKind::ConcreteWallProp, device, bank, physWorld, retirement, level,
                    profiles, cli, cfg, playerPos, world, rng, telemetry, false, nullptr);
        telemetry.lastHitSummary =
            "Showcase Lineup Ready: Humanoid (Center) | Mech (Right) | Spider (Left) | Glass & Wall (Bay B)";
    }

    static void retireUnusedVividBundles(gfx::Device& device,
                                         render::Renderer3D* renderer,
                                         SchismGpuRetirementManager& retirement,
                                         RangeWorldEntities& world) {
        std::vector<const VividModelBundle*> inUse;
        inUse.reserve(world.humanoids.size() + world.pieces.size());
        for (const auto& h : world.humanoids) if (h && h->modelBundle()) inUse.push_back(h->modelBundle());
        for (const auto& p : world.pieces) if (p.bundle) inUse.push_back(p.bundle.get());
        auto isUsed = [&](const VividModelBundle* ptr) {
            return std::find(inUse.begin(), inUse.end(), ptr) != inUse.end();
        };

        std::vector<std::shared_ptr<VividModelBundle>> toRetire;
        for (const auto& b : world.bundleRegistry) {
            if (b && !isUsed(b.get())) toRetire.push_back(b);
        }
        if (toRetire.empty()) return;

        for (auto it = world.bundleCache.begin(); it != world.bundleCache.end();) {
            if (it->second && !isUsed(it->second.get())) it = world.bundleCache.erase(it);
            else ++it;
        }
        std::erase_if(world.bundleRegistry, [&](const std::shared_ptr<VividModelBundle>& b) {
            return !b || !isUsed(b.get());
        });
        for (auto& b : toRetire) {
            // Nonblocking GPU-fenced retirement (zero waitForResourceIdle mid-game stalls!).
            if (b->asset.head) retirement.retireModel(device, renderer, std::move(b->asset.head));
            if (b->asset.hair) retirement.retireModel(device, renderer, std::move(b->asset.hair));
            b->asset = {};
        }
    }

    static void clearAllTargets(gfx::Device& device,
                                render::Renderer3D* renderer,
                                SchismPhysicsWorld& physWorld,
                                SchismGpuRetirementManager& retirement,
                                RangeWorldEntities& world) {
        for (auto& h : world.humanoids) if (h) h->shutdownGpu(device);
        for (auto& m : world.mechs) {
            if (m) {
                m->clearDetachedVisuals(&physWorld, &retirement, &device, renderer);
                m->shutdownGpu(device);
            }
        }
        for (auto& s : world.spiders) {
            if (s) {
                s->clearSeveredVisuals(&physWorld);
                s->shutdownGpu(device);
            }
        }
        for (auto& p : world.props) if (p) p->shutdownGpu(device);
        world.humanoids.clear();
        world.mechs.clear();
        world.spiders.clear();
        world.props.clear();
        world.grenades.clear();
        world.nextSpawnSlot = 0;
        retireUnusedVividBundles(device, renderer, retirement, world);
    }

    static void clearDebrisAndBlood(gfx::Device& device,
                                    render::Renderer3D* renderer,
                                    SchismPhysicsWorld& physWorld,
                                    SchismGpuRetirementManager& retirement,
                                    RangeWorldEntities& world,
                                    DemoRuntimeTelemetry& telemetry) {
        world.pieces.clear();
        world.particles.clear();
        world.bloodPools.clear();
        world.sparks.clear();
        world.splatters.clear();
        for (auto& m : world.mechs) {
            if (m) m->clearDetachedVisuals(&physWorld, &retirement, &device, renderer);
        }
        for (auto& s : world.spiders) {
            if (s) s->clearSeveredVisuals(&physWorld);
        }
        retireUnusedVividBundles(device, renderer, retirement, world);
        telemetry.lastHitSummary = "Cleared severed pieces, splatters, blood pools, and retired unused VRAM";
    }

    static NearestTargetSnapshot findNearestTarget(const RangeWorldEntities& world,
                                                   const render::float3& playerPos) {
        NearestTargetSnapshot best;
        float bestDist = 1e9f;
        auto consider = [&](const IRangeTarget* t) {
            if (!t) return;
            const float d = render::length(t->worldPos() - playerPos);
            if (d < bestDist) {
                bestDist = d;
                best.valid = true;
                best.status = t->hudStatus();
                best.body = t->anatomyState();
                best.profile = t->anatomyProfile();
            }
        };
        for (const auto& h : world.humanoids) consider(h.get());
        for (const auto& m : world.mechs) consider(m.get());
        for (const auto& s : world.spiders) consider(s.get());
        for (const auto& p : world.props) consider(p.get());
        return best;
    }
};

} // namespace aiverse::demo::anatomy_fps
