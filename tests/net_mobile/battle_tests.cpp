// Tests for battle networking (docs/battle-net.md): crypto + tickets, the secure UDP transport over
// the simulated mobile network (loss, jitter, NAT rebinding, replays), hero input, hosted battles
// (allocation, seating, payload, results consensus, desync, suspend/resume) and the control plane.
#include "engine/platform/TemplatesDir.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include "apps/battle/BattleLoad.h"
#include "apps/battle/HeroDuel.h"
#include "apps/battle/UnitBattle.h"
#include "engine/game/GameCore.h"
#include "engine/game/DirectControl.h"
#include "engine/net/BattleJoin.h"
#include "engine/net/HeroInput.h"
#include "engine/net/Conn.h"
#include "engine/net/MatchTicket.h"
#include "engine/net/NetClient.h"
#include "engine/net/SecureUdp.h"
#include "engine/net/SimNet.h"
#include "engine/net/Smoothing.h"
#include "engine/net/server/BattleControl.h"

using namespace aiverse;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
static std::vector<std::pair<const char*, std::function<void()>>>& registry() { static std::vector<std::pair<const char*, std::function<void()>>> r; return r; }
struct Reg { Reg(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); } };
#define TEST(name) static void name(); static Reg reg_##name(#name, name); static void name()

static const uint64_t kUnix = 1'800'000'000'000ull;

static net::TicketClaims claims(uint64_t match, const std::string& player, uint8_t slot, const std::string& compat = "1.0|protocol:3|map:x") {
    net::TicketClaims c;
    c.matchId = match; c.playerId = player; c.slot = slot; c.compatHash = net::compatibilityHash(compat); c.expiresAtMs = kUnix + 600000;
    return c;
}

// ---------------- crypto + tickets
TEST(crypto_aead_detects_tampering) {
    net::Key k = net::randomKey(), other = net::randomKey();
    net::Nonce n{}; n[0] = 7;
    const uint8_t ad[3] = {1, 2, 3};
    const std::string text = "attack at dawn";
    auto sealed = net::aeadSeal(k, n, ad, 3, reinterpret_cast<const uint8_t*>(text.data()), text.size());
    net::Bytes plain;
    CHECK(net::aeadOpen(k, n, ad, 3, sealed.data(), sealed.size(), plain) && std::string(plain.begin(), plain.end()) == text);
    auto bad = sealed; bad[2] ^= 1;
    CHECK(!net::aeadOpen(k, n, ad, 3, bad.data(), bad.size(), plain));
    CHECK(!net::aeadOpen(other, n, ad, 3, sealed.data(), sealed.size(), plain));
    const uint8_t ad2[3] = {1, 2, 4};
    CHECK(!net::aeadOpen(k, n, ad2, 3, sealed.data(), sealed.size(), plain));
    CHECK(net::toHexString(k.data(), 32).size() == 64 && net::keyFromHex(net::toHexString(k.data(), 32)) == k);
}

TEST(ticket_opens_only_with_the_server_key_and_in_time) {
    net::Key key = net::randomKey();
    auto t = net::issueTicket(key, claims(42, "alice", 2), "10.0.0.1:27017");
    auto c = net::openTicket(key, t.sealed, kUnix);
    CHECK(c && c->matchId == 42 && c->playerId == "alice" && c->slot == 2 && c->c2s == t.claims.c2s && c->s2c == t.claims.s2c);
    CHECK(!net::openTicket(key, t.sealed, kUnix + 600000));                // expired
    CHECK(!net::openTicket(net::randomKey(), t.sealed, kUnix));            // another server's key
    auto forged = t.sealed; forged[8] ^= 1;                                 // match id in the public header
    CHECK(!net::openTicket(key, forged, kUnix));
    auto back = net::ClientTicket::decode(t.encode());
    CHECK(back && back->server == "10.0.0.1:27017" && back->sealed == t.sealed && back->claims.c2s == t.claims.c2s && back->claims.playerId == "alice");
    CHECK(!net::ClientTicket::decode("aivt1.zz"));
    CHECK(net::compatibilityKey("1.2.3", 14, "square") == "1.2.3|protocol:14|map:square");
    CHECK(net::compatibilityHash("a") != net::compatibilityHash("b"));
}

