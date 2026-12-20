#include "OnlineLua.h"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <new>
#include <chrono>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "engine/sim/Replay.h"

namespace aiverse::online {

namespace fs = std::filesystem;

std::optional<OnlineHostConfig> onlineConfigFromManifest(const Json& game, const std::string& storageDir) {
    const Json& o = game["online"];
    if (o.isNull()) return std::nullopt;
    if (!o.isObject()) throw std::runtime_error("game.json online must be an object: {\"url\": \"https://...\"}");
    const std::string url = o.getStr("url");
    if (url.empty()) return std::nullopt;
    const bool local = url.rfind("http://127.0.0.1", 0) == 0 || url.rfind("http://localhost", 0) == 0 || url.rfind("http://[::1]", 0) == 0;
    if (url.rfind("https://", 0) != 0 && !local)
        throw std::runtime_error("game.json online.url must be https:// (plain http:// only for localhost): the session token travels with every request");
    if (!o["protocol"].isNull() && !o["protocol"].isNumber()) throw std::runtime_error("game.json online.protocol must be a number");
    OnlineHostConfig c;
    c.url = url;
    c.gameId = game.getStr("id");
    c.appVersion = game.getStr("version", "0");
    c.protocol = uint32_t(o.getInt("protocol", 1));
    c.map = o.getStr("map");
    c.autoJoin = o.getBool("autoJoin", true);
    c.partyVoice = o.getBool("partyVoice", true);
    c.storageDir = storageDir;
    return c;
}

namespace {
std::string readText(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool writePrivate(const fs::path& p, const std::string& text) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const auto tmp = fs::path(p.string() + ".tmp");
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << text;
    }
    fs::permissions(tmp, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ec);   // secrets: owner only
    fs::rename(tmp, p, ec);
    return !ec;
}

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}
} // namespace

OnlineHost::OnlineHost(OnlineHostConfig cfg, Transport transport) : cfg_(std::move(cfg)), client_(cfg_.url, std::move(transport)) {
    joinOnMatch_ = cfg_.autoJoin;
    if (!cfg_.storageDir.empty()) {
        try {
            const std::string text = readText(fs::path(cfg_.storageDir) / "online-session.json");
            if (!text.empty()) {
                Json j = Json::parse(text);
                if (j.getStr("url") == cfg_.url) client_.setSession(Session::fromJson(j["session"]));   // never send a token to another server
            }
        } catch (const std::exception&) {}
    }
    client_.onSession = [this](const Session& s) {
        saveSession(s);
        partyChecked_ = false;
        if (!s.valid()) partyChanged();   // signed out: party voice ends
        if (emit) {
            Json e = Json::object();
            e.set("event", Json::string("session"));
            e.set("signedIn", Json::fromBool(s.valid()));
            e.set("account", Json::string(s.account));
            e.set("display", Json::string(s.display));
            e.set("guest", Json::fromBool(s.guest));
            emit("online", e);
        }
    };
}

void OnlineHost::saveSession(const Session& s) {
    if (cfg_.storageDir.empty()) return;
    const auto path = fs::path(cfg_.storageDir) / "online-session.json";
    if (!s.valid()) { std::error_code ec; fs::remove(path, ec); return; }
    Json j = Json::object();
    j.set("url", Json::string(cfg_.url));
    j.set("session", s.toJson());
    writePrivate(path, j.dump(-1));
}

std::string OnlineHost::deviceSecret() {
    const auto path = fs::path(cfg_.storageDir.empty() ? "." : cfg_.storageDir) / "online-device.txt";
    std::string s = cfg_.storageDir.empty() ? std::string() : trim(readText(path));
    if (s.size() >= 16) return s;
    s = OnlineClient::newDeviceSecret();
    if (!cfg_.storageDir.empty()) writePrivate(path, s + "\n");
    return s;
}

std::string OnlineHost::compatKey(const std::string& map) const {
    return net::compatibilityKey(cfg_.appVersion, cfg_.protocol, map.empty() ? (cfg_.map.empty() ? "default" : cfg_.map) : map);
}

