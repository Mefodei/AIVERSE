// Registration, discovery and COW regression for world owners. No renderer or game module required.
#include "engine/physis/PhysisFieldCommandHost.h"
#include "engine/physis/PhysisProjectConfig.h"
#include "engine/physis/PhysisPlanarSnowContacts.h"
#include "engine/world/CaveEcsSteering.h"
#include "engine/world/FractureEcs.h"
#include "engine/world/MorphEcs.h"
#include "engine/world/TerraWeaveFloodShorelineSystem.h"
#include "engine/world/TerraWeaveForestEcologyEcs.h"
#include "engine/world/TerraWeaveNereidMicroNutrients.h"
#include "engine/world/TerraWeaveSedimentEcs.h"
#include "engine/world/TerraWeaveShoreRecoveryEcs.h"
#include "engine/world/nereid/NereidNativeWater.h"
#include "tests/AlwaysCheck.h"
#include <cstdio>

using namespace aiverse;
namespace nw = aiverse::lib::nereid;
namespace tw = aiverse::terraweave;
namespace ph = aiverse::physis;

namespace {
void checkAccess(const Simulation& sim) {
    for (const auto& v : sim.accessViolations())
        std::fprintf(stderr, "%s unexpected write %s\n", v.system.c_str(), v.typeName().c_str());
    AIVERSE_TEST_CHECK(sim.accessViolations().empty());
    for (size_t i = 0; i < sim.systemCount(); ++i) {
        const auto& declared = sim.systemAccess(i);
        const auto& used = sim.discoveredAccess().at(sim.systemName(i));
        AIVERSE_TEST_CHECK(sim.systemDeclared(i) && used.declared && used.runs > 0);
        const auto require = [&](bool ok, AccessId id) {
            if (!ok) std::fprintf(stderr, "%s missing %s\n", declared.name.c_str(), AccessTypeNames::name(id).c_str());
            AIVERSE_TEST_CHECK(ok);
        };
        for (auto id : used.reads) require(declared.mayRead(id), id);
        for (auto id : used.writes) require(declared.mayWrite(id), id);
        for (auto id : used.resourceReads)
            require(declared.mayWriteResource(id) || SystemAccess::contains(declared.resourceReads, id), id);
        for (auto id : used.resourceWrites) require(declared.mayWriteResource(id), id);
        if (used.structural) AIVERSE_TEST_CHECK(declared.structural);
    }
}

nav::CaveSimulationNavigationHooks caveHooks() {
    using namespace tw::caverns;
    auto snapshot = std::make_shared<CaveVolumeSnapshot>();
    canonicalizeCaveSnapshot(*snapshot);
    auto source = std::make_shared<const CaveNavigationDataProvider>(
        std::make_shared<const CaveSnapshotSpatialIndex>(snapshot));
    nav::CaveSimulationNavigationHooks hooks;
    hooks.publishedSource = [source] { return source; };
    hooks.search = [](const auto&, const auto&) { return CavePathResult{}; };
    hooks.collision = [](Entity, PointCm, PointCm, const CaveAgentProfile&) { return false; };
    return hooks;
}

// The direct Transform follower and the external terrain commit belong to
// separate hosts from motor steering and authoritative terrain resources.
struct DirectHost final {
    tw::EarthworksLayer earth{100, [](int64_t, int64_t) { return 0; }};
    std::string name() const { return "ecs-world-direct"; }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    void setup(Simulation& sim, const Json&, const Json&) {
        nav::installCaveNavigationSimulation(sim, caveHooks());
        tw::addTerraWeaveEcsBankCommitSystem(sim, "land.commit", earth, nullptr, nullptr, [](const auto&) {});
        auto& world = sim.world();
        const auto e = world.create();
        world.add<Transform>(e);
        world.add<nav::CaveRouteFollower>(e);
        world.add<nav::CaveRouteIntent>(e);
        world.add<tw::BankEarthVertexComponent>(e);
        world.add<nw::WaterBankSoilComponent>(e);
        world.add<nw::WaterBankErosionOutputComponent>(e).sampledTick = sim.tick();
    }
};

struct Host final {
    std::string name() const { return "ecs-world-access"; }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }

    void setup(Simulation& sim, const Json&, const Json&) {
        auto& world = sim.world();
        ph::InstallOptions options;
        options.climate.width = options.climate.height = 8;
        options.enableDisasters = options.enableTornadoes = options.enableForces = true;
        options.enableGravityFields = options.enableWindZones = options.enableSnowpack = true;
        options.enableNatureContacts = options.enableNatureStress = options.enableFractureOutbox = true;
        options.streamingChunkCells = 4;
        ph::install(sim, options);
        ph::installPlanarSnowContacts(sim);
        ph::addIgnitionSystem(sim, {ph::AuthoredIgnition{}});
        world.setResource<ph::RuntimeFieldRegistry>();
        auto fields = ph::installFieldCommandHost(sim);
        ph::AuthoredField wind;
        wind.id = "gust";
        fields->submit({0, 1, {wind}});
        const auto e = world.create();
        world.add<Transform>(e);
        world.add<ph::ForceReceiver>(e);
        world.add<ph::ForceOutput>(e);
        world.add<ph::NatureProbeComponent>(e);
        world.add<ph::NatureContactComponent>(e);
        world.add<ph::NatureStressReceiverComponent>(e);
        world.add<ph::NatureStressOutputComponent>(e);
        world.add<ph::NatureFractureOutboxComponent>(e);

        nw::NativeWaterPipelineConfig water;
        water.enableFloodRouting = water.enableBankErosion = water.enableSphereWater = true;
        water.enableInteractions = water.enableBuoyancy = true;
        nw::registerNativeWaterPipeline(sim, "sea", water);
        nw::addWaterSamplingSystem(sim, "sea.direct");
        nw::addIndexedWaterSamplingSystem(sim, "sea.indexed");
        nw::WaterBodyComponent lake;
        lake.footprint = nw::WaterFootprint::Disc;
        lake.radius = 3_fx;
        lake.surfaceY = 2_fx;
        lake.bottomY = -2_fx;
        nw::spawnNativeWaterBodies(world, {lake});
        world.add<nw::WaterProbeComponent>(e);
        world.add<nw::WaterContactComponent>(e);
        world.add<nw::WaterBuoyancyComponent>(e);
        world.add<nw::WaterForceComponent>(e);
        world.add<nw::WaterVelocityInputComponent>(e);
        world.add<nw::WaterInteractionComponent>(e);
        world.add<nw::WaterInteractionStateComponent>(e);
        world.add<nw::WaterInteractionOutputComponent>(e);
        world.add<nw::WaterWakeDirectionComponent>(e);
        world.add<nw::WaterSphereContactComponent>(e);
        world.add<nw::WaterSphereInteractionStateComponent>(e);

        tw::TerraWeaveEcsAuthorityConfig cfg;
        cfg.immutableRecipeId = "ecs-world-access";
        tw::registerTerraWeaveAuthorityResource(sim, cfg);
        tw::registerTerraWeaveForestEcologyPersistence(sim);
        tw::registerTerraWeaveForestDeadwoodPersistence(sim);
        tw::registerShoreRecoveryPersistence(sim);
        tw::registerAutomaticShorelineRevisionPersistence(sim);
        tw::addTerraWeaveFloodGroundSyncSystem(sim, "land.ground", cfg);
        tw::addTerraWeaveAuthoritativeBankSystem(sim, "land.bank", cfg, [](const auto&) {});
        tw::ShorelineRasterSettings raster;
        raster.area = {-400, -400, 400, 400};
        tw::addAutomaticNereidShorelineRefreshSystem(sim, "land.shore", cfg, raster);
        tw::addNereidSedimentTransportSystem(sim, "land.sediment", 100);
        tw::addTerraWeaveShoreEcologySystem(sim, "land.recovery", cfg);
        tw::ForestEcologySpecies species;
        species.speciesId = 1;
        tw::addTerraWeaveForestEcologySystem(sim, "land.forest", cfg, {species});
        tw::addTerraWeaveForestDeadwoodSystem(sim, "land.deadwood");
        tw::addTerraWeaveForestNutrientSystem(sim, "land.nutrients", cfg);
        tw::addTerraWeaveForestMicroNutrientSystem(sim, "land.micro", cfg);

        fracture::install(sim);
        morph::install(sim);
        world.add<fracture::Member>(e);
        world.add<fracture::Collapse>(e);
        world.add<morph::Node>(e);
        sim.addSystem(SystemAccess::named("motor").read<nav::CaveSteeringRequest>(), [](Simulation&) {});
        auto hooks = caveHooks();
        hooks.providerAccess.read<Transform>();
        nav::installCaveMotorNavigationBefore(sim, hooks, nav::readCaveTransformPosition, "motor");
        world.add<nav::CaveRouteIntent>(e);
        world.add<nav::CaveRouteFollower>(e);
        world.add<nav::CaveSteeringRequest>(e);
    }
};
}

