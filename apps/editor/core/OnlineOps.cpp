// Online backend (engine/net/online/Online.h, tools/online/server.py, docs/online-backend.md) for agents and Studio:
// the project's game.json "online" block (what the game client connects to) and the reference server's
// configuration files, generated from the project so queues and boards agree with the game. Files stay inside the project.
#include <filesystem>
#include <fstream>
#include <regex>
#include <chrono>
#include <set>
#include <sstream>
#include "Workspace.h"
#include "engine/core/HashPrimitives.h"
#include "engine/net/LockstepMode.h"
#include "engine/net/MatchTicket.h"
#include "engine/net/lockstep/ProjectMultiplayer.h"
#include "engine/net/online/OnlineLua.h"

namespace aiverse::editor {

namespace {
namespace fs = std::filesystem;
using namespace aiverse::net::lockstep;

fs::path inProject(const Workspace& ws, const std::string& relative) {
    if (ws.project.dir.empty()) throw std::runtime_error("open a project first");
    const fs::path given(relative);
    if (relative.empty() || given.is_absolute() || given.has_root_name() || given.has_root_directory() || relative[0] == '/' || relative[0] == '\\')
        throw std::runtime_error("expected a project-relative path");
    const auto root = fs::weakly_canonical(ws.project.dir), target = fs::weakly_canonical(root / relative);
    const auto rel = target.lexically_relative(root);
    if (rel.empty() || *rel.begin() == "..") throw std::runtime_error("path escapes the project");
    return target;
}

const std::regex& idPattern() { static const std::regex r("^[A-Za-z0-9_.:-]{1,64}$"); return r; }

Json projectState(const Workspace& ws) {
    const Json& m = ws.project.manifest;
    Json j = Json::object();
    j.set("online", m["online"].isObject() ? m["online"] : Json::object());
    try {
        auto cfg = online::onlineConfigFromManifest(m, "");
        j.set("ok", Json::fromBool(true));
        j.set("configured", Json::fromBool(bool(cfg)));
        if (cfg) j.set("compatibilityKey", Json::string(net::compatibilityKey(cfg->appVersion, cfg->protocol, cfg->map.empty() ? "default" : cfg->map)));
    } catch (const std::exception& e) {
        j.set("ok", Json::fromBool(false));
        j.set("error", Json::string(e.what()));
    }
    const auto mp = checkProjectMultiplayer(m);
    j.set("multiplayerMode", Json::string(multiplayerModeName(mp.mode)));
    j.set("numericMode", Json::string(numericModeName(mp.numericMode)));
    j.set("lockstepQueuesAllowed", Json::fromBool(mp.ok() && mp.numericModeSet && mp.numericMode == NumericMode::Deterministic));
    j.set("buildNumericMode", Json::string(numericModeName(kNumericMode)));
    return j;
}

Json readJson(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("no file " + p.filename().string() + " (write it with online_server_config_set)");
    std::stringstream ss; ss << f.rdbuf();
    return Json::parse(ss.str());
}

void writeJson(const fs::path& p, const Json& j) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) throw std::runtime_error("cannot write " + p.filename().string());
    f << j.dump(2) << "\n";
    f.close();
    if (!f) throw std::runtime_error("cannot finish writing " + p.filename().string());
}

// GPU-TWIN: exempt — project settings and revision-checked file I/O.
int64_t roomSize(const Json& party) {
    if (!party.isObject()) throw std::runtime_error("parties must be an object");
    const auto value=party.has("maxSize") ? party["maxSize"].toDouble(-1) : 4;
    if (!(value>=2 && value<=64 && value==int64_t(value)))
        throw std::runtime_error("parties.maxSize must be an integer from 2 to 64");
    if (party.has("publicRooms") && party["publicRooms"].type()!=Json::Type::Bool)
        throw std::runtime_error("parties.publicRooms must be boolean");
    return int64_t(value);
}