int64_t OnlineHost::knownRevision(const std::string& slot) const {
    auto it = revisions_.find(slot);
    return it == revisions_.end() ? 0 : it->second;
}

void OnlineHost::noteRevision(const std::string& slot, int64_t revision) { revisions_[slot] = revision; }

static Json partyJson(const PartyStatus& p) {
    if (!p.inParty()) return Json();
    Json j = Json::object();
    j.set("party", Json::string(p.party));
    j.set("leader", Json::string(p.leader));
    j.set("code", Json::string(p.code));
    j.set("maxSize", Json::number(int64_t(p.maxSize)));
    j.set("voice", Json::fromBool(p.voice));
    Json ms = Json::array();
    for (const auto& m : p.members) {
        Json e = Json::object();
        e.set("account", Json::string(m.account));
        e.set("display", Json::string(m.display));
        e.set("leader", Json::fromBool(m.leader));
        e.set("ready", Json::fromBool(m.ready));
        ms.push(std::move(e));
    }
    j.set("members", std::move(ms));
    if (!p.listingRoom.empty()) {
        Json listing = Json::object();
        listing.set("room", Json::string(p.listingRoom));
        listing.set("queue", Json::string(p.listingQueue));
        j.set("listing", std::move(listing));
    }
    if (!p.request.empty()) {
        Json r = Json::object();
        r.set("request", Json::string(p.request));
        r.set("queue", Json::string(p.requestQueue));
        r.set("state", Json::string(p.requestState));
        j.set("request", std::move(r));
    }
    return j;
}

void OnlineHost::partyChanged() {
    const auto& p = client_.party();
    // A member whose leader queued the party follows the request like its own (same auto-join, its own build key).
    if (!p.request.empty() && client_.match().request == p.request && client_.match().state == "waiting" && !partyCompat_.empty())
        queueCompat_ = partyCompat_;
    Json j = partyJson(p);
    const std::string dump = j.isNull() ? std::string() : j.dump(-1);
    if (dump != partySeen_) {
        partySeen_ = dump;
        if (emit) {
            Json e = j.isNull() ? Json::object() : j;
            e.set("event", Json::string("party"));
            emit("online", e);
        }
    }
    // Party voice: a ticket for this party once (renewed before it expires); none once the party is gone.
    if (!partyVoice || !cfg_.partyVoice) return;
    if (!p.inParty() || !p.voice) {
        if (!voiceParty_.empty()) { voiceParty_.clear(); partyVoice(nullptr); }
        return;
    }
    if (voiceParty_ != p.party) voiceRenewIn_ = 0;
}

void OnlineHost::updateParty(double dt) {
    const auto& p = client_.party();
    if (!partyChecked_ && client_.signedIn() && !partyPolling_) {   // after start / sign-in: is this account in a party?
        partyChecked_ = partyPolling_ = true;
        client_.refreshParty([this](const Reply& r) {
            partyPolling_ = false;
            if (r.code == "disabled") return;   // the server has no parties
            partyChanged();
        });
        return;
    }
    if (p.inParty() && !partyPolling_ && (partyIn_ -= dt) <= 0) {
        partyIn_ = 3.0;
        partyPolling_ = true;
        client_.refreshParty([this](const Reply&) { partyPolling_ = false; partyChanged(); });
    }
    if (!partyVoice || !cfg_.partyVoice || !p.inParty() || !p.voice || voiceFetching_) return;
    if (voiceParty_ == p.party && (voiceRenewIn_ -= dt) > 0) return;
    voiceFetching_ = true;
    voiceRenewIn_ = 30.0;   // retry pace after a failure; a ticket sets it from its lifetime
    client_.partyVoiceTicket([this](const Reply& r, const VoiceTicket& t) {
        voiceFetching_ = false;
        if (!r.ok() || t.party != client_.party().party) return;
        voiceParty_ = t.party;
        voiceRenewIn_ = std::max(60.0, double(t.expiresInSec) - 300.0);
        if (partyVoice) partyVoice(&t);
    });
}

