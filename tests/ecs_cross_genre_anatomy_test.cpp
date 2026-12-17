// Cross-genre ECS proof for AIVERSE::lib_anatomy_damage:
// Runs the SAME AnatomyEcsSystem in two independent simulation hosts (a layered
// humanoid FLESH host with WoundsDisease + HostHealth, and a repairable
// combat-mech host), verifying no genre dependency, stale-entity safety,
// persistent v10 serialization, COW rollback and deterministic replay checksums.

#include "tests/AlwaysCheck.h"
#include <aiverselib/mechanics/anatomy/AnatomyEcs.h>
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::lib::mechanics;

namespace host_types {
struct HostHealth {
    int32_t current = 5000;
    int32_t maximum = 5000;
};
inline void io(Archive& a, HostHealth& h) {
    a(h.current, h.maximum);
}
} // namespace host_types

using host_types::HostHealth;

namespace {

int32_t applyDamageClamped(int32_t& current, int32_t incoming) noexcept {
    if (current <= 0 || incoming <= 0) {
        return 0;
    }
    const int32_t applied = std::min(current, incoming);
    current -= applied;
    return applied;
}

// Host 1: Humanoid FLESH combatant composing AnatomyEcsSystem + HostHealth + WoundsDisease.
class HumanoidFleshHost final {
public:
    explicit HumanoidFleshHost(std::string presetPath)
        : presetPath_(std::move(presetPath)) {}

    Entity actor = kNullEntity;
    Entity staleTarget = kNullEntity;
    HealthData healthData;
    HealthState healthState;

    std::string name() const { return "cross-genre-anatomy-humanoid"; }

    void setup(Simulation& sim, const Json&, const Json&) {
        AnatomyEcsSystem::registerPersistence(sim);
        sim.registerPersistentComponent<HostHealth>("test.hp", 1);

        auto profile = AnatomyJsonReader::parseFile(presetPath_);
        AnatomyProfileRegistry registry;
        AIVERSE_TEST_CHECK(registry.registerProfile(profile));

        healthData.wounds[1] = {1, 40, 1, 60, TreatBandage, 0, 0, TreatDisinfect, 0};
        healthData.wounds[2] = {2, 10, 3, 180, TreatBandage, TreatSplint, 0, 0, 0};
        healthData.wounds[3] = {3, 600, 5, 600, TreatBandage | TreatSurgery, TreatSurgery, 0, 0, 0};

        World& world = sim.world();
        world.setResource<AnatomyProfileRegistry>(std::move(registry));
        world.setResource<AnatomyCommandQueue>();
        world.setResource<AnatomyTickEventLog>();

        actor = world.create();
        auto bodyOpt = makeAnatomyBodyState(profile, 42);
        AIVERSE_TEST_CHECK(bodyOpt.has_value());
        world.add<AnatomyBodyComponent>(actor, AnatomyBodyComponent{*bodyOpt});
        world.add<HostHealth>(actor, HostHealth{5000, 5000});

        staleTarget = world.create();
        world.destroy(staleTarget); // Recycled/dead entity handle must be rejected.

        AnatomyEcsSystem::addSystem(
            sim, "anatomy.damage",
            [this](Simulation& current, Entity entity, const AnatomyStepResult& result) {
                if (auto* hp = current.world().tryGet<HostHealth>(entity)) {
                    (void)applyDamageClamped(hp->current, result.totalBodyDamage);
                    if (result.fatal) {
                        hp->current = 0;
                    }
                }
                const auto* reg = current.world().resourceConst<AnatomyProfileRegistry>();
                const auto* body = current.world().tryGetConst<AnatomyBodyComponent>(entity);
                if (reg && body) {
                    if (const auto* prof = reg->find(body->state.profileId)) {
                        const auto wounds = AnatomyWoundsBridge::buildRequests(
                            *prof, static_cast<int64_t>(entity.index + 1), result);
                        const uint32_t tick = static_cast<uint32_t>(current.tick());
                        (void)stepHealth(healthData, healthState, tick, wounds, {}, {});
                    }
                }
            });
    }

    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& a) { return a.ok(); }

private:
    std::string presetPath_;
};

