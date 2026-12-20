#include "tests/replica/ReplicaTest.h"

namespace rt {

TEST(peer_snapshot_cap_splits_large_removal_batches) {
    ServerOptions opt;
    opt.maxSnapshotBytes = 512;
    opt.bytesPerSecond = 256000;
    LoopWorld w(opt);
    auto& client = w.add();
    w.server.setViewer(1, {0,0,0});
    std::vector<ObjectId> objects;
    for (int i=0; i<900; ++i) objects.push_back(w.server.create(w.game.prop));
    auto runBounded = [&](int frames) {
        uint64_t peak = 0;
        for (int i=0; i<frames; ++i) {
            const auto prior = w.server.stats().snapshotBytes;
            w.frame();
            peak = std::max(peak, w.server.stats().snapshotBytes-prior);
        }
        CHECK(peak > 0 && peak <= uint64_t(opt.maxSnapshotBytes));
    };
    runBounded(180);
    CHECK(client.objects().size()==objects.size());
    for (auto id : objects) w.server.setVisibleTo(id,1,false);
    runBounded(30);
    CHECK(client.objects().empty());
    for (auto id : objects) w.server.resetVisibility(id,1);
    runBounded(180);
    CHECK(client.objects().size()==objects.size());
}

TEST(peer_snapshot_budget_isolated_and_live_stats_match_server) {
    ServerOptions opt;
    opt.bytesPerSecond = 256000;
    LoopWorld w(opt);
    auto& s = w.server;
    auto& slow = w.add();
    auto& fast = w.add();
    s.setViewer(1, {0, 0, 0});
    s.setViewer(2, {0, 0, 0});
    w.run(15);
    auto read = [&](uint8_t slot) {
        auto stats = s.peerStats(slot);
        CHECK(stats.has_value());
        return stats.value_or(PeerStats{});
    };
    auto initial = read(1);
    auto other = read(2);
    CHECK(initial.bytesPerSecond == opt.bytesPerSecond && initial.snapshots > 0);
    CHECK(initial.relevant == 0 && initial.reliableBytes > 0);
    CHECK(s.setPeerBudget(1, 10000000));
    CHECK(read(1).bytesPerSecond == 10000000);
    CHECK(s.setPeerBudget(1, 4096));
    for (int bad : {-1, 1, 4095, 10000001}) CHECK(!s.setPeerBudget(1, bad));
    CHECK(read(1).bytesPerSecond == 4096 && read(2).bytesPerSecond == opt.bytesPerSecond);

    s.send(1, 42, {5, 4, 3});
    CHECK(read(1).reliableBytes > initial.reliableBytes && read(2).reliableBytes == other.reliableBytes);
    ObjectId last = 0;
    for (int i = 0; i < 300; ++i) last = s.create(w.game.prop);
    w.run(15);
    auto a = read(1), b = read(2);
    CHECK(a.relevant == 300 && b.relevant == 300);
    CHECK(a.starved > 0 && b.starved == 0);
    CHECK(a.snapshotBytes - initial.snapshotBytes < b.snapshotBytes - other.snapshotBytes);
    CHECK(!slow.exists(last) && fast.exists(last));
    CHECK(a.snapshots + b.snapshots == s.stats().snapshots);
    CHECK(a.snapshotBytes + b.snapshotBytes == s.stats().snapshotBytes);
    CHECK(a.reliableBytes + b.reliableBytes == s.stats().reliableBytes);
    CHECK(a.starved + b.starved == s.stats().starved);
    CHECK(s.stats().relevant > a.relevant + b.relevant);

    CHECK(s.setPeerBudget(1, 0));
    CHECK(read(1).bytesPerSecond == opt.bytesPerSecond);
    s.setViewer(2, {0, 0, 500});
    w.run(15);
    CHECK(slow.exists(last) && !fast.exists(last));
    CHECK(read(1).relevant == 300 && read(2).relevant == 0);
    CHECK(read(1).starved == a.starved);
}

TEST(peer_budget_and_counters_are_scoped_to_welcomed_connection) {
    ServerOptions opt;
    opt.bytesPerSecond = 32000;
    LoopWorld w(opt);
    auto& s = w.server;
    CHECK(!s.peerStats(0) && !s.setPeerBudget(0, 4096));
    CHECK(!s.peerStats(255) && !s.setPeerBudget(255, 0));
    int joins = 0;
    uint64_t welcomeBytes = 0;
    s.onJoin = [&](uint8_t slot) {
        ++joins;
        auto stats = s.peerStats(slot);
        CHECK(slot == 1 && stats.has_value());
        if (!stats) return;
        CHECK(stats->snapshots == 0 && stats->snapshotBytes == 0);
        CHECK(stats->starved == 0 && stats->relevant == 0);
        CHECK(stats->bytesPerSecond == opt.bytesPerSecond);
        if (joins == 1) {
            welcomeBytes = stats->reliableBytes;
            CHECK(s.setPeerBudget(slot, 4096));
        } else {
            CHECK(stats->reliableBytes == welcomeBytes);
            s.kick(slot); // closing inside poll, before the slot is released
            CHECK(!s.peerStats(slot) && !s.setPeerBudget(slot, 4096));
        }
    };
    w.add();
    CHECK(!s.peerStats(1) && !s.setPeerBudget(1, 4096));
    s.setViewer(1, {0, 0, 0});
    for (int i = 0; i < 60; ++i) s.create(w.game.player);
    w.run(10);
    auto previous = s.peerStats(1).value_or(PeerStats{});
    CHECK(previous.bytesPerSecond == 4096 && previous.relevant == 60);
    CHECK(previous.starved > 0 && previous.snapshotBytes > 0);
    s.send(1, 7, {1});
    CHECK(s.peerStats(1).value_or(PeerStats{}).reliableBytes > welcomeBytes);
    s.kick(1);
    CHECK(!s.peerStats(1) && !s.setPeerBudget(1, 0));
    w.add();
    w.run(10);
    CHECK(joins == 2 && !s.peerStats(1));
}

} // namespace rt