void OnlineHost::update(double dt) {
    client_.pump();
    updateParty(dt);
    const auto& current = client_.match();
    const uint64_t lost = lostBattle && joinOnMatch_ ? lostBattle() : 0;
    const bool restoring = lost && current.match == std::to_string(lost);
    if (joinedRequest_ != current.request) {
        joinedRequest_ = current.request;
        joinedTicket_.clear();
    }
    if (restoring && joinedTicket_.empty()) joinedTicket_ = current.ticket;
    if ((!restoring && current.state != "waiting" && !(immediatePoll_ && current.state == "matched")) || polling_) return;
    // Keep the normal queue cadence. A late reply must still pass the live battle check below.
    if (restoring && managedLockstep) pollIn_ = std::min(pollIn_, 0.15);
    pollIn_ -= dt;
    if (pollIn_ > 0) return;
    pollIn_ = restoring && managedLockstep ? 0.15 : 2.0;
    polling_ = true;
    client_.pollMatch([this, id = restoring ? lost : 0, request = current.request](const Reply& r) {
        polling_ = false;
        if (!r.ok() || client_.match().state == "waiting") return;
        if (id && (!lostBattle || lostBattle() != id || client_.match().request != request ||
                   (client_.match().state == "matched" && client_.match().ticket == joinedTicket_))) return;
        immediatePoll_ = false;
        managedLockstep = r.data.getBool("managedLockstep");
        recoveryTick = 0;
        recoveryHash = 0;
        if (id && managedLockstep && client_.match().match == std::to_string(id)) {
            const auto tick = replyInt(r.data, "restoreTick", 0);
            const auto hash = r.data.getStr("restoreHash");
            const auto parsed = std::from_chars(hash.data(), hash.data()+hash.size(), recoveryHash);
            if (tick > 0 && tick <= 1000000 && parsed.ec == std::errc{} && parsed.ptr == hash.data()+hash.size())
                recoveryTick = uint32_t(tick);
        }
        const auto& m = client_.match();
        Json e = Json::object();
        e.set("event", Json::string(m.state == "matched" ? "matched" : "queue"));
        e.set("state", Json::string(m.state));
        e.set("match", Json::string(m.match));
        e.set("slot", Json::number(int64_t(m.slot)));
        e.set("team", Json::number(int64_t(m.team)));
        e.set("players", m.players);
        e.set("restoreTick", Json::number(int64_t(recoveryTick)));
        if (emit) emit("online", e);
        if (m.state == "matched" && joinOnMatch_ && joinBattle && !m.ticket.empty()) {
            std::string why;
            if (joinBattle(m.ticket, queueCompat_, &why)) {
                joinedRequest_ = m.request;
                joinedTicket_ = m.ticket;
            } else {
                Json f = Json::object();
                f.set("event", Json::string("joinFailed"));
                f.set("reason", Json::string(why));
                if (emit) emit("online", f);
            }
        }
    });
}

// ------------------------------------------------------------------------------------------------------------ Lua

struct OnlineLuaApi {
    struct Ctx { OnlineHost* host; std::shared_ptr<bool> alive; };
    static Ctx& ctx(lua_State* L) { return *static_cast<Ctx*>(lua_touserdata(L, lua_upvalueindex(1))); }