// Host 2: Repairable combat mech composing the exact same AnatomyEcsSystem + HostHealth.
class CombatMechHost final {
public:
    explicit CombatMechHost(std::string presetPath)
        : presetPath_(std::move(presetPath)) {}

    Entity mech = kNullEntity;

    std::string name() const { return "cross-genre-anatomy-mech"; }

    void setup(Simulation& sim, const Json&, const Json&) {
        AnatomyEcsSystem::registerPersistence(sim);
        sim.registerPersistentComponent<HostHealth>("test.hp", 1);

        auto profile = AnatomyJsonReader::parseFile(presetPath_);
        AnatomyProfileRegistry registry;
        AIVERSE_TEST_CHECK(registry.registerProfile(profile));

        World& world = sim.world();
        world.setResource<AnatomyProfileRegistry>(std::move(registry));
        world.setResource<AnatomyCommandQueue>();
        world.setResource<AnatomyTickEventLog>();

        mech = world.create();
        auto bodyOpt = makeAnatomyBodyState(profile, 99);
        AIVERSE_TEST_CHECK(bodyOpt.has_value());
        world.add<AnatomyBodyComponent>(mech, AnatomyBodyComponent{*bodyOpt});
        world.add<HostHealth>(mech, HostHealth{10000, 10000});

        AnatomyEcsSystem::addSystem(
            sim, "anatomy.damage",
            [](Simulation& current, Entity entity, const AnatomyStepResult& result) {
                if (auto* hp = current.world().tryGet<HostHealth>(entity)) {
                    (void)applyDamageClamped(hp->current, result.totalBodyDamage);
                    if (result.fatal) {
                        hp->current = 0;
                    }
                }
            });
    }

    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& a) { return a.ok(); }

private:
    std::string presetPath_;
};

void verifyHumanoidHost(const std::string& presetPath) {
    auto module = std::make_unique<HumanoidFleshHost>(presetPath);
    auto* host = module.get();
    Simulation sim(SimConfig{31, 20, 0, true}, std::move(module));
    sim.setup(Json::object(), Json::object());
    sim.world().enableCowSnapshots(true);

    SimSnapshot startSnap;
    sim.saveState(startSnap);

    // Enqueue hit against dead entity handle -> must be rejected cleanly.
    const AnatomyHitInput slash{5, AnatomyDamageType::Slash, 850, {}, {1_fx, Fixed{}, Fixed{}}};
    AIVERSE_TEST_CHECK(!AnatomyEcsSystem::enqueueHit(sim.world(), host->staleTarget, slash));

    // Enqueue valid arm-severing slash and step.
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueHit(sim.world(), host->actor, slash));
    sim.step();

    const auto* body = sim.world().tryGetConst<AnatomyBodyComponent>(host->actor);
    const auto* hp = sim.world().tryGetConst<HostHealth>(host->actor);
    const auto* log = sim.world().resourceConst<AnatomyTickEventLog>();
    AIVERSE_TEST_CHECK(body && hp && log);
    AIVERSE_TEST_CHECK(!body->state.zones.at(5).isAlive()); // upperarm_l detached
    AIVERSE_TEST_CHECK(!body->state.zones.at(6).isAlive()); // lowerarm_l cascaded
    AIVERSE_TEST_CHECK(!body->state.zones.at(7).isAlive()); // hand_l cascaded
    AIVERSE_TEST_CHECK(hp->current < 5000);
    AIVERSE_TEST_CHECK(log->byEntityPacked.contains(host->actor.packed()));
    AIVERSE_TEST_CHECK(!host->healthState.bodies.empty());
    AIVERSE_TEST_CHECK(host->healthState.bodies.begin()->second.bloodMilli < 1000000);

    // Binary v10 persistence roundtrip on a fresh simulation.
    const std::string saved = sim.serialize();
    const uint64_t expectedChecksum = sim.checksum();

    auto loadedModule = std::make_unique<HumanoidFleshHost>(presetPath);
    Simulation loadedSim(SimConfig{31, 20, 0, true}, std::move(loadedModule));
    loadedSim.setup(Json::object(), Json::object());
    std::string err;
    AIVERSE_TEST_CHECK(loadedSim.deserialize(saved, &err));
    AIVERSE_TEST_CHECK(loadedSim.checksum() == expectedChecksum);

    // COW snapshot rollback and replay parity.
    sim.loadState(startSnap);
    AIVERSE_TEST_CHECK(sim.world().tryGetConst<AnatomyBodyComponent>(host->actor)->state.zones.at(5).isAlive());
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueHit(sim.world(), host->actor, slash));
    sim.step();
    AIVERSE_TEST_CHECK(sim.checksum() == expectedChecksum);
}