// GPU-TWIN: exempt — trusted host configuration and operator telemetry.
Json fleetNodes(const Json& nodes) {
    if(!nodes.isArray()||nodes.size()>16)throw std::runtime_error("Expected up to 16 fleet nodes");
    static const std::regex host(R"(^[A-Za-z0-9][A-Za-z0-9.-]{0,252}:[1-9][0-9]{0,4}$)");
    auto endpoint=[](const std::string& value){
        return std::regex_match(value,host)&&std::stoi(value.substr(value.rfind(':')+1))<=65535;
    };
    std::set<std::string> ids,addresses,controls;
    auto result=Json::array();
    for(const auto& item:nodes.items()){
        auto id=item.getStr("id"),address=item.getStr("address"),control=item.getStr("control");
        if(item.has("region")&&!std::regex_match(item.getStr("region"),idPattern()))
            throw std::runtime_error("Invalid region ID");
        if(!std::regex_match(id,idPattern())||!endpoint(address)||!endpoint(control)||
           !ids.insert(id).second||!addresses.insert(address).second||!controls.insert(control).second||
           (item.has("recovery")&&item["recovery"].type()!=Json::Type::Bool)||
           (item.has("drain")&&item["drain"].type()!=Json::Type::Bool))
            throw std::runtime_error("Use unique node IDs and distinct game and control endpoints in host:port format");
        Json node=Json::object();
        node.set("id",Json::string(id));node.set("address",Json::string(address));
        if(item.has("recovery"))node.set("recovery",Json::fromBool(item.getBool("recovery")));
        if(item.has("region"))node.set("region",Json::string(item.getStr("region")));
        node.set("control",Json::string(control));node.set("drain",Json::fromBool(item.getBool("drain")));
        result.push(std::move(node));
    }
    return result;
}

Json fleetStatus(const Workspace& ws){
    auto path=inProject(ws,"online/fleet-status.json");
    Json out=Json::object(),rows=Json::array();
    out.set("fresh",Json::fromBool(false));
    out.set("nodes",rows);
    if(!fs::exists(path))return out;
    if(!fs::is_regular_file(path)||fs::file_size(path)>1024*1024)throw std::runtime_error("Invalid fleet status");
    auto data=readJson(path);
    auto now=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    auto at=data.getInt("at",0);
    if(data.getInt("schema")!=1||at<=0||at>now||now-at>10000||!data["nodes"].isArray())return out;
    for(const auto& n:data["nodes"].items()){
        Json row=Json::object();
        for(auto key:{"queue","id","state"})row.set(key,Json::string(n.getStr(key)));
        for(auto key:{"running","capacity","clients","latencyMs"})row.set(key,Json::number(n.getInt(key)));
        for(auto key:{"checkpoints","recovering"})
            if(n.has(key)&&n.getInt(key,-1)>=0)row.set(key,Json::number(n.getInt(key)));
        const auto worker=n.getStr("worker");
        if(worker=="idle"||worker=="running"||worker=="paused"||worker=="draining"){
            row.set("worker",Json::string(worker));
            for(auto key:{"cpuTenths","rssKiB"})row.set(key,Json::number(n.getInt(key,-1)));
        }
        rows.push(std::move(row));
    }
    out.set("fresh",Json::fromBool(true));out.set("nodes",std::move(rows));return out;
}

Json lobbyState(const Json& cfg) {
    if (!cfg.isObject() || (cfg.has("schema") && cfg.getInt("schema")!=1) ||
        (cfg.has("queues") && !cfg["queues"].isArray()))
        throw std::runtime_error("Invalid online server configuration");
    Json result=Json::object(), queues=Json::array();
    const auto& party=cfg["parties"];
    result.set("maxSize",Json::number(party.isNull()?int64_t(0):roomSize(party)));
    result.set("publicRooms",Json::fromBool(party.getBool("publicRooms")));
    result.set("revision",Json::string(std::to_string(fnv1a64(cfg.dump(-1)))));
    size_t registered=0;
    for (const auto& queue:cfg["queues"].items()) {
        registered+=queue["fleet"].size();
        if(registered>32)throw std::runtime_error("Up to 32 fleet registrations across queues");
        auto row=Json::object();
        row.set("id",Json::string(queue.getStr("id")));
        row.set("mode",Json::string(queue.getStr("mode","lockstep")));
        row.set("teamSize",Json::number(queue.getInt("teamSize",1)));
        row.set("teams",Json::number(queue.getInt("teams",2)));
        row.set("managed",Json::fromBool(queue.getBool("managed")));
        row.set("external",Json::fromBool(!queue["servers"].items().empty()));
        if(queue.has("fleet"))row.set("fleet",fleetNodes(queue["fleet"]));
        queues.push(std::move(row));
    }
    result.set("queues",std::move(queues));
    return result;
}

