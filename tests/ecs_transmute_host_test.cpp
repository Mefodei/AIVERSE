#include "engine/mechanics/EcsTransmuteHost.h"
#include "engine/mechanics/VehicleControllers.h"
#include "engine/sim/Replay.h"
#include "tests/AlwaysCheck.h"
#include "tests/ecs_library_access_check.h"
#include <limits>
#include <memory>

namespace {
using namespace aiverse;
namespace tx = aiverse::lib::mechanics::transmute;
namespace mech = aiverse::lib::mechanics;
constexpr uint16_t commandType = 602;
struct Config {
    double massKg = 1, restitution = 0;
    double minMassKg = 0.001, maxMassKg = 10000, minRestitution = 0, maxRestitution = 1;
    bool massEnabled = true, restitutionEnabled = true, send = true, receive = true, allowCopy = true;
};

struct Contact {
    Entity peer;
    Real impulse{};
};
void io(Archive& ar, Contact& c) { ar(c.peer, c.impulse); }

struct PairContact {
    static Real impulse(const tx::BodyProperties& a, const tx::BodyProperties& b) {
        mech::VehicleState left{}, right{};
        left.velocity.x = -10_fx;
        return mech::vehicleResolvePair(left, right, {1_fx, {}, {}}, b.restitution, a.massKg, b.massKg);
    }
};
struct SpringContact {
    static Real impulse(const tx::BodyProperties&, const tx::BodyProperties& surface) {
        mech::VehicleState object{};
        object.velocity.y = -10_fx;
        return mech::vehicleResolveCollision(object, {}, {{}, 1_fx, {}}, surface.restitution);
    }
};

template<class ContactPolicy>
struct Host {
    Entity a{}, b{};
    std::string name() const { return "transmute-test"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        World& w = sim.world();
        a = w.create();
        b = w.create();
        auto authorize = [](const World& world, const Command& c) {
            const auto* link = world.tryGetConst<Contact>(c.units.front());
            return c.player == 1 && link && link->peer == c.target;
        };
        sim.registerPersistentComponent<Contact>("test.contact");
        tx::registerActionBudget(sim);
        auto rights = SystemAccess::named("contact").read<Contact>();
        AIVERSE_TEST_CHECK(!tx::installBodies(sim, kLiveEditCommand, authorize, rights));
        AIVERSE_TEST_CHECK(tx::installBodies(sim, commandType, authorize, rights));
        AIVERSE_TEST_CHECK(!tx::installBodies(sim, commandType, authorize, rights));
        AIVERSE_TEST_CHECK(!tx::installBody(w, a, Config{0.0, 0.5}));
        AIVERSE_TEST_CHECK(!tx::installBody(w, a, Config{1.0, std::numeric_limits<double>::quiet_NaN()}));
        AIVERSE_TEST_CHECK(!w.has<tx::BodyProperties>(a));
        AIVERSE_TEST_CHECK(tx::installBody(w, a, Config{8, 1}));
        AIVERSE_TEST_CHECK(tx::installBody(w, b, Config{2, 0}));
        AIVERSE_TEST_CHECK(!tx::installBody(w, a, Config{7, 0}));
        w.add<Contact>(a, Contact{b});
        w.add<tx::ActionBudget>(a, tx::ActionBudget{9, 3, 0});
        sim.addSystem(SystemAccess::named("test.contact").stage("contacts")
            .read<tx::BodyProperties>().write<Contact>(), [](Simulation& current) {
                auto& world = current.world();
                world.eachExisting<Contact>([&](Entity e, Contact& sample) {
                    const auto* first = world.tryGetConst<tx::BodyProperties>(e);
                    const auto* second = world.tryGetConst<tx::BodyProperties>(sample.peer);
                    sample.impulse = first && second ? ContactPolicy::impulse(*first, *second) : Real{};
                });
            });
    }
    void applyCommand(Simulation&, const Command&) { AIVERSE_TEST_CHECK(false); }
    void hashState(Simulation&, Hasher&) {}
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
    int result(Simulation&) { return 0; }
};

template<class Policy>
uint64_t exercise(bool cow) {
    auto owner = std::make_unique<Host<Policy>>();
    auto* host = owner.get();
    SimConfig config{11, 20, 0, true};
    Simulation sim(config, std::move(owner));
    sim.setup(Json::object(), Json::object());
    World& w = sim.world();
    if (cow) w.enableCowSnapshots();
    using enum tx::BodyField;
    using enum tx::BodyAction;
    const auto a = host->a, b = host->b;
    auto read = [&](Entity e) { return *w.tryGetConst<tx::BodyProperties>(e); };
    auto credits = [&] { return w.tryGetConst<tx::ActionBudget>(a)->credits; };
    auto impulse = [&] { return w.tryGetConst<Contact>(a)->impulse; };
    const auto step = [&] { test::auditedLibraryStep(sim); };
    const auto transfer = tx::bodyCommand(commandType, 1, Mass, Transfer, {a, b, 3_fx, 1}, 2);
    const auto copy = tx::bodyCommand(commandType, 1, Restitution, Copy, {a, b, {}, 1}, 2);
    ByteWriter writer;
    writeCommand(writer, transfer);
    ByteReader reader(writer.buf.data(), writer.buf.size());
    AIVERSE_TEST_CHECK(readCommand(reader) == transfer && reader.ok() && reader.atEnd());
    ByteReader shortRead(writer.buf.data(), writer.buf.size() - 1);
    readCommand(shortRead);
    AIVERSE_TEST_CHECK(!shortRead.ok());
    auto denied = transfer;
    denied.player = 2;
    sim.submit(denied);
    auto invalid = transfer;
    invalid.args.pop_back();
    sim.submit(invalid);
    invalid = transfer;
    invalid.args[0] = 256;
    sim.submit(invalid);
    invalid = transfer;
    invalid.args[3] = -1;
    sim.submit(invalid);
    step();
    AIVERSE_TEST_CHECK(read(a).massKg == 8_fx && read(b).massKg == 2_fx);
    AIVERSE_TEST_CHECK(credits() == 9);
    const Real initial = impulse();
    sim.submit(transfer);
    sim.submit(copy);
    step();
    AIVERSE_TEST_CHECK(read(a).massKg == 5_fx && read(b).massKg == 5_fx);
    AIVERSE_TEST_CHECK(read(b).restitution == 1_fx && impulse() > initial);
    AIVERSE_TEST_CHECK(credits() == 3);
    const auto saved = sim.serialize();
    const auto hash = sim.checksum();
    AIVERSE_TEST_CHECK(!saved.empty());
    SimSnapshot snap;
    sim.saveState(snap);
    const auto finish = [&] {
        step();
        AIVERSE_TEST_CHECK(read(a).massKg == 5_fx && read(b).restitution == 1_fx);
        // Execute exactly at expiry. Cleanup must precede the new exchange.
        sim.submit(tx::bodyCommand(commandType, 1, Mass, Exchange, {a, b, {}, 2}));
        step();
        AIVERSE_TEST_CHECK(read(a).massKg == 2_fx && read(b).massKg == 8_fx);
        AIVERSE_TEST_CHECK(read(b).restitution == 0_fx);
        sim.submit(transfer);
        step();
        AIVERSE_TEST_CHECK(read(a).massKg == 2_fx && !tx::locked<tx::Mass>(w, a));
        AIVERSE_TEST_CHECK(credits() == 0);
        return sim.checksum();
    };
    const auto finalHash = finish();
    sim.loadState(snap);
    AIVERSE_TEST_CHECK(sim.checksum() == hash && finish() == finalHash);
    std::string error;
    AIVERSE_TEST_CHECK(sim.deserialize(saved, &error));
    AIVERSE_TEST_CHECK(sim.checksum() == hash && finish() == finalHash);
    AIVERSE_TEST_CHECK(!sim.deserialize(saved.substr(0, saved.size() - 3), &error));
    AIVERSE_TEST_CHECK(sim.checksum() == finalHash);

    Replay original, decoded;
    original.commands = sim.executedCommands();
    original.endTick = sim.tick();
    original.finalChecksum = finalHash;
    AIVERSE_TEST_CHECK(decoded.decode(original.encode(), &error) && decoded.playableHere());
    Simulation replay(config, std::make_unique<Host<Policy>>());
    replay.setup(Json::object(), Json::object());
    for (const auto& command : decoded.commands) replay.submit(command);
    while (replay.tick() < decoded.endTick) test::auditedLibraryStep(replay);
    AIVERSE_TEST_CHECK(replay.checksum() == decoded.finalChecksum);

    AIVERSE_TEST_CHECK(sim.deserialize(saved, &error));
    w.get<tx::Lease<tx::Mass>>(b).sequence++;
    const auto mismatched = sim.serialize();
    AIVERSE_TEST_CHECK(sim.deserialize(saved, &error));
    AIVERSE_TEST_CHECK(!mismatched.empty() && !sim.deserialize(mismatched, &error));
    AIVERSE_TEST_CHECK(sim.checksum() == hash);
    sim.submit(tx::bodyCommand(commandType, 1, Mass, Cancel, {a, b, {}, 1}));
    step();
    AIVERSE_TEST_CHECK(read(a).massKg == 8_fx && read(b).massKg == 2_fx);
    AIVERSE_TEST_CHECK(read(b).restitution == 1_fx);
    AIVERSE_TEST_CHECK(credits() == 3);
    w.destroy(a);
    const auto orphan = sim.serialize();
    AIVERSE_TEST_CHECK(sim.deserialize(orphan, &error));
    step();
    AIVERSE_TEST_CHECK(read(b).restitution == 0_fx);
    return finalHash;
}
} // namespace

int main() {
    AIVERSE_TEST_CHECK(exercise<PairContact>(false) == exercise<PairContact>(true));
    AIVERSE_TEST_CHECK(exercise<SpringContact>(false) == exercise<SpringContact>(true));
}
