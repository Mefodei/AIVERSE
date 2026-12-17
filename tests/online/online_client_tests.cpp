// The online backend client (engine/net/online/Online.h) against a running reference server (tools/online/server.py),
// started by tests/online/online_backend_test.py with a real battle server behind its matchmaker.
//   aiverse_online_tests --url http://127.0.0.1:PORT --authority TOKEN --server-key-file F --queue duel [--voice-key-file K]
//   aiverse_online_tests --unit       (no server: save header and mode rules only)
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <iterator>
#include <thread>
#include <vector>

#include "engine/meta/Client.h"
#include "engine/net/PlainHttp.h"
#include "engine/net/online/Online.h"
#include "engine/net/online/OnlineLua.h"
#include "engine/net/Crypto.h"
#include "engine/voice/VoiceRelayServer.h"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

using namespace aiverse;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { ++failures; std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

namespace {

uint64_t nowMs() {
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// Plain-HTTP transport over the engine's own sockets (loopback test server; games use platformTransport()).
struct Http {
    net::HttpClient client;
    online::Transport transport() {
        return [this](const pack::HttpCall& c, std::function<void(pack::HttpReply)> done) { client.request(c, std::move(done)); };
    }
};

template <class Pred> bool pumpUntil(Http& http, std::initializer_list<online::OnlineClient*> clients, Pred done, int ms = 20000) {
    const uint64_t end = nowMs() + uint64_t(ms);
    while (nowMs() < end) {
        http.client.update(nowMs());
        for (auto* c : clients) c->pump();
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

// Waits for one request of `c` and returns its reply.
online::Reply wait(Http& http, online::OnlineClient& c, const std::function<void(online::Done)>& start) {
    online::Reply out;
    bool got = false;
    start([&](const online::Reply& r) { out = r; got = true; });
    if (!pumpUntil(http, {&c}, [&] { return got; })) { out.status = 0; out.code = "timeout"; }
    return out;
}

std::string fakeSave(uint32_t version, NumericMode mode, const std::string& tail) {
    std::string b;
    auto put = [&](uint64_t v, int n) { for (int i = 0; i < n; ++i) b.push_back(char((v >> (8 * i)) & 0xFF)); };
    put(0x35535641, 4); put(version, 4); put(7, 8); put(20, 4);
    if (version >= 15) put(uint8_t(mode), 1);
    return b + tail;
}

// Reply numbers Json::integer() refuses (an exponent, a literal outside int64) read as the default; they must not
// throw out of pump() / OnlineHost::update(), which the game client calls every frame.
void oddReplyNumbers() {
    int polls = 0;
    std::string pollBody = R"({"request":"r1","state":"waiting","slot":1e2,"team":1E1,"waitedSec":99999999999999999999})";
    online::Transport fake = [&](const pack::HttpCall& c, std::function<void(pack::HttpReply)> done) {
        pack::HttpReply r;
        r.status = 200;
        if (c.url.find("/v1/match/queue") != std::string::npos) r.body = R"({"request":"r1","state":"waiting"})";
        else if (c.url.find("/v1/match/requests/") != std::string::npos) { ++polls; r.body = pollBody; }
        else if (c.url.find("/v1/saves/") != std::string::npos) r.body = R"({"slot":"a","revision":99999999999999999999,"format":1e1,"data":""})";
        else if (c.url.find("/v1/saves") != std::string::npos) r.body = R"({"saves":[{"slot":"a","revision":99999999999999999999}]})";
        else if (c.url.find("/v1/party") != std::string::npos) r.body = R"({"party":"p1","maxSize":1E1})";
        else r.body = "{}";
        done(std::move(r));
    };
    auto safely = [](const std::function<void()>& f) {
        try { f(); return true; } catch (const std::exception& e) { std::fprintf(stderr, "threw: %s\n", e.what()); return false; }
    };

    online::OnlineClient c("http://unit.invalid", fake);
    bool queued = false, polled = false, party = false, loaded = false;
    c.joinQueue("duel", "", [&](const online::Reply& r) { queued = r.ok(); });
    CHECK(safely([&] { c.pump(); }) && queued && c.match().state == "waiting");
    c.pollMatch([&](const online::Reply& r) { polled = r.ok(); });
    CHECK(safely([&] { c.pump(); }) && polled);
    CHECK(c.match().slot == 0 && c.match().team == 0 && c.match().waitedSec == 0 && c.match().request == "r1");
    c.refreshParty([&](const online::Reply&) { party = true; });
    CHECK(safely([&] { c.pump(); }) && party && c.party().party == "p1" && c.party().maxSize == 0);
    online::CloudSave save;
    c.loadSave("a", [&](const online::Reply&, const online::CloudSave& s) { loaded = true; save = s; });
    CHECK(safely([&] { c.pump(); }) && loaded && save.slot == "a" && save.revision == 0 && save.format == 0);

    // OnlineHost: the poll callback still runs, so polling goes on; the Lua save list gets the big literal as a float.
    online::OnlineHostConfig cfg;
    cfg.url = "http://unit.invalid";
    auto alive = std::make_shared<bool>(true);
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    {
        online::OnlineHost host(cfg, fake);
        online::openOnlineLua(L, host, alive);
        host.client().joinQueue("duel", "", nullptr);
        polls = 0;
        CHECK(safely([&] { host.update(0.016); }) && host.client().match().state == "waiting");   // queue reply in, poll 1 out
        CHECK(polls == 1);
        CHECK(safely([&] { host.update(2.1); }));                                                  // poll 1 in, poll 2 out
        CHECK(polls == 2);
        const char* script = R"LUA(
            online.saves(function(r)
                local s = r.saves and r.saves[1]
                bigRevision = r.ok and s ~= nil and math.type(s.revision) == "float" and s.revision > 9e19
            end)
        )LUA";
        if (luaL_dostring(L, script) != LUA_OK) { std::fprintf(stderr, "lua: %s\n", lua_tostring(L, -1)); ++failures; }
        CHECK(safely([&] { host.update(0.016); }));
        lua_getglobal(L, "bigRevision");
        CHECK(lua_toboolean(L, -1));
        lua_pop(L, 1);
        *alive = false;
    }
    lua_close(L);
}

void unit() {
    using online::saveReadable;
    CHECK(saveReadable(NumericMode::Deterministic, NumericMode::Deterministic));
    CHECK(saveReadable(NumericMode::Float, NumericMode::Float));
    CHECK(saveReadable(NumericMode::Deterministic, NumericMode::Float));          // float builds convert Q47.16 exactly
    std::string why;
    CHECK(!saveReadable(NumericMode::Float, NumericMode::Deterministic, &why) && why.find("float") != std::string::npos);
    auto h = online::inspectSimulationSave(fakeSave(15, NumericMode::Float, "x"));
    CHECK(h && h->version == 15 && h->numericMode == NumericMode::Float);
    h = online::inspectSimulationSave(fakeSave(11, NumericMode::Float, "x"));
    CHECK(h && h->version == 11 && h->numericMode == NumericMode::Deterministic);   // before v15: always deterministic
    CHECK(!online::inspectSimulationSave("not a save state at all"));
    auto old = fakeSave(17, kNumericMode, "old");
    old.replace(0, 4, "RTSV");
    CHECK(!online::inspectSimulationSave(old));
    CHECK(!online::cloudSaveFromSimulation("old", old, "build", "label"));
    auto s = online::cloudSaveFromSimulation("a", fakeSave(15, kNumericMode, "state"), "b1", "label");
    CHECK(s && s->format == 15 && s->numericMode == kNumericMode && s->build == "b1");
    auto sess = online::Session::fromJson(online::Session{"u_1", "", "Guest", "tok", true, 9}.toJson());
    CHECK(sess.account == "u_1" && sess.token == "tok" && sess.guest && sess.expires == 9);
    CHECK(online::OnlineClient::newDeviceSecret().size() == 43 && online::OnlineClient::newDeviceSecret() != online::OnlineClient::newDeviceSecret());
    oddReplyNumbers();
}

std::string arg(int argc, char** argv, const char* name, const char* def = "") {
    for (int i = 1; i + 1 < argc; ++i) if (!std::strcmp(argv[i], name)) return argv[i + 1];
    return def;
}

std::string readFile(const std::string& path) {
    std::ifstream f(path);
    std::string s;
    std::getline(f, s);
    return s;
}

void endToEnd(const std::string& url, const std::string& authority, const std::string& keyFile, const std::string& queue) {
    Http http;
    online::OnlineClient a(url, http.transport()), b(url, http.transport()), c(url, http.transport());
    int sessionEvents = 0;
    a.onSession = [&](const online::Session&) { ++sessionEvents; };

    // --- accounts: guest by device secret, same device -> same account
    const std::string deviceA = online::OnlineClient::newDeviceSecret();
    auto r = wait(http, a, [&](online::Done d) { a.signInGuest(deviceA, d); });
    CHECK(r.ok() && a.signedIn() && a.session().guest && !r.data.has("token") && sessionEvents == 1);
    const std::string accountA = a.session().account;
    online::OnlineClient again(url, http.transport());
    r = wait(http, again, [&](online::Done d) { again.signInGuest(deviceA, d); });
    CHECK(r.ok() && again.session().account == accountA);
    r = wait(http, a, [&](online::Done d) { a.signInGuest("short", d); });
    CHECK(r.status == 400 && r.code == "invalid");

    // --- cloud saves: revision CAS and the numeric-mode mark
    auto save = *online::cloudSaveFromSimulation("slot1", fakeSave(15, kNumericMode, std::string(3000, 'q')), "build-1", "Chapter 1");
    r = wait(http, a, [&](online::Done d) { a.storeSave(save, d); });
    CHECK(r.ok() && r.data.getInt("revision") == 1 && r.data.getStr("numericMode") == numericModeName(kNumericMode));
    online::CloudSave loaded;
    bool got = false;
    a.loadSave("slot1", [&](const online::Reply& rr, const online::CloudSave& s) { r = rr; loaded = s; got = true; });
    CHECK(pumpUntil(http, {&a}, [&] { return got; }));
    CHECK(r.ok() && r.code.empty() && loaded.data == save.data && loaded.revision == 1 && loaded.format == 15 && loaded.label == "Chapter 1");
    r = wait(http, a, [&](online::Done d) { a.storeSave(save, d); });   // still revision 0: another device won
    CHECK(r.status == 409 && r.code == "conflict" && r.data["current"].getInt("revision") == 1);
    save.revision = 1;
    r = wait(http, a, [&](online::Done d) { a.storeSave(save, d); });
    CHECK(r.ok() && r.data.getInt("revision") == 2);
    // A save written by the other numeric mode: a float build reads deterministic saves, a deterministic build refuses float ones.
    auto other = save;
    other.slot = "other-mode";
    other.revision = 0;
    other.numericMode = kNumericMode == NumericMode::Float ? NumericMode::Deterministic : NumericMode::Float;
    r = wait(http, a, [&](online::Done d) { a.storeSave(other, d); });
    CHECK(r.ok());
    got = false;
    a.loadSave("other-mode", [&](const online::Reply& rr, const online::CloudSave& s) { r = rr; loaded = s; got = true; });
    CHECK(pumpUntil(http, {&a}, [&] { return got; }));
    if (kDeterministicSimulation) CHECK(r.ok() && r.code == "numeric_mode" && loaded.data.empty() && loaded.numericMode == NumericMode::Float);
    else CHECK(r.ok() && r.code.empty() && loaded.data == other.data);
    r = wait(http, a, [&](online::Done d) { a.listSaves(d); });
    CHECK(r.ok() && r.data["saves"].size() == 2);
    r = wait(http, a, [&](online::Done d) { a.deleteSave("other-mode", 1, d); });
    CHECK(r.ok());

    // --- link the guest to a name; log in elsewhere with it
    const std::string name = "alex" + std::to_string(nowMs() % 100000);
    r = wait(http, a, [&](online::Done d) { a.registerAccount(name, "correct horse battery", d); });
    CHECK(r.ok() && a.session().account == accountA && !a.session().guest && a.session().name == name);
    r = wait(http, c, [&](online::Done d) { c.login(name, "wrong password!", d); });
    CHECK(r.status == 401 && r.code == "credentials" && !c.signedIn());
    r = wait(http, c, [&](online::Done d) { c.login(name, "correct horse battery", d); });
    CHECK(r.ok() && c.session().account == accountA);
    r = wait(http, c, [&](online::Done d) { c.listSaves(d); });
    CHECK(r.ok() && r.data["saves"].size() == 1);             // the guest's saves stayed with the account
    r = wait(http, again, [&](online::Done d) { again.signInGuest(deviceA, d); });
    CHECK(r.ok() && again.session().account != accountA);      // the device secret stopped being a credential
    r = wait(http, c, [&](online::Done d) { c.logout(d); });
    CHECK(r.ok() && !c.signedIn());

    // --- matchmaking: lockstep queue, same compatibility key, real allocation and tickets
    r = wait(http, b, [&](online::Done d) { b.signInGuest(online::OnlineClient::newDeviceSecret(), d); });
    CHECK(r.ok());
    const std::string compat = net::compatibilityKey("1.0.0", 3, "duel");   // "|numeric:float" in a float build
    r = wait(http, c, [&](online::Done d) { c.signInGuest(online::OnlineClient::newDeviceSecret(), d); });
    r = wait(http, c, [&](online::Done d) { c.joinQueue(queue, "1.0.0|protocol:3|map:duel|numeric:float", d); });
    CHECK(r.status == 422 && r.code == "numeric_mode");       // lockstep never runs float builds
    r = wait(http, c, [&](online::Done d) { c.joinQueue(queue, "0.9.0|protocol:3|map:duel", d); });
    CHECK(r.ok() && c.match().state == "waiting");             // another build: never grouped with a / b
    if (kDeterministicSimulation) {
        r = wait(http, a, [&](online::Done d) { a.joinQueue(queue, compat, d); });
        CHECK(r.ok() && a.match().state == "waiting");
        r = wait(http, b, [&](online::Done d) { b.joinQueue(queue, compat, d); });
        CHECK(r.ok() && b.match().state == "matched");
        r = wait(http, a, [&](online::Done d) { a.pollMatch(d); });
        CHECK(r.ok() && a.match().state == "matched" && a.match().match == b.match().match && a.match().slot != b.match().slot);
        r = wait(http, c, [&](online::Done d) { c.pollMatch(d); });
        CHECK(r.ok() && c.match().state == "waiting");
        const net::Key key = *net::keyFromHex(readFile(keyFile));
        for (auto* p : {&a, &b}) {
            auto t = p->matchTicket();
            CHECK(t && t->server == p->match().server && !t->server.empty());
            auto claims = t ? net::openTicket(key, t->sealed, net::unixMs()) : std::nullopt;
            CHECK(claims && std::to_string(claims->matchId) == p->match().match && claims->playerId == p->session().account &&
                  claims->slot == p->match().slot && claims->compatHash == net::compatibilityHash(compat));
        }
        // A game server reports the result (authority credential): team Elo, then the queue's leaderboard.
        const int winner = a.match().team;
        pack::HttpCall call;
        call.method = "POST";
        call.url = url + "/v1/match/" + a.match().match + "/result";
        call.headers = {{"Authorization", "Bearer " + authority}, {"Content-Type", "application/json"}};
        call.body = "{\"winner\":" + std::to_string(winner) + "}";
        pack::HttpReply hr;
        bool done = false;
        http.client.request(call, [&](pack::HttpReply x) { hr = std::move(x); done = true; });
        CHECK(pumpUntil(http, {}, [&] { return done; }));
        CHECK(hr.status == 200);
        r = wait(http, a, [&](online::Done d) { a.rating(queue, d); });
        CHECK(r.ok() && r.data.getInt("rating") == 1516 && r.data.getInt("games") == 1);
        r = wait(http, b, [&](online::Done d) { b.leaderboard("rating", 10, d); });
        CHECK(r.ok() && r.data["entries"].size() == 2 && r.data["entries"][size_t(0)].getStr("account") == accountA &&
              r.data["entries"][size_t(0)].getInt("score") == 1516 && r.data["me"].getInt("score") == 1484);
        // Client scores are refused unless the board allows them.
        r = wait(http, b, [&](online::Done d) { b.submitScore("rating", 99999, "cheat-1", d); });
        CHECK(r.status == 403 && r.code == "denied");
        r = wait(http, b, [&](online::Done d) { b.submitScore("arcade", 4200, "run-1", d); });
        CHECK(r.ok());
    }
    r = wait(http, c, [&](online::Done d) { c.cancelMatch(d); });
    CHECK(r.ok() && c.match().state == "cancelled");

    // --- the meta service through the same session (meta::Client over RemoteBackend)
    meta::RemoteBackend backend(b.metaTransport());
    meta::Client metaClient(backend);
    CHECK(metaClient.begin(meta::requests::view()));
    CHECK(pumpUntil(http, {&b}, [&] { backend.pump(); metaClient.pump(); return !metaClient.pending(); }));
    const auto view = metaClient.reply();
    CHECK(bool(view.result) && view.data["boards"].has("arcade"));
    std::printf("online client end to end: %s\n", failures ? "FAILED" : "ok");
}


// The `online` Lua table over OnlineHost (what game UI scripts call), against the same server.
void luaScenario(const std::string& url, const std::string& storage) {
    Http http;
    online::OnlineHostConfig cfg;
    cfg.url = url; cfg.gameId = "org.aiverse.online-test"; cfg.appVersion = "1.0.0"; cfg.protocol = 3; cfg.map = "duel";
    cfg.storageDir = storage;
    std::vector<std::string> events;
    auto alive = std::make_shared<bool>(true);
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    {
        online::OnlineHost host(cfg, http.transport());
        host.emit = [&](const char*, const Json& e) { events.push_back(e.getStr("event")); };
        host.matchSavePath = [&](const std::string& slot) { return storage + "/" + slot + ".match"; };
        online::openOnlineLua(L, host, alive);
        { std::ofstream f(storage + "/m1.match", std::ios::binary); f << "match bytes"; }
        const char* script = R"LUA(
            results = {}
            assert(online.available() and online.account() == nil)
            assert(online.compatKey() == "1.0.0|protocol:3|map:duel" or online.compatKey():find("|numeric:float", 1, true))
            online.signIn(function(r)
                results.signIn = r.ok and r.guest and r.token == nil
                local a = online.account()
                results.account = a and a.account and a.token == nil
                online.save("slot", "hello cloud", {label = "L1"}, function(s1)
                    results.save1 = s1.ok and s1.revision == 1
                    online.save("slot", "hello again", function(s2)          -- the remembered revision: no conflict
                        results.save2 = s2.ok and s2.revision == 2
                        online.load("slot", function(l)
                            results.load = l.ok and l.data == "hello again" and l.revision == 2
                            online.uploadMatch("m1", function(u)
                                results.upload = u.ok and u.slot == "match-m1"
                                online.downloadMatch("m1", function(d)
                                    results.download = d.ok
                                    online.leaderboard("rating", 5, function(b)
                                        results.board = b.ok and type(b.entries) == "table"
                                        online.queue("duel", {autoJoin = false}, function(q)
                                            results.queue = q.ok and online.match().state == "waiting"
                                            online.cancel(function(c) results.cancel = c.ok and online.match().state == "cancelled"; done = true end)
                                        end)
                                    end)
                                end)
                            end)
                        end)
                    end)
                end)
            end)
        )LUA";
        if (luaL_dostring(L, script) != LUA_OK) { std::fprintf(stderr, "lua: %s\n", lua_tostring(L, -1)); ++failures; }
        const uint64_t end = nowMs() + 20000;
        auto finished = [&] { lua_getglobal(L, "done"); const bool d = lua_toboolean(L, -1); lua_pop(L, 1); return d; };
        while (!finished() && nowMs() < end) { http.client.update(nowMs()); host.update(0.016); std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
        CHECK(finished());
        for (const char* k : {"signIn", "account", "save1", "save2", "load", "upload", "download", "board", "queue", "cancel"}) {
            lua_getglobal(L, "results"); lua_getfield(L, -1, k);
            const bool ok = lua_toboolean(L, -1);
            lua_pop(L, 2);
            if (!ok) { ++failures; std::fprintf(stderr, "FAIL lua step %s\n", k); }
        }
        CHECK(!events.empty() && events[0] == "session");
        std::ifstream back(storage + "/m1.match", std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(back)), std::istreambuf_iterator<char>());
        CHECK(bytes == "match bytes");
        // The session and the device secret persist (owner-only files): a new host is signed in at once.
        online::OnlineHost again(cfg, http.transport());
        CHECK(again.client().signedIn() && again.client().session().account == host.client().session().account);
        CHECK(again.deviceSecret() == host.deviceSecret());
        cfg.url += "/other";
        online::OnlineHost elsewhere(cfg, http.transport());
        CHECK(!elsewhere.client().signedIn());                 // a token is never sent to another server
        *alive = false;
    }
    lua_close(L);
    // game.json "online" block
    Json game = Json::parse(R"({"id":"g","version":"2.1","online":{"url":"https://play.example.com","protocol":4,"map":"m"}})");
    auto c = online::onlineConfigFromManifest(game, "/tmp/x");
    CHECK(c && c->url == "https://play.example.com" && c->protocol == 4 && c->appVersion == "2.1" && c->autoJoin);
    CHECK(!online::onlineConfigFromManifest(Json::parse(R"({"id":"g"})"), ""));
    bool threw = false;
    try { online::onlineConfigFromManifest(Json::parse(R"({"online":{"url":"http://play.example.com"}})"), ""); } catch (const std::exception&) { threw = true; }
    CHECK(threw);                                          // plain http only for localhost
    std::printf("online lua: %s\n", failures ? "FAILED" : "ok");
}

// Parties: join codes, the leader queues the whole party, members follow its request, party voice tickets that a real
// voice relay (engine/voice/VoiceRelayServer.h) admits into one room, and the OnlineHost party voice hook.
void partyScenario(const std::string& url, const std::string& voiceKeyFile) {
    Http http;
    online::OnlineClient a(url, http.transport()), b(url, http.transport()), c(url, http.transport());
    for (auto* cl : {&a, &b, &c}) {
        auto r = wait(http, *cl, [&](online::Done d) { cl->signInGuest(online::OnlineClient::newDeviceSecret(), d); });
        CHECK(r.ok());
    }
    const std::string compat = "1.0.0|protocol:3|map:squad", other = "0.9.0|protocol:3|map:squad";
    auto r = wait(http, a, [&](online::Done d) { a.createParty(compat, d); });
    CHECK(r.ok() && a.party().inParty() && a.party().leader == a.session().account && a.party().code.size() == 8);
    std::string lower = a.party().code;
    for (char& ch : lower) ch = char(std::tolower(uint8_t(ch)));
    r = wait(http, b, [&](online::Done d) { b.joinParty(lower, compat, d); });   // codes are case-insensitive
    CHECK(r.ok() && b.party().party == a.party().party && b.party().members.size() == 2);
    r = wait(http, c, [&](online::Done d) { c.joinParty(a.party().code, other, d); });
    CHECK(r.ok() && c.party().members.size() == 3);
    r = wait(http, b, [&](online::Done d) { b.joinQueue("squad", compat, d); });
    CHECK(r.status == 403 && r.code == "denied");                         // only the leader queues the party
    r = wait(http, a, [&](online::Done d) { a.joinQueue("squad", compat, d); });
    CHECK(r.status == 422 && r.code == "party_too_large");                // squad seats 2 per team
    r = wait(http, c, [&](online::Done d) { c.leaveParty(d); });
    CHECK(r.ok() && !c.party().inParty());
    r = wait(http, b, [&](online::Done d) { b.setPartyReady(other, d); });   // b switched to another build
    CHECK(r.ok());
    r = wait(http, a, [&](online::Done d) { a.joinQueue("squad", compat, d); });
    CHECK(r.status == 409 && r.code == "party_not_ready" && r.data["members"].size() == 1);
    r = wait(http, b, [&](online::Done d) { b.setPartyReady(compat, d); });
    CHECK(r.ok());
    r = wait(http, a, [&](online::Done d) { a.joinQueue("squad", compat, d); });
    CHECK(r.ok() && a.match().state == "waiting");
    r = wait(http, b, [&](online::Done d) { b.refreshParty(d); });
    CHECK(r.ok() && !b.party().request.empty() && b.match().request == b.party().request && b.party().requestQueue == "squad");
    r = wait(http, b, [&](online::Done d) { b.pollMatch(d); });
    CHECK(r.ok() && b.match().state == "waiting");
    r = wait(http, c, [&](online::Done d) { c.joinParty(a.party().code, compat, d); });
    CHECK(r.status == 409 && r.code == "party_busy");                     // no joining a queued party
    r = wait(http, b, [&](online::Done d) { b.cancelMatch(d); });         // one member out: the party leaves the queue
    r = wait(http, a, [&](online::Done d) { a.pollMatch(d); });
    CHECK(r.ok() && a.match().state == "cancelled");

    // --- party voice: both members get tickets for one room on one relay; the relay admits them together
    online::VoiceTicket ta, tb;
    r = {};
    a.partyVoiceTicket([&](const online::Reply& rr, const online::VoiceTicket& t) { r = rr; ta = t; });
    CHECK(pumpUntil(http, {&a}, [&] { return !ta.ticket.empty() || r.status; }));
    r = {};
    b.partyVoiceTicket([&](const online::Reply& rr, const online::VoiceTicket& t) { r = rr; tb = t; });
    CHECK(pumpUntil(http, {&b}, [&] { return !tb.ticket.empty() || r.status; }));
    if (!r.ok()) std::fprintf(stderr, "party voice ticket: %d %s %s\n", r.status, r.code.c_str(), r.detail.c_str());
    CHECK(r.ok() && ta.room == tb.room && ta.relay == tb.relay && !ta.room.empty() && ta.expiresInSec > 0);
    const auto da = ta.decode(), db = tb.decode();
    CHECK(da && db && da->claims.compatHash == voice::voiceCompatHash() && da->claims.playerId == a.session().account &&
          da->claims.matchId == db->claims.matchId && std::to_string(da->claims.matchId) == ta.room);
    bool got = false;
    c.partyVoiceTicket([&](const online::Reply& rr, const online::VoiceTicket&) { r = rr; got = true; });
    CHECK(pumpUntil(http, {&c}, [&] { return got; }) && r.status == 404);   // not in a party
    if (!voiceKeyFile.empty() && da && db) {
        const auto key = net::keyFromHex(readFile(voiceKeyFile));
        CHECK(key.has_value());
        {
            const auto opened = net::openTicket(key ? *key : net::Key{}, da->sealed, net::unixMs());
            if (!opened) std::fprintf(stderr, "voice ticket does not open with the relay key (key %s, expires %llu, now %llu)\n",
                                      key ? "read" : "unreadable", (unsigned long long)da->claims.expiresAtMs, (unsigned long long)net::unixMs());
            else if (opened->compatHash != voice::voiceCompatHash()) std::fprintf(stderr, "voice ticket compat hash differs\n");
        }
        voice::VoiceRelayServerConfig rc;
        rc.serverKey = key ? *key : net::Key{};
        voice::VoiceRelayServer relay(rc);
        const uint16_t port = uint16_t(std::atoi(ta.relay.substr(ta.relay.rfind(':') + 1).c_str()));
        CHECK(relay.open(port, true));
        voice::VoiceRelayClient va(net::connectSecure(*da)), vb(net::connectSecure(*db));
        const uint64_t end = nowMs() + 10000;
        while (nowMs() < end && (!va.localId() || !vb.localId())) {
            relay.update(nowMs()); va.update(nowMs()); vb.update(nowMs());
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        const auto members = relay.members();
        const auto& ts = relay.transportStats();
        if (members.size() != 2)
            std::fprintf(stderr, "relay: handshakes %llu rejected %llu bad %llu in %llu; a %d b %d\n", (unsigned long long)ts.handshakes,
                         (unsigned long long)ts.rejectedTickets, (unsigned long long)ts.badPackets, (unsigned long long)ts.packetsIn,
                         int(va.connected()), int(vb.connected()));
        CHECK(va.localId() && vb.localId() && va.localId() != vb.localId());
        CHECK(members.size() == 2 && members[0].room == members[1].room && members[0].room == da->claims.matchId);
        std::printf("party voice: relay admitted %zu members into room %s\n", members.size(), ta.room.c_str());
    }

    // --- leader tools: kick, promote, new code; the last member out closes the party
    r = wait(http, a, [&](online::Done d) { a.promoteInParty(b.session().account, d); });
    CHECK(r.ok() && a.party().leader == b.session().account);
    r = wait(http, a, [&](online::Done d) { a.newPartyCode(d); });
    CHECK(r.status == 403);                                                // a is no longer the leader
    const std::string oldCode = a.party().code;
    r = wait(http, b, [&](online::Done d) { b.newPartyCode(d); });
    CHECK(r.ok() && b.party().code != oldCode);
    r = wait(http, c, [&](online::Done d) { c.joinParty(oldCode, compat, d); });
    CHECK(r.status == 404);                                                // the old code stopped working
    r = wait(http, b, [&](online::Done d) { b.kickFromParty(a.session().account, d); });
    CHECK(r.ok() && b.party().members.size() == 1);
    r = wait(http, a, [&](online::Done d) { a.refreshParty(d); });
    CHECK(r.ok() && !a.party().inParty());
    r = wait(http, b, [&](online::Done d) { b.leaveParty(d); });
    CHECK(r.ok() && !b.party().inParty());

    // --- OnlineHost: Lua party table and the party voice hook the game client uses
    online::OnlineHostConfig cfg;
    cfg.url = url; cfg.appVersion = "1.0.0"; cfg.protocol = 3; cfg.map = "squad";
    auto alive = std::make_shared<bool>(true);
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    {
        online::OnlineHost host(cfg, http.transport());
        std::vector<std::string> tickets;   // "" = left
        std::vector<std::string> events;
        host.emit = [&](const char*, const Json& e) { events.push_back(e.getStr("event")); };
        host.partyVoice = [&](const online::VoiceTicket* t) { tickets.push_back(t ? t->ticket : std::string()); };
        online::openOnlineLua(L, host, alive);
        const char* script = R"LUA(
            step = "start"
            online.signIn(function(r)
                assert(r.ok)
                online.createParty(function(p)
                    local party = online.party()
                    created = p.ok and party and #party.code == 8 and party.members[1].leader and party.voice
                    online.partyVoice(function(v) voiceInfo = v.ok and v.relay ~= nil and v.ticket == nil; step = "voice" end)
                end)
            end)
        )LUA";
        if (luaL_dostring(L, script) != LUA_OK) { std::fprintf(stderr, "lua: %s\n", lua_tostring(L, -1)); ++failures; }
        auto global = [&](const char* name) { lua_getglobal(L, name); const bool v = lua_toboolean(L, -1); lua_pop(L, 1); return v; };
        const uint64_t end = nowMs() + 20000;
        while (nowMs() < end && (tickets.empty() || !global("voiceInfo"))) {
            http.client.update(nowMs()); host.update(0.05); std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(global("created") && global("voiceInfo"));
        CHECK(tickets.size() == 1 && !tickets[0].empty());                 // the host fetched the party's voice ticket
        CHECK(std::find(events.begin(), events.end(), "party") != events.end());
        luaL_dostring(L, "online.leaveParty(function(r) left = r.ok and online.party() == nil end)");
        const uint64_t end2 = nowMs() + 10000;
        while (nowMs() < end2 && !global("left")) { http.client.update(nowMs()); host.update(0.05); std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
        CHECK(global("left") && tickets.size() == 2 && tickets[1].empty());   // left: the game drops party voice
        *alive = false;
    }
    lua_close(L);
    std::printf("online parties: %s\n", failures ? "FAILED" : "ok");
}

} // namespace

int main(int argc, char** argv) {
    unit();
    if (argc > 1 && std::strcmp(argv[1], "--unit") == 0) {
        std::printf("online client unit checks: %s\n", failures ? "FAILED" : "ok");
        return failures ? 1 : 0;
    }
    endToEnd(arg(argc, argv, "--url"), arg(argc, argv, "--authority"), arg(argc, argv, "--server-key-file"), arg(argc, argv, "--queue", "duel"));
    if (!arg(argc, argv, "--storage").empty()) luaScenario(arg(argc, argv, "--url"), arg(argc, argv, "--storage"));
    partyScenario(arg(argc, argv, "--url"), arg(argc, argv, "--voice-key-file"));
    return failures ? 1 : 0;
}