    static void pushJson(lua_State* L, const Json& j, int depth = 0) {
        if (depth > 16) { lua_pushnil(L); return; }
        switch (j.type()) {
        case Json::Type::Object:
            lua_createtable(L, 0, int(j.size()));
            for (auto& [k, v] : j.members()) { pushJson(L, v, depth + 1); lua_setfield(L, -2, k.c_str()); }
            break;
        case Json::Type::Array:
            lua_createtable(L, int(j.size()), 0);
            for (size_t i = 0; i < j.size(); ++i) { pushJson(L, j[i], depth + 1); lua_rawseti(L, -2, lua_Integer(i + 1)); }
            break;
        case Json::Type::String: lua_pushlstring(L, j.str().data(), j.str().size()); break;
        case Json::Type::Bool: lua_pushboolean(L, j.boolean()); break;
        case Json::Type::Number: {
            const std::string& lit = j.numberLiteral();
            if (lit.find_first_of(".eE") == std::string::npos) {
                // An integer literal outside int64 (untrusted server data) becomes a Lua float instead of throwing.
                try { lua_pushinteger(L, lua_Integer(j.integer())); } catch (const JsonError&) { lua_pushnumber(L, j.toDouble()); }
            } else lua_pushnumber(L, j.toDouble());
            break;
        }
        default: lua_pushnil(L);
        }
    }

    // A Lua callback kept in the registry until the reply arrives (dropped when the state is closed).
    static std::function<void(const Reply&, const Json&)> keep(lua_State* L, int idx) {
        if (!lua_isfunction(L, idx)) return {};
        lua_pushvalue(L, idx);
        const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
        auto alive = ctx(L).alive;
        return [L, ref, alive](const Reply& r, const Json& extra) {
            if (!alive || !*alive) return;
            lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
            luaL_unref(L, LUA_REGISTRYINDEX, ref);
            Json t = r.data.isObject() ? r.data : Json::object();
            for (auto& [k, v] : extra.members()) t.set(k, v);
            t.set("ok", Json::fromBool(r.ok() && r.code.empty()));
            t.set("status", Json::number(int64_t(r.status)));
            if (!r.code.empty()) t.set("code", Json::string(r.code));
            if (!r.detail.empty()) t.set("detail", Json::string(r.detail));
            pushJson(L, t);
            if (lua_pcall(L, 1, 0, 0) != LUA_OK) { std::fprintf(stderr, "[online] callback: %s\n", lua_tostring(L, -1)); lua_pop(L, 1); }
        };
    }
    static Done done(lua_State* L, int idx) {
        auto cb = keep(L, idx);
        if (!cb) return {};
        return [cb](const Reply& r) { cb(r, Json::object()); };
    }
    static int lastFn(lua_State* L) { int top = lua_gettop(L); return top > 0 && lua_isfunction(L, top) ? top : 0; }

