#include "engine/net/replica/EcsEntities.h"
#include "tests/replica/ReplicaTest.h"
#include <limits>

namespace rt {

TEST(entity_interest_policy_position_overrides_and_reentry) {
    Schema schema;
    auto cls = EcsEntities::define(schema);
    ServerOptions opt;
    opt.snapshotRate = 60;
    Server server(schema, opt);
    auto [a, b] = makeLoopbackPair({});
    auto slot = server.attach(std::move(a));
    Client client(schema, std::move(b));
    uint64_t now = 1000;
    auto run = [&](int frames = 12) {
        while (frames--) {
            now += 20;
            server.poll(now);
            server.tick();
            server.broadcast(now);
            client.poll(now);
        }
    };
    server.setViewer(slot, {0, 0, 0});
    auto id = server.create(cls);
    auto global = server.create(cls);
    server.set(id, EcsEntities::Position, vec(900, 0, 0));
    std::string fields(180, 'a');
    server.set(id, EcsEntities::Fields, sval(fields));
    CHECK(!server.setInterest(id, 1, 1)); // no class position
    CHECK(server.setInterest(id, 1024, 10, EcsEntities::Position));
    run();
    CHECK(client.exists(id) && client.exists(global));
    CHECK(client.latest(id, EcsEntities::Fields).s == fields);

    // Shrink without moving either side. A reliable patch cannot escape before the next snapshot.
    auto bytes = server.stats().reliableBytes;
    CHECK(server.setInterest(id, 0.1f, 0.1f));
    fields[5] = 'b';
    server.set(id, EcsEntities::Fields, sval(fields));
    run(1);
    CHECK(server.stats().reliableBytes == bytes);
    CHECK(server.setInterest(id, 0, 1));
    run();
    CHECK(client.exists(id) && client.latest(id, EcsEntities::Fields).s == fields);
    CHECK(server.setInterest(id, 0.1f, 1));
    run();
    CHECK(!client.exists(id) && client.exists(global));
    fields[6] = 'c';
    server.set(id, EcsEntities::Fields, sval(fields));
    server.setViewer(slot, {899.8f, 0, 0});
    run();
    CHECK(!client.exists(id));
    server.setViewer(slot, {899.95f, 0, 0}); // below class-level movement tolerance
    run();
    CHECK(client.exists(id) && client.latest(id, EcsEntities::Fields).s == fields);

    const FieldUpdate moved[] = {{EcsEntities::Position, vec(901, 0, 0)}};
    server.setFields(id, moved);
    run();
    CHECK(!client.exists(id));
    server.setOwner(id, slot);
    run();
    CHECK(client.exists(id));
    server.setVisibleTo(id, slot, false);
    run();
    CHECK(!client.exists(id));
    server.resetVisibility(id, slot);
    run();
    CHECK(client.exists(id));
    server.setOwner(id, 0);
    run();
    CHECK(!client.exists(id));
    server.setVisibleTo(id, slot, true);
    run();
    CHECK(client.exists(id));
    server.resetVisibility(id);
    run();
    CHECK(!client.exists(id));
    server.set(id, EcsEntities::Position, vec(900, 0, 0));
    run();
    CHECK(client.exists(id));
}

TEST(object_interest_validation_and_reuse) {
    LoopWorld w;
    auto& s = w.server;
    auto id = s.create(w.game.player);
    s.set(id, w.game.pPos, vec(100, 0, 0));
    CHECK(s.setInterest(id, 0, 1));
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(!s.setInterest(id, nan, 1));
    CHECK(!s.setInterest(id, -1, 1));
    CHECK(!s.setInterest(id, 0.09f, 1));
    CHECK(!s.setInterest(id, 1025, 1));
    CHECK(!s.setInterest(id, 1, nan));
    CHECK(!s.setInterest(id, 1, 0));
    CHECK(!s.setInterest(id, 1, 11));
    CHECK(!s.setInterest(id, 1, 1, -2));
    CHECK(!s.setInterest(id, 1, 1, w.game.pRot));
    CHECK(!s.setInterest(id, 1, 1, 99));
    auto& c = w.add();
    s.setViewer(1, {0, 0, 0});
    w.run(15);
    CHECK(c.exists(id));
    s.destroy(id);
    CHECK(!s.setInterest(id, 1, 1));
    w.run(30);
    auto next = s.create(w.game.player);
    CHECK(next == id);
    s.set(next, w.game.pPos, vec(100, 0, 0));
    w.run(15);
    CHECK(!c.exists(next));
    CHECK(s.setInterest(next, 101, 2));
    w.run(15);
    CHECK(c.exists(next));
}

TEST(object_interest_absolute_priority_under_snapshot_cap) {
    ServerOptions opt;
    opt.maxSnapshotBytes = 64;
    LoopWorld w(opt);
    auto& c = w.add();
    w.server.setViewer(1, {0, 0, 0});
    w.run(10);
    // Multiplying by the class priority (4) would rank the players ahead of the prop.
    auto first = w.server.create(w.game.player);
    CHECK(w.server.setInterest(first, 0, 3));
    for (int i = 0; i < 30; ++i)
        CHECK(w.server.setInterest(w.server.create(w.game.player), 0, 3));
    auto last = w.server.create(w.game.prop);
    CHECK(w.server.setInterest(last, 0, 10));
    for (int i = 0; i < 10 && !c.exists(first) && !c.exists(last); ++i) w.frame();
    CHECK(c.exists(last) && w.server.stats().starved > 0);
    w.run(180);
    CHECK(c.exists(first));
}

} // namespace rt
