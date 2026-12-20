#include "engine/game/GameCore.h"
#include "engine/game/TransmuteMap.h"
#include "engine/mechanics/EcsTransmuteHost.h"
#include "tests/AlwaysCheck.h"
#include "examples/native/transmute/TransmuteIntent.h"
#include <aiverselib/BehaviorData.h>
#include "engine/net/LockstepMode.h"
#include "engine/net/Protocol.h"
#include "engine/net/Rollback.h"
#include <future>
#include <iostream>

using namespace aiverse;
namespace tx = lib::mechanics::transmute;
namespace g = game;

// Run the same history on a predicted peer and a late joiner. The network
// transport stays on its owner thread. Separate worlds may advance in parallel.
static void checkNetwork(const Json& rules, const Json& map, const Command& transfer) {
    if (!net::lockstepSupported()) return;
    auto create = [&] {
        auto sim = std::make_unique<Simulation>(SimConfig{29,20,0,true}, std::make_unique<g::GameCore>());
        sim->setup(rules, map);
        return sim;
    };
    auto [client, server] = net::makeLoopbackPair({15, 5, 29});
    auto sender = create();
    net::SessionConfig cfg;
    cfg.inputDelay = 1;
    cfg.incrementalWorldSnapshots = true;
    const auto ignoreHash = [](uint32_t, uint64_t) {};
    net::RollbackSession local(*sender, cfg, {1}, [&](uint32_t tick, const std::vector<Command>& commands) {
        client->send(net::encode(net::InputFrameMsg{tick, commands}));
    }, ignoreHash);
    AIVERSE_TEST_CHECK(sender->submit(transfer) == 1);
    AIVERSE_TEST_CHECK(local.update(.05, 0) == 1);
    net::Bytes bytes;
    AIVERSE_TEST_CHECK(!server->recv(bytes));
    server->update(21);
    AIVERSE_TEST_CHECK(server->recv(bytes));
    net::InputFrameMsg frame;
    ByteReader input(bytes.data(), bytes.size());
    AIVERSE_TEST_CHECK(net::Msg(input.u8()) == net::Msg::InputFrame && net::decode(input, frame));
    AIVERSE_TEST_CHECK(frame.tick == 1 && frame.commands.size() == 1);
    server->send(net::encode(net::TickBatchMsg{2, 0, 2, frame.commands}));
    client->update(42);
    AIVERSE_TEST_CHECK(client->recv(bytes));
    ByteReader reply(bytes.data(), bytes.size());
    net::TickBatchMsg batch;
    AIVERSE_TEST_CHECK(net::Msg(reply.u8()) == net::Msg::TickBatch && net::decode(reply, batch));
    local.confirm(batch.first, batch.count, batch.commands);
    AIVERSE_TEST_CHECK(local.update(.05, 50) == 1);
    const auto source = transfer.units.front();
    const auto target = transfer.target;
    const auto check = [&](const Simulation& sim, bool active) {
        const auto& w = sim.world();
        AIVERSE_TEST_CHECK(w.tryGetConst<tx::BodyProperties>(source)->massKg == (active ? 6_fx : 9_fx));
        AIVERSE_TEST_CHECK(w.tryGetConst<tx::BodyProperties>(target)->massKg == (active ? 4_fx : 1_fx));
        AIVERSE_TEST_CHECK(w.tryGetConst<tx::ActionBudget>(source)->credits == 2);
    };
    check(*sender, true);
    const auto activeHash = sender->checksum();
    local.confirm(2, 2, {});
    AIVERSE_TEST_CHECK(local.update(.10, 150) == 2);
    check(*sender, false);
    const auto expiredHash = sender->checksum();

    auto replay = [&](bool late) {
        auto sim = create();
        auto noInput = [](uint32_t, const std::vector<Command>&) {};
        // A spectator waits for history. Only the player predicts unconfirmed ticks.
        std::vector<uint8_t> slots;
        if (late) slots.push_back(2);
        net::RollbackSession peer(*sim, cfg, slots, noInput, ignoreHash);
        if (late) {
            AIVERSE_TEST_CHECK(peer.update(.10, 100) == 2);
            AIVERSE_TEST_CHECK(sim->world().tryGetConst<tx::ActionBudget>(source)->credits == 4);
        }
        peer.confirm(batch.first, batch.count, batch.commands);
        peer.confirm(batch.first, batch.count, batch.commands); // resume delivered history twice
        peer.update(late ? 0. : .10, 120);
        AIVERSE_TEST_CHECK(!peer.broken() && peer.stats().rollbacks == (late ? 1u : 0u));
        check(*sim, true);
        AIVERSE_TEST_CHECK(sim->checksum() == activeHash);
        peer.confirm(2, 2, {});
        AIVERSE_TEST_CHECK(peer.update(.10, 220) == 2);
        check(*sim, false);
        AIVERSE_TEST_CHECK(sim->checksum() == expiredHash);
    };
    auto prediction = std::async(std::launch::async, replay, true);
    replay(false);
    prediction.get();
    std::cout << "PASS TRANSMUTE loopback, delayed correction, concurrent resume and duplicate history\n";
}

