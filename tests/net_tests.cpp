// Tests for networking: rollback snapshots, protocol, transports, lockstep/rollback sessions,
// server rooms and matchmaking. Run: ./aiverse_net_tests (from the repo root or with AIVERSE_SOURCE_DIR).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "engine/net/Conn.h"
#include "apps/server/GameData.h"
#include "engine/i18n/GameLanguage.h"
#include "engine/i18n/Translation.h"
#include "engine/net/NetClient.h"
#include "engine/net/NetLocalize.h"
#include "engine/net/server/Server.h"
#include "engine/sim/Replay.h"
#include "engine/net/LockstepMode.h"
#include "engine/net/lockstep/Lockstep.h"
#include "engine/net/lockstep/Desync.h"
#include "engine/net/lockstep/MatchRecord.h"
#include "engine/net/lockstep/TimeTravel.h"
#include "engine/sim/ReplayKeyframes.h"
#include "engine/game/Components.h"
#include "engine/net/MatchTicket.h"
#include <filesystem>
#include <map>
#include <set>
#include <fstream>
#include <sstream>
#include "engine/net/Udp.h"
#include "engine/net/LanDiscovery.h"
#include "engine/net/WebSocket.h"
#include "engine/sim/Simulation.h"
#include <thread>
#include "engine/game/ComputerPlayer.h"
#include "engine/game/GameCore.h"

using namespace aiverse;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
static std::vector<std::pair<const char*, std::function<void()>>>& registry() { static std::vector<std::pair<const char*, std::function<void()>>> r; return r; }
struct Reg { Reg(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); } };
#define TEST(name) static void name(); static Reg reg_##name(#name, name); static void name()

#include "engine/platform/TemplatesDir.h"
#ifndef AIVERSE_SOURCE_DIR
#define AIVERSE_SOURCE_DIR "."
#endif
static const std::string kSkirmish = aiverse::platform::templatesDir(AIVERSE_SOURCE_DIR) + "/skirmish";
static const std::string kMushrooms = aiverse::platform::templatesDir(AIVERSE_SOURCE_DIR) + "/mushrooms";

static std::unique_ptr<Simulation> makeSim(const std::string& game, const std::string& map, uint64_t seed) {
    SimConfig cfg; cfg.seed = seed;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(Json::parseFile(game + "/rules.json"), Json::parseFile(game + "/" + map));
    return sim;
}

// ---------------- snapshots ----------------
static void snapshotRoundTrip(const std::string& game, const std::string& map) {
    auto sim = makeSim(game, map, 5);
    std::vector<game::ComputerPlayer> bots;
    for (auto& p : sim->players()) bots.emplace_back(p.slot, 5);
    auto botsStep = [&](uint32_t n) { for (uint32_t i = 0; i < n && sim->result() == 0; ++i) { for (auto& b : bots) b.update(*sim); sim->step(); } };
    botsStep(600);
    SimSnapshot snap;
    sim->saveState(snap);
    const uint64_t atSnap = sim->checksum();
    const size_t execBefore = sim->executedCommands().size();
    botsStep(300);
    const uint64_t reference = sim->checksum();
    const uint32_t endTick = sim->tick();
    std::vector<Command> later(sim->executedCommands().begin() + long(execBefore), sim->executedCommands().end());

    for (int round = 0; round < 2; ++round) {   // twice: the second restore reuses pool memory
        sim->loadState(snap);
        CHECK(sim->checksum() == atSnap);
        CHECK(sim->executedCommands().size() == execBefore);
        for (auto& c : later) {
            bool queued = false;   // commands submitted before the snapshot are still pending in it
            auto it = snap.pending.find(c.tick);
            if (it != snap.pending.end()) for (auto& p : it->second) queued |= p.player == c.player && p.seq == c.seq;
            if (!queued) sim->inject(c);
        }
        while (sim->tick() < endTick) sim->step();
        CHECK(sim->checksum() == reference);
    }

    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 50; ++i) sim->saveState(snap);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 50;
    std::printf("  snapshot %s: %.3f ms, %zu entities\n", map.c_str(), ms, sim->world().count<game::Unit>());
}

TEST(snapshot_restore_resimulates_identically) {
    snapshotRoundTrip(kSkirmish, "maps/valley.json");
    snapshotRoundTrip(kMushrooms, "maps/duel.json");
}

TEST(command_sink_intercepts_submit) {
    auto sim = makeSim(kSkirmish, "maps/valley.json", 1);
    std::vector<Command> got;
    sim->setCommandSink([&](Command&& c) { got.push_back(c); return sim->tick() + 7; });
    Command c; c.player = 1; c.type = 1;
    CHECK(sim->submit(c) == 7);
    CHECK(got.size() == 1 && got[0].player == 1);
    sim->step();
    CHECK(sim->executedCommands().empty());
}

// ---------------- transport ----------------
static net::Bytes pattern(size_t n, uint8_t salt) { net::Bytes b(n); for (size_t i = 0; i < n; ++i) b[i] = uint8_t(i * 31 + salt); return b; }