// ---------------- secure transport on the simulated network
struct SecurePair {
    net::SimNetwork simnet;
    net::Key key = net::randomKey();
    std::unique_ptr<net::SecureListener> server;
    std::unique_ptr<net::Conn> client, peer;
    net::Address serverAddr = net::SimNetwork::address("10.0.0.1", 27017);
    net::Address clientAddr = net::SimNetwork::address("10.1.0.1", 40000);
    uint64_t now = 1000;
    explicit SecurePair(net::LinkProfile link = {}, uint32_t redundancyMs = 30, std::function<bool(const net::TicketClaims&)> admit = {}, uint64_t seed = 5)
        : simnet(seed) {
        net::SecureServerConfig sc;
        sc.serverKey = key;
        sc.admit = admit ? admit : [](const net::TicketClaims& c) { return c.matchId == 42; };
        sc.clock = [this] { return kUnix + now; };
        sc.link.redundancyMs = redundancyMs;
        server = std::make_unique<net::SecureListener>(sc);
        server->attach(simnet.open("10.0.0.1", 27017));
        net::SecureLinkConfig lc; lc.redundancyMs = redundancyMs;
        client = net::connectSecure(simnet.open("10.1.0.1", 40000, link), serverAddr, net::issueTicket(key, claims(42, "alice", 1), "x:1"), lc);
    }
    void step(uint32_t ms = 10) {
        now += ms; simnet.setTime(now);
        client->update(now);
        for (auto& a : server->poll(now)) { peer = std::move(a.conn); CHECK(a.claims.playerId == "alice" && a.claims.slot == 1); }
        if (peer) peer->update(now);
    }
    bool connect(uint32_t maxMs = 5000) {
        for (uint32_t t = 0; t < maxMs && !(peer && client->state() == net::ConnState::Connected); t += 10) step();
        return peer && client->state() == net::ConnState::Connected;
    }
};

TEST(secure_handshake_and_both_directions) {
    SecurePair p;
    CHECK(p.connect());
    p.client->send({1, 2, 3});
    p.peer->send({9, 8});
    net::Bytes got;
    bool c2s = false, s2c = false;
    for (int i = 0; i < 50; ++i) {
        p.step();
        while (p.peer->recv(got)) c2s |= got == net::Bytes{1, 2, 3};
        while (p.client->recv(got)) s2c |= got == net::Bytes{9, 8};
    }
    CHECK(c2s && s2c);
    CHECK(p.server->stats().handshakes == 1 && p.server->sessions() == 1);
    p.client->close();
    for (int i = 0; i < 20; ++i) p.step();
    CHECK(p.peer->state() == net::ConnState::Closed);
}

TEST(secure_rejects_unadmitted_tickets_and_garbage) {
    SecurePair p({}, 30, [](const net::TicketClaims&) { return false; });
    CHECK(!p.connect(1500));
    CHECK(p.server->stats().rejectedTickets > 0 && !p.peer);
    // Garbage and a truncated request from a stranger: counted, never answered with a session.
    auto stranger = p.simnet.open("10.6.6.6", 5555);
    std::vector<uint8_t> junk(1000, 0xA1);
    stranger->sendTo(p.serverAddr, junk.data(), junk.size());
    std::vector<uint8_t> data(64, 0xA4);
    stranger->sendTo(p.serverAddr, data.data(), data.size());
    uint8_t x = 0x77;
    stranger->sendTo(p.serverAddr, &x, 1);
    for (int i = 0; i < 10; ++i) p.step();
    CHECK(p.server->stats().badPackets >= 2 && p.server->sessions() == 0);
}

// Records what the client sends so the test can replay it from another address.
struct TapPort : net::DatagramPort {
    std::unique_ptr<net::DatagramPort> inner;
    std::vector<std::vector<uint8_t>>* log;
    bool sendTo(const net::Address& to, const uint8_t* d, size_t n) override { log->emplace_back(d, d + n); return inner->sendTo(to, d, n); }
    int recvFrom(net::Address& from, uint8_t* b, size_t cap) override { return inner->recvFrom(from, b, cap); }
    uint16_t localPort() const override { return inner->localPort(); }
};

TEST(secure_drops_replays_and_survives_nat_rebinding) {
    // TapPort may record the disconnect sent while SecurePair is destroyed.
    std::vector<std::vector<uint8_t>> sent;
    SecurePair p;
    auto tap = std::make_unique<TapPort>();
    tap->inner = p.simnet.open("10.1.0.2", 40001);
    tap->log = &sent;
    p.client = net::connectSecure(std::move(tap), p.serverAddr, net::issueTicket(p.key, claims(42, "alice", 1), "x:1"));
    CHECK(p.connect());
    for (int i = 0; i < 20; ++i) { p.client->send({uint8_t(i)}); p.step(); }
    net::Bytes got;
    int received = 0;
    for (int i = 0; i < 30; ++i) { p.step(); while (p.peer->recv(got)) ++received; }
    CHECK(received == 20);
    // An attacker replays captured datagrams (from the same and from another address): ignored.
    auto attacker = p.simnet.open("10.6.6.7", 6666);
    const auto before = p.server->stats().replays;
    for (auto& d : sent) if (!d.empty() && d[0] == 0xA4) attacker->sendTo(p.serverAddr, d.data(), d.size());
    for (int i = 0; i < 10; ++i) { p.step(); while (p.peer->recv(got)) ++received; }
    CHECK(received == 20);
    CHECK(p.server->stats().replays > before);
    CHECK(p.server->stats().migrations == 0);
    // Wi-Fi -> LTE: the phone now appears from another address; the session follows it.
    p.simnet.rebind(net::SimNetwork::address("10.1.0.2", 40001), "10.2.0.9", 50000);
    for (int i = 0; i < 10; ++i) { p.client->send({uint8_t(100 + i)}); p.peer->send({uint8_t(200 + i)}); p.step(); }
    int up = 0, down = 0;
    for (int i = 0; i < 40; ++i) { p.step(); while (p.peer->recv(got)) up += got[0] >= 100; while (p.client->recv(got)) down += got[0] >= 200; }
    CHECK(up == 10 && down == 10);
    CHECK(p.server->stats().migrations == 1);
    CHECK(p.client->state() == net::ConnState::Connected && p.peer->state() == net::ConnState::Connected);
}