void verifyMechHost(const std::string& presetPath) {
    auto module = std::make_unique<CombatMechHost>(presetPath);
    auto* host = module.get();
    Simulation sim(SimConfig{31, 20, 0, true}, std::move(module));
    sim.setup(Json::object(), Json::object());
    sim.world().enableCowSnapshots(true);

    SimSnapshot startSnap;
    sim.saveState(startSnap);

    // Tick 1: blow off left cannon arm.
    const AnatomyHitInput blast{3, AnatomyDamageType::Explosive, 1600, {}, {-1_fx, Fixed{}, Fixed{}}};
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueHit(sim.world(), host->mech, blast));
    sim.step();
    AIVERSE_TEST_CHECK(!sim.world().tryGetConst<AnatomyBodyComponent>(host->mech)->state.zones.at(3).isAlive());

    // Tick 2: reattach modular cannon arm in hangar.
    const AnatomyRepairCommand reattach{AnatomyRepairKind::ReattachZone, 3, -1, 0};
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueRepair(sim.world(), host->mech, reattach));
    sim.step();
    AIVERSE_TEST_CHECK(sim.world().tryGetConst<AnatomyBodyComponent>(host->mech)->state.zones.at(3).isAlive());

    const uint64_t expectedChecksum = sim.checksum();
    const std::string saved = sim.serialize();

    // Verify deserialize parity.
    auto loadedModule = std::make_unique<CombatMechHost>(presetPath);
    Simulation loadedSim(SimConfig{31, 20, 0, true}, std::move(loadedModule));
    loadedSim.setup(Json::object(), Json::object());
    std::string err;
    AIVERSE_TEST_CHECK(loadedSim.deserialize(saved, &err));
    AIVERSE_TEST_CHECK(loadedSim.checksum() == expectedChecksum);

    // Verify COW rollback and replay parity.
    sim.loadState(startSnap);
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueHit(sim.world(), host->mech, blast));
    sim.step();
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueRepair(sim.world(), host->mech, reattach));
    sim.step();
    AIVERSE_TEST_CHECK(sim.checksum() == expectedChecksum);

    // Verify stale-entity rejection for enqueueRepair AND destroy-between-enqueue-and-step.
    const auto* mechProfile = sim.world().resourceConst<AnatomyProfileRegistry>()->find(
        sim.world().tryGetConst<AnatomyBodyComponent>(host->mech)->state.profileId);
    AIVERSE_TEST_CHECK(mechProfile != nullptr);
    const Entity doomed = sim.world().create();
    sim.world().add<AnatomyBodyComponent>(
        doomed, AnatomyBodyComponent{*makeAnatomyBodyState(*mechProfile, 777)});
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueHit(sim.world(), doomed, blast));
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueRepair(sim.world(), doomed, reattach));
    sim.world().destroy(doomed);
    AIVERSE_TEST_CHECK(!AnatomyEcsSystem::enqueueRepair(sim.world(), doomed, reattach));
    sim.step(); // Queued hit/repair for destroyed entity must be skipped cleanly without crash.
}

// Host 3: Multi-archetype 36-entity 100-tick ECS stress host mixing Humanoid, Combat Mech,
// and 8-Legged Spider with mid-tick non-empty queue serialize/deserialize, COW rollback,
// queue overflow cap, and corrupt archive rejection.
class MultiArchetypeStressHost final {
public:
    explicit MultiArchetypeStressHost(std::string presetsDir)
        : presetsDir_(std::move(presetsDir)) {}