    static int available(lua_State* L) { lua_pushboolean(L, !ctx(L).host->config().url.empty()); return 1; }
    static int account(lua_State* L) {
        const auto& s = ctx(L).host->client().session();
        if (!s.valid()) { lua_pushnil(L); return 1; }
        Json j = s.toJson();
        j.erase("token");                // the token never reaches scripts
        pushJson(L, j);
        return 1;
    }
    static int signIn(lua_State* L) {
        auto& h = *ctx(L).host;
        h.client().signInGuest(h.deviceSecret(), done(L, 1));
        return 0;
    }
    static int registerAccount(lua_State* L) {
        ctx(L).host->client().registerAccount(luaL_checkstring(L, 1), luaL_checkstring(L, 2), done(L, 3));
        return 0;
    }
    static int login(lua_State* L) {
        ctx(L).host->client().login(luaL_checkstring(L, 1), luaL_checkstring(L, 2), done(L, 3));
        return 0;
    }
    static int logout(lua_State* L) { ctx(L).host->client().logout(done(L, 1)); return 0; }
    static int saves(lua_State* L) {
        auto* h = ctx(L).host;
        auto cb = done(L, 1);
        h->client().listSaves([h, cb](const Reply& r) {
            if (r.ok()) for (auto& s : r.data["saves"].items()) h->noteRevision(s.getStr("slot"), replyInt(s, "revision"));
            if (cb) cb(r);
        });
        return 0;
    }
    static void store(lua_State* L, OnlineHost* h, CloudSave save, Done cb) {
        h->client().storeSave(save, [h, slot = save.slot, cb](const Reply& r) {
            if (r.ok()) h->noteRevision(slot, replyInt(r.data, "revision"));
            else if (r.code == "conflict" && r.data["current"].isObject()) h->noteRevision(slot, replyInt(r.data["current"], "revision"));
            if (cb) cb(r);
        });
        (void)L;
    }
    static int save(lua_State* L) {
        auto* h = ctx(L).host;
        CloudSave s;
        s.slot = luaL_checkstring(L, 1);
        size_t n = 0;
        const char* data = luaL_checklstring(L, 2, &n);
        s.data.assign(data, n);
        s.revision = h->knownRevision(s.slot);
        s.build = Replay::currentBuildId();
        if (lua_istable(L, 3)) {
            lua_getfield(L, 3, "label");
            if (lua_isstring(L, -1)) s.label = lua_tostring(L, -1);
            lua_getfield(L, 3, "revision");
            if (lua_isinteger(L, -1)) s.revision = lua_tointeger(L, -1);
            lua_getfield(L, 3, "format");
            if (lua_isinteger(L, -1)) s.format = uint32_t(lua_tointeger(L, -1));
            lua_pop(L, 3);
        }
        store(L, h, std::move(s), done(L, lastFn(L)));
        return 0;
    }
    static int load(lua_State* L) {
        auto* h = ctx(L).host;
        const std::string slot = luaL_checkstring(L, 1);
        auto cb = keep(L, 2);
        h->client().loadSave(slot, [h, cb](const Reply& r, const CloudSave& s) {
            if (r.ok()) h->noteRevision(s.slot, s.revision);
            Json extra = Json::object();
            if (r.ok() && r.code.empty()) extra.set("data", Json::string(s.data));
            if (cb) cb(r, extra);
        });
        return 0;
    }
    static int uploadMatch(lua_State* L) {
        auto* h = ctx(L).host;
        const std::string slot = luaL_checkstring(L, 1);
        Done cb = done(L, 2);
        const std::string path = h->matchSavePath ? h->matchSavePath(slot) : std::string();
        std::string bytes = path.empty() ? std::string() : readText(path);
        if (bytes.empty()) {
            if (cb) cb(Reply{404, "missing", "no local match save '" + slot + "' (match_files.save first)", Json::object()});
            return 0;
        }
        CloudSave s;
        s.slot = "match-" + slot;
        s.data = std::move(bytes);
        s.numericMode = kNumericMode;      // written by this build
        s.format = 1;                      // MatchFiles container version
        s.build = Replay::currentBuildId();
        s.label = slot;
        s.revision = h->knownRevision(s.slot);
        store(L, h, std::move(s), std::move(cb));
        return 0;
    }
    static int downloadMatch(lua_State* L) {
        auto* h = ctx(L).host;
        const std::string slot = luaL_checkstring(L, 1);
        Done cb = done(L, 2);
        h->client().loadSave("match-" + slot, [h, slot, cb](const Reply& r, const CloudSave& s) {
            Reply out = r;
            if (r.ok() && r.code.empty()) {
                h->noteRevision(s.slot, s.revision);
                const std::string path = h->matchSavePath ? h->matchSavePath(slot) : std::string();
                if (path.empty() || !writePrivate(path, s.data)) { out.status = 500; out.code = "io"; out.detail = "cannot write the match save"; }
            }
            if (cb) cb(out);
        });
        return 0;
    }
    static int leaderboard(lua_State* L) {
        const std::string board = luaL_checkstring(L, 1);
        const int limit = lua_isinteger(L, 2) ? int(lua_tointeger(L, 2)) : 50;
        ctx(L).host->client().leaderboard(board, limit, done(L, lastFn(L)));
        return 0;
    }
    static int submitScore(lua_State* L) {
        static std::atomic<uint64_t> seq{0};
        const std::string board = luaL_checkstring(L, 1);
        const int64_t score = int64_t(luaL_checkinteger(L, 2));
        const std::string op = "lua-" + OnlineClient::newDeviceSecret().substr(0, 16) + "-" + std::to_string(++seq);
        ctx(L).host->client().submitScore(board, score, op, done(L, 3));
        return 0;
    }
    static int probeRegions(lua_State* L) {
        ctx(L).host->client().probeRegions(luaL_checkstring(L, 1), done(L, lastFn(L)));
        return 0;
    }
    static int queue(lua_State* L) {
        auto* h = ctx(L).host;
        const std::string q = luaL_checkstring(L, 1);
        std::string map;
        h->joinOnMatch_ = h->config().autoJoin;
        if (lua_istable(L, 2)) {
            lua_getfield(L, 2, "map");
            if (lua_isstring(L, -1)) map = lua_tostring(L, -1);
            lua_getfield(L, 2, "autoJoin");
            if (!lua_isnil(L, -1)) h->joinOnMatch_ = lua_toboolean(L, -1);
            lua_pop(L, 2);
        }
        h->queueCompat_ = h->compatKey(map);
        h->pollIn_ = 2.0;
        h->client().joinQueue(q, h->queueCompat_, [h, cb = done(L, lastFn(L))](const Reply& r) {
            h->immediatePoll_ = r.ok() && r.data.getStr("state") == "matched";
            if (cb) cb(r);
        });
        return 0;
    }
    static int match(lua_State* L) {
        const auto& m = ctx(L).host->client().match();
        Json j = Json::object();
        j.set("state", Json::string(m.state));
        j.set("queue", Json::string(m.queue));
        j.set("match", Json::string(m.match));
        j.set("server", Json::string(m.server));
        j.set("ticket", Json::string(m.ticket));   // the game passes it to game.joinBattle when autoJoin is off
        j.set("slot", Json::number(int64_t(m.slot)));
        j.set("team", Json::number(int64_t(m.team)));
        j.set("waitedSec", Json::number(int64_t(m.waitedSec)));
        j.set("inQueue", Json::number(int64_t(m.inQueue)));
        j.set("players", m.players);
        pushJson(L, j);
        return 1;
    }
    static int cancel(lua_State* L) { ctx(L).host->client().cancelMatch(done(L, 1)); return 0; }
    static int rating(lua_State* L) { ctx(L).host->client().rating(luaL_checkstring(L, 1), done(L, 2)); return 0; }
    static int compatKey(lua_State* L) { lua_pushstring(L, ctx(L).host->compatKey(luaL_optstring(L, 1, "")).c_str()); return 1; }