// Delivery latency of a 20 Hz input stream on a bad mobile link, with and without redundancy.
static std::pair<int, uint64_t> lossyStream(uint32_t redundancyMs, uint32_t lossPercent) {
    net::LinkProfile link;
    link.latencyMs = 75; link.jitterMs = 40; link.lossPercent = lossPercent; link.burstPercent = 1; link.burstLength = 4;
    SecurePair p(link, redundancyMs, {}, 11 + lossPercent);
    if (!p.connect(15000)) return {0, 0};
    std::vector<uint64_t> sentAt;
    std::vector<uint64_t> lat;
    net::Bytes got;
    for (int i = 0; i < 400; ++i) {   // 20 seconds
        net::Bytes m(12, uint8_t(i)); m[0] = uint8_t(i); m[1] = uint8_t(i >> 8);
        p.client->send(m);
        sentAt.push_back(p.now);
        for (int k = 0; k < 5; ++k) { p.step(); while (p.peer->recv(got)) lat.push_back(p.now - sentAt[size_t(got[0] | got[1] << 8)]); }
    }
    for (int k = 0; k < 300; ++k) { p.step(); while (p.peer->recv(got)) lat.push_back(p.now - sentAt[size_t(got[0] | got[1] << 8)]); }
    std::sort(lat.begin(), lat.end());
    return {int(lat.size()), lat.empty() ? 0 : lat[lat.size() * 95 / 100]};
}

TEST(secure_stream_tolerates_mobile_loss) {
    for (uint32_t loss : {10u, 20u}) {
        auto on = lossyStream(30, loss), off = lossyStream(0, loss);
        std::printf("  %u%% loss, 150 ms RTT, 40 ms jitter: p95 one-way %llu ms with redundancy, %llu ms without (%d/%d delivered)\n", loss,
                    (unsigned long long)on.second, (unsigned long long)off.second, on.first, off.first);
        CHECK(on.first == 400 && off.first == 400);   // reliable and ordered either way
        CHECK(on.second <= off.second);
        CHECK(on.second < 300);                       // one-way p95 stays within ~ two ticks of the 95 ms base
    }
}

TEST(secure_ping_for_server_selection) {
    SecurePair p;
    net::LinkProfile l; l.latencyMs = 30;
    auto port = p.simnet.open("10.3.0.1", 7000, l);
    p.server->setLoad(37);
    p.step();
    net::sendBattlePing(*port, p.serverAddr, p.now);
    uint32_t rtt = 0; uint8_t load = 0; bool got = false;
    for (int i = 0; i < 20 && !got; ++i) {
        p.step();
        uint8_t buf[64]; net::Address from; int n;
        while ((n = port->recvFrom(from, buf, sizeof(buf))) >= 0) got |= net::readBattlePong(buf, size_t(n), p.now, rtt, load);
    }
    std::printf("  pong: %d, rtt %u ms, load %u\n", int(got), rtt, load);
    CHECK(got && rtt >= 60 && rtt <= 70 && load == 37);
}

