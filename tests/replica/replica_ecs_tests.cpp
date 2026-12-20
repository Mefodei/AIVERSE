#include "engine/net/replica/EcsReplica.h"
#include "tests/replica/ReplicaTest.h"

namespace rt {

TEST(ecs_private_projection_leases_and_reconnect) {
    struct Inventory { int hp; Bytes items; };
    World world;
    LoopWorld w;
    Client& a = w.add();
    Client& b = w.add();
    w.run(15);
    CHECK(w.allReady());
    constexpr uint16_t channel = 121;
    EcsReplica bridge(w.server, world, channel);
    EcsReplicaCache first, second;
    Bytes oldGrant;
    int aMessages = 0, bMessages = 0;
    a.onMessage = [&](uint16_t ch, const Bytes& msg) {
        CHECK(ch == channel);
        if (!aMessages++) oldGrant = msg;
        CHECK(first.receive(msg));
    };
    b.onMessage = [&](uint16_t ch, const Bytes& msg) {
        CHECK(ch == channel);
        ++bMessages;
        CHECK(second.receive(msg));
    };
    auto e = world.create();
    world.add<Inventory>(e, Inventory{87, {6, 9}});
    auto id = bridge.bind(e, w.game.player);
    CHECK(id && !bridge.bind(e, w.game.player));
    w.server.setViewer(a.slot(), {0,0,0});
    w.server.setViewer(b.slot(), {0,0,0});
    CHECK(!bridge.publishOwner(e, {99})); // slot zero must never mean broadcast
    CHECK(bridge.setOwner(e, a.slot()));
    const auto& state = world.get<Inventory>(e);
    FieldUpdate values[] = {{w.game.pHp, ival(state.hp)}};
    CHECK(bridge.publish(e, values));
    CHECK(bridge.publishOwner(e, state.items));
    w.run(15);
    CHECK(a.latest(id,w.game.pHp).i == 87 && b.latest(id,w.game.pHp).i == 87);
    auto old = bridge.lease(e);
    CHECK(first.get(id) && first.get(id)->payload == state.items && first.get(id)->lease == old);
    CHECK(!second.get(id) && aMessages == 1 && bMessages == 0);
    CHECK(bridge.accepts(e, a.slot(), old) && !bridge.accepts(e, b.slot(), old));
    CHECK(bridge.setOwner(e, b.slot()));
    auto current = bridge.lease(e);
    CHECK(!bridge.accepts(e, a.slot(), old) && !bridge.accepts(e, b.slot(), old));
    CHECK(bridge.publishOwner(e, {42}));
    w.run(10);
    CHECK(aMessages == 2 && bMessages == 1 && !first.get(id));
    CHECK(!first.receive(oldGrant) && !first.receive({1,2}) && !first.get(id));
    CHECK(second.get(id) && second.get(id)->payload == Bytes{42});
    uint8_t slot = b.slot();
    w.server.setVisibleTo(id, slot, false);
    CHECK(!bridge.publishOwner(e, {43}) && !bridge.accepts(e, slot, current));
    w.run(10);
    CHECK(!second.get(id) && bMessages == 2);
    w.server.resetVisibility(id, slot);
    CHECK(!bridge.accepts(e, slot, current));
    CHECK(bridge.publishOwner(e, {44}));
    w.run(10);
    auto beforeDrop = bridge.lease(e);
    w.server.setVisibleTo(id, slot, true);
    w.server.kick(slot);
    second.clear();
    auto& rejoined = w.add();
    rejoined.onMessage = [&](uint16_t ch, const Bytes& msg) {
        CHECK(ch == channel && second.receive(msg));
    };
    w.run(12);
    CHECK(rejoined.slot() == slot && !rejoined.exists(id) && !second.get(id));
    CHECK(!bridge.accepts(e, slot, beforeDrop) && !bridge.publishOwner(e, {45}));
    CHECK(bridge.setOwner(e, slot) && bridge.publishOwner(e, {46}));
    w.run(10);
    CHECK(second.get(id) && second.get(id)->payload == Bytes{46});
    CHECK(!bridge.accepts(e, slot, beforeDrop) && bridge.accepts(e, slot, bridge.lease(e)));
    world.destroy(e);
    auto replacement = world.create();
    CHECK(replacement.index == e.index && !bridge.object(e) && !bridge.object(replacement));
    CHECK(!bridge.publish(e, values) && !bridge.publishOwner(e, {47}));
    bridge.prune();
    w.run(10);
    CHECK(!w.server.exists(id) && !second.get(id));
}

TEST(ecs_external_destroy_and_object_reuse) {
    World world;
    LoopWorld w;
    EcsReplica bridge(w.server, world, 42);
    auto e = world.create();
    auto id = w.server.create(w.game.player);
    CHECK(bridge.attach(e, id));
    w.server.destroy(id);
    auto fresh = w.server.create(w.game.prop);
    CHECK(fresh == id && !bridge.object(e));
    CHECK(bridge.unbind(e) && w.server.exists(fresh));
}

TEST(visibility_revokes_reliable_fields_before_flush_and_resumes_before_ack) {
    ServerOptions so;
    so.snapshotRate = 60;
    LoopWorld w(so);
    auto& c = w.add();
    auto id = w.server.create(w.game.player);
    w.server.setOwner(id, 1);
    w.server.set(id, w.game.pName, sval("public"));
    w.run(30);
    CHECK(c.exists(id));
    int received = 0;
    c.onReliableChange = [&](ObjectId o, int f) {
        if (o == id && f == w.game.pName) ++received;
    };
    w.server.setVisibleTo(id, 1, false);
    w.server.set(id, w.game.pName, sval("hidden"));
    w.frame();
    CHECK(received == 0);
    w.server.set(id, w.game.pName, sval(""));
    w.server.broadcast(w.now); // removal still awaiting acknowledgement
    c.poll(w.now);
    CHECK(received == 0);
    w.server.resetVisibility(id, 1);
    w.run(12);
    CHECK(c.exists(id) && c.latest(id, w.game.pName).s.empty() && received == 1);
}

} // namespace rt
