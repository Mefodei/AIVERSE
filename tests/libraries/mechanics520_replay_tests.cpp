// A confirmed impact belongs to the world, even when a double replays the intent.
#include "aiverselib/mechanics/portals-rewind/ChronosEcs.h"
#include "engine/mechanics/EcsDamageSystems.h"
#include "engine/net/LockstepMode.h"
#include "engine/net/Protocol.h"
#include "engine/net/Rollback.h"
#include "tests/AlwaysCheck.h"
#include "tests/RuntimeAccess.h"
#include <iostream>

namespace aiverse::lib::mechanics {
// The host owns the HP save layout, just as in nexus_channels_tests.
void io(Archive& ar, HitPointsComponent& hp) { ar(hp.current, hp.maximum); }
}

namespace {
using namespace aiverse;
namespace m = lib::mechanics;
constexpr uint16_t strike = 44012;
struct Impact {
    Entity shooter{}, victim{};
    uint64_t event = 0;
    uint32_t shot = 0;
};
void io(Archive& ar, Impact& hit) { ar(hit.shooter, hit.victim, hit.event, hit.shot); }

struct Host {
    // Test-only observation. Dispatch never consults this counter.
    unsigned replayCalls = 0;
    std::string name() const { return "linked-impact"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        sim.registerPersistentComponent<Impact>("host.impact");
        sim.registerPersistentComponent<m::HitPointsComponent>("host.hp");
        sim.registerPersistentComponent<m::NexusDamageLink>("host.link");
        sim.registerPersistentResource<m::DamageQueue>("host.pending");
        sim.registerPersistentResource<m::NexusDamageCursor>("host.cursor");
        sim.world().setResource<m::DamageQueue>();
        sim.world().setResource<m::NexusDamageCursor>();
        auto access = m::nexusRouteAccess().read<Impact, m::ChronosClip>();
        sim.setCommandAccess(m::chronosCommandAccess().include(access));
        m::addChronosPlayback(sim, [this](Simulation& current, const Command& proposal) {
            ++replayCalls;
            AIVERSE_TEST_CHECK(deliver(current, proposal, true) == m::NexusDelivery::DuplicateOrStale);
        }, access);
        m::addDamageResolutionSystem(sim, "resolve", [](Simulation&, const m::DamageApplied&) {});
        m::addChronosCleanup(sim, [](Simulation&, Entity) {}, {});
    }