TEST(secure_real_udp_on_loopback) {
    net::Key key = net::randomKey();
    net::SecureServerConfig sc;
    sc.serverKey = key;
    sc.admit = [](const net::TicketClaims&) { return true; };
    net::SecureListener server(sc);
    if (!server.open(0, true)) { std::printf("  (no UDP sockets here, skipped)\n"); return; }
    auto t = net::issueTicket(key, [] { auto c = claims(1, "bob", 1); c.expiresAtMs = net::unixMs() + 60000; return c; }(),
                              "127.0.0.1:" + std::to_string(server.port()));
    auto client = net::connectSecure(t);
    CHECK(client != nullptr);
    if (!client) return;
    std::unique_ptr<net::Conn> peer;
    net::Bytes got;
    bool echoed = false;
    const uint64_t start = net::nowMs();
    while (net::nowMs() - start < 3000 && !echoed) {
        const uint64_t now = net::nowMs();
        client->update(now);
        for (auto& a : server.poll(now)) peer = std::move(a.conn);
        if (peer) { peer->update(now); while (peer->recv(got)) peer->send(got); }
        if (client->state() == net::ConnState::Connected) client->send({4, 2});
        while (client->recv(got)) echoed |= got == net::Bytes{4, 2};
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(echoed);
}

// ---------------- hero input + smoothing
TEST(hero_input_is_one_command_scheme) {
    // The engine's hero ids are the RTS module's top-down commands: one scheme for games, server filter and load test.
    CHECK(net::kCmdHeroInput == game::kCmdDirectControl && net::kCmdHeroAbility == game::kCmdDirectControlAbility);
    direct_control::Input in;
    in.moveAngle = 16384; in.moveMag = 1000; in.aim = true; in.aimAngle = 32768; in.fire = true;
    CHECK(direct_control::unpack(direct_control::pack(in)) == in);
    const Vec2 v = direct_control::moveVector(in);   // a quarter turn = +x
    CHECK(v.x > Real::fromRatio(99, 100) && fxAbs(v.y) < Real::fromRatio(1, 100));
    const Vec2 a = direct_control::aimVector(in);    // half a turn = -z
    CHECK(a.y < Real::fromRatio(-99, 100));
    net::HeroInputQuantizer q;               // client sticks (world x, z) -> the sim's quantization (45 sectors, step 1)
    auto s1 = q.update(1, 0, 0, 0, false);
    CHECK(s1 && s1->moveMag == 1000 && s1->moveAngle == direct_control::quantizeAngle(16384, 45) && !s1->aim);
    CHECK(!q.update(0.99f, 0.01f, 0, 0, false).has_value());   // same sector + magnitude: nothing to send
    auto s2 = q.update(0, 1, 0, -1, true);
    CHECK(s2 && s2->moveAngle == 0 && s2->aim && s2->aimAngle == 32768 && s2->fire);
    CHECK(q.update(0.01f, 0, 0, 0, false)->moveMag == 0);      // dead zone: stop
    // ability button events; old clients' plain index = a tap
    direct_control::Ability ab; ab.index = 3; ab.phase = direct_control::Phase::Release; ab.hasAngle = true; ab.angle = 12000; ab.distance = 640;
    Command c = net::heroAbilityCommand(2, ab);
    CHECK(c.type == net::kCmdHeroAbility && direct_control::unpackAbility(c.param) == ab);
    CHECK(direct_control::unpackAbility(1).index == 1 && direct_control::unpackAbility(1).phase == direct_control::Phase::Tap && !direct_control::unpackAbility(1).hasAngle);
    CHECK(direct_control::unpackAbility(-1).index == -1 && direct_control::unpackAbility(int64_t(1) << 50).index == -1);   // hostile bits
    CHECK(direct_control::unpack(-1).moveMag <= direct_control::kMagMax);
}

TEST(correction_smoother_blends_and_snaps) {
    net::CorrectionSmoother s({50.0f, 4.0f});
    s.correct(1, 1.0f, 0.0f);
    float dx, dy;
    s.offset(1, dx, dy);
    CHECK(dx == 1.0f && dy == 0.0f);
    s.advance(50.0f);
    s.offset(1, dx, dy);
    CHECK(dx > 0.49f && dx < 0.51f);
    s.correct(2, 10.0f, 0.0f);                 // teleport: not smoothed
    s.offset(2, dx, dy);
    CHECK(dx == 0.0f);
    for (int i = 0; i < 40; ++i) s.advance(16.0f);
    CHECK(s.active() == 0);
}

// ---------------- hosted battles
static net::MatchAllocation allocation(uint64_t id, int humans = 2) {
    net::MatchAllocation a;
    a.matchId = id; a.gameId = "g"; a.compatKey = "1.0|protocol:3|map:x"; a.mapId = "x";
    a.map.file = "heroduel"; a.map.dataHash = 1; a.map.slotTeams = {1, 2};
    a.settings = net::battleSettings();
    for (int i = 0; i < 2; ++i) {
        net::MatchAllocation::Player p;
        p.info.slot = uint8_t(i + 1); p.info.team = uint8_t(i + 1);
        if (i < humans) p.playerId = "u" + std::to_string(i + 1); else p.info.kind = net::SlotKind::Bot;
        a.players.push_back(p);
    }
    return a;
}

TEST(hosted_allocation_validation_and_admission) {
    net::ServerConfig cfg; cfg.udpPort = cfg.wsPort = 0; cfg.log = false; cfg.hostedOnly = true;
    net::Server srv(cfg);
    std::string err;
    auto bad = allocation(5); bad.players[1].info.slot = 1;
    CHECK(!srv.allocateMatch(bad, &err) && err.find("twice") != std::string::npos);
    auto bots = allocation(6, 0);
    CHECK(!srv.allocateMatch(bots, &err) && err.find("no human") != std::string::npos);
    CHECK(srv.allocateMatch(allocation(7), &err));
    CHECK(!srv.allocateMatch(allocation(7), &err));
    CHECK(srv.admits(claims(7, "u1", 1)));
    CHECK(!srv.admits(claims(7, "u1", 2)));                         // wrong slot
    CHECK(!srv.admits(claims(7, "mallory", 1)));                    // not in the match
    CHECK(!srv.admits(claims(7, "u1", 1, "0.9|protocol:3|map:x"))); // other build
    CHECK(!srv.admits(claims(8, "u1", 1)));
    // No one shows up: the join timeout ends the allocation with an aborted report.
    auto quick = allocation(9); quick.joinTimeoutMs = 1000;
    CHECK(srv.allocateMatch(quick, &err));
    srv.update(10); srv.update(2000);
    auto reps = srv.takeReports();
    CHECK(reps.size() == 1 && reps[0].matchId == 9 && reps[0].aborted && reps[0].reason.key == "net.end.no_show");
    CHECK(srv.releaseMatch(7) && !srv.releaseMatch(7));
    reps = srv.takeReports();
    CHECK(reps.size() == 1 && reps[0].aborted && reps[0].reason.key == "net.end.released");
    // A plain (ticketless) connection may not even say Hello on a hosted-only server.
    auto [a, b] = net::makeLoopbackPair();
    srv.addConnection(std::move(b));
    net::HelloMsg h; h.name = "x"; h.gameId = "g";
    a->send(net::encode(h));
    bool refused = false;
    for (uint64_t t = 3000; t < 3500 && !refused; t += 10) {
        a->update(t); srv.update(t);
        net::Bytes m;
        while (a->recv(m)) {
            ByteReader r(m.data(), m.size());
            net::ErrorMsg e;
            if (net::peekType(m) == net::Msg::Error && r.u8() && net::decode(r, e)) refused |= e.text.key == "net.error.ticket_required";
        }
    }
    CHECK(refused);
}

TEST(hosted_restore_confirms_only_the_input_delay_prefix) {
    for (uint32_t delay : {1u, 5u}) {
        net::ServerConfig cfg;
        cfg.udpPort = cfg.wsPort = 0;
        cfg.log = false;
        cfg.hostedOnly = true;
        net::Server srv(cfg);
        auto match = allocation(83);
        match.seed = 123;
        match.settings.inputDelay = delay;
        match.settings.rollbackWindow = 0;
        match.settings.lagToleranceMs = 500;
        auto& restore = match.restore.emplace(net::MatchAllocation::Checkpoint{});
        restore.seed = match.seed;
        restore.compat = match.compatKey;
        restore.tick = 60;
        restore.hash = 111;
        CHECK(srv.allocateMatch(match));
        std::unique_ptr<net::Conn> peers[2];
        for (int i = 0; i < 2; ++i) {
            auto [peer, endpoint] = net::makeLoopbackPair();
            srv.addSecureConnection(std::move(endpoint), claims(83, i ? "u2" : "u1", uint8_t(i+1)));
            net::HelloMsg hello;
            hello.gameId = "g";
            hello.name = i ? "B" : "A";
            peer->send(net::encode(hello));
            peers[i] = std::move(peer);
        }
        uint64_t now = 0;
        auto expect = [&](uint32_t tick) {
            for (auto end = now + 100; now < end; now += 10) {
                for (auto& peer : peers) {
                    peer->update(now);
                    net::Bytes message;
                    while (peer->recv(message)) {}
                }
                srv.update(now);
            }
            const auto rooms = srv.hostedMatches();
            CHECK(rooms.size() == 1 && rooms[0].tick == tick);
        };
        net::InputFrameMsg first;
        first.tick = restore.tick + delay;
        expect(first.tick);
        peers[0]->send(net::encode(first));
        expect(first.tick); // waiting for the second peer
        peers[1]->send(net::encode(first));
        expect(first.tick + 1);
    }
}

TEST(hosted_recovery_needs_both_checksums_even_after_timeout) {
    net::ServerConfig cfg;
    cfg.udpPort = cfg.wsPort = 0;
    cfg.log = false;
    cfg.hostedOnly = true;
    net::Server srv(cfg);
    auto match = allocation(82);
    match.seed = 123;
    std::string err;
    CHECK(srv.allocateMatch(match, &err));
    std::unique_ptr<net::Conn> peers[2];
    for (int i = 0; i < 2; ++i) {
        auto [peer, endpoint] = net::makeLoopbackPair();
        srv.addSecureConnection(std::move(endpoint), claims(82, i ? "u2" : "u1", uint8_t(i+1)));
        net::HelloMsg hello;
        hello.gameId = "g";
        hello.name = i ? "B" : "A";
        peer->send(net::encode(hello));
        peers[i] = std::move(peer);
    }
    uint64_t now = 0;
    auto pump = [&](uint64_t duration) {
        for (auto end = now + duration; now < end; now += 10) {
            for (auto& p : peers) {
                p->update(now);
                net::Bytes message;
                while (p->recv(message)) {}
            }
            srv.update(now);
        }
    };
    pump(3000);
    for (auto& p : peers) p->send(net::encode(net::ChecksumMsg{20, 111}));
    pump(100);
    auto cp = srv.hostedCheckpoint(82);
    CHECK(cp && cp->tick == 20 && cp->hash == 111);
    peers[0]->send(net::encode(net::ChecksumMsg{40, 222}));
    pump(11000);
    auto matches = srv.hostedMatches();
    CHECK(matches.size() == 1 && matches[0].tick > 240);
    cp = srv.hostedCheckpoint(82);
    CHECK(cp && cp->tick == 20 && cp->hash == 111);
    for (auto& p : peers) p->send(net::encode(net::ChecksumMsg{260, 333}));
    pump(100);
    cp = srv.hostedCheckpoint(82);
    CHECK(cp && cp->tick == 260 && cp->hash == 333);
}

TEST(hosted_battles_on_a_bad_mobile_link) {
    battle::BattleLoadConfig cfg;
    cfg.matches = 3; cfg.playersPerMatch = 2; cfg.seconds = 15;
    cfg.link = net::linkPreset("bad");   // 20% loss + bursts, 150 ms RTT, 40 ms jitter, duplicates
    auto r = battle::runBattleLoad(cfg);
    std::printf("  %s\n", r.summary().c_str());
    CHECK(r.matches == 3 && r.finished == 3 && r.consensus == 3);
    CHECK(r.desyncs == 0 && r.brokenSessions == 0);
    CHECK(r.rollbacks > 0);                       // remote input changes are predicted, then corrected
    CHECK(r.maxRollback <= net::battleSettings().rollbackWindow);
    for (auto& rep : r.reports) {
        CHECK(rep.players.size() == 2 && !rep.report.empty() && rep.result != 0);
        for (auto& p : rep.players) CHECK(p.joined && p.connectedAtEnd && p.report == rep.report && p.droppedCommands == 0);
    }
}

TEST(hosted_battle_survives_suspend_and_network_change) {
    battle::BattleLoadConfig cfg;
    cfg.matches = 1; cfg.playersPerMatch = 2; cfg.seconds = 20;
    cfg.link = net::linkPreset("4g");
    cfg.suspendOne = true; cfg.suspendMs = 6000;   // app in the background for 6 s mid-match
    cfg.rebindOne = true;                          // the other phone changes its address
    auto r = battle::runBattleLoad(cfg);
    std::printf("  %s\n", r.summary().c_str());
    CHECK(r.finished == 1 && r.consensus == 1 && r.desyncs == 0 && r.brokenSessions == 0);
    CHECK(r.reconnects >= 1);                       // resume after a long suspend reconnects at once
    CHECK(r.migrations >= 1);                       // the rebound phone kept its session
    CHECK(r.handshakes >= 3);
}

TEST(hosted_battle_reports_desync) {
    battle::BattleLoadConfig cfg;
    cfg.matches = 1; cfg.playersPerMatch = 2; cfg.seconds = 8;
    cfg.link = net::linkPreset("wifi");
    cfg.desyncOne = true;
    auto r = battle::runBattleLoad(cfg);
    CHECK(r.desyncs >= 1);
    CHECK(r.reports.size() == 1 && r.reports[0].desync && !r.reports[0].consensus);
}

// An RTS-module battle (templates/direct_control_arena rules, a small duel map) through the dedicated battle server:
// GameCore simulations on every client, heroes steered by the computer pilot with kCmdDirectControl, ability taps with
// kCmdDirectControlAbility, only those two allowed by the server, rollback corrections smoothed, and the frozen outcome
// blob (GameCore::outcomeBlob) as the result report that every client must agree on.
static std::string duelMap() {
    std::string rows;
    for (int y = 0; y < 10; ++y) rows += std::string(y ? "," : "") + "\"" + std::string(24, '.') + "\"";
    return R"({"size":[24,10],"players":[{"name":"A","team":1},{"name":"B","team":2}],"terrain":{"rows":[)" + rows +
           R"(]},"entities":[{"type":"drone","owner":1,"pos":[5.5,5.5]},{"type":"drone","owner":2,"pos":[18.5,5.5]}]})";
}

TEST(hosted_rts_topdown_battle_agrees_on_the_outcome) {
    battle::UnitBattleOptions o;
    o.project = aiverse::platform::templatesDir(AIVERSE_SOURCE_DIR) + "/topdown_arena";
    o.mapJson = duelMap();
    o.rulesPatch = R"({"victory": "noUnits", "fogOfWar": {"mode": "off"}, "topDown": {"respawn": 0},
                      "types": {"drone": {"health": {"max": 220, "regen": 0}}}})";
    battle::BattleLoadConfig cfg;
    cfg.matches = 2; cfg.playersPerMatch = 2; cfg.seconds = 40;
    cfg.link = net::linkPreset("bad");
    cfg.game = battle::unitBattleGame(o);
    auto r = battle::runBattleLoad(cfg);
    std::printf("  %s\n", r.summary().c_str());
    CHECK(r.matches == 2 && r.finished == 2 && r.consensus == 2);
    CHECK(r.desyncs == 0 && r.brokenSessions == 0);
    for (auto& rep : r.reports) {
        CHECK(rep.result != 0 && rep.report.size() > 8 && rep.report[0] == 'O' && int8_t(rep.report[2]) == int8_t(rep.result));
        for (auto& p : rep.players) CHECK(p.joined && p.report == rep.report && p.droppedCommands == 0);
    }
    // presentation: rollback corrections went through the smoother; drawn heroes never jump more than the sim does
    CHECK(r.maxDrawnJump <= r.maxRawJump + 0.1f);
}