Json lobbyConfig(const Workspace& ws,const Json* changes) {
    auto path=inProject(ws,"online/online.json");
    Json cfg=Json::object();
    if (fs::exists(path)) cfg=readJson(path);
    else {
        cfg.set("schema",Json::number(int64_t(1)));
        cfg.set("game",Json::string(ws.project.manifest.getStr("id","game")));
        cfg.set("queues",Json::array());
    }
    auto before=lobbyState(cfg);
    if (!changes) return before;
    if (changes->getStr("expectedRevision")!=before.getStr("revision"))
        throw std::runtime_error("Online configuration changed. Reload lobby settings.");
    if (changes->has("queueId") || changes->has("managed") || changes->has("fleet")) {
        const auto id=changes->getStr("queueId");
        const bool fleet=changes->has("fleet");
        if (id.empty() || (fleet?changes->has("managed"):(*changes)["managed"].type()!=Json::Type::Bool) ||
            changes->has("maxSize") || changes->has("publicRooms"))
            throw std::runtime_error("Specify queueId and managed separately from party settings");
        auto queues=Json::array();
        bool found=false;
        for (auto q:cfg["queues"].items()) {
            if (q.getStr("id")==id) {
                if(fleet){
                    if(q.getBool("managed")||!q["servers"].items().empty()||q.getStr("mode","lockstep")!="lockstep")
                        throw std::runtime_error("Fleet requires a lockstep queue without other hosting");
                    q.set("fleet",fleetNodes((*changes)["fleet"]));
                }else if(q.has("fleet")){
                    if(changes->getBool("managed")||q["fleet"].size())throw std::runtime_error("Remove all fleet nodes before changing hosting");
                    q.erase("fleet");
                }else if (changes->getBool("managed") && !q["servers"].items().empty())
                    throw std::runtime_error("Remove external servers before enabling managed hosting");
                if(!fleet)q.set("managed",(*changes)["managed"]);
                found=true;
            }
            queues.push(std::move(q));
        }
        if (!found) throw std::runtime_error("Unknown queue");
        cfg.set("queues",std::move(queues));
    } else {
        if (!changes->has("maxSize") || !changes->has("publicRooms"))
            throw std::runtime_error("Supply maxSize and publicRooms");
        auto party=cfg["parties"].isObject()?cfg["parties"]:Json::object();
        party.set("maxSize",Json::number(roomSize(*changes)));
        party.set("publicRooms",(*changes)["publicRooms"]);
        cfg.set("parties",std::move(party));
    }
    auto after=lobbyState(cfg);
    // Keep an incomplete write out of the server config and avoid following a stale temp link.
    fs::create_directories(path.parent_path());
    const auto staging=path.parent_path()/(".rooms-"+before.getStr("revision"));
    if (!fs::create_directory(staging)) throw std::runtime_error("Lobby settings save is busy");
    const auto file=staging/"online.json";
    try {
        writeJson(file,cfg);
        fs::rename(file,path);
    } catch (...) {
        std::error_code ec;
        fs::remove(file,ec);
        fs::remove(staging,ec);
        throw;
    }
    std::error_code ec;
    fs::remove(staging,ec);
    return after;
}

} // namespace