int main(int argc, char** argv) {
    AIVERSE_TEST_CHECK(argc == 3);
    const std::string root = argv[1];
    const auto rules = Json::parseFile(root + "/rules.json");
    auto map = Json::parseFile(root + "/maps/valley.json");
    const auto make = [&] {
        auto sim = std::make_unique<Simulation>(SimConfig{29,20,0,true}, std::make_unique<g::GameCore>());
        sim->setup(rules, map);
        return sim;
    };
    auto legacy = make();
    for (const auto& schema : legacy->persistentSchemas())
        AIVERSE_TEST_CHECK(!schema.id.starts_with("transmute."));
    const auto place = [&](size_t index, const char* json) {
        map.member("entities").at(index).member("components").set("TransmuteBody", Json::parse(json));
    };
    place(2, R"({"massKg":9,"send":true,"credits":4,"cost":2,"maxDurationTicks":2,"restitution":1,"allowCopy":true})");
    place(3, R"({"massKg":1,"receive":true,"allowCopy":true})");
    place(1, R"({"massKg":2,"receive":true})");
    auto sim = make();
    auto& w = sim->world();
    w.enableCowSnapshots(true);
    sim->setAccessAudit(true);
    sim->setAccessDiscovery(true);
    const auto step = [&] {
        sim->step();
        AIVERSE_TEST_CHECK(sim->accessViolations().empty());
        auto check = [&](const SystemAccess& access) {
            const auto& actual = sim->discoveredAccess().at(access.name);
            AIVERSE_TEST_CHECK(actual.declared && actual.runs);
            for (auto id : actual.reads) AIVERSE_TEST_CHECK(access.mayRead(id));
            for (auto id : actual.writes) AIVERSE_TEST_CHECK(access.mayWrite(id));
            for (auto id : actual.resourceReads)
                AIVERSE_TEST_CHECK(access.mayWriteResource(id) || SystemAccess::contains(access.resourceReads, id));
            for (auto id : actual.resourceWrites) AIVERSE_TEST_CHECK(access.mayWriteResource(id));
        };
        check(*sim->commandAccess());
        bool registered = false;
        for (size_t i = 0; i < sim->systemCount(); ++i)
            if (sim->systemAccess(i).name == "transmute.return") {
                check(sim->systemAccess(i));
                registered = true;
            }
        AIVERSE_TEST_CHECK(registered);
    };
    const auto ids = g::mapPlaced(w);
    const auto a = ids.at(2), b = ids.at(3);
    const auto mass = [&](Entity e) { return w.tryGetConst<tx::BodyProperties>(e)->massKg; };
    using enum tx::BodyField;
    using enum tx::BodyAction;
    const auto graph = lib::readAiPlanning(Json::parseFile(argv[2]));
    const auto& tree = graph.definitions.at(0);
    using transmute_example::propose;
    AIVERSE_TEST_CHECK(!propose(tree, false, 1, {a, b, 3_fx, 1}, 2));
    const auto proposal = propose(tree, true, 1, {a, b, 3_fx, 1}, 2);
    AIVERSE_TEST_CHECK(proposal);
    const auto move = *proposal;
    checkNetwork(rules, map, move);
    const auto credits = [&] { return w.tryGetConst<tx::ActionBudget>(a)->credits; };
    auto invalid = move;
    invalid.args[3] = 0;
    sim->submit(invalid);
    invalid.args[3] = 3;
    sim->submit(invalid);
    invalid = move;
    invalid.player = 2;
    sim->submit(invalid);
    invalid = move;
    invalid.target = ids.at(1);
    sim->submit(invalid);
    invalid = move;
    invalid.args[2] = INT64_MAX;
    sim->submit(invalid);
    step();
    AIVERSE_TEST_CHECK(mass(a) == 9_fx && mass(b) == 1_fx && mass(ids.at(1)) == 2_fx);
    AIVERSE_TEST_CHECK(credits() == 4);
    sim->submit(move);
    sim->submit(tx::bodyCommand(g::kCmdTransmute, 1, Restitution, Copy, {a, b, {}, 1}, 2));
    step();
    AIVERSE_TEST_CHECK(mass(a) == 6_fx && mass(b) == 4_fx);
    AIVERSE_TEST_CHECK(w.tryGetConst<tx::BodyProperties>(b)->restitution == 1_fx);
    AIVERSE_TEST_CHECK(credits() == 0);
    const auto bytes = sim->serialize();
    auto peer = make();
    std::string error;
    if (!peer->deserialize(bytes, &error)) throw std::runtime_error(error);
    AIVERSE_TEST_CHECK(sim->checksum() == peer->checksum());
    for (int i = 0; i < 3; ++i) {
        if (i == 2) { sim->submit(move); peer->submit(move); }
        step();
        peer->step();
        AIVERSE_TEST_CHECK(sim->checksum() == peer->checksum());
        AIVERSE_TEST_CHECK(mass(a) == (i == 0 ? 6_fx : 9_fx));
    }
    AIVERSE_TEST_CHECK(mass(b) == 1_fx && w.tryGetConst<tx::BodyProperties>(b)->restitution == Real{});
    auto unpaid = move;
    unpaid.args[2] = 2;
    sim->submit(unpaid);
    step();
    AIVERSE_TEST_CHECK(credits() == 0 && mass(a) == 9_fx && mass(b) == 1_fx);
    place(3, R"({"massKg":1,"minMassKg":2})");
    bool rejected = false;
    try { make(); } catch (const std::runtime_error& ex) {
        rejected = std::string(ex.what()).find("TransmuteBody") != std::string::npos;
    }
    AIVERSE_TEST_CHECK(rejected);
    std::cout << "PASS TRANSMUTE GameCore ownership, sequences, restore, expiry and legacy maps\n";
}