TEST(rts_outcome_freezes_at_the_result_tick) {
    battle::UnitBattleOptions o;
    o.project = aiverse::platform::templatesDir(AIVERSE_SOURCE_DIR) + "/topdown_arena";
    o.mapJson = duelMap();
    o.rulesPatch = R"({"victory": "noUnits", "topDown": {"respawn": 0}, "types": {"drone": {"health": {"max": 120, "regen": 0}}}})";
    auto g = battle::unitBattleGame(o);
    SimConfig sc; sc.seed = 3;
    auto sim = g->create(sc, nullptr, g->mapJson(2, 0));
    auto& m = sim->module().as<game::GameCore>();
    CHECK(g->resultBlob(*sim).empty() && !m.outcome(*sim));
    battle::BotThumbs t1, t2;
    uint32_t decided = 0;
    for (uint32_t i = 0; i < 20 * 60 && !decided; ++i) {
        std::vector<Command> cmds;
        g->bot(*sim, 1, t1, uint64_t(i) * 50, cmds);
        for (auto& c : cmds) { c.player = 1; sim->submit(c); }
        cmds.clear();
        g->bot(*sim, 2, t2, uint64_t(i) * 50, cmds);
        for (auto& c : cmds) { c.player = 2; sim->submit(c); }
        sim->step();
        if (sim->result()) decided = sim->tick();
    }
    CHECK(decided > 0);
    const auto blob = g->resultBlob(*sim);
    const int result = sim->result();
    CHECK(!blob.empty() && m.outcome(*sim) && m.outcome(*sim)->result == result);
    for (int i = 0; i < 100; ++i) sim->step();   // the world goes on (predicted ticks), the outcome does not
    CHECK(g->resultBlob(*sim) == blob && sim->result() == result);
}