int main() {
    Simulation s(SimConfig{}, std::make_unique<Host>());
    s.setup(Json::object(), Json::object());
    s.setAccessAudit(true);
    s.setAccessDiscovery(true);
    s.world().enableCowSnapshots(true);
    const auto n = s.systemCount();
    bool fractureStage = false, morphStage = false;
    for (size_t i = 0; i < n; ++i) {
        if (s.systemName(i) == "fracture.support") fractureStage = s.systemAccess(i).stageName == "fracture";
        if (s.systemName(i) == "morph.constraints") morphStage = s.systemAccess(i).stageName == "morph";
    }
    AIVERSE_TEST_CHECK(fractureStage && morphStage);
    AIVERSE_TEST_CHECK(n >= 3 && s.systemName(n - 3) == "caverns.navigation.repath");
    AIVERSE_TEST_CHECK(s.systemName(n - 2) == "caverns.navigation.intent" && s.systemName(n - 1) == "motor");
    AIVERSE_TEST_CHECK(s.systemAccess(n - 2).mayWrite(accessId<nav::CaveSteeringRequest>()));
    AIVERSE_TEST_CHECK(!s.systemAccess(n - 2).mayWrite(accessId<Transform>()));
    s.step();
    checkAccess(s);
    AIVERSE_TEST_CHECK(s.world().resourceConst<ph::FieldCommandCheckpoint>()->lastSequence == 1);
    const auto& observed = s.discoveredAccess();
    AIVERSE_TEST_CHECK(observed.at("physis.field_commands").structural);
    AIVERSE_TEST_CHECK(SystemAccess::contains(observed.at("physis.forces").writes, accessId<ph::ForceOutput>()));
    AIVERSE_TEST_CHECK(SystemAccess::contains(observed.at("sea.indexed").writes, accessId<nw::WaterContactComponent>()));
    AIVERSE_TEST_CHECK(SystemAccess::contains(observed.at("sea.interaction").writes, accessId<nw::WaterInteractionOutputComponent>()));
    AIVERSE_TEST_CHECK(SystemAccess::contains(observed.at("land.forest").resourceWrites, accessId<tw::ForestEcologyResource>()));
    SimSnapshot snap;
    s.saveState(snap);
    s.step();
    const auto hash = s.checksum();
    s.loadState(snap);
    s.step();
    AIVERSE_TEST_CHECK(hash == s.checksum());
    checkAccess(s);
    Simulation direct(SimConfig{}, std::make_unique<DirectHost>());
    direct.setup(Json::object(), Json::object());
    direct.setAccessAudit(true);
    direct.setAccessDiscovery(true);
    direct.step();
    checkAccess(direct);
    AIVERSE_TEST_CHECK(SystemAccess::contains(direct.discoveredAccess().at("caverns.navigation.follow").writes,
                                               accessId<Transform>()));
    AIVERSE_TEST_CHECK(SystemAccess::contains(direct.discoveredAccess().at("land.commit").reads,
                                               accessId<nw::WaterBankSoilComponent>()));
    std::printf("ecs_world_access: %zu + %zu declared systems, discovery and rollback OK\n", n, direct.systemCount());
}