    // --- parties
    static std::string mapOption(lua_State* L, int idx) {
        std::string map;
        if (lua_istable(L, idx)) {
            lua_getfield(L, idx, "map");
            if (lua_isstring(L, -1)) map = lua_tostring(L, -1);
            lua_pop(L, 1);
        }
        return map;
    }
    static Done partyDone(lua_State* L, OnlineHost* h, int idx) {
        auto cb = done(L, idx);
        return [h, cb](const Reply& r) { h->partyIn_ = 3.0; h->partyChanged(); if (cb) cb(r); };
    }
    static int party(lua_State* L) { pushJson(L, partyJson(ctx(L).host->client().party())); return 1; }
    static int createParty(lua_State* L) {
        auto* h = ctx(L).host;
        h->partyCompat_ = h->compatKey(mapOption(L, 1));
        h->client().createParty(h->partyCompat_, partyDone(L, h, lastFn(L)));
        return 0;
    }
    static int joinParty(lua_State* L) {
        auto* h = ctx(L).host;
        const std::string code = luaL_checkstring(L, 1);
        h->partyCompat_ = h->compatKey(mapOption(L, 2));
        h->client().joinParty(code, h->partyCompat_, partyDone(L, h, lastFn(L)));
        return 0;
    }
    static int setPartyListing(lua_State* L) {
        auto* h = ctx(L).host;
        const std::string queue = luaL_checkstring(L, 1);
        h->client().setPartyListing(queue, partyDone(L, h, 2));
        return 0;
    }
    static int browseRooms(lua_State* L) {
        auto* h = ctx(L).host;
        const std::string queue = luaL_checkstring(L, 1);
        h->client().browseRooms(queue, h->compatKey(mapOption(L, 2)), done(L, lastFn(L)));
        return 0;
    }
    static int enterRoom(lua_State* L) {
        auto* h = ctx(L).host;
        const std::string room = luaL_checkstring(L, 1);
        const auto key = h->compatKey(mapOption(L, 2));
        auto cb = partyDone(L, h, lastFn(L));
        h->client().enterRoom(room, key, [h, key, cb](const Reply& r) {
            if (r.ok()) h->partyCompat_ = key;
            cb(r);
        });
        return 0;
    }
    static int leaveParty(lua_State* L) { auto* h = ctx(L).host; h->client().leaveParty(partyDone(L, h, 1)); return 0; }
    static int kick(lua_State* L) { auto* h = ctx(L).host; h->client().kickFromParty(luaL_checkstring(L, 1), partyDone(L, h, 2)); return 0; }
    static int promote(lua_State* L) { auto* h = ctx(L).host; h->client().promoteInParty(luaL_checkstring(L, 1), partyDone(L, h, 2)); return 0; }
    static int newPartyCode(lua_State* L) { auto* h = ctx(L).host; h->client().newPartyCode(partyDone(L, h, 1)); return 0; }
    static int partyVoice(lua_State* L) {
        auto cb = keep(L, 1);
        ctx(L).host->client().partyVoiceTicket([cb](const Reply& r, const VoiceTicket& t) {
            if (!cb) return;
            Reply out = r;
            out.data = Json::object();   // the ticket holds this account's session keys: scripts get where, not the secret
            if (r.ok()) {
                out.data.set("party", Json::string(t.party));
                out.data.set("relay", Json::string(t.relay));
                out.data.set("room", Json::string(t.room));
                out.data.set("expiresInSec", Json::number(int64_t(t.expiresInSec)));
            }
            cb(out, Json::object());
        });
        return 0;
    }
};