// ---------------- control plane
TEST(battle_control_requests_are_signed_fresh_and_unique) {
    net::ServerConfig cfg; cfg.udpPort = cfg.wsPort = 0; cfg.log = false; cfg.hostedOnly = true;
    net::Server srv(cfg);
    net::BattleControlConfig bc;
    bc.controlKey = net::randomKey(); bc.maxMatches = 1; bc.publicAddress = "203.0.113.5:27017";
    uint64_t clock = kUnix;
    bc.clock = [&] { return clock; };
    net::BattleControl ctl(srv, bc);
    auto call = [&](const std::string& json, const net::Key& key) {
        std::string out;
        CHECK(net::verifyControl(bc.controlKey, ctl.handleLine(net::signControl(key, json)), out));
        return Json::parse(out);
    };
    const std::string ts = std::to_string(kUnix);
    const std::string alloc = R"({"op":"allocate","ts":")" + ts + R"(","nonce":"n1","match":{"matchId":"77","gameId":"g","compatKey":"1.0|protocol:3|map:x",
        "map":{"file":"heroduel","dataHash":"ab","slotTeams":[1,2]},"seed":"5","players":[{"playerId":"u1","slot":1,"loadout":"0a0b"},{"slot":2,"bot":true}]}})";
    Json r = call(alloc, bc.controlKey);
    CHECK(r.getBool("ok") && r.getStr("matchId") == "77" && r.getStr("server") == "203.0.113.5:27017");
    CHECK(srv.admits(claims(77, "u1", 1)));
    CHECK(!call(alloc, bc.controlKey).getBool("ok"));                                   // replayed nonce
    CHECK(call(alloc, net::randomKey()).getStr("error") == "bad signature");           // wrong key
    CHECK(!call(R"({"op":"status","ts":")" + std::to_string(kUnix - 600000) + R"(","nonce":"n2"})", bc.controlKey).getBool("ok"));  // stale
    std::string full = alloc; full.replace(full.find("\"n1\""), 4, "\"n3\""); full.replace(full.find("\"77\""), 4, "\"78\"");
    CHECK(call(full, bc.controlKey).getStr("error").find("full") == 0);                // capacity 1
    Json st = call(R"({"op":"status","ts":")" + ts + R"(","nonce":"n4"})", bc.controlKey);
    CHECK(st.getInt("running") == 1 && st["matches"].size() == 1 && st["matches"][0].getStr("phase") == "waiting");
    CHECK(call(R"({"op":"release","ts":")" + ts + R"(","nonce":"n5","matchId":"77"})", bc.controlKey).getBool("ok"));
    Json reps = call(R"({"op":"reports","ts":")" + ts + R"(","nonce":"n6"})", bc.controlKey);
    CHECK(reps["reports"].size() == 1 && reps["reports"][0].getStr("matchId") == "77" && reps["reports"][0].getBool("aborted"));
}