// Client sends `count` messages (one of them large); server echoes; client must get all back in order.
template <class Listener>
static bool echoRoundTrip(Listener& lis, std::unique_ptr<net::Conn> client, int count, size_t bigSize) {
    std::vector<std::unique_ptr<net::Conn>> serverSide;
    std::vector<net::Bytes> sent;
    for (int i = 0; i < count; ++i) sent.push_back(pattern(i == count / 2 ? bigSize : size_t(1 + i * 7 % 300), uint8_t(i)));
    for (auto& m : sent) client->send(m);
    size_t got = 0;
    bool inOrder = true;
    const uint64_t t0 = net::nowMs();
    while (got < sent.size() && net::nowMs() - t0 < 20000) {
        uint64_t now = net::nowMs();
        for (auto& c : lis.poll(now)) serverSide.push_back(std::move(c));
        for (auto& c : serverSide) {
            c->update(now);
            net::Bytes m;
            while (c->recv(m)) c->send(m);
            c->update(now);
        }
        client->update(now);
        net::Bytes m;
        while (client->recv(m)) { inOrder &= got < sent.size() && m == sent[got]; ++got; }
        if (client->state() == net::ConnState::Closed) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::printf("  %s: %zu/%zu echoed in %llu ms, rtt %u ms\n", client->describe().c_str(), got, sent.size(),
                (unsigned long long)(net::nowMs() - t0), client->rttMs());
    return got == sent.size() && inOrder;
}

TEST(transport_loopback_latency_preserves_order) {
    auto [a, b] = net::makeLoopbackPair({40, 30, 7});
    for (int i = 0; i < 100; ++i) a->send(pattern(10, uint8_t(i)));
    int got = 0; bool ok = true;
    for (uint64_t t = 0; t < 200; ++t) {
        a->update(t); b->update(t);
        net::Bytes m;
        while (b->recv(m)) { ok &= m == pattern(10, uint8_t(got)); ++got; CHECK(t >= 40); }
    }
    CHECK(got == 100 && ok);
}

TEST(transport_udp_survives_packet_loss) {
    net::UdpListener lis;
    CHECK(lis.open(0));
    net::setUdpTestFaults({25, 11});
    auto c = net::connectUdp("127.0.0.1", lis.port());
    CHECK(c != nullptr);
    if (c) CHECK(echoRoundTrip(lis, std::move(c), 300, 200000));
    net::setUdpTestFaults({});
    auto c6 = net::connectTo("udp://[::1]:" + std::to_string(lis.port()));
    if (c6) CHECK(echoRoundTrip(lis, std::move(c6), 50, 5000));   // IPv6 when the host has it
}

TEST(transport_websocket_echo) {
    CHECK(net::websocketAccept("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo="); // RFC 6455 example
    net::WsListener lis;
    CHECK(lis.open(0));
    auto c = net::connectTo("ws://127.0.0.1:" + std::to_string(lis.port()) + "/rts");
    CHECK(c != nullptr);
    if (c) CHECK(echoRoundTrip(lis, std::move(c), 200, 300000));
}

// ---------------- network matches (in-process server, loopback links, simulated time) ----------------
struct NetPlayer {
    NetPlayer(std::string n, std::string dir) : name(std::move(n)), gameDir(std::move(dir)) {}
    std::string name, gameDir;
    std::unique_ptr<Simulation> sim;            // declared first: must outlive the client's session
    std::unique_ptr<net::NetClient> net;
    std::vector<game::ComputerPlayer> bots;
    bool ended = false, desync = false;
    uint32_t desyncTick = 0;
    int endResult = 0;
    std::vector<std::string> log;
    bool paused = false;
    int matchStarts = 0;
};

static std::string gameIdOf(const std::string& dir) { return Json::parseFile(dir + "/game.json").getStr("id"); }

static void connectPlayer(net::Server& srv, NetPlayer& p, net::LoopbackOptions link, uint64_t key, uint64_t token = 0) {
    auto [c, s] = net::makeLoopbackPair(link);
    srv.addConnection(std::move(s));
    p.net = std::make_unique<net::NetClient>(std::move(c), net::ClientIdentity{p.name, gameIdOf(p.gameDir), key}, token);
}

static std::set<std::string> g_seenKeys;   // every NetText key that reached a client in these tests

static void pump(NetPlayer& p, uint64_t now, double dt) {
    if (!p.net || p.paused) return;
    p.net->update(now);
    for (auto& e : p.net->takeEvents()) {
        p.log.push_back(e.text.key);
        if (!e.text.empty()) g_seenKeys.insert(e.text.key);
        if (e.kind == net::NetEvent::Kind::MatchEnded && !p.ended) { p.ended = true; p.endResult = e.value; }
        if (e.kind == net::NetEvent::Kind::Desync) { p.desync = true; p.desyncTick = uint32_t(e.value); }
        if (e.kind == net::NetEvent::Kind::MatchStarted) ++p.matchStarts;
        if (e.kind == net::NetEvent::Kind::Error) std::printf("    [%s] error: %s\n", p.name.c_str(), e.text.key.c_str());
    }
    if (p.net->matchReady()) {
        auto& m = p.net->match();
        auto data = netgame::loadMatchData(p.gameDir, m.map.file);
        p.sim = netgame::makeSimulation(data.module, p.net->simConfig());
        p.sim->setup(data.rules, data.map);
        p.net->attach(*p.sim);
        p.bots.clear();
        for (uint8_t s : m.controlled) p.bots.emplace_back(s, 1000 + s);
        p.ended = false;
    }
    if (p.sim && p.net->session()) {
        // Bots follow control changes (a host leaving hands its bots over).
        auto& ctl = p.net->session()->controlled();
        if (p.bots.size() != ctl.size()) { p.bots.clear(); for (uint8_t s : ctl) p.bots.emplace_back(s, 1000 + s); }
        if (!p.net->session()->confirmedResult()) for (auto& b : p.bots) b.update(*p.sim);
        p.net->advance(dt);
    }
}

// Two matches can finish in the same filesystem timestamp. Never choose a replay
// from another test by comparing modification times across the whole run.
static const std::filesystem::path kReplayRoot = [] {
    namespace fs = std::filesystem;
    const auto base = fs::temp_directory_path();
    const auto prefix = "aiverse_net_test_replays-" + std::to_string(net::nowMs()) + "-";
    for (unsigned i = 0;; ++i) {
        auto dir = base / (prefix + std::to_string(i));
        if (fs::create_directory(dir)) return dir;
    }
}();
static std::string replayDir;

static net::ServerConfig testServerConfig() {
    net::ServerConfig cfg;
    cfg.udpPort = 0; cfg.wsPort = 0; cfg.log = false;
    cfg.replayDir = replayDir;
    cfg.gameDirs[gameIdOf(kSkirmish)] = kSkirmish;
    cfg.gameDirs[gameIdOf(kMushrooms)] = kMushrooms;
    cfg.surrenderCommand = game::kCmdSurrender;
    cfg.arbiter = netgame::makeArbiter(cfg.gameDirs);
    net::QueueConfig q1; q1.id = "1v1"; q1.title = "1 на 1"; q1.settings.rollbackWindow = 0; // classic lockstep here
    net::QueueConfig qb; qb.id = "1v1bots"; qb.botFillSec = 2;
    cfg.queues = {q1, qb};
    return cfg;
}

// Runs everyone in lock-step simulated time until all players got MatchEnd (or the time limit).
static uint64_t runUntilEnd(net::Server& srv, std::vector<NetPlayer*> ps, uint64_t& now, uint64_t limitMs,
                            const std::function<void(uint64_t)>& hook = nullptr) {
    const uint64_t start = now;
    for (; now - start < limitMs; now += 5) {
        srv.update(now);
        for (auto* p : ps) pump(*p, now, 0.005);
        if (hook) hook(now - start);
        bool all = true;
        for (auto* p : ps) all &= p->ended || !p->net;
        if (all) break;
    }
    return now - start;
}

// Re-simulate the server's replay offline: it must reproduce the players' final state exactly.
// expectHash 0: accept the replay's own final checksum (a server verdict). result: the winner it re-simulates to.
static bool verifyLatestReplay(uint64_t expectHash, std::string* name = nullptr, const std::vector<Command>* truth = nullptr,
                               int* result = nullptr, Replay* out = nullptr) {
    std::filesystem::path latest;
    std::error_code ec;
    for (auto& e : std::filesystem::directory_iterator(replayDir, ec))
        if (latest.empty() || e.last_write_time() > std::filesystem::last_write_time(latest)) latest = e.path();
    Replay rep;
    if (latest.empty() || !rep.load(latest.string())) return false;
    if (name) *name = latest.filename().string();
    if (hashFileContents({rep.rulesPath, rep.mapPath}) != rep.dataHash) return false;
    SimConfig cfg; cfg.seed = rep.seed; cfg.tickRate = rep.tickRate; cfg.inputDelayTicks = rep.inputDelay;
    Simulation sim(cfg, std::make_unique<game::GameCore>());
    sim.setup(Json::parseFile(rep.rulesPath), Json::parseFile(rep.mapPath));
    for (auto& c : rep.commands) sim.inject(c);
    if (truth) {
        size_t i = 0;
        for (; i < rep.commands.size() && i < truth->size(); ++i) if (!(rep.commands[i] == (*truth)[i])) break;
        if (i < rep.commands.size()) {
            auto& r = rep.commands[i];
            std::printf("    first difference at #%zu: replay tick %u p%u type %u seq %u", i, r.tick, r.player, r.type, r.seq);
            if (i < truth->size()) { auto& t = (*truth)[i]; std::printf(" | client tick %u p%u type %u seq %u", t.tick, t.player, t.type, t.seq); }
            std::printf(" (replay %zu cmds, client %zu)\n", rep.commands.size(), truth->size());
        }
    }
    size_t ci = 0;
    while (sim.tick() < rep.endTick) {
        sim.step();
        if (ci < rep.checksums.size() && rep.checksums[ci].first == sim.tick()) { if (sim.checksum() != rep.checksums[ci].second) return false; ++ci; }
    }
    std::printf("    replay %s: %u ticks, %zu commands, %zu/%zu checkpoints ok\n", latest.filename().string().c_str(), rep.endTick,
                rep.commands.size(), ci, rep.checksums.size());
    if (result) *result = sim.result();
    if (out) *out = rep;
    return sim.checksum() == rep.finalChecksum && (expectHash == 0 || rep.finalChecksum == expectHash) && ci == rep.checksums.size();
}

// A client's own recording (lockstep-module L3): replays bit for bit, and keyframes seek back and forth in it.
static bool verifyClientRecording(NetPlayer& p, const std::string& game, const std::string& mapFile) {
    auto* s = p.net->session();
    if (!s || !p.sim) return false;
    net::lockstep::ReplaySource src{"game", game + "/rules.json", game + "/" + mapFile, 0};
    src.dataHash = hashFileContents({src.rulesPath, src.mapPath});
    const Replay rep = net::lockstep::recordMatch(*p.sim, *s, src, p.net->match().settings.checksumInterval);
    if (rep.endTick == 0 || rep.checksums.size() < 3 || rep.endTick > p.sim->tick()) { std::printf("    empty client recording\n"); return false; }
    Replay back;
    if (!back.decode(rep.encode()) || !back.playableHere()) return false;
    SimConfig cfg; cfg.seed = back.seed; cfg.tickRate = back.tickRate; cfg.inputDelayTicks = back.inputDelay;
    Simulation sim(cfg, std::make_unique<game::GameCore>());
    sim.setup(Json::parseFile(back.rulesPath), Json::parseFile(back.mapPath));
    for (auto& c : back.commands) sim.inject(c);
    ReplayKeyframes keys(back.checksumInterval * 4, 16);
    keys.observe(sim);
    size_t ci = 0;
    while (sim.tick() < back.endTick) {
        sim.step(); keys.observe(sim);
        if (ci < back.checksums.size() && back.checksums[ci].first == sim.tick()) { if (sim.checksum() != back.checksums[ci].second) return false; ++ci; }
    }
    if (ci != back.checksums.size() || sim.checksum() != back.finalChecksum) return false;
    // Seek back to a checksum tick in the middle, then forward to another: both states match the recording.
    const auto mid = back.checksums[back.checksums.size() / 2], early = back.checksums[1], late = back.checksums[back.checksums.size() - 2];
    if (!keys.seek(sim, mid.first) || sim.tick() != mid.first || sim.checksum() != mid.second) return false;
    if (!keys.seek(sim, early.first) || sim.checksum() != early.second) return false;
    if (!keys.seek(sim, late.first) || sim.checksum() != late.second) return false;
    if (keys.size() > 16) return false;
    std::printf("    %s client recording: %u ticks, %zu commands, %zu checkpoints, %zu keyframes (every %u)\n", p.name.c_str(),
                back.endTick, back.commands.size(), back.checksums.size(), keys.size(), keys.interval());
    return true;
}

static void printSession(NetPlayer& p) {
    auto* s = p.net->session();
    if (!s) return;
    auto& st = s->stats();
    std::printf("    %-6s slot %u: result %d at tick %u, rollbacks %u (max %u, resim %u), predicted %u, stalls %u\n", p.name.c_str(),
                p.net->match().localSlot, s->confirmedResult(), s->resultTick(), st.rollbacks, st.maxRollback, st.resimulatedTicks,
                st.predictedTicks, st.stallUpdates);
}

TEST(net_room_match_with_rollback_and_spectator) {
    net::Server srv(testServerConfig());
    NetPlayer a{"Alice", kMushrooms}, b{"Bob", kMushrooms}, spec{"Watcher", kMushrooms};
    connectPlayer(srv, a, {35, 50, 1}, 101);   // high jitter: predictions miss, rollbacks happen
    connectPlayer(srv, b, {25, 50, 2}, 202);
    connectPlayer(srv, spec, {60, 10, 3}, 303);
    uint64_t now = 1000;
    auto step = [&](int ms) { for (int i = 0; i < ms; i += 5, now += 5) { srv.update(now); pump(a, now, .005); pump(b, now, .005); pump(spec, now, .005); } };
    step(300);
    CHECK(a.net->phase() == net::NetClient::Phase::Online && b.net->phase() == net::NetClient::Phase::Online);
    auto maps = net::describeGameMaps(kMushrooms);
    net::RoomSettings rs; rs.rollbackWindow = 10;
    a.net->createRoom("Test room", maps[0], rs);
    step(300);
    CHECK(a.net->room() && a.net->isHost());
    b.net->refreshRooms();
    step(300);
    CHECK(b.net->rooms().size() == 1);
    if (b.net->rooms().empty()) return;
    b.net->joinRoom(b.net->rooms()[0].id, 12345);         // wrong data hash: refused
    step(300);
    CHECK(!b.net->room());
    CHECK(std::count(b.log.begin(), b.log.end(), "net.error.data_mismatch") == 1);
    b.net->joinRoom(b.net->rooms()[0].id, maps[0].dataHash);
    step(300);
    CHECK(b.net->room() && b.net->room()->slots.size() == 2);
    a.net->startMatch();                                  // Bob not ready yet
    step(300);
    CHECK(!a.net->inMatch());
    CHECK(std::count(a.log.begin(), a.log.end(), "net.error.not_ready") == 1);
    b.net->setReady(true);
    step(300);
    a.net->startMatch();
    step(300);
    CHECK(a.net->inMatch() && b.net->inMatch());
    bool specJoined = false;
    runUntilEnd(srv, {&a, &b, &spec}, now, 400000, [&](uint64_t t) {
        if (!specJoined && t > 20000) { spec.net->joinRoom(a.net->room()->id, maps[0].dataHash, true); specJoined = true; }
    });
    printSession(a); printSession(b); printSession(spec);
    CHECK(a.ended && b.ended && a.endResult > 0 && a.endResult == b.endResult);
    CHECK(!a.desync && !b.desync && !spec.desync);
    auto* sa = a.net->session(); auto* sb = b.net->session(); auto* ss = spec.net->session();
    CHECK(sa && sb && ss);
    if (!sa || !sb || !ss) return;
    CHECK(sa->resultTick() == sb->resultTick() && sa->resultHash() == sb->resultHash());
    CHECK(sa->stats().rollbacks > 0);
    // The spectator joined late, caught up from history and saw the same ending.
    for (int i = 0; i < 2000 && !ss->confirmedResult(); ++i) { now += 5; srv.update(now); pump(spec, now, .005); }
    CHECK(ss->confirmedResult() == sa->confirmedResult() && ss->resultHash() == sa->resultHash());
    CHECK(verifyLatestReplay(sa->resultHash()));
    CHECK(verifyClientRecording(a, kMushrooms, maps[0].file));   // rolled back during the match
    CHECK(verifyClientRecording(b, kMushrooms, maps[0].file));
}

TEST(net_matchmaking_lockstep_reconnect_skirmish) {
    net::Server srv(testServerConfig());
    NetPlayer a{"Ann", kSkirmish}, b{"Ben", kSkirmish};
    connectPlayer(srv, a, {40, 15, 4}, 111);
    connectPlayer(srv, b, {20, 5, 5}, 222);
    uint64_t now = 1000;
    for (int i = 0; i < 60; ++i, now += 5) { srv.update(now); pump(a, now, .005); pump(b, now, .005); }
    CHECK(a.net->queues().size() == 2);
    auto maps = net::describeGameMaps(kSkirmish);
    a.net->joinQueue("1v1", maps);
    b.net->joinQueue("1v1", maps);
    uint64_t droppedToken = 0;
    bool dropped = false, back = false;
    runUntilEnd(srv, {&a, &b}, now, 2000000, [&](uint64_t t) {
        if (!dropped && t > 60000) {            // Ben's game crashes one minute in...
            droppedToken = b.net->reconnectToken();
            b.net.reset(); b.sim.reset(); b.bots.clear();
            dropped = true;
        }
        if (dropped && !back && t > 75000) {    // ...and comes back 15 s later, catching up from history
            connectPlayer(srv, b, {20, 5, 6}, 222, droppedToken);
            back = true;
        }
        if (t == 100000) a.paused = true;       // Ann freezes for 2 s: Ben must not freeze with her
        if (t == 102000) a.paused = false;
    });
    printSession(a); printSession(b);
    CHECK(dropped && back);
    CHECK(a.ended && b.ended && a.endResult > 0 && a.endResult == b.endResult);
    CHECK(!a.desync && !b.desync);
    auto* sa = a.net->session(); auto* sb = b.net->session();
    CHECK(sa && sb && sa->resultHash() == sb->resultHash());
    if (sa) CHECK(sa->stats().rollbacks == 0);  // lockstep queue: rollbackWindow 0
    if (sa) CHECK(verifyLatestReplay(sa->resultHash(), nullptr, &a.sim->executedCommands()));
    CHECK(srv.rating("1v1", 111) != 1000 && srv.rating("1v1", 111) + srv.rating("1v1", 222) == 2000);
}

TEST(net_matchmaking_fills_with_bots) {
    net::Server srv(testServerConfig());
    NetPlayer a{"Solo", kMushrooms};
    connectPlayer(srv, a, {30, 10, 7}, 333);
    uint64_t now = 1000;
    for (int i = 0; i < 60; ++i, now += 5) { srv.update(now); pump(a, now, .005); }
    a.net->joinQueue("1v1bots", net::describeGameMaps(kMushrooms));
    runUntilEnd(srv, {&a}, now, 400000);
    printSession(a);
    CHECK(a.net->inMatch() && a.net->match().controlled.size() == 2);   // own slot + the bot
    CHECK(a.ended && a.endResult > 0 && !a.desync);
}

TEST(net_desync_is_detected) {
    net::Server srv(testServerConfig());
    NetPlayer a{"A", kMushrooms}, b{"B", kMushrooms};
    connectPlayer(srv, a, {20, 0, 8}, 1);
    connectPlayer(srv, b, {20, 0, 9}, 2);
    uint64_t now = 1000;
    for (int i = 0; i < 60; ++i, now += 5) { srv.update(now); pump(a, now, .005); pump(b, now, .005); }
    auto maps = net::describeGameMaps(kMushrooms);
    a.net->createRoom("r", maps[0]);
    for (int i = 0; i < 60; ++i, now += 5) { srv.update(now); pump(a, now, .005); pump(b, now, .005); }
    b.net->refreshRooms();
    for (int i = 0; i < 60; ++i, now += 5) { srv.update(now); pump(a, now, .005); pump(b, now, .005); }
    if (b.net->rooms().empty()) { CHECK(false); return; }
    b.net->joinRoom(b.net->rooms()[0].id, maps[0].dataHash);
    for (int i = 0; i < 60; ++i, now += 5) { srv.update(now); pump(a, now, .005); pump(b, now, .005); }
    b.net->setReady(true);
    for (int i = 0; i < 60; ++i, now += 5) { srv.update(now); pump(a, now, .005); pump(b, now, .005); }
    a.net->startMatch();
    bool tampered = false;
    for (int i = 0; i < 4000 && !a.desync; ++i, now += 5) {
        srv.update(now); pump(a, now, .005); pump(b, now, .005);
        if (!tampered && b.sim && b.sim->tick() > 100) { b.sim->rng().next(); tampered = true; } // a "bug" on one machine
    }
    CHECK(tampered && a.desync && b.desync);
    // lockstep-module L3: A's own confirmed recording, replayed on this machine, reproduces the exact state A sent
    // for the desync tick: the in-client desync report describes the state the server compared.
    auto* sa = a.net->session();
    CHECK(sa && a.desyncTick > 0);
    if (!sa) return;
    net::lockstep::ReplaySource src{"game", kMushrooms + "/rules.json", kMushrooms + "/" + maps[0].file, 0};
    src.dataHash = hashFileContents({src.rulesPath, src.mapPath});
    const Replay rep = net::lockstep::recordMatch(*a.sim, *sa, src, a.net->match().settings.checksumInterval);
    CHECK(rep.endTick >= a.desyncTick);
    uint64_t sent = 0;
    for (auto& [t, h] : sa->confirmedChecksums()) if (t == a.desyncTick) sent = h;
    CHECK(sent != 0);
    net::lockstep::DesyncReport report;
    std::string err;
    auto make = [](const Replay& r) {
        SimConfig cfg; cfg.seed = r.seed; cfg.tickRate = r.tickRate; cfg.inputDelayTicks = r.inputDelay;
        auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
        sim->setup(Json::parseFile(r.rulesPath), Json::parseFile(r.mapPath));
        return sim;
    };
    CHECK(net::lockstep::captureDesyncFromReplay(rep, a.desyncTick, make, report, 2, false, &err));
    CHECK(report.tick == a.desyncTick && report.checksum == sent && !report.sections.entries.empty());
}

TEST(net_real_sockets_udp_and_websocket) {
    net::ServerConfig cfg = testServerConfig();
    cfg.udpPort = 0; cfg.wsPort = 0;
    net::Server probe(cfg);
    // Ephemeral ports: open listeners on port 0 by asking the OS, then point clients at them.
    cfg.udpPort = 39000 + uint16_t(net::nowMs() % 2000); cfg.wsPort = cfg.udpPort + 1;
    net::Server srv(cfg);
    std::string err;
    CHECK(srv.listen(&err));
    if (!err.empty()) { std::printf("    %s\n", err.c_str()); return; }
    NetPlayer a{"Udp", kMushrooms}, b{"Ws", kMushrooms};
    const auto game = gameIdOf(kMushrooms);
    net::LanDiscovery advert, browser;
    CHECK(advert.advertise(game, "Socket test", srv.udpPort()));
    CHECK(browser.browse(game, "127.0.0.1"));
    const auto discoveryStart = net::nowMs();
    while (browser.hosts().empty() && net::nowMs() - discoveryStart < 3000) {
        browser.update(net::nowMs());
        advert.update(net::nowMs());
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(!browser.hosts().empty());
    if (browser.hosts().empty()) return;
    const std::string address = browser.hosts().begin()->first;
    CHECK(address == "127.0.0.1:" + std::to_string(srv.udpPort()));
    browser.close();
    a.net = std::make_unique<net::NetClient>(net::connectTo(address), net::ClientIdentity{"Udp", game, 1});
    b.net = std::make_unique<net::NetClient>(net::connectTo("ws://127.0.0.1:" + std::to_string(srv.wsPort())), net::ClientIdentity{"Ws", gameIdOf(kMushrooms), 2});
    auto maps = net::describeGameMaps(kMushrooms);
    uint64_t last = net::nowMs();
    int stage = 0;
    const uint64_t t0 = net::nowMs();
    while (net::nowMs() - t0 < 8000) {
        const uint64_t now = net::nowMs();
        const double dt = double(now - last) / 1000.0; last = now;
        srv.update(now); pump(a, now, dt); pump(b, now, dt);
        if (stage == 0 && a.net->phase() == net::NetClient::Phase::Online && b.net->phase() == net::NetClient::Phase::Online) { a.net->createRoom("real", maps[0]); stage = 1; }
        if (stage == 1 && a.net->room()) { b.net->refreshRooms(); stage = 2; }
        if (stage == 2 && !b.net->rooms().empty()) { b.net->joinRoom(b.net->rooms()[0].id, maps[0].dataHash); stage = 3; }
        if (stage == 3 && b.net->room()) { b.net->setReady(true); stage = 4; }
        if (stage == 4 && a.net->room() && a.net->room()->slots[1].ready) { a.net->startMatch(); stage = 5; }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(stage == 5 && a.sim && b.sim);
    if (!a.sim || !b.sim) return;
    auto* sa = a.net->session(); auto* sb = b.net->session();
    std::printf("    real sockets: udp at tick %u (confirmed %u, rtt %u), ws at tick %u (confirmed %u, rtt %u)\n", sa->tick(), sa->confirmedNext(),
                a.net->rttMs(), sb->tick(), sb->confirmedNext(), b.net->rttMs());
    CHECK(sa->confirmedNext() > 60 && sb->confirmedNext() > 60);      // a few seconds of play went through
    CHECK(!a.desync && !b.desync);
    CHECK(std::abs(int(sa->tick()) - int(sb->tick())) < 10);
    (void)probe;
}


// ---------------- leaving, server verdicts, delta resume ----------------
// Room with two mushroom players; returns once both are in the match.
static bool startRoomMatch(net::Server& srv, NetPlayer& a, NetPlayer& b, uint64_t& now, net::RoomSettings rs = {}) {
    auto step = [&](int ms) { for (int i = 0; i < ms; i += 5, now += 5) { srv.update(now); pump(a, now, .005); pump(b, now, .005); } };
    step(200);
    auto maps = net::describeGameMaps(a.gameDir);
    a.net->createRoom("r", maps[0], rs);
    step(200);
    b.net->refreshRooms();
    step(200);
    if (b.net->rooms().empty()) return false;
    b.net->joinRoom(b.net->rooms()[0].id, maps[0].dataHash);
    step(200);
    b.net->setReady(true);
    step(200);
    a.net->startMatch();
    step(300);
    return a.net->inMatch() && b.net->inMatch();
}

static bool hasSurrender(const Replay& rep, uint8_t slot) {
    for (auto& c : rep.commands) if (c.type == game::kCmdSurrender && c.player == slot) return true;
    return false;
}

TEST(net_leaving_is_a_surrender_in_the_simulation) {
    net::Server srv(testServerConfig());
    NetPlayer a{"Stayer", kMushrooms}, b{"Leaver", kMushrooms};
    connectPlayer(srv, a, {30, 10, 21}, 501);
    connectPlayer(srv, b, {30, 10, 22}, 502);
    uint64_t now = 1000;
    CHECK(startRoomMatch(srv, a, b, now));
    const uint8_t aTeam = a.sim ? a.sim->player(a.net->match().localSlot)->team : 0;
    const uint8_t bSlot = b.net->match().localSlot;
    runUntilEnd(srv, {&a}, now, 200000, [&](uint64_t t) { if (t == 15000) b.net->leaveMatch(); });
    CHECK(a.ended && a.endResult == aTeam);
    CHECK(std::count(a.log.begin(), a.log.end(), "net.player.left") == 1);
    auto* sa = a.net->session();
    Replay rep; int res = 0;
    CHECK(sa && verifyLatestReplay(sa->resultHash(), nullptr, nullptr, &res, &rep));
    CHECK(res == aTeam && hasSurrender(rep, bSlot));                  // the replay shows why the match ended
}

TEST(net_server_decides_when_nobody_reports) {
    net::ServerConfig cfg = testServerConfig();
    cfg.reconnectGraceSec = 2;
    net::Server srv(cfg);
    NetPlayer a{"Silent", kMushrooms}, b{"Quitter", kMushrooms};
    connectPlayer(srv, a, {30, 10, 23}, 601);
    connectPlayer(srv, b, {30, 10, 24}, 602);
    uint64_t now = 1000;
    for (int i = 0; i < 60; ++i, now += 5) { srv.update(now); pump(a, now, .005); pump(b, now, .005); }
    auto maps = net::describeGameMaps(kMushrooms);
    a.net->joinQueue("1v1", maps);
    b.net->joinQueue("1v1", maps);
    uint8_t aTeam = 0, bSlot = 0;
    for (int i = 0; i < 3000; ++i, now += 5) {           // 15 s of play
        srv.update(now); pump(a, now, .005); pump(b, now, .005);
        if (a.sim && !aTeam) aTeam = a.sim->player(a.net->match().localSlot)->team;
    }
    CHECK(a.net->inMatch() && b.net->inMatch());
    if (!b.net->inMatch()) return;
    bSlot = b.net->match().localSlot;
    b.net->leaveMatch();       // surrenders...
    a.paused = true;           // ...and the winner freezes before it can report, then its connection dies
    for (int i = 0; i < 40; ++i, now += 5) { srv.update(now); pump(b, now, .005); }
    a.net.reset();             // the client dies (net before sim: the session detaches from the sim)
    const uint64_t t0 = net::nowMs();
    for (int i = 0; i < 2000 || (srv.busy() && net::nowMs() - t0 < 60000); ++i, now += 5) {
        srv.update(now); pump(b, now, .005);
        if (srv.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(!srv.busy() && srv.stats().verdicts == 1);
    CHECK(srv.rating("1v1", 601) > 1000 && srv.rating("1v1", 602) < 1000);   // the server's verdict counts
    Replay rep; int res = 0;
    CHECK(verifyLatestReplay(0, nullptr, nullptr, &res, &rep));
    CHECK(res == aTeam && hasSurrender(rep, bSlot));
}

TEST(net_crashing_out_still_costs_rating) {
    net::ServerConfig cfg = testServerConfig();
    cfg.reconnectGraceSec = 2;
    net::Server srv(cfg);
    NetPlayer a{"Winner", kMushrooms}, b{"RageQuit", kMushrooms};
    connectPlayer(srv, a, {30, 10, 25}, 801);
    connectPlayer(srv, b, {30, 10, 26}, 802);
    uint64_t now = 1000;
    for (int i = 0; i < 60; ++i, now += 5) { srv.update(now); pump(a, now, .005); pump(b, now, .005); }
    auto maps = net::describeGameMaps(kMushrooms);
    a.net->joinQueue("1v1", maps);
    b.net->joinQueue("1v1", maps);
    runUntilEnd(srv, {&a}, now, 200000, [&](uint64_t t) {
        if (t < 15000) pump(b, now, .005);
        if (t == 15000) { b.net.reset(); b.sim.reset(); }      // the game is killed and never comes back
    });
    CHECK(a.ended && a.endResult > 0);
    CHECK(std::count(a.log.begin(), a.log.end(), "net.player.dropped") == 1 && std::count(a.log.begin(), a.log.end(), "net.player.left") == 1);
    CHECK(srv.rating("1v1", 801) > 1000 && srv.rating("1v1", 802) < 1000);
}

TEST(net_server_verdict_matches_offline_on_a_tile_map) {
    // The server's re-simulation must load maps exactly like the game: 2D tile maps get their tileset.
    const std::string dir = aiverse::platform::templatesDir(AIVERSE_SOURCE_DIR) + "/tiles2d";
    Json manifest = Json::parseFile(dir + "/game.json");
    const std::string mapFile = manifest["maps"][size_t(0)].getStr("file");
    auto data = netgame::loadMatchData(dir, mapFile);
    SimConfig cfg; cfg.seed = 9;
    auto sim = netgame::makeSimulation(data.module, cfg);
    sim->setup(data.rules, data.map);
    std::vector<game::ComputerPlayer> bots;
    for (auto& p : sim->players()) bots.emplace_back(p.slot, 9);
    std::vector<std::pair<uint32_t, uint64_t>> checks;
    while (sim->tick() < 3000 && sim->result() == 0) {
        for (auto& b : bots) b.update(*sim);
        sim->step();
        if (sim->tick() % 100 == 0) checks.emplace_back(sim->tick(), sim->checksum());
    }
    net::ArbiterJob job;
    job.gameId = manifest.getStr("id"); job.mapFile = mapFile; job.seed = 9;
    job.dataHash = hashFileContents({dir + "/" + manifest.getStr("rules", "rules.json"), dir + "/" + mapFile});
    job.endTick = sim->tick(); job.commands = sim->executedCommands(); job.checkpoints = checks;
    auto res = netgame::makeArbiter({{job.gameId, dir}})(job);
    CHECK(res.ok && res.mismatchTick == 0 && res.tick == sim->tick() && res.hash == sim->checksum() && res.result == sim->result());
    if (!res.ok) std::printf("    arbiter: %s\n", res.error.c_str());
    job.dataHash ^= 1;   // a player with other data: the server refuses to judge
    CHECK(!netgame::makeArbiter({{job.gameId, dir}})(job).ok);
}

// The browser transport has no control-frame timing. Drive the application protocol with a virtual clock.
TEST(net_pong_rtt_fallback) {
    struct Link final : net::Conn {
        std::deque<net::Bytes> inbox;
        uint64_t ping = 0;
        uint32_t native = 0;
        bool closed = false;
        void send(const net::Bytes& msg) override {
            ByteReader r(msg.data(), msg.size());
            if (net::Msg(r.u8()) == net::Msg::Ping) ping = r.u64();
        }
        bool recv(net::Bytes& msg) override {
            if (inbox.empty()) return false;
            msg = std::move(inbox.front());
            inbox.pop_front();
            return true;
        }
        void update(uint64_t) override {}
        net::ConnState state() const override { return closed ? net::ConnState::Closed : net::ConnState::Connected; }
        void close() override { closed = true; }
        uint32_t rttMs() const override { return native; }
        std::string describe() const override { return "test clock"; }
        void pong(uint64_t stamp) {
            net::Writer w(net::Msg::Pong);
            w.u64(stamp);
            w.u32(0);
            inbox.push_back(w.buf);
        }
    };
    for (uint32_t delay : {50u, 100u, 200u}) {
        auto sim = makeSim(kSkirmish, "maps/valley.json", 1);
        auto link = std::make_unique<Link>();
        auto* wire = link.get();
        net::NetClient client(std::move(link), net::ClientIdentity{});
        net::WelcomeMsg welcome;
        welcome.reconnectToken = 7;
        wire->inbox.push_back(net::encode(welcome));
        client.update(3000);
        CHECK(wire->ping == 3000);
        wire->pong(wire->ping - 1);
        wire->pong(wire->ping);
        wire->inbox.back().pop_back(); // truncated server tick
        client.update(3010);
        CHECK(client.rttMs() == 0);
        wire->pong(wire->ping);
        wire->inbox.push_back(net::encode(net::MatchStartMsg{}));
        wire->inbox.push_back(net::encode(net::TickBatchMsg{}));
        client.update(3000 + delay);
        CHECK(client.rttMs() == delay);
        client.attach(*sim);
        CHECK(client.session() != nullptr);
        if (!client.session()) return;
        const auto offset = int32_t(delay * sim->tickRate() / 2000);
        CHECK(client.session()->drift(3000 + delay) == -offset);
        wire->pong(wire->ping); // duplicate must not skew the estimate
        wire->inbox.push_back(net::encode(net::TickBatchMsg{}));
        client.update(3300);
        CHECK(client.rttMs() == delay && client.session()->drift(3300) == -offset);
        client.update(5100);
        CHECK(wire->ping == 5100);
        wire->pong(wire->ping);
        client.update(5100 + delay + 80);
        CHECK(client.rttMs() == delay + 10);
        wire->native = 17;
        CHECK(client.rttMs() == 17);
        wire->close();
        client.setReconnect([] { return std::make_unique<Link>(); });
        client.update(5500);
        CHECK(client.rttMs() == 0);
    }
}

// Wraps a client connection so a test can cut it like a dead network link.
struct CuttableConn final : net::Conn {
    std::unique_ptr<net::Conn> inner;
    std::shared_ptr<bool> cut;
    CuttableConn(std::unique_ptr<net::Conn> c, std::shared_ptr<bool> flag) : inner(std::move(c)), cut(std::move(flag)) {}
    void send(const net::Bytes& m) override { if (!*cut) inner->send(m); }
    bool recv(net::Bytes& m) override { return !*cut && inner->recv(m); }
    void update(uint64_t now) override { if (!*cut) inner->update(now); }
    net::ConnState state() const override { return *cut ? net::ConnState::Closed : inner->state(); }
    void close() override { inner->close(); }
    uint32_t rttMs() const override { return inner->rttMs(); }
    std::string describe() const override { return "cuttable " + inner->describe(); }
};

TEST(net_network_drop_resumes_with_a_delta) {
    net::Server srv(testServerConfig());
    NetPlayer a{"Subway", kMushrooms}, b{"Home", kMushrooms};
    uint64_t now = 1000, outageEnd = 0;
    auto cut = std::make_shared<bool>(false);
    auto open = [&](net::LoopbackOptions link) -> std::unique_ptr<net::Conn> {
        auto [c, sv] = net::makeLoopbackPair(link);
        srv.addConnection(std::move(sv));
        *cut = false;
        return std::make_unique<CuttableConn>(std::move(c), cut);
    };
    a.net = std::make_unique<net::NetClient>(open({30, 20, 31}), net::ClientIdentity{"Subway", gameIdOf(kMushrooms), 701});
    a.net->setReconnect([&]() -> std::unique_ptr<net::Conn> { return now < outageEnd ? nullptr : open({30, 20, 32}); });
    connectPlayer(srv, b, {30, 20, 33}, 702);
    net::RoomSettings rs; rs.rollbackWindow = 8;
    CHECK(startRoomMatch(srv, a, b, now, rs));
    Simulation* simBefore = a.sim.get();
    net::RollbackSession* sessionBefore = a.net->session();
    uint32_t tickAtCut = 0;
    runUntilEnd(srv, {&a, &b}, now, 400000, [&](uint64_t t) {
        if (t == 20000) { *cut = true; outageEnd = now + 3000; tickAtCut = a.sim->tick(); }   // 3 s without network
    });
    printSession(a); printSession(b);
    CHECK(tickAtCut > 0 && std::count(a.log.begin(), a.log.end(), "net.reconnecting") == 1);
    CHECK(a.matchStarts == 1);                                          // no second MatchStart: nothing rebuilt
    CHECK(a.sim.get() == simBefore && a.net->session() == sessionBefore);
    CHECK(a.ended && b.ended && a.endResult == b.endResult && !a.desync && !b.desync);
    auto* sa = a.net->session(); auto* sb = b.net->session();
    CHECK(sa && sb && sa->resultHash() == sb->resultHash());
    if (sa) CHECK(sa->stats().resimulatedTicks < 200);                 // re-simulated the gap, not the match
    if (sa) CHECK(verifyLatestReplay(sa->resultHash()));
}

// ---------------- MARKUP pause in multiplayer (LivePatch Stage 47) ----------------
TEST(net_markup_pause_stops_everyone_at_one_tick) {
    net::MatchPauseMsg pm; pm.paused = 1; pm.bySlot = 2; pm.orphaned = 1; pm.tick = 1234; pm.byClient = 9; pm.byName = "Ann";
    {
        net::Bytes bytes = net::encode(pm);
        ByteReader r(bytes.data(), bytes.size());
        CHECK(net::Msg(r.u8()) == net::Msg::MatchPause);
        net::MatchPauseMsg d;
        CHECK(net::decode(r, d) && d.paused == 1 && d.bySlot == 2 && d.orphaned == 1 && d.tick == 1234 && d.byClient == 9 && d.byName == "Ann");
        net::MarkupPauseMsg on; on.on = 1;
        net::Bytes ob = net::encode(on);
        ByteReader r2(ob.data(), ob.size());
        net::MarkupPauseMsg od;
        CHECK(net::Msg(r2.u8()) == net::Msg::MarkupPause && net::decode(r2, od) && od.on == 1);
    }
    CHECK(uint8_t(net::Msg::MarkupPause) == 22 && uint8_t(net::Msg::MatchPause) == 79);   // appended: older peers skip them

    net::Server srv(testServerConfig());
    NetPlayer a{"Painter", kMushrooms}, b{"Watcher", kMushrooms};
    uint64_t now = 1000, outageEnd = 0;
    auto cut = std::make_shared<bool>(false);
    auto open = [&](net::LoopbackOptions link) -> std::unique_ptr<net::Conn> {
        auto [c, sv] = net::makeLoopbackPair(link);
        srv.addConnection(std::move(sv));
        *cut = false;
        return std::make_unique<CuttableConn>(std::move(c), cut);
    };
    connectPlayer(srv, a, {30, 15, 41}, 801);
    b.net = std::make_unique<net::NetClient>(open({40, 15, 42}), net::ClientIdentity{"Watcher", gameIdOf(kMushrooms), 802});
    b.net->setReconnect([&]() -> std::unique_ptr<net::Conn> { return now < outageEnd ? nullptr : open({40, 15, 43}); });
    net::RoomSettings rs; rs.rollbackWindow = 8;
    CHECK(startRoomMatch(srv, a, b, now, rs));
    auto step = [&](int ms) { for (int i = 0; i < ms; i += 5, now += 5) { srv.update(now); pump(a, now, .005); pump(b, now, .005); } };
    auto count = [](NetPlayer& p, const char* key) { return std::count(p.log.begin(), p.log.end(), std::string(key)); };
    step(3000);
    CHECK(a.sim && b.sim && a.net->session() && b.net->session());
    if (!a.sim || !b.sim || !a.net->session() || !b.net->session()) return;
    const uint32_t before = a.sim->tick();

    // A opens MARKUP: both stop at the same tick, with the same state, and both are told who paused.
    a.net->requestMarkupPause(true);
    step(2000);
    CHECK(a.net->matchPause() && b.net->matchPause());
    CHECK(a.net->pauseReached() && b.net->pauseReached());
    const uint32_t stopAt = a.net->matchPause() ? a.net->matchPause()->tick : 0;
    std::printf("    paused at tick %u (A was at %u when it asked)\n", stopAt, before);
    CHECK(stopAt > before && a.sim->tick() == stopAt && b.sim->tick() == stopAt);
    CHECK(a.sim->checksum() == b.sim->checksum());
    CHECK(count(a, "net.markup.paused") == 1 && count(b, "net.markup.paused") == 1);
    CHECK(a.net->pausedByMe() && a.net->canResumePause() && !b.net->pausedByMe() && !b.net->canResumePause());
    CHECK(b.net->matchPause() && b.net->matchPause()->byName == "Painter");
    step(3000);                                          // the match stays where it is
    CHECK(a.sim->tick() == stopAt && b.sim->tick() == stopAt);
    b.net->requestMarkupPause(false);                    // B may not lift A's pause
    step(1000);
    CHECK(a.sim->tick() == stopAt && b.sim->tick() == stopAt && b.net->matchPause());

    // A resumes: everyone runs again.
    a.net->requestMarkupPause(false);
    step(2000);
    CHECK(!a.net->matchPause() && !b.net->matchPause());
    CHECK(a.sim->tick() > stopAt + 20 && b.sim->tick() > stopAt + 20);
    CHECK(count(a, "net.markup.resumed") == 1 && count(b, "net.markup.resumed") == 1);

    // B pauses, then its link dies: the pause is orphaned and A may lift it; B comes back running.
    b.net->requestMarkupPause(true);
    step(1500);
    CHECK(a.net->pauseReached() && b.net->pauseReached() && !a.net->canResumePause());
    const uint32_t stop2 = a.sim->tick();
    *cut = true; outageEnd = now + 2000;
    step(1500);
    CHECK(count(a, "net.markup.paused_orphaned") == 1 && a.net->canResumePause());
    a.net->requestMarkupPause(true);                     // A's MARKUP takes the orphaned pause over
    step(500);
    CHECK(a.net->pausedByMe() && a.net->matchPause() && !a.net->matchPause()->orphaned && a.sim->tick() == stop2);
    a.net->requestMarkupPause(false);
    step(4000);
    CHECK(!a.net->matchPause() && !b.net->matchPause());
    CHECK(a.sim->tick() > stop2 + 20 && b.sim->tick() > stop2 + 20);
    runUntilEnd(srv, {&a, &b}, now, 400000);
    CHECK(a.ended && b.ended && a.endResult == b.endResult && !a.desync && !b.desync);
    auto* sa = a.net->session(); auto* sb = b.net->session();
    CHECK(sa && sb && sa->resultHash() == sb->resultHash());
    if (sa) CHECK(verifyLatestReplay(sa->resultHash()));
}

// ---------------- LivePatch edits in a paused network match (Stage 50) ----------------
TEST(net_markup_live_edit_reaches_everyone_at_the_stop_tick) {
    {
        net::LivePatchMsg m; m.tick = 77; m.byClient = 5; m.first = 2;
        LiveEdit e; e.op = LiveEditOp::Remove; e.entity = {4, 1};
        m.commands.push_back(encodeLiveEdit(e));
        net::Bytes bytes = net::encode(m, true);
        ByteReader r(bytes.data(), bytes.size());
        CHECK(net::Msg(r.u8()) == net::Msg::LivePatchApply);
        net::LivePatchMsg d;
        CHECK(net::decode(r, d) && d.tick == 77 && d.byClient == 5 && d.first == 2 && d.commands.size() == 1 &&
              sameLiveCommand(d.commands[0], m.commands[0]));
        net::LivePatchMsg bad = m; bad.commands[0].player = 1;   // only system live commands travel
        net::Bytes bb = net::encode(bad, false);
        ByteReader r2(bb.data(), bb.size());
        net::LivePatchMsg bd;
        CHECK(net::Msg(r2.u8()) == net::Msg::LivePatchCommit && !net::decode(r2, bd));
    }

    net::Server srv(testServerConfig());
    NetPlayer a{"Editor", kMushrooms}, b{"Peer", kMushrooms};
    uint64_t now = 1000, outageEnd = 0;
    auto cut = std::make_shared<bool>(false);
    auto open = [&](net::LoopbackOptions link) -> std::unique_ptr<net::Conn> {
        auto [c, sv] = net::makeLoopbackPair(link);
        srv.addConnection(std::move(sv));
        *cut = false;
        return std::make_unique<CuttableConn>(std::move(c), cut);
    };
    uint64_t outageA = 0;
    auto cutA = std::make_shared<bool>(false);
    auto openA = [&](net::LoopbackOptions link) -> std::unique_ptr<net::Conn> {
        auto [c, sv] = net::makeLoopbackPair(link);
        srv.addConnection(std::move(sv));
        *cutA = false;
        return std::make_unique<CuttableConn>(std::move(c), cutA);
    };
    a.net = std::make_unique<net::NetClient>(openA({30, 15, 51}), net::ClientIdentity{"Editor", gameIdOf(kMushrooms), 811});
    a.net->setReconnect([&]() -> std::unique_ptr<net::Conn> { return now < outageA ? nullptr : openA({30, 15, 54}); });
    b.net = std::make_unique<net::NetClient>(open({40, 15, 52}), net::ClientIdentity{"Peer", gameIdOf(kMushrooms), 812});
    b.net->setReconnect([&]() -> std::unique_ptr<net::Conn> { return now < outageEnd ? nullptr : open({40, 15, 53}); });
    net::RoomSettings rs; rs.rollbackWindow = 8;
    CHECK(startRoomMatch(srv, a, b, now, rs));
    auto step = [&](int ms) { for (int i = 0; i < ms; i += 5, now += 5) { srv.update(now); pump(a, now, .005); pump(b, now, .005); } };
    auto count = [](NetPlayer& p, const char* key) { return std::count(p.log.begin(), p.log.end(), std::string(key)); };
    step(3000);
    CHECK(a.sim && b.sim && a.net->session() && b.net->session());
    if (!a.sim || !b.sim || !a.net->session() || !b.net->session()) return;

    // Without the pause nobody may edit: the session owns the ticks.
    LiveEdit move; move.op = LiveEditOp::SetField; move.component = "Transform"; move.field = "pos";
    a.sim->world().each<game::Unit>([&](Entity e, game::Unit&) { if (move.entity == kNullEntity && !a.sim->world().has<game::Footprint>(e)) move.entity = e; });
    CHECK(move.entity != kNullEntity);
    move.value = {q16(Real::fromInt(3)), 0, q16(Real::fromInt(4))};
    CHECK(a.sim->applyLiveEdit(move) == LiveEditResult::Hosted);

    a.net->requestMarkupPause(true);
    step(2000);
    CHECK(a.net->pauseReached() && b.net->pauseReached());
    const uint32_t stopAt = a.sim->tick();
    CHECK(b.sim->tick() == stopAt && a.sim->checksum() == b.sim->checksum());

    // B is not the pauser: it may not edit or commit.
    b.sim->setLiveEditHold(b.net->pausedByMe() && b.net->pauseReached());
    CHECK(b.sim->applyLiveEdit(move) == LiveEditResult::Hosted);
    CHECK(!b.net->commitLivePatch({encodeLiveEdit(move)}));

    // A edits at the stop tick (MARKUP Accept), B's link is down while A commits.
    a.sim->setLiveEditHold(a.net->pausedByMe() && a.net->pauseReached());
    { auto r = a.sim->applyLiveEdit(move); CHECK(r == LiveEditResult::Ok); if (r != LiveEditResult::Ok) std::printf("    move: %s %s\n", liveEditResultName(r), a.sim->liveEditWhy().c_str()); }
    LiveEdit heal = move; heal.component = "Unit"; heal.field = "hp"; heal.value = {q16(Real::fromInt(1))};
    CHECK(a.sim->applyLiveEdit(heal) == LiveEditResult::Ok);
    const auto sent = a.sim->boundaryLiveCommands();
    CHECK(sent.size() == 2);
    CHECK(a.sim->checksum() != b.sim->checksum());
    // Both links are down while A commits and asks to resume: A resends after its reconnect, the server keeps
    // the edits once and B gets them after its own reconnect; A's resume waits for the server's acknowledgement.
    *cut = true; outageEnd = now + 1500;
    *cutA = true; outageA = now + 2500;
    CHECK(a.net->commitLivePatch(sent));
    CHECK(!a.net->livePatchAcknowledged());
    a.net->requestMarkupPause(false);                    // held until the server has the edits
    step(1000);
    CHECK(a.net->matchPause() && a.sim->tick() == stopAt && b.sim->tick() == stopAt);
    step(6000);                                          // both back; A resent, the server acknowledged, then resumed
    CHECK(a.net->livePatchAcknowledged());
    CHECK(b.net->livePatchTick() == stopAt && !b.net->livePatchPending());
    CHECK(count(b, "net.markup.patch_applied") == 1 && count(b, "net.markup.patch_refused") == 0);
    CHECK(count(a, "net.markup.patch_unsent") == 0);
    CHECK(!a.net->matchPause() && !b.net->matchPause() && a.sim->tick() > stopAt + 20 && b.sim->tick() > stopAt + 20);
    a.sim->setLiveEditHold(false);

    // The same match runs on with the edit on both sides, no desync, and the replay agrees.
    runUntilEnd(srv, {&a, &b}, now, 400000);
    CHECK(a.ended && b.ended && a.endResult == b.endResult && !a.desync && !b.desync);
    auto* sa = a.net->session(); auto* sb = b.net->session();
    CHECK(sa && sb && sa->resultHash() == sb->resultHash());
    if (sa) CHECK(verifyLatestReplay(sa->resultHash()));
}

// ---------------- localization of network texts ----------------
TEST(net_rating_signs_in_shipped_tables) {
    // The client supplies a positive magnitude. The bundled UI font supports ASCII signs.
    for (const auto& lang : i18n::siteLanguages()) {
        i18n::Localization loc;
        loc.addTable(lang, Json::parseFile(std::string(AIVERSE_SOURCE_DIR) + "/engine/assets/lang/" + lang + ".json"));
        loc.setLanguage(lang);
        CHECK(net::translate(loc, net::NetText("net.rating_up").num("delta", 18)).find("+18") != std::string::npos);
        CHECK(net::translate(loc, net::NetText("net.rating_down").num("delta", 18)).find("-18") != std::string::npos);
    }
}

TEST(net_texts_are_localization_keys) {
    auto readTable = [](const std::string& lang) {
        std::ifstream f(std::string(AIVERSE_SOURCE_DIR) + "/engine/assets/lang/" + lang + ".json");
        std::stringstream ss; ss << f.rdbuf();
        return Json::parse(ss.str());
    };
    i18n::Localization en, ru;
    en.addTable("en", readTable("en")); en.setLanguage("en");
    ru.addTable("en", readTable("en")); ru.addTable("ru", readTable("ru")); ru.setLanguage("ru");
    const auto& keys = net::netTextKeys();
    for (auto& k : keys) {
        CHECK(en.catalog("en")->find(k) != nullptr);
        CHECK(ru.catalog("ru")->find(k) != nullptr);
        if (!ru.catalog("ru")->find(k)) std::printf("    missing in ru: %s\n", k.c_str());
    }
    for (auto& k : g_seenKeys) {   // the code emits nothing outside the list
        CHECK(std::find(keys.begin(), keys.end(), k) != keys.end());
        if (std::find(keys.begin(), keys.end(), k) == keys.end()) std::printf("    unlisted key: %s\n", k.c_str());
    }
    CHECK(g_seenKeys.count("net.connected") && g_seenKeys.count("net.error.not_ready"));
    CHECK(net::translate(ru, net::NetText("net.player.left").str("name", "Bob").num("slot", 2)) == "Bob покинул игру");
    CHECK(net::translate(en, net::NetText("net.error.no_maps_for_queue").str("queue", "Custom")) == "No suitable maps for “Custom”");
    CHECK(net::translate(ru, net::NetText("net.error.no_maps_for_queue").str("queue", "@net.queue.2v2")) == "Нет подходящих карт для режима «2 на 2»");
    CHECK(net::translate(ru, net::NetText("net.player.dropped").str("name", "@net.player.unnamed").num("slot", 2)) == "Игрок 2 потерял соединение");
    CHECK(net::translate(en, net::NetText("net.player.left").str("name", "@@root").num("slot", 1)) == "@root left the game");
    CHECK(net::translate(ru, net::NetText("net.rating_down").num("delta", 18)) == "Рейтинг -18");
    CHECK(net::translate(ru, net::NetText("net.markup.paused").str("name", "Ann").num("slot", 1)) == "Ann открыл MARKUP: игра на паузе у всех");
    CHECK(net::displayName(ru, "@net.bot", 2) == "Бот 2");
    CHECK(net::displayName(en, "", 3) == "Player 3");
    CHECK(net::displayName(ru, "@net.queue.2v2", 0) == "2 на 2");     // titles from server.json
    CHECK(net::displayName(en, "@@admin", 1) == "@admin");            // a player's own "@" is escaped by the server
    // NetText survives the wire.
    net::ErrorMsg e; e.code = net::ErrorCode::RoomFull; e.text = net::NetText("net.error.no_maps_for_queue").str("queue", "x").num("n", -5);
    net::Bytes b = net::encode(e);
    ByteReader r(b.data() + 1, b.size() - 1);
    net::ErrorMsg d;
    CHECK(net::decode(r, d) && d.code == e.code && d.text == e.text);
    // Nothing user-facing in the network code is a hard-coded sentence any more.
    for (const char* f : {"/engine/net/NetClient.cpp", "/engine/net/server/Server.cpp", "/engine/net/server/ServerMatch.cpp", "/engine/net/server/Matchmaker.cpp"}) {
        std::ifstream in(std::string(AIVERSE_SOURCE_DIR) + f);
        std::string line; int n = 0, bad = 0;
        while (std::getline(in, line)) {
            ++n;
            const size_t comment = line.find("//");
            for (size_t i = 0; i + 1 < line.size() && i < comment; ++i)
                if ((uint8_t(line[i]) == 0xD0 || uint8_t(line[i]) == 0xD1) && uint8_t(line[i + 1]) >= 0x80) { ++bad; std::printf("    Cyrillic in code: %s:%d\n", f, n); break; }
        }
        CHECK(bad == 0);
    }
}

// ---- game speed of match modes in network play (Msg::ClockRate / ClockRateSet)
// A copy of the mushrooms game with a time limit that doubles the game speed after 10 game seconds.
static std::string speedGameDir() {
    namespace fs = std::filesystem;
    const fs::path dir = kReplayRoot / "speedgame";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::copy(kMushrooms, dir, fs::copy_options::recursive, ec);
    std::ifstream in(dir / "rules.json"); std::stringstream ss; ss << in.rdbuf(); in.close();
    std::string rules = ss.str();
    const size_t at = rules.find("\"victory\"");
    rules.insert(at, "\"modes\": {\"timeLimit\": {\"seconds\": 60, \"speed\": [{\"remaining\": 50, \"speed\": 2}]}},\n  ");
    std::ofstream(dir / "rules.json") << rules;
    return dir.string();
}

TEST(net_match_clock_follows_the_game_speed) {
    const std::string dir = speedGameDir();
    net::ServerConfig cfg = testServerConfig();
    cfg.gameDirs[gameIdOf(dir)] = dir;
    cfg.arbiter = netgame::makeArbiter(cfg.gameDirs);
    net::Server srv(cfg);
    NetPlayer a{"Fast A", dir}, b{"Fast B", dir};
    connectPlayer(srv, a, {30, 10, 31}, 601);
    connectPlayer(srv, b, {40, 10, 32}, 602);
    uint64_t now = 1000;
    CHECK(startRoomMatch(srv, a, b, now));
    auto step = [&](int ms) { for (int i = 0; i < ms; i += 5, now += 5) { srv.update(now); pump(a, now, .005); pump(b, now, .005); } };
    step(5000);                                        // 5 s in: still the nominal speed
    CHECK(a.net->session() && a.net->session()->clockRate() == 1.0 && b.net->session()->clockRate() == 1.0);
    const uint32_t t5 = a.sim->tick();
    CHECK(t5 > 80 && t5 < 115);
    step(7000);                                        // game second 10 passed: both simulations ask for speed 2
    CHECK(a.net->session()->clockRate() == 2.0 && b.net->session()->clockRate() == 2.0);
    const uint32_t t12 = a.sim->tick(), u12 = b.sim->tick();
    step(5000);                                        // 5 real seconds = 10 game seconds = 200 ticks
    CHECK(a.sim->tick() - t12 > 185 && a.sim->tick() - t12 < 215);
    CHECK(b.sim->tick() - u12 > 185 && b.sim->tick() - u12 < 215);
    CHECK(a.net->session()->stats().stallUpdates < 50);
    runUntilEnd(srv, {&a, &b}, now, 120000);
    CHECK(a.ended && b.ended && !a.desync && !b.desync && a.endResult == b.endResult);
    // time up after 60 game seconds: 10 at speed 1 + 50 at speed 2 = 35 real seconds (not 60)
    CHECK(now - 1000 < 50000);
    CHECK(a.net->session() && verifyLatestReplay(a.net->session()->resultHash()));
}

TEST(net_render_alpha_follows_session_clock) {
    auto sim = makeSim(kSkirmish, "maps/valley.json", 9);
    auto reference = makeSim(kSkirmish, "maps/valley.json", 9);
    net::RollbackSession ses(*sim, {}, {1}, [](uint32_t, const std::vector<Command>&) {}, [](uint32_t, uint64_t) {});
    ses.confirm(0, 400, {});
    CHECK(sim->tickRate() == 20 && ses.renderAlpha() == 0);
    for (int frame = 1; frame <= 60; ++frame) {
        int steps = ses.update(1.0 / 60, frame * 1000 / 60);
        for (int i = 0; i < steps; ++i) reference->step();
        CHECK(std::abs(sim->tick() + ses.renderAlpha() - frame / 3.0) < 1e-6);
        CHECK(sim->alpha() == 0);
    }
    CHECK(sim->tick() == reference->tick() && sim->checksum() == reference->checksum());
    ses.setStopTick(sim->tick());
    CHECK(ses.update(.2, 1200) == 0 && ses.renderAlpha() == 1);
    ses.setStopTick(UINT32_MAX);
    CHECK(ses.update(0, 1200) == 1 && ses.renderAlpha() == 0);
    CHECK(ses.update(1, 2200) == 8 && ses.renderAlpha() == 1);
}

TEST(net_render_alpha_survives_late_input_and_rate_change) {
    auto sim = makeSim(kSkirmish, "maps/valley.json", 9);
    net::RollbackSession ses(*sim, {}, {1}, [](uint32_t, const std::vector<Command>&) {}, [](uint32_t, uint64_t) {});
    CHECK(ses.update(.075, 75) == 1);
    Command late{}; late.player = 2; late.tick = 0;
    ses.confirm(0, 1, {late});
    CHECK(ses.update(0, 75) == 0 && ses.stats().rollbacks == 1);
    CHECK(std::abs(ses.renderAlpha() - .5) < 1e-6);
    ses.clockRate(sim->tick(), net::kClockRateOne / 2, 0, 75);
    CHECK(ses.update(.025, 100) == 0 && std::abs(ses.renderAlpha() - .75) < 1e-6);
}

TEST(net_clock_rate_messages_are_optional) {
    // encode / decode, bounds, and a session without a server answer keeps the nominal rate
    net::ClockRateMsg m; m.tick = 77; m.rate = net::kClockRateOne * 3 / 2;
    for (bool fromServer : {false, true}) {
        net::Bytes b = net::encode(m, fromServer);
        ByteReader r(b.data(), b.size());
        CHECK(net::Msg(r.u8()) == (fromServer ? net::Msg::ClockRateSet : net::Msg::ClockRate));
        net::ClockRateMsg d;
        CHECK(net::decode(r, d) && d.tick == 77 && d.rate == m.rate);
    }
    m.rate = net::kClockRateMax + 1;
    net::Bytes bad = net::encode(m, false);
    ByteReader r(bad.data(), bad.size()); r.u8();
    net::ClockRateMsg d;
    CHECK(!net::decode(r, d));
    CHECK(uint8_t(net::Msg::ClockRate) == 21 && uint8_t(net::Msg::ClockRateSet) == 78);   // appended: older peers skip them
    const std::string sdir = speedGameDir();
    auto sim = makeSim(sdir, net::describeGameMaps(sdir)[0].file, 5);
    int sent = 0;
    net::RollbackSession ses(*sim, {}, {1}, [](uint32_t, const std::vector<Command>&) {}, [](uint32_t, uint64_t) {});
    ses.setClockRateSender([&](uint32_t, uint32_t) { ++sent; });
    ses.confirm(0, 400, {});
    uint64_t now = 0;
    for (int i = 0; i < 2600; ++i, now += 5) ses.update(0.005, now);   // 13 s, no server clock: speed 2 asked, rate stays 1
    CHECK(sent == 1 && ses.clockRate() == 1.0 && sim->tick() > 250 && sim->tick() < 270);
}

// ---------------- desync diagnosis (lockstep-module L2) ----------------
TEST(desync_sections_keep_the_checksum_and_name_the_diverged_entity) {
    auto a = makeSim(kSkirmish, "maps/valley.json", 9);
    auto b = makeSim(kSkirmish, "maps/valley.json", 9);
    std::vector<game::ComputerPlayer> botsA, botsB;
    for (auto& p : a->players()) { botsA.emplace_back(p.slot, 9); botsB.emplace_back(p.slot, 9); }
    for (int i = 0; i < 300; ++i) {
        for (auto& bot : botsA) bot.update(*a);
        for (auto& bot : botsB) bot.update(*b);
        a->step(); b->step();
    }
    const uint64_t before = a->checksum();
    const auto coarse = a->checksumSections(1);
    CHECK(a->checksum() == before);   // a sectioned pass changes nothing
    CHECK(coarse.entries.size() > 5);
    CHECK(!coarse.entries.empty() && coarse.entries.front().name == "sim.tick");
    auto names = [](const HashSections& s) { std::set<std::string> n; for (auto& e : s.entries) n.insert(e.name); return n; };
    CHECK(names(coarse).count("game.units") == 1 && names(coarse).count("game.unit") == 0);
    const auto fine = a->checksumSections(2);
    CHECK(names(fine).count("game.unit") == 1);

    auto ra = net::lockstep::captureDesync(*a), rb = net::lockstep::captureDesync(*b);
    CHECK(ra.checksum == rb.checksum);
    auto same = net::lockstep::diffDesync(ra, rb);
    CHECK(same.comparable && !same.checksumsDiffer && same.sections.empty());

    // Diverge one unit's hit points on B only.
    Entity victim = kNullEntity;
    b->world().each<game::Unit>([&](Entity e, game::Unit& u) { if (victim == kNullEntity) { victim = e; u.hp = u.hp + Real::fromInt(1); } });
    CHECK(victim != kNullEntity);
    rb = net::lockstep::captureDesync(*b, 2, true);
    CHECK(!rb.state.empty());
    auto diff = net::lockstep::diffDesync(ra, rb);
    CHECK(diff.comparable && diff.checksumsDiffer);
    // Detail 2 moves each unit's bytes into its own section, so exactly that unit differs.
    if (diff.sections.size() != 1) std::printf("%s", net::lockstep::formatDesyncDiff(diff).c_str());
    CHECK(diff.sections.size() == 1);
    CHECK(!diff.sections.empty() && diff.sections[0].name == "game.unit" && diff.sections[0].id == victim.packed() &&
          diff.sections[0].kind == net::lockstep::SectionDiff::Kind::Changed);
    // Detail 1 names the unit list.
    auto ca = net::lockstep::captureDesync(*a, 1), cb = net::lockstep::captureDesync(*b, 1);
    auto coarseDiff = net::lockstep::diffDesync(ca, cb);
    CHECK(coarseDiff.sections.size() == 1 && coarseDiff.sections[0].name == "game.units");
    CHECK(net::lockstep::formatDesyncDiff(diff).find("game.unit") != std::string::npos);

    // Reports survive a file round trip.
    net::lockstep::DesyncReport back; std::string err;
    CHECK(back.decode(rb.encode(), &err));
    CHECK(back.tick == rb.tick && back.checksum == rb.checksum && back.state == rb.state &&
          back.sections.entries.size() == rb.sections.entries.size() && back.buildId == rb.buildId);
    CHECK(net::lockstep::diffDesync(ra, back).sections.size() == 1);
    rb.tick += 1;
    CHECK(!net::lockstep::diffDesync(ra, rb).comparable);
}

// ---------------- time-travel debugger (docs/time-travel.md) ----------------
// A bot match on skirmish recorded as a replay (commands + checkpoints every 20 ticks) and its straight-run checksums.
static Replay recordBotReplay(uint32_t ticks, std::vector<uint64_t>& straight) {
    auto sim = makeSim(kSkirmish, "maps/valley.json", 9);
    std::vector<game::ComputerPlayer> bots;
    for (auto& p : sim->players()) bots.emplace_back(p.slot, 9);
    Replay rep;
    rep.module = "game"; rep.rulesPath = kSkirmish + "/rules.json"; rep.mapPath = kSkirmish + "/maps/valley.json";
    rep.dataHash = hashFileContents({rep.rulesPath, rep.mapPath}); rep.seed = 9;
    rep.tickRate = sim->config().tickRate; rep.inputDelay = sim->config().inputDelayTicks;
    straight = {sim->checksum()};
    while (sim->tick() < ticks) {
        for (auto& bot : bots) bot.update(*sim);
        sim->step();
        straight.push_back(sim->checksum());
        if (sim->tick() % rep.checksumInterval == 0) rep.checksums.push_back({sim->tick(), straight.back()});
    }
    rep.endTick = sim->tick(); rep.finalChecksum = straight.back();
    rep.commands = sim->executedCommands();
    return rep;
}

static std::unique_ptr<Simulation> timeTravelSim(const Replay& r) {
    SimConfig cfg; cfg.seed = r.seed; cfg.tickRate = r.tickRate; cfg.inputDelayTicks = r.inputDelay;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(Json::parseFile(r.rulesPath), Json::parseFile(r.mapPath));
    return sim;
}

TEST(time_travel_seeks_any_tick_and_shows_component_values) {
    std::vector<uint64_t> straight;
    const Replay rep = recordBotReplay(400, straight);
    CHECK(!rep.commands.empty());
    net::lockstep::ReplaySession s; std::string err;
    CHECK(s.open(rep, timeTravelSim, &err, 50));
    CHECK(s.tick() == 0 && s.checksum() == straight[0]);
    // forward, back past several keyframes, forward again: every tick reproduces the straight run
    for (uint32_t t : {250u, 37u, 399u, 120u, 121u, 0u, 400u, 260u}) {
        CHECK(s.seek(t));
        CHECK(s.tick() == t && s.checksum() == straight[t]);
    }
    CHECK(s.seek(100000) && s.tick() == 400);   // clamped to the end
    CHECK(s.step(-15) && s.tick() == 385 && s.checksum() == straight[385]);
    CHECK(s.seek(240));
    CHECK(s.recordedChecksum() && *s.recordedChecksum() == straight[240]);
    CHECK(s.seek(241) && !s.recordedChecksum());
    CHECK(s.keyframes() > 2);
    const auto cmds = s.commandsIn(0, 400);
    CHECK(cmds.size() == rep.commands.size());

    // State with values: a value-capturing pass changes no checksum and labels unit components.
    const uint64_t before = s.checksum();
    const auto state = s.capture(2, true);
    CHECK(s.checksum() == before && state.checksum == before && state.sections.captureValues);
    std::set<std::string> components;
    size_t unitSections = 0;
    for (auto& e : state.sections.entries) {
        if (e.name != "game.unit") continue;
        ++unitSections;
        CHECK(!e.values.empty());
        for (auto& v : e.values) if (v.label < state.sections.labels.size()) components.insert(state.sections.labels[v.label]);
    }
    CHECK(unitSections > 0 && components.count("Unit") && components.count("Transform") && components.count("Owner"));
    // Section hashes do not depend on value capture.
    const auto plain = s.capture(2, false);
    CHECK(plain.sections.entries.size() == state.sections.entries.size());
    bool sameHashes = plain.sections.entries.size() == state.sections.entries.size();
    for (size_t i = 0; sameHashes && i < plain.sections.entries.size(); ++i) sameHashes = plain.sections.entries[i].hash == state.sections.entries[i].hash;
    CHECK(sameHashes);

    // Reports with values survive a round trip; a v1 report (before values) still reads.
    net::lockstep::DesyncReport back;
    CHECK(back.decode(state.encode(), &err) && back.sections.captureValues && back.sections.labels == state.sections.labels);
    CHECK(back.sections.entries.size() == state.sections.entries.size() &&
          back.sections.entries.back().values.size() == state.sections.entries.back().values.size());
    std::string v1 = plain.encode();
    v1.resize(v1.size() - 4 - 4 - plain.sections.entries.size());   // v2 adds the mark levels and one u32 (no values)
    v1[4] = 1; v1[5] = v1[6] = v1[7] = 0;
    CHECK(back.decode(v1, &err) && !back.sections.captureValues && back.sections.entries.size() == plain.sections.entries.size());
}

TEST(time_travel_finds_the_first_divergent_tick_and_component) {
    std::vector<uint64_t> straight;
    const Replay rep = recordBotReplay(400, straight);
    // B: the same match with one player command missing (a lost input).
    Replay other = rep;
    size_t drop = 0;
    while (drop < other.commands.size() && (other.commands[drop].tick < 100 || other.commands[drop].units.empty())) ++drop;
    CHECK(drop < other.commands.size());
    if (drop >= other.commands.size()) return;
    const uint32_t lostTick = other.commands[drop].tick;
    other.commands.erase(other.commands.begin() + ptrdiff_t(drop));

    net::lockstep::ReplaySession a, b; std::string err;
    CHECK(a.open(rep, timeTravelSim, &err, 50) && b.open(other, timeTravelSim, &err, 50));
    const auto d = net::lockstep::findFirstDivergence(a, b);
    CHECK(d.comparable && d.diverged);
    CHECK(d.tick >= lostTick && d.tick <= lostTick + 2);
    CHECK(d.lastEqualTick + 1 == d.tick && d.checksumA != d.checksumB);
    CHECK(a.tick() == d.tick && b.tick() == d.tick);
    CHECK(d.hasDiff && !d.diff.sections.empty());
    bool named = false;
    for (auto& x : d.diff.sections) if (x.hasValue && !x.label.empty()) named = true;
    if (!named) std::printf("%s", net::lockstep::formatDesyncDiff(d.diff).c_str());
    CHECK(named);   // a differing unit section names the component and value
    CHECK(net::lockstep::formatDesyncDiff(d.diff).find(" value ") != std::string::npos);
    // A stride finds the same tick (narrowed back through keyframes).
    const auto coarse = net::lockstep::findFirstDivergence(a, b, 0, net::lockstep::kToEnd, 64);
    CHECK(coarse.diverged && coarse.tick == d.tick && coarse.lastEqualTick == d.lastEqualTick && coarse.comparedTicks < d.comparedTicks);
    // Identical replays never diverge.
    net::lockstep::ReplaySession c;
    CHECK(c.open(rep, timeTravelSim, &err));
    const auto same = net::lockstep::findFirstDivergence(a, c, 0, net::lockstep::kToEnd, 25);
    CHECK(same.comparable && !same.diverged && same.tick == 400);
    // Another match is not comparable.
    Replay seed = rep; seed.seed = 10;
    net::lockstep::ReplaySession e;
    CHECK(e.open(seed, timeTravelSim, &err));
    CHECK(!net::lockstep::findFirstDivergence(a, e).comparable);

    // Across machines: A's per-tick trace against B's run gives the same exact tick.
    auto trace = net::lockstep::traceReplay(a);
    CHECK(trace.startTick == 0 && trace.checksums.size() == 401 && trace.checksums[123] == straight[123]);
    net::lockstep::ChecksumTrace back;
    CHECK(back.decode(trace.encode(), &err) && back.checksums == trace.checksums && back.seed == trace.seed);
    const auto t = net::lockstep::compareTrace(b, back);
    CHECK(t.comparable && t.diverged && t.tick == d.tick && b.tick() == d.tick && !t.hasDiff);
    CHECK(!net::lockstep::compareTrace(c, back).diverged);
}

TEST(time_travel_restore_check_reproduces_the_straight_run) {
    std::vector<uint64_t> straight;
    const Replay rep = recordBotReplay(300, straight);
    const auto snap = net::lockstep::checkRestore(rep, timeTravelSim, net::lockstep::RestoreKind::Snapshot, 50, 10);
    if (!snap.ok) std::printf("snapshot restore: %s %s", snap.problem.c_str(), net::lockstep::formatDesyncDiff(snap.divergence.diff).c_str());
    CHECK(snap.ok && snap.restores == 6 && snap.divergence.comparedTicks == 60);
    const auto save = net::lockstep::checkRestore(rep, timeTravelSim, net::lockstep::RestoreKind::Save, 100, 10);
    if (!save.ok) std::printf("save restore at %u: %s %s", save.restoredAt, save.problem.c_str(), net::lockstep::formatDesyncDiff(save.divergence.diff).c_str());
    CHECK(save.ok && save.restores == 3);
}

// ---------------- lockstep numeric mode (lockstep-module L1) ----------------
TEST(lockstep_refuses_the_float_numeric_mode) {
    CHECK(net::lockstepSupported(NumericMode::Deterministic));
    CHECK(!net::lockstepSupported(NumericMode::Float));
    CHECK(net::lockstepRefusal(NumericMode::Deterministic).empty());
    CHECK(net::lockstepRefusal(NumericMode::Float).find("deterministic") != std::string::npos);
    bool threw = false;
    try { net::requireLockstepMode(NumericMode::Float); } catch (const net::LockstepModeError&) { threw = true; }
    CHECK(threw);
    net::requireLockstepMode(NumericMode::Deterministic);   // no throw
    // This test binary is a deterministic build: sessions and the key keep their original behaviour.
    CHECK(net::lockstepSupported());
    CHECK(net::compatibilityKey("1.0", 3, "valley") == "1.0|protocol:3|map:valley");
    const auto keys = net::netTextKeys();
    CHECK(std::find(keys.begin(), keys.end(), "net.error.numeric_mode") != keys.end());
}

TEST(lockstep_project_setting_requires_explicit_deterministic_mode) {
    using net::lockstep::checkProjectMultiplayer; using net::lockstep::MultiplayerMode;
    auto check = [](const char* text) { return checkProjectMultiplayer(Json::parse(text)); };
    auto none = check("{}");
    CHECK(none.ok() && none.mode == MultiplayerMode::None && !none.numericModeSet && none.numericMode == NumericMode::Float);
    auto lockstep = check(R"({"multiplayer":{"mode":"lockstep"},"simulation":{"numericMode":"deterministic"}})");
    CHECK(lockstep.ok() && lockstep.mode == MultiplayerMode::Lockstep && lockstep.numericMode == NumericMode::Deterministic);
    auto implicit = check(R"({"multiplayer":{"mode":"lockstep"}})");   // default is float: missing is an error
    CHECK(!implicit.ok() && implicit.error.find("explicitly") != std::string::npos);
    auto floaty = check(R"({"multiplayer":{"mode":"lockstep"},"simulation":{"numericMode":"float"}})");
    CHECK(!floaty.ok() && floaty.mode == MultiplayerMode::Lockstep);
    auto server = check(R"({"multiplayer":{"mode":"authoritative"}})");
    CHECK(server.ok() && server.mode == MultiplayerMode::Authoritative);
    CHECK(check(R"({"multiplayer":{"mode":"authoritative"},"simulation":{"numericMode":"float"}})").ok());
    CHECK(!check(R"({"multiplayer":{"mode":"p2p"}})").ok());
    CHECK(!check(R"({"multiplayer":"lockstep"})").ok());
    CHECK(!check(R"({"simulation":{"numericMode":"fixed"}})").ok());
    CHECK(std::string(net::lockstep::multiplayerModeName(MultiplayerMode::Lockstep)) == "lockstep");
}

TEST(replay_v3_records_numeric_mode_and_build) {
    Replay rep;
    rep.module = "game"; rep.rulesPath = "rules.json"; rep.mapPath = "maps/a.json"; rep.dataHash = 7; rep.seed = 3;
    rep.endTick = 40; rep.finalChecksum = 99; rep.checksums = {{20, 5}, {40, 99}};
    Command c; c.tick = 4; c.player = 1; c.seq = 1; rep.commands.push_back(c);
    CHECK(rep.version == Replay::kVersion && Replay::kVersion == 3);
    CHECK(rep.numericMode == kNumericMode);
    CHECK(rep.buildId == Replay::currentBuildId());
    CHECK(Replay::currentBuildId().find(numericModeName(kNumericMode)) != std::string::npos);
    CHECK(Replay::currentBuildId().find(' ') == std::string::npos);
    const std::string bytes = rep.encode();
    Replay back; std::string err;
    CHECK(back.decode(bytes, &err));
    CHECK(back.version == 3 && back.numericMode == rep.numericMode && back.buildId == rep.buildId);
    CHECK(back.encode() == bytes);
    CHECK(back.playableHere(&err));

    for (uint32_t version : {1u, 2u}) {
        Replay legacy = rep;
        legacy.version = version;
        CHECK(!legacy.playableHere());
        err.clear();
        CHECK(!back.decode(legacy.encode(), &err));
        CHECK(err.find("4.x") != std::string::npos);
        CHECK(back.encode() == bytes);
    }
    auto future = bytes;
    future[4] = 4;
    CHECK(!back.decode(future, &err));
    CHECK(err == "unsupported replay version");
    CHECK(back.encode() == bytes);

    // Mode and build refusals.
    Replay other = rep;
    other.numericMode = kDeterministicSimulation ? NumericMode::Float : NumericMode::Deterministic;
    CHECK(!other.playableHere(&err));
    CHECK(err.find("numeric mode") != std::string::npos);
    Replay floatRep = rep; floatRep.numericMode = NumericMode::Float; floatRep.buildId = "aiverse-0.0.1|cc|other-other|float";
    CHECK(!floatRep.playableHere());
    Replay bad = rep; std::string broken = bad.encode();
    broken[broken.size() - bad.buildId.size() - 4 - 1] = char(9);   // numeric mode byte
    CHECK(!Replay().decode(broken, &err));
}

#ifndef __EMSCRIPTEN__
TEST(lan_discovery_matches_game_and_expires_closed_relays) {
    net::LanDiscovery host, browser, other;
    CHECK(host.advertise("fixture", "LAN room", 29001));
    CHECK(browser.browse("fixture","127.0.0.1"));
    CHECK(other.browse("other","127.0.0.1"));
    for (uint64_t tick=0; tick<100; ++tick) {
        browser.update(tick); other.update(tick); host.update(tick);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto found = browser.hosts().find("127.0.0.1:29001");
    CHECK(found != browser.hosts().end());
    if (found != browser.hosts().end()) CHECK(found->second.label == "LAN room");
    CHECK(other.hosts().empty());
    host.close();
    browser.update(6000);
    CHECK(browser.hosts().empty());
}
#endif

int main(int argc, char** argv) {
    for (auto& [name, fn] : registry()) {
        if (argc > 1 && std::string(name).find(argv[1]) == std::string::npos) continue; // ./aiverse_net_tests <name filter>
        replayDir = (kReplayRoot / name).string();
        int before = g_failed;
        fn();
        std::printf("%s %s\n", g_failed == before ? "[ OK ]" : "[FAIL]", name);
    }
    std::printf("\n%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