void openOnlineLua(lua_State* L, OnlineHost& host, std::shared_ptr<bool> alive) {
    using A = OnlineLuaApi;
    auto* c = static_cast<A::Ctx*>(lua_newuserdatauv(L, sizeof(A::Ctx), 0));
    new (c) A::Ctx{&host, std::move(alive)};
    lua_newtable(L);                     // __gc: the context lives exactly as long as the state
    lua_pushcfunction(L, [](lua_State* S) { static_cast<A::Ctx*>(lua_touserdata(S, 1))->~Ctx(); return 0; });
    lua_setfield(L, -2, "__gc");
    lua_setmetatable(L, -2);
    luaL_ref(L, LUA_REGISTRYINDEX);
    const luaL_Reg fns[] = {
        {"available", A::available}, {"account", A::account}, {"signIn", A::signIn}, {"register", A::registerAccount},
        {"login", A::login}, {"logout", A::logout}, {"saves", A::saves}, {"save", A::save}, {"load", A::load},
        {"uploadMatch", A::uploadMatch}, {"downloadMatch", A::downloadMatch}, {"leaderboard", A::leaderboard},
        {"submitScore", A::submitScore}, {"probeRegions", A::probeRegions}, {"queue", A::queue}, {"match", A::match}, {"cancel", A::cancel},
        {"rating", A::rating}, {"compatKey", A::compatKey}, {"party", A::party}, {"createParty", A::createParty},
        {"setPartyListing", A::setPartyListing}, {"browseRooms", A::browseRooms}, {"enterRoom", A::enterRoom},
        {"joinParty", A::joinParty}, {"leaveParty", A::leaveParty}, {"kick", A::kick}, {"promote", A::promote},
        {"newPartyCode", A::newPartyCode}, {"partyVoice", A::partyVoice}};
    lua_newtable(L);
    for (auto& f : fns) {
        lua_pushlightuserdata(L, c);
        lua_pushcclosure(L, f.func, 1);
        lua_setfield(L, -2, f.name);
    }
    lua_setglobal(L, "online");
}

} // namespace aiverse::online