// ---------------- game client side: joining by ticket text (net::joinBattle, game.joinBattle in UI Lua)
TEST(battle_join_by_ticket_payload_and_compat) {
    const std::string compat = "1.0|protocol:3|map:x";
    const net::Key key = net::randomKey();
    net::BattleJoinOptions o;
    o.name = "Alice"; o.gameId = "g"; o.compatKey = compat;
    o.clock = [] { return kUnix; };
    std::string why;
    CHECK(!net::joinBattle("not a ticket", o, &why) && why == "ticket");
    {   // expired, or issued for another build
        auto c = claims(31, "u1", 1); c.expiresAtMs = kUnix - 1;
        CHECK(!net::joinBattle(net::issueTicket(key, c, "10.0.0.1:27015").encode(), o, &why) && why == "expired");
        CHECK(!net::joinBattle(net::issueTicket(key, claims(31, "u1", 1, "0.9|protocol:3|map:x"), "10.0.0.1:27015").encode(), o, &why) &&
              why == "compat");
    }
    // a real hosted battle on the simulated network: one human (with a JSON loadout) + a bot seat
    net::SimNetwork simnet(5);
    uint64_t now = 1000;
    simnet.setTime(now);
    net::ServerConfig cfg; cfg.udpPort = cfg.wsPort = 0; cfg.log = false; cfg.hostedOnly = true;
    net::Server srv(cfg);
    srv.setTicketClock([&] { return kUnix + now; });
    const net::Address serverAddr = net::SimNetwork::address("10.0.0.1", 27015);
    srv.attachSecure(simnet.open("10.0.0.1", 27015), key);
    auto a = allocation(31, 1);
    const std::string deck = R"({"deck": {"units": ["scout", "tank"], "tech": 2}})";
    a.players[0].info.loadout.assign(deck.begin(), deck.end());
    const std::string gd = R"({"mode": "pve"})";
    a.gameData.assign(gd.begin(), gd.end());
    std::string err;
    CHECK(srv.allocateMatch(a, &err));
    uint16_t port = 41000;
    int opened = 0;
    o.connect = [&](const net::ClientTicket& t) {
        ++opened;
        return net::connectSecure(simnet.open("10.1.0.9", port++, net::linkPreset("wifi")), serverAddr, t);
    };
    o.clock = [&] { return kUnix + now; };
    auto client = net::joinBattle(net::issueTicket(key, claims(31, "u1", 1, compat), "10.0.0.1:27015").encode(), o, &why);
    CHECK(client != nullptr && why.empty() && opened == 1);
    if (!client) return;
    for (int i = 0; i < 500 && !client->matchReady(); ++i) {
        now += 10;
        simnet.setTime(now);
        srv.update(now);
        client->update(now);
    }
    CHECK(client->matchReady() && client->matchPayload() != nullptr);
    if (!client->matchPayload()) return;
    const net::MatchPayloadMsg& pl = *client->matchPayload();
    CHECK(pl.matchId == 31 && net::battleCompatible(pl, compat) && net::battleCompatible(pl, ""));
    CHECK(!net::battleCompatible(pl, "2.0|protocol:3|map:x"));
    CHECK(client->match().localSlot == 1);
    // the seat's JSON loadout lands in the map's players[slot - 1]; other seats keep their entry; gameData -> "battle"
    Json map = Json::parse(R"({"size": [8, 8], "players": [{"name": "A", "team": 1}, {"name": "B", "team": 2}]})");
    net::applyBattlePayload(map, pl);
    CHECK(map["players"][size_t(0)]["deck"]["units"].size() == 2 && map["players"][size_t(0)]["deck"].getInt("tech") == 2);
    CHECK(map["players"][size_t(0)].getStr("name") == "A" && !map["players"][size_t(1)].has("deck"));
    CHECK(map["battle"].getStr("mode") == "pve");
    // non-JSON loadouts stay out of the map
    net::MatchPayloadMsg raw = pl;
    raw.players[0].loadout = {1, 2, 3};
    raw.gameData.clear();
    Json m2 = Json::parse(R"({"players": [{"team": 1}, {"team": 2}]})");
    net::applyBattlePayload(m2, raw);
    CHECK(!m2["players"][size_t(0)].has("deck") && !m2.has("battle"));
}

int main(int argc, char** argv) {
    const std::string only = argc > 1 ? argv[1] : "";
    for (auto& [name, fn] : registry()) {
        if (!only.empty() && std::string(name).find(only) == std::string::npos) continue;
        std::printf("%s\n", name);
        fn();
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
