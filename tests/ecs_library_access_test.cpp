// Exercise real library registrations without a game-specific host.
#include "tests/AlwaysCheck.h"
#include "tests/ecs_library_access_check.h"
#include <aiverselib/BehaviorLlmHostPump.h>
#include <aiverselib/BehaviorLlmSpoolTransport.h>
#include <aiverselib/animation/EcsRootMotionSystems.h>
#include <aiverselib/world/AetherPhysisBridge.h>
#include <aiverselib/world/CircuitDevices.h>
#include <aiverselib/world/CrowdRoutes.h>
#include <aiverselib/world/EvolvePhysisBridge.h>
#include <aiverselib/world/FracturePhysisBridge.h>
#include <aiverselib/world/ImprintCrowdBridge.h>
#include <aiverselib/world/SocietyNpcTriggers.h>
#include <aiverselib/world/WorldProcessGravity.h>
#include <iostream>
#include <type_traits>

using namespace aiverse;
using namespace aiverse::lib;
namespace motion = aiverse::lib::animation;

namespace {
struct LocalTransport {
    std::vector<uint64_t> cancelled;
    std::optional<AiLlmHostJob> queued;
    std::optional<AiLlmHostCompletion> completed;
    bool enqueue(AiLlmHostJob job) { queued = std::move(job); return true; }
    std::optional<AiLlmHostCompletion> poll() { return std::exchange(completed, std::nullopt); }
    void cancelSession(uint64_t session) { cancelled.push_back(session); }
};
static_assert(AiLlmHostTransport<LocalTransport> && AiLlmHostTransport<AiLlmSpoolTransport>);
static_assert(!AiLlmHostTransport<int> && !std::is_polymorphic_v<AiLlmSpoolTransport>);

struct MotorCalls { int count = 0; };
struct Fixture final {
    explicit Fixture(bool gravity) : gravity(gravity) {}
    bool gravity;
    Entity actor{};
    std::string name() const { return "ecs-library-access"; }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    void setup(Simulation& sim, const Json&, const Json&) {
        auto& w = sim.world();
        actor = w.create();
        circuit::registerDevicePersistence(sim);
        circuit::installSwitches(sim);
        circuit::install(sim);
        circuit::installDevices(sim);
        w.add<circuit::Node>(actor, circuit::Node{10});
        w.add<circuit::Switch>(actor, circuit::Switch{actor, true});
        w.add<circuit::Device>(actor, circuit::Device{actor});

        crowd::installRoutes(sim);
        crowd::install(sim);
        imprint::install(sim);
        worldprocess::installCrowdFootprints(sim);
        imprint::installTrails(sim);
        w.add<crowd::Agent>(actor);
        w.add<imprint::Cell>(actor);
        w.add<imprint::Tracker>(actor, imprint::Tracker{actor, actor});
        evolve::registerClimatePersistence(sim);
        evolve::installClimateBridge(sim);
        evolve::install(sim);
        w.add<evolve::Region>(actor);
        w.add<evolve::Pressure>(actor);
        w.add<evolve::ClimateLink>(actor, evolve::ClimateLink{actor, actor});
        w.add<physis::Atmosphere>(actor);
        w.add<physis::Surface>(actor);
        society::install(sim);
        society::registerNpcTriggerPersistence(sim);
        society::installNpcTriggers(sim);
        w.add<society::Person>(actor);
        w.add<society::NpcTrigger>(actor, society::NpcTrigger{actor, 1, 1});
        aether::install(sim);
        aether::addPhysisFireSystem(sim);
        w.add<aether::GasCell>(actor);
        fracture::addPhysisFractureBridgeSystem(sim);
        w.add<fracture::Member>(actor);
        if (gravity) {
            worldprocess::installGranularWithGravity(sim, SystemAccess::named("granular.local").read<Transform>(),
                [](const World& read, Entity e) -> std::optional<Vec3> {
                    if (!read.tryGetConst<Transform>(e)) return {};
                    return Vec3{0_fx, -1_fx, 0_fx};
                });
        } else {
            granular::install(sim);
        }
        w.add<granular::Field>(actor);
        w.add<granular::Source>(actor, granular::Source{actor, 0, 0, 5});
        registerAiLlmBridgeComponent(sim);
        addAiLlmExpirySystem(sim, "ai.expire");
        w.add<AiLlmBridgeComponent>(actor);

        w.add<Transform>(actor);
        w.add<motion::RootMotionIntentComponent>(actor, motion::RootMotionIntentComponent{1, 1, true});
        w.add<motion::RootMotionStateComponent>(actor);
        w.add<motion::RootMotionResultComponent>(actor);
        w.setResource<MotorCalls>();
        w.setResource<motion::RootMotionTracksResource>().clips.push_back({1, 20, true, {{{1_fx, 0_fx, 0_fx}, {}}}});
        motion::addRootMotionMotorSystem(sim, SystemAccess::named("motor").writeResource<MotorCalls>(),
            [](Simulation& current, Entity, Vec3 translation) {
                ++current.world().resource<MotorCalls>()->count;
                return motion::RootMotorResult{translation, true};
            });
    }
};

void exercise(bool gravity) {
    auto owner = std::make_unique<Fixture>(gravity);
    const auto* host = owner.get();
    Simulation sim(SimConfig{73, 20, 0, true}, std::move(owner));
    sim.setup(Json::object(), Json::object());
    sim.world().enableCowSnapshots(gravity);
    auto& bridge = sim.world().get<AiLlmBridgeComponent>(host->actor).bridge;
    const AiLlmRequest request{1, 1, 1, 1, sim.tick(), sim.tick() + 10, AiLlmPurpose::Goal, {}, {7}};
    AIVERSE_TEST_CHECK(beginAiLlmRequest(bridge, request, sim.tick(), 1));
    LocalTransport transport;
    AiLlmHostPump pump(transport);
    const std::array actors{host->actor};
    unsigned submitted = 0;
    auto exchange = [&] {
        return pump.pump(sim, actors, 123, sim.tick() + 1, true, false,
            [](const World&, Entity, const AiLlmRequest&) { return true; },
            [](uint64_t, bool, uint32_t) { return std::optional<std::string>{"goal"}; },
            [&](const Command& cmd) {
                ++submitted;
                return cmd.units == std::vector<Entity>{host->actor} && cmd.args.back() == 7;
            });
    };
    AIVERSE_TEST_CHECK(pump.reset(1) && exchange().queued == 1 && transport.queued);
    auto reply = Json::object();
    reply.set("schema", ai_data::number(1));
    reply.set("request", Json::string("1"));
    reply.set("fingerprint", Json::string(std::to_string(aiLlmFingerprint(request))));
    reply.set("choice", ai_data::number(7));
    transport.completed = AiLlmHostCompletion{*transport.queued, reply.dump(-1)};
    AIVERSE_TEST_CHECK(pump.reset(2));
    const auto stale = exchange();
    AIVERSE_TEST_CHECK(stale.dropped == 1 && stale.queued == 1 && !submitted);
    transport.completed = AiLlmHostCompletion{*transport.queued, reply.dump(-1)};
    AIVERSE_TEST_CHECK(exchange().submitted == 1 && submitted == 1);
    AIVERSE_TEST_CHECK(bridge.phase == AiLlmPhase::Waiting); // only a future command was delivered
    AIVERSE_TEST_CHECK(sim.systemCount() == 18 && sim.declaredSystemCount() == sim.systemCount());
    auto run = [&] {
        test::auditedLibraryStep(sim);
        const auto& read = sim.world();
        AIVERSE_TEST_CHECK(read.resourceConst<MotorCalls>()->count == 1);
        AIVERSE_TEST_CHECK(read.tryGetConst<motion::RootMotionResultComponent>(host->actor)->valid);
        AIVERSE_TEST_CHECK(read.tryGetConst<granular::Field>(host->actor)->mass[0] == 5);
        AIVERSE_TEST_CHECK(read.tryGetConst<circuit::Node>(host->actor)->drive);
        for (size_t i = 0; i < sim.systemCount(); ++i)
            AIVERSE_TEST_CHECK(sim.discoveredAccess().at(sim.systemName(i)).runs > 0);
    };
    SimSnapshot snap;
    sim.saveState(snap);
    run();
    sim.loadState(snap);
    run();
}
} // namespace

int main() {
    LocalTransport host;
    {
        AiLlmHostPump pump(host);
        AIVERSE_TEST_CHECK(pump.reset(1) && !pump.reset(1) && pump.reset(2));
    }
    AIVERSE_TEST_CHECK((host.cancelled == std::vector<uint64_t>{1, 2}));
    exercise(false);
    exercise(true);
    std::cout << "PASS library access, callback dependencies, transport lifetime and rollback\n";
}