    static m::NexusDelivery deliver(Simulation& sim, const Command& c, bool playback) {
        auto& world = sim.world();
        if (c.type != strike || c.units.size() != 1 || c.tick != sim.tick() ||
            !c.player || c.param || c.flags || !c.args.empty()) return m::NexusDelivery::Rejected;
        const Entity unit = c.units.front();
        const auto* actor = world.tryGetConst<m::ChronosClip>(unit);
        const auto* hit = world.tryGetConst<Impact>(c.target);
        if (!actor || !hit || actor->player != c.player || hit->shooter != actor->source ||
            !world.alive(hit->shooter) || (playback ? actor->actor != unit : actor->source != unit))
            return m::NexusDelivery::Rejected;
        // Never derive event identity from the player, command sequence or shot number.
        return m::routeNexusDamage(world, {hit->victim, unit, hit->shot, 20}, hit->event, 4);
    }
    void applyCommand(Simulation& sim, const Command& c) {
        if (deliver(sim, c, false) == m::NexusDelivery::Queued)
            AIVERSE_TEST_CHECK(m::captureChronosAction(sim, c));
    }
    void hashState(Simulation&, Hasher&) {}
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
    int result(Simulation&) { return 0; }
};

uint64_t exercise(bool cow) {
    const SimConfig cfg{31, 20, 0, true};
    auto primary = std::make_unique<Host>(), peer = std::make_unique<Host>();
    auto* const primaryLog = primary.get();
    auto* const peerLog = peer.get();
    Simulation sim(cfg, std::move(primary)), joined(cfg, std::move(peer));
    for (auto* run : {&sim, &joined}) {
        run->setup(Json::object(), Json::object());
        run->world().enableCowSnapshots(cow);
        runtime_test::traceAccess(*run);
    }
    auto& w = sim.world();
    const auto source = w.create(), shield = w.create(), guard = w.create();
    const auto first = w.create(), next = w.create();
    AIVERSE_TEST_CHECK(m::beginChronosRecording(sim, source, 1));
    w.add<m::HitPointsComponent>(shield);
    w.add<m::HitPointsComponent>(guard);
    w.add<m::NexusDamageLink>(shield, m::NexusDamageLink{guard, 2500});
    // Two confirmed impacts from one shot, IDs beyond the 32-bit range.
    constexpr uint64_t id = (uint64_t{1} << 34) + 1;
    w.add<Impact>(first, Impact{source, shield, id, 7});
    w.add<Impact>(next, Impact{source, shield, id + 1, 7});
    auto send = [&](Simulation& run, Entity actor, Entity target, uint8_t player, uint32_t seq) {
        Command c;
        c.tick = run.tick();
        c.units = {actor};
        c.target = target;
        c.type = strike;
        c.player = player;
        c.seq = seq;
        run.submit(c);
    };
    auto verify = [&](Simulation& run, int hits) {
        const auto& world = run.world();
        AIVERSE_TEST_CHECK(world.tryGetConst<m::HitPointsComponent>(shield)->current == 100 - 15 * hits);
        AIVERSE_TEST_CHECK(world.tryGetConst<m::HitPointsComponent>(guard)->current == 100 - 5 * hits);
        AIVERSE_TEST_CHECK(world.resourceConst<m::DamageQueue>()->pending.empty());
        AIVERSE_TEST_CHECK(world.resourceConst<m::NexusDamageCursor>()->lastEventId == id + hits - 1);
        AIVERSE_TEST_CHECK(run.accessViolations().empty());
    };
    send(sim, source, first, 1, 1);
    sim.step();
    verify(sim, 1);
    const Entity copy = m::spawnChronosDouble(sim, source, 1, 1);
    AIVERSE_TEST_CHECK(w.alive(copy));
    SimSnapshot before;
    sim.saveState(before);
    const auto bytes = sim.serialize();
    AIVERSE_TEST_CHECK(!bytes.empty() && joined.deserialize(bytes));
    AIVERSE_TEST_CHECK(sim.checksum() == joined.checksum());
    auto resume = [&](Simulation& run, const Host& log) {
        const auto callsBefore = log.replayCalls;
        // A live command may not impersonate a double or use another player's clip.
        send(run, copy, next, 1, 2);
        send(run, source, next, 2, 1);
        run.step();
        verify(run, 1);
        AIVERSE_TEST_CHECK(log.replayCalls == callsBefore + 1);
        AIVERSE_TEST_CHECK(!run.world().alive(copy));
        const auto afterPlayback = run.checksum();
        send(run, source, first, 1, 3);
        send(run, source, next, 1, 4);
        run.step();
        verify(run, 2);
        runtime_test::checkAccess(run, {"chronos.playback", "resolve", "chronos.cleanup"});
        return std::pair{afterPlayback, run.checksum()};
    };
    const auto expected = resume(sim, *primaryLog);
    AIVERSE_TEST_CHECK(resume(joined, *peerLog) == expected);
    sim.loadState(before);
    AIVERSE_TEST_CHECK(resume(sim, *primaryLog) == expected);
    if (net::lockstepSupported()) {
        // Resume at tick 1 with a live double. The remote confirmation arrives
        // after prediction has already removed it. A rollback must recreate it.
        Simulation remote(cfg, std::make_unique<Host>());
        remote.setup(Json::object(), Json::object());
        AIVERSE_TEST_CHECK(remote.deserialize(bytes));
        runtime_test::traceAccess(remote);
        const auto start = remote.tick();
        std::vector<Command> history;
        for (const auto& cmd : sim.executedCommands())
            if (cmd.tick >= start) history.push_back(cmd);
        AIVERSE_TEST_CHECK(history.size() == 4);
        net::SessionConfig config;
        config.incrementalWorldSnapshots = cow;
        const auto ignore = [](auto, const auto&) {};
        net::RollbackSession peerSession(remote, config, {2}, ignore, ignore);
        auto [server, client] = net::makeLoopbackPair({120, 10, 31});
        const auto message = net::encode(net::TickBatchMsg{sim.tick(), start, 2, history});
        server->send(message);
        server->send(message);
        client->update(100);
        net::Bytes packet;
        AIVERSE_TEST_CHECK(!client->recv(packet));
        AIVERSE_TEST_CHECK(peerSession.update(.10, 100) == 2);
        verify(remote, 1);
        AIVERSE_TEST_CHECK(!remote.world().alive(copy));
        client->update(135);
        for (int i = 0; i < 2; ++i) {
            AIVERSE_TEST_CHECK(client->recv(packet));
            ByteReader reader(packet.data(), packet.size());
            net::TickBatchMsg batch;
            AIVERSE_TEST_CHECK(net::Msg(reader.u8()) == net::Msg::TickBatch &&
                               net::decode(reader, batch) && reader.atEnd());
            peerSession.confirm(batch.first, batch.count, batch.commands);
            AIVERSE_TEST_CHECK(peerSession.update(0., 135) == 0);
            AIVERSE_TEST_CHECK(!peerSession.broken() && peerSession.confirmedNext() == sim.tick());
            AIVERSE_TEST_CHECK(peerSession.stats().rollbacks == 1 && peerSession.stats().resimulatedTicks == 2);
            verify(remote, 2);
            AIVERSE_TEST_CHECK(remote.checksum() == expected.second);
        }
        runtime_test::checkAccess(remote, {"chronos.playback", "resolve", "chronos.cleanup"});
        std::cout << "PASS delayed TickBatch, two corrected ticks and duplicate history, COW=" << cow << '\n';
    }
    return expected.second;
}
} // namespace

int main() {
    const auto checksum = exercise(false);
    AIVERSE_TEST_CHECK(exercise(true) == checksum);
    std::cout << "PASS CHRONOS + NEXUS, authorization, duplicate delivery, next impact, byte restore, rollback and COW\n";
}