    std::vector<Entity> actors;

    std::string name() const { return "cross-genre-anatomy-stress-36"; }

    void setup(Simulation& sim, const Json&, const Json&) {
        AnatomyEcsSystem::registerPersistence(sim);
        sim.registerPersistentComponent<HostHealth>("test.hp", 1);

        const auto flesh = AnatomyJsonReader::parseFile(presetsDir_ + "/humanoid_flesh.json");
        const auto mech = AnatomyJsonReader::parseFile(presetsDir_ + "/combat_mech.json");
        const auto spider = AnatomyJsonReader::parseFile(presetsDir_ + "/spider_arachnid.json");
        const std::array<const AnatomyProfileDef*, 3> profs = {&flesh, &mech, &spider};

        AnatomyProfileRegistry registry;
        AIVERSE_TEST_CHECK(registry.registerProfile(flesh));
        AIVERSE_TEST_CHECK(registry.registerProfile(mech));
        AIVERSE_TEST_CHECK(registry.registerProfile(spider));

        World& world = sim.world();
        world.setResource<AnatomyProfileRegistry>(std::move(registry));
        world.setResource<AnatomyCommandQueue>();
        world.setResource<AnatomyTickEventLog>();

        actors.clear();
        actors.reserve(36);
        for (std::size_t i = 0; i < 36; ++i) {
            const Entity e = world.create();
            auto body = makeAnatomyBodyState(*profs[i % 3], 1000u + i);
            AIVERSE_TEST_CHECK(body.has_value());
            world.add<AnatomyBodyComponent>(e, AnatomyBodyComponent{*body});
            world.add<HostHealth>(e, HostHealth{8000, 8000});
            actors.push_back(e);
        }

        AnatomyEcsSystem::addSystem(
            sim, "anatomy.damage",
            [](Simulation& current, Entity entity, const AnatomyStepResult& result) {
                if (auto* hp = current.world().tryGet<HostHealth>(entity)) {
                    (void)applyDamageClamped(hp->current, result.totalBodyDamage);
                    if (result.fatal) {
                        hp->current = 0;
                    }
                }
            });
    }

    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& a) { return a.ok(); }

private:
    std::string presetsDir_;
};