void registerOnlineOps(Workspace& ws) {
    ws.registerOp({"online_fleet_status","Read local matchmaker fleet telemetry without control keys.",
        Json::parse(R"({"type":"object","properties":{},"additionalProperties":false})"),
        [&ws](const Json&){return fleetStatus(ws);}});
    ws.registerOp({"online_rooms_get",
        "Read lobby capacity, public room discovery and team queue summaries for the current project.",
        Json::parse(R"({"type":"object","properties":{}})"),
        [&ws](const Json&) { return lobbyConfig(ws,nullptr); }});
    ws.registerOp({"online_rooms_set",
        "Set party capacity and public room discovery in online/online.json. Read online_rooms_get first. Alternatively set queueId and managed for one queue without external servers. Use queueId and fleet [{id,address,control,drain,region?,recovery?}] for remote lockstep placement. A region enables player probes to the game address.",
        Json::parse(R"({"type":"object","required":["expectedRevision"],"properties":{"queueId":{"type":"string"},"managed":{"type":"boolean"},"fleet":{"type":"array","items":{"type":"object"}},
          "maxSize":{"type":"integer","minimum":2,"maximum":64},"publicRooms":{"type":"boolean"},"expectedRevision":{"type":"string"}}})"),
        [&ws](const Json& p) { return lobbyConfig(ws,&p); }});

    ws.registerOp({"online_project_get",
        "The project's online backend settings (game.json online: url, protocol, map, autoJoin), whether they are valid, "
        "the compatibility key this build sends to matchmaking, and whether lockstep queues are allowed (they need "
        "simulation.numericMode deterministic set explicitly; float builds are refused by lockstep queues).",
        Json::parse(R"({"type":"object","properties":{}})"),
        [&ws](const Json&) { return projectState(ws); }});

    ws.registerOp({"online_project_set",
        "Set game.json online (what the game client's online.* Lua table connects to): url (https://, or http:// on "
        "localhost for local tests), protocol (the game's own network protocol number in the compatibility key), map "
        "(default map id of the key), autoJoin (join the battle as soon as matchmaking finds a match), partyVoice (join the "
        "party's voice room when game.json voice is on; default true). Validated, then "
        "saved through set_manifest (undoable). An empty url removes the block.",
        Json::parse(R"({"type":"object","properties":{"url":{"type":"string"},"protocol":{"type":"integer","minimum":0},
            "map":{"type":"string"},"autoJoin":{"type":"boolean"},"partyVoice":{"type":"boolean"}},"required":["url"]})"),
        [&ws](const Json& p) {
            Json next = ws.project.manifest;
            Json q = Json::object();
            q.set("path", Json::string("online"));
            if (p.getStr("url").empty()) {
                q.set("value", Json::object());
            } else {
                Json o = next["online"].isObject() ? next["online"] : Json::object();
                o.set("url", Json::string(p.getStr("url")));
                if (p.has("protocol")) o.set("protocol", Json::number(p.getInt("protocol")));
                if (p.has("map")) o.set("map", Json::string(p.getStr("map")));
                if (p.has("autoJoin")) o.set("autoJoin", Json::fromBool(p.getBool("autoJoin")));
                if (p.has("partyVoice")) o.set("partyVoice", Json::fromBool(p.getBool("partyVoice", true)));
                next.set("online", o);
                try { online::onlineConfigFromManifest(next, ""); }
                catch (const std::exception& e) { Json r = Json::object(); r.set("ok", Json::fromBool(false)); r.set("error", Json::string(e.what())); return r; }
                q.set("value", o);
            }
            const Json r = ws.call("set_manifest", q);
            if (r.has("error") || !r.getBool("ok", true)) return r;
            return projectState(ws);
        }});

    ws.registerOp({"online_server_config_set",
        "Write the reference online server's configuration for this project (tools/online/server.py serve --config): "
        "queues [{id, mode lockstep|authoritative, teams, teamSize, board, managed (local pool, no external servers), servers [{address, control}], map {file, "
        "dataHash, slotTeams} or a map file name, ratingRange, botFillSec}], leaderboards [{id, update best|latest|sum, "
        "clientScores}], saves {slots, maxBytes}, parties {maxSize, publicRooms} (players who queue together on one team and share a voice "
        "room), voice {relays [host:port of aiverse_voicerelay], ticketMinutes} (party voice; needs parties). Also writes the meta service definition with the boards "
        "(serve --meta-config). Lockstep queues are refused unless the project's numeric mode is explicitly deterministic. "
        "dir: project-relative folder (default 'online'). Returns the files and the serve command.",
        Json::parse(R"({"type":"object","properties":{"queues":{"type":"array","items":{"type":"object"}},
            "leaderboards":{"type":"array","items":{"type":"object"}},"saves":{"type":"object"},"parties":{"type":"object"},
            "voice":{"type":"object"},"dir":{"type":"string"}}})"),
        [&ws](const Json& p) {
            const Json& m = ws.project.manifest;
            const auto mp = checkProjectMultiplayer(m);
            const bool lockstepOk = mp.ok() && mp.numericModeSet && mp.numericMode == NumericMode::Deterministic;
            const std::string gameId = m.getStr("id", "game");
            Json boards = Json::object(), metaBoards = Json::object();
            for (const auto& b : p["leaderboards"].items()) {
                const std::string id = b.getStr("id"), update = b.getStr("update", "best");
                if (!std::regex_match(id, idPattern())) throw std::runtime_error("leaderboard id: 1..64 of A-Z a-z 0-9 _ . : -");
                if (update != "best" && update != "latest" && update != "sum") throw std::runtime_error("leaderboard " + id + ": update best, latest or sum");
                Json spec = Json::object();
                spec.set("clientScores", Json::fromBool(b.getBool("clientScores")));
                boards.set(id, spec);
                Json mb = Json::object();
                mb.set("update", Json::string(update));
                if (b.getBool("ascending")) mb.set("ascending", Json::fromBool(true));
                metaBoards.set(id, mb);
            }
            Json queues = Json::array();
            for (const auto& q : p["queues"].items()) {
                const std::string id = q.getStr("id"), mode = q.getStr("mode", "lockstep");
                if (!std::regex_match(id, idPattern())) throw std::runtime_error("queue id: 1..64 of A-Z a-z 0-9 _ . : -");
                if (mode != "lockstep" && mode != "authoritative") throw std::runtime_error("queue " + id + ": mode lockstep or authoritative");
                if (mode == "lockstep" && !lockstepOk)
                    throw std::runtime_error("queue " + id + " is lockstep, but the project's numeric mode is not explicitly deterministic "
                                             "(set it with lockstep_project_set mode=lockstep setDeterministic=true, or use mode authoritative)");
                const int64_t teams = q.getInt("teams", 2), teamSize = q.getInt("teamSize", 1);
                if (teams < 1 || teams > 16 || teamSize < 1 || teamSize > 64 || teams * teamSize > 64) throw std::runtime_error("queue " + id + ": teams 1..16, teamSize 1..64, at most 64 players");
                if (!q.getStr("board").empty() && !boards.has(q.getStr("board"))) throw std::runtime_error("queue " + id + ": board " + q.getStr("board") + " is not in leaderboards");
                Json out = Json::object();
                out.set("id", Json::string(id));
                out.set("mode", Json::string(mode));
                out.set("teams", Json::number(teams));
                out.set("teamSize", Json::number(teamSize));
                for (const char* k : {"ratingRange", "ratingWidenPerSec", "botFillSec", "ticketSeconds", "queueTimeoutSec"})
                    if (q.has(k)) out.set(k, Json::number(q.getInt(k)));
                if (!q.getStr("board").empty()) out.set("board", Json::string(q.getStr("board")));
                Json servers = Json::array();
                for (const auto& s : q["servers"].items()) {
                    if (s.getStr("address").find(':') == std::string::npos) throw std::runtime_error("queue " + id + ": server address host:port");
                    Json e = Json::object();
                    e.set("address", Json::string(s.getStr("address")));
                    if (!s.getStr("control").empty()) e.set("control", Json::string(s.getStr("control")));
                    servers.push(std::move(e));
                }
                if (q.has("managed")) {
                    if (q["managed"].type()!=Json::Type::Bool || (q.getBool("managed") && !servers.items().empty()))
                        throw std::runtime_error("managed must be boolean and cannot enable hosting with external servers");
                    out.set("managed",q["managed"]);
                }
                if(q.has("fleet")){
                    if(mode!="lockstep"||q.getBool("managed")||servers.size())throw std::runtime_error("Incompatible fleet hosting");
                    out.set("fleet",fleetNodes(q["fleet"]));
                }
                out.set("servers", std::move(servers));
                Json alloc = Json::object();
                alloc.set("gameId", Json::string(gameId));
                alloc.set("mapId", Json::string(q.getStr("mapId", id)));
                if (q.has("map")) alloc.set("map", q["map"]);
                alloc.set("tickRate", Json::number(q.getInt("tickRate", 20)));
                alloc.set("joinTimeoutMs", Json::number(q.getInt("joinTimeoutMs", 30000)));
                alloc.set("maxDurationSec", Json::number(q.getInt("maxDurationSec", 1800)));
                out.set("allocate", std::move(alloc));
                queues.push(std::move(out));
            }
            Json cfg = Json::object();
            cfg.set("schema", Json::number(int64_t(1)));
            cfg.set("game", Json::string(gameId));
            if (p["saves"].isObject()) {
                Json s = Json::object();
                const int64_t slots = p["saves"].getInt("slots", 8), bytes = p["saves"].getInt("maxBytes", 1 << 20);
                if (slots < 1 || slots > 256 || bytes < 1 || bytes > (3 << 20)) throw std::runtime_error("saves: slots 1..256, maxBytes 1..3 MiB");
                s.set("slots", Json::number(slots));
                s.set("maxBytes", Json::number(bytes));
                cfg.set("saves", std::move(s));
            }
            cfg.set("leaderboards", std::move(boards));
            cfg.set("queues", std::move(queues));
            if (p["parties"].isObject()) {
                const int64_t size = roomSize(p["parties"]);
                Json pt = Json::object();
                pt.set("maxSize", Json::number(size));
                if (p["parties"].has("publicRooms")) pt.set("publicRooms",p["parties"]["publicRooms"]);
                cfg.set("parties", std::move(pt));
            }
            const bool voice = p["voice"].isObject();
            if (voice) {
                if (!cfg.has("parties")) throw std::runtime_error("voice needs parties (party voice rooms)");
                Json relays = Json::array();
                for (const auto& r : p["voice"]["relays"].items()) {
                    if (r.str().find(':') == std::string::npos) throw std::runtime_error("voice.relays: host:port of aiverse_voicerelay");
                    relays.push(Json::string(r.str()));
                }
                if (relays.size() == 0) throw std::runtime_error("voice.relays: one or more host:port of aiverse_voicerelay");
                const int64_t minutes = p["voice"].getInt("ticketMinutes", 240);
                if (minutes < 1 || minutes > 1440) throw std::runtime_error("voice.ticketMinutes: 1..1440");
                Json v = Json::object();
                v.set("relays", std::move(relays));
                v.set("ticketMinutes", Json::number(minutes));
                cfg.set("voice", std::move(v));
            }
            Json metaCfg = Json::object();
            metaCfg.set("version", Json::number(int64_t(1)));
            metaCfg.set("economy", Json::object());
            metaCfg.set("boards", std::move(metaBoards));
            const std::string dir = p.getStr("dir", "online");
            const auto onlinePath = inProject(ws, dir + "/online.json"), metaPath = inProject(ws, dir + "/meta-service.json");
            (void)lobbyState(cfg);
            writeJson(onlinePath, cfg);
            writeJson(metaPath, metaCfg);
            Json r = Json::object();
            r.set("ok", Json::fromBool(true));
            r.set("config", Json::string(dir + "/online.json"));
            r.set("metaConfig", Json::string(dir + "/meta-service.json"));
            r.set("serve", Json::string("python3 tools/online/server.py --db online.sqlite serve --config " + dir + "/online.json --meta-binary "
                                        "aiverse_meta_service --meta-config " + dir + "/meta-service.json --battle-tool aiverse_battle "
                                        "--server-key-file server.key --control-key-file control.key" +
                                        std::string(voice ? " --voice-tool aiverse_voicerelay --voice-key-file relay.key" : "")));
            r.set("queues", Json::number(int64_t(cfg["queues"].size())));
            r.set("leaderboards", Json::number(int64_t(cfg["leaderboards"].size())));
            return r;
        }});

    ws.registerOp({"online_server_config_get",
        "Read the reference online server's configuration of this project (written by online_server_config_set): queues, "
        "leaderboards and save limits, plus the meta service boards. dir: project-relative folder (default 'online').",
        Json::parse(R"({"type":"object","properties":{"dir":{"type":"string"}}})"),
        [&ws](const Json& p) {
            const std::string dir = p.getStr("dir", "online");
            Json r = Json::object();
            r.set("config", readJson(inProject(ws, dir + "/online.json")));
            const auto metaPath = inProject(ws, dir + "/meta-service.json");
            r.set("metaConfig", fs::exists(metaPath) ? readJson(metaPath) : Json());
            return r;
        }});
}

} // namespace aiverse::editor