void verifyMultiArchetype36Entities100Ticks(const std::string& presetsDir) {
    auto module = std::make_unique<MultiArchetypeStressHost>(presetsDir);
    auto* host = module.get();
    Simulation sim(SimConfig{31, 20, 0, true}, std::move(module));
    sim.setup(Json::object(), Json::object());
    sim.world().enableCowSnapshots(true);

    auto enqueueTickTraffic = [&](Simulation& s, const std::vector<Entity>& ents, uint32_t t) {
        // Deliberately enqueue in reverse/mixed order to verify canonical ordering determinism.
        for (std::size_t idx = ents.size(); idx-- > 0;) {
            if (((idx + t) % 4u) != 0u) continue;
            const Entity e = ents[idx];
            if (!s.world().alive(e)) continue;
            const auto* comp = s.world().tryGetConst<AnatomyBodyComponent>(e);
            if (!comp) continue;
            int64_t targetZone = 1;
            if ((idx % 3u) == 0u) targetZone = (t % 2u == 0u) ? 5 : 11;       // Humanoid arm/thigh
            else if ((idx % 3u) == 1u) targetZone = (t % 2u == 0u) ? 3 : 5;   // Mech cannon/strut
            else targetZone = 3 + static_cast<int64_t>(t % 8u);               // Spider leg_l1..r4
            const AnatomyHitInput hit{targetZone, AnatomyDamageType::Ballistic, 180,
                                      {}, {Fixed{}, Fixed{}, -1_fx}};
            AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueHit(s.world(), e, hit));
            if ((idx % 3u) == 1u && (t % 10u) == 0u) {
                const AnatomyRepairCommand rep{AnatomyRepairKind::ReattachZone, 3, -1, 0};
                AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueRepair(s.world(), e, rep));
            }
        }
    };

    SimSnapshot midSnap;
    std::string midTickSavedWithQueue;
    for (uint32_t t = 1; t <= 100; ++t) {
        enqueueTickTraffic(sim, host->actors, t);
        if (t == 50) {
            // Destroy one entity mid-run while it may have queued commands; verify clean skip.
            sim.world().destroy(host->actors.back());
            sim.saveState(midSnap);
            // Serialize mid-tick WITH NON-EMPTY AnatomyCommandQueue!
            AIVERSE_TEST_CHECK(!sim.world().resourceConst<AnatomyCommandQueue>()->hits.empty());
            midTickSavedWithQueue = sim.serialize();
        }
        sim.step();
    }
    const uint64_t finalChecksum = sim.checksum();

    // 1) Restore mid-tick non-empty queue save into a fresh Simulation and step ticks 50..100.
    auto restoredMod = std::make_unique<MultiArchetypeStressHost>(presetsDir);
    auto* restoredHost = restoredMod.get();
    Simulation restoredSim(SimConfig{31, 20, 0, true}, std::move(restoredMod));
    restoredSim.setup(Json::object(), Json::object());
    std::string err;
    AIVERSE_TEST_CHECK(restoredSim.deserialize(midTickSavedWithQueue, &err));
    AIVERSE_TEST_CHECK(!restoredSim.world().resourceConst<AnatomyCommandQueue>()->hits.empty());
    restoredSim.step(); // Drains the serialized tick-50 queue!
    for (uint32_t t = 51; t <= 100; ++t) {
        enqueueTickTraffic(restoredSim, restoredHost->actors, t);
        restoredSim.step();
    }
    AIVERSE_TEST_CHECK(restoredSim.checksum() == finalChecksum);

    // 2) COW rollback to tick 50 and replay 50..100 -> bit-identical checksum!
    sim.loadState(midSnap);
    sim.step();
    for (uint32_t t = 51; t <= 100; ++t) {
        enqueueTickTraffic(sim, host->actors, t);
        sim.step();
    }
    AIVERSE_TEST_CHECK(sim.checksum() == finalChecksum);

    // 3) Queue capacity overflow rejection (kAnatomyEcsMaxQueued = 4096) + corrupt archive rejection.
    auto* q = sim.world().resource<AnatomyCommandQueue>();
    AIVERSE_TEST_CHECK(q != nullptr);
    q->hits.clear();
    const AnatomyHitInput tinyHit{1, AnatomyDamageType::Blunt, 10, {}, {Fixed{}, 1_fx, Fixed{}}};
    for (std::size_t i = 0; i < kAnatomyEcsMaxQueued; ++i) {
        AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueHit(sim.world(), host->actors[0], tinyHit));
    }
    AIVERSE_TEST_CHECK(!AnatomyEcsSystem::enqueueHit(sim.world(), host->actors[0], tinyHit));

    // Craft corrupt AnatomyCommandQueue archive with hitCount > kAnatomyEcsMaxQueued -> must fail!
    std::string badBytes;
    Archive writer(&badBytes);
    uint64_t nextSeq = 1;
    uint32_t badCount = static_cast<uint32_t>(kAnatomyEcsMaxQueued + 1u);
    writer(nextSeq, badCount);
    Archive reader(badBytes);
    AnatomyCommandQueue parsedQ;
    io(reader, parsedQ);
    AIVERSE_TEST_CHECK(!reader.ok());
}

} // namespace

int main(int argc, char** argv) {
    const std::string dir = (argc > 1 && argv[1] && argv[1][0] != '\0')
        ? std::string(argv[1])
        : std::string("examples/libraries/mechanics/anatomy");

    verifyHumanoidHost(dir + "/humanoid_flesh.json");
    verifyMechHost(dir + "/combat_mech.json");
    verifyMultiArchetype36Entities100Ticks(dir);
    std::cout << "ecs_cross_genre_anatomy_test: ALL PASSED\n";
    return 0;
}
