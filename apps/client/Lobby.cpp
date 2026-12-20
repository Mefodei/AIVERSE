// Online play: connection, lobby (quick match queues, rooms), room screen and network matches.
// The match itself is the same client as offline: NetClient drives the Simulation (attach / advance),
// the UI keeps submitting Commands as the local slot. Layout: engine/assets/ui/lobby.rml.
#include "engine/net/NetLocalize.h"
#include "engine/net/BattleJoin.h"
#ifndef __EMSCRIPTEN__
#include "engine/net/SecureUdp.h"
#endif
#include "engine/net/lockstep/Desync.h"
#include "engine/net/lockstep/MatchRecord.h"
#include <filesystem>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>

#include "GameClient.h"
#include "engine/view/game/GameView.h"
#include "engine/core/Hash.h"
#include "engine/data/JsonCompose.h"
#include "engine/game/Tiles.h"
#include "engine/game/LiveRules.h"
#include <RmlUi/Core/Input.h>

namespace aiverse::client {

using i18n::Args;

namespace {

std::string clockText(int64_t seconds) {
    char b[32];
    std::snprintf(b, sizeof b, "%lld:%02lld", (long long)(seconds / 60), (long long)(seconds % 60));
    return b;
}

std::string netFile() { return platform::userDataDir() + "/net.txt"; }

} // namespace

// ------------------------------------------------------------------ settings

void GameClient::loadNetSettings() {
    std::ifstream f(netFile());
    std::string key, name, address;
    if (f && std::getline(f, key) && std::getline(f, name) && std::getline(f, address)) {
        netKey_ = std::strtoull(key.c_str(), nullptr, 16);
        netName_ = name;
        if (!address.empty()) netAddress_ = address;
    }
    if (!netKey_) {
        std::random_device rd; // only identifies this install for matchmaking ratings
        netKey_ = (uint64_t(rd()) << 32) ^ rd();
    }
    if (netName_.empty()) netName_ = tr("lobby.default_name");
}

void GameClient::saveNetSettings() const {
    std::ofstream f(netFile());
    char key[32];
    std::snprintf(key, sizeof key, "%llx", (unsigned long long)netKey_);
    f << key << "\n" << netName_ << "\n" << netAddress_ << "\n";
}

// Same identity as net::describeMap(), but through the content reader so packed and mobile builds
// (APK assets, web preload, .rpak) work: players only meet on byte-identical rules + map.
void GameClient::describeNetMaps() {
    netMaps_.clear();
    JsonOrigin rules;   // rules.json and every file it includes: all of them must be identical
    try { composeJson(manifest_.getStr("rules", "rules.json"), [](const std::string& p, std::string& o) { return platform::readContentFile(p, o); }, &rules); } catch (const std::exception&) { return; }
    for (auto& m : maps_) {
        std::string text;
        if (!platform::readContentFile(m.file, text)) continue;
        net::MapInfo info;
        info.file = m.file;
        info.title = m.title;
        Hasher h;
        for (auto& [i, t] : rules.text) h.str(t);
        h.str(text);
        info.dataHash = h.value();
        try {
            const Json map = Json::parse(text);
            const Json& ps = map["players"];
            for (size_t i = 0; i < ps.size(); ++i) info.slotTeams.push_back(uint8_t(ps[i].getInt("team", int64_t(i + 1))));
        } catch (const std::exception&) { continue; }
        netMaps_.push_back(std::move(info));
    }
}

// ------------------------------------------------------------------ actions from the documents

void GameClient::stopLan() {
#ifndef __EMSCRIPTEN__
    lanDiscovery_.close();
    lanRelay_.reset();
#endif
}

void GameClient::netAction(const std::string& what, int arg) {
#ifndef __EMSCRIPTEN__
    if (what == "findLan") {
        if (!lanRelay_ && !lanDiscovery_.browse(manifest_.getStr("id")))
            netError_ = tr("lobby.discovery_failed");
        else netError_.clear();
        return;
    }
    if (what == "hostLan") {
        if (netMatch_ || lanRelay_) return;
        stopLan();
        net::ServerConfig config;
        config.wsPort = 0;
        config.maxClients = 64;
        config.name = netName_.empty() ? tr("lobby.lan_host") : netName_;
        auto relay = std::make_unique<net::Server>(config);
        if (!relay->listen(&netError_)) return;
        if (!lanDiscovery_.advertise(manifest_.getStr("id"), config.name, relay->udpPort())) {
            netError_ = tr("lobby.discovery_failed");
            return;
        }
        netAddress_ = "127.0.0.1:" + std::to_string(relay->udpPort());
        lanRelay_ = std::move(relay);
        netAction("connect", -1);
        return;
    }
#endif
    if (what == "open") { setScreen(Screen::Lobby); netError_.clear(); return; }
    if (what == "back") { net_.reset(); stopLan(); setScreen(Screen::Menu); return; }
    if (what == "connect") {
        if (netName_.empty()) netName_ = tr("lobby.default_name");
#ifndef __EMSCRIPTEN__
        if (!lanRelay_) lanDiscovery_.close();
#endif
        saveNetSettings();
        describeNetMaps();
        // By address: after a network drop it reconnects by itself and the match goes on (delta resume).
        net_ = std::make_unique<net::NetClient>(netAddress_, net::ClientIdentity{netName_, manifest_.getStr("id"), netKey_});
        netError_.clear();
        chat_.clear();
        return;
    }
    if (!net_) return;
    if (what == "disconnect") { net_.reset(); stopLan(); return; }
    if (what == "refresh") net_->refreshRooms();
    else if (what == "create" && arg >= 0 && size_t(arg) < netMaps_.size()) {
        const std::string name = roomName_.empty() ? tr("lobby.room_default", Args().str("name", netName_)) : roomName_;
        net_->createRoom(name, netMaps_[size_t(arg)]);
    }
    else if (what == "leave") net_->leaveRoom();
    else if (what == "ready") {
        bool ready = false;
        if (auto& r = net_->room())
            for (auto& sl : r->slots) if (sl.clientId == net_->clientId()) ready = sl.ready;
        net_->setReady(!ready);
    }
    else if (what == "start") net_->startMatch();
    else if (what == "spectate") net_->takeSlot(0);
    else if (what == "chatkey" && arg != Rml::Input::KI_RETURN) return;
    else if ((what == "chat" || what == "chatkey") && !chatInput_.empty()) { net_->chat(chatInput_); chatInput_.clear(); model_.DirtyVariable("chatInput"); }
    else if (what == "unqueue") net_->leaveQueue();
}

// ------------------------------------------------------------------ per frame

void GameClient::updateNet(double dt, bool& advanced) {
    advanced = false;
#ifndef __EMSCRIPTEN__
    const auto now = net::nowMs();
    if (lanRelay_) lanRelay_->update(now);
    if (lanRelay_ || screen_ == Screen::Lobby) lanDiscovery_.update(now);
#endif
    if (!net_) return;
    net_->update(net::nowMs());
    for (auto& e : net_->takeEvents()) {
        const std::string text = net::translate(loc_, e.text); // the server sends keys (protocol v2)
        using K = net::NetEvent::Kind;
        switch (e.kind) {
        case K::Connected:
            net_->refreshRooms();
            if (!pendingQueue_.empty()) { net_->joinQueue(pendingQueue_, netMaps_); pendingQueue_.clear(); }   // game.connect
            break;
        case K::Disconnected:
            netError_ = text;
            if (battle_) { battleFailed(netMatch_ ? "disconnected" : "connect", text); return; }
            if (netMatch_) leaveNetMatch();
            break;
        case K::Error:
            netError_ = text;
            if (battle_ && !netMatch_) { battleFailed("error", text); return; }
            break;
        case K::Chat:
            chat_.push_back(text);
            if (chat_.size() > 50) chat_.erase(chat_.begin());
            if (netMatch_) notice(text);
            break;
        case K::Desync:
            if (netMatch_) { notice(text); saveDesyncDiagnosis(uint32_t(e.value)); }
            break;
        case K::MatchPaused:
            if (netMatch_) netPauseChanged(e.value != 0, text);
            break;
        case K::LivePatchApplied:   // another player's MARKUP edits ran here at the stop tick (Stage 50)
            if (netMatch_ && sim_) {
                game::copyRulesTuning(sim_->module().as<GameCore>().rules(), rules_);   // display copy follows
                notice(text);
            }
            break;
        case K::PlayerStatus: case K::Reconnecting: case K::RatingChanged:
            if (netMatch_) notice(text);
            break;
        case K::MatchEnded:
            if (!text.empty()) { chat_.push_back(text); if (netMatch_) notice(text); }
            if (netMatch_ && screen_ != Screen::Over) setScreen(Screen::Over);
            break;
        case K::ControlChanged:
            // slots of players who dropped may be handed to us: their bots run here now
            if (netMatch_ && sim_ && net_->session()) {
                const auto& controlled = net_->session()->controlled();
                for (const auto& bot : bots_)
                    if (std::find(controlled.begin(), controlled.end(), bot.player()) == controlled.end())
                        bot.release(*sim_);
                bots_.clear();
                for (uint8_t sl : controlled)
                    if (sl != human_) bots_.emplace_back(sl, sim_->config().seed, AIConfig{});
            }
            break;
        default: break;
        }
    }
    if (net_ && net_->matchReady()) {
        const net::MatchPayloadMsg* pl = net_->matchPayload();
        if (battle_ && (!pl || !net::battleCompatible(*pl, battleCompat_))) { battleFailed("compat"); return; }   // another build's match
        startNetMatch();
    }
    if (!netMatch_ || !sim_ || !net_ || !net_->session()) return;
    sim_->setLiveEditHold(netLiveEditHold());   // Stage 50: only the pausing client authors live edits
    if (!net_->session()->confirmedResult())
        for (auto& b : bots_) b.update(*sim_);
    net_->advance(dt);   // instead of sim_->advance(): predicted ticks, rollbacks, confirmed input
    advanced = true;
}

// ---------------------------------------------------------- MARKUP pause in a network match

bool GameClient::markupNetMatch() const {
    return netMatch_ && net_ && net_->inMatch() && net_->session() && sim_ && !mapLoading_ && !city_ &&
        net_->match().localSlot && (screen_ == Screen::Playing || screen_ == Screen::Paused);
}
bool GameClient::netLiveEditHold() const {
    return markupNetMatch() && net_->pausedByMe() && net_->pauseReached() && !playback_;
}
// Accepted edits at the stop tick are the live commands this sim recorded there; the ones not sent yet go to the
// server, which relays them to the other players and keeps them as the first input of that tick.
void GameClient::commitNetLivePatch() {
    if (!netMatch_ || !net_ || !sim_ || !net_->pausedByMe() || !net_->matchPause()) return;
    const auto cmds = sim_->boundaryLiveCommands();
    const size_t sent = net_->livePatchTick() == sim_->tick() ? net_->livePatchCommands() : 0;
    if (sim_->tick() != net_->matchPause()->tick || cmds.size() <= sent) return;
    if (!net_->commitLivePatch(std::vector<Command>(cmds.begin() + std::ptrdiff_t(sent), cmds.end())))
        notice(tr("net.markup.patch_unsent"));
}

bool GameClient::markupCanControl() const { return hostCanControl() || markupNetMatch(); }
bool GameClient::markupPaused() const {
    if (!netMatch_) return hostPaused();
    if (!markupNetMatch()) return false;
    const auto& p = net_->matchPause();
    // An orphaned pause (its client left) is nobody's: MARKUP takes it over before it draws.
    return p && net_->pauseReached() && (!p->orphaned || net_->pausedByMe());
}
bool GameClient::setMarkupPaused(bool paused) {
    if (!netMatch_) return setHostPaused(paused);
    if (!markupNetMatch()) return false;
    markupWantsNetPause_ = paused;
    if (paused) net_->requestMarkupPause(true);          // or takes over an orphaned pause
    else if (net_->pausedByMe()) { commitNetLivePatch(); net_->requestMarkupPause(false); }   // edits first, then resume
    return true;
}
void GameClient::netPauseChanged(bool paused, const std::string& text) {
    if (netPauseNotice_ < notices_.size()) notices_[netPauseNotice_].until = time_;   // replace the previous one
    netPauseNotice_ = SIZE_MAX;
    if (paused) {
        notice(text, 1e9, "markup-pause");             // stays on screen until the match resumes
        netPauseNotice_ = notices_.size() - 1;
        // MARKUP was closed before the pause arrived: give the match back right away.
        if (net_->pausedByMe() && !markupWantsNetPause_) net_->requestMarkupPause(false);
    } else {
        markupWantsNetPause_ = false;
        notice(text);
    }
}

// game.joinBattle: the game's matchmaker allocated a hosted battle and handed this player a sealed ticket
// (net::ClientTicket::encode text). The secure transport connects to the server in the ticket; the match then
// starts like any network match (MatchPayload + MatchStart), with the outcome blob as the result report.
bool GameClient::joinBattle(const std::string& ticketText, const std::string& name, const std::string& compatKey, std::string* reason) {
    net::BattleJoinOptions o;
#ifndef __EMSCRIPTEN__
    if (battle_ && net_ && net_->matchPayload() &&
        (net_->phase() == net::NetClient::Phase::Reconnecting || net_->recoveryProbeDue())) {
        // Only a replacement connection uses a tighter handshake retry cadence.
        o.connect = [](const net::ClientTicket& ticket) {
            net::SecureLinkConfig link;
            link.retryMs = 60;
            return net::connectSecure(ticket, link);
        };
    }
#endif
    if (netMatch_) leaveNetMatch();
    net_.reset();
    stopLan();
    battle_ = false;
    o.name = name.empty() ? (netName_.empty() ? tr("lobby.default_name") : netName_) : name;
    o.gameId = manifest_.getStr("id");
    o.compatKey = compatKey;
    o.clientKey = netKey_;
    std::string why;
    net_ = net::joinBattle(ticketText, o, &why);
    if (!net_) {
        if (reason) *reason = why;
        battleFailed(why);
        return false;
    }
    battle_ = true;
    battleCompat_ = compatKey;
    pendingQueue_.clear();
    netError_.clear();
    return true;
}

void GameClient::battleFailed(const std::string& reason, const std::string& text) {
    const bool wasBattle = battle_ || !net_;
    if (netMatch_) leaveNetMatch();
    if (battle_) { net_.reset(); battle_ = false; }
    if (!wasBattle) return;
    Json e = Json::object();
    e.set("reason", Json::string(reason));
    if (!text.empty()) e.set("text", Json::string(text));
    luaEmit("battleFailed", e);
    if (screen_ != Screen::Menu) setScreen(Screen::Menu);
}

// game.connect: an external matchmaker (the game's meta backend) formed a match: connect to the game
// server it named and join the queue it gave ("ticket:<ticket>" claims a reserved seat or a spectator
// place, Server::reserve). The match then starts like any network match.
void GameClient::joinServer(const std::string& address, const std::string& queueId) {
    stopLan();
    if (netName_.empty()) netName_ = tr("lobby.default_name");
    describeNetMaps();
    net_ = std::make_unique<net::NetClient>(address, net::ClientIdentity{netName_, manifest_.getStr("id"), netKey_});
    pendingQueue_ = queueId;
    netError_.clear();
    chat_.clear();
}

// Rules and map exactly as a network match builds its simulation (startNetMatch and the desync diagnosis replay).
bool GameClient::netMatchData(Json& rules, Json& map, std::string& mapText, std::string& error) {
    const net::MatchStartMsg& m = net_->match();
    if (!platform::readContentFile(m.map.file, mapText)) { error = "map missing: " + m.map.file; return false; }
    map = Json::parse(mapText);
    std::string terr; // 2D tile maps: same as offline, or the match desyncs from the server's replay
    if (!applyTilesToMap(map, [](const std::string& p, std::string& o) { return platform::readContentFile(p, o); }, &terr)) { error = terr; return false; }
    if (const net::MatchPayloadMsg* pl = net_->matchPayload()) net::applyBattlePayload(map, *pl);   // hosted: per-seat loadouts
    rules = readComposedJson(manifest_.getStr("rules", "rules.json"), [](const std::string& p, std::string& o) { return platform::readContentFile(p, o); });
    if (!embedScripts(rules, map, [](const std::string& p, std::string& o) { return platform::readContentFile(p, o); }, &terr)) { error = terr; return false; }
    return true;
}

// The server reported a desync at `tick`: keep this machine's confirmed recording and its state sections at that
// tick (engine/net/lockstep), so the reports of two players name the part of the world that diverged
// (aiverse_headless --desync-diff a.desync b.desync). Replays the match from the start once, on the desync only.
void GameClient::saveDesyncDiagnosis(uint32_t tick) {
    if (!net_ || !net_->session() || !sim_ || desyncSaved_) return;
    desyncSaved_ = true;
    const net::MatchStartMsg& m = net_->match();
    net::lockstep::ReplaySource src{sim_->module().name(), manifest_.getStr("rules", "rules.json"), m.map.file, m.map.dataHash};
    const Replay rep = net::lockstep::recordMatch(*sim_, *net_->session(), src, m.settings.checksumInterval);
    auto make = [this](const Replay& r) {
        Json rules, map; std::string mapText, err;
        if (!netMatchData(rules, map, mapText, err)) throw std::runtime_error(err);
        SimConfig cfg = net_->simConfig();
        cfg.role = WorldRole::Replay;
        cfg.seed = r.seed; cfg.tickRate = r.tickRate; cfg.inputDelayTicks = r.inputDelay;
        auto sim = std::make_unique<Simulation>(cfg, std::make_unique<GameCore>());
        sim->setup(rules, map);
        return sim;
    };
    net::lockstep::DesyncReport report;
    std::string err;
    const auto dir = std::filesystem::path(saveDir()) / "desync";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::string stem = "tick" + std::to_string(tick) + "-slot" + std::to_string(m.localSlot);
    rep.save((dir / (stem + ".rpl")).string());
    if (net::lockstep::captureDesyncFromReplay(rep, tick, make, report, 2, false, &err)) {
        report.label = netName_ + " (slot " + std::to_string(m.localSlot) + ")";
        report.save((dir / (stem + ".desync")).string());
        std::fprintf(stderr, "[lockstep] desync at tick %u: report and replay saved in the game's desync folder\n", tick);
    } else {
        std::fprintf(stderr, "[lockstep] desync at tick %u: replay saved, report failed: %s\n", tick, err.c_str());
    }
    platform::syncUserData();
}

void GameClient::startNetMatch() {
    const net::MatchStartMsg& m = net_->match();
    desyncSaved_ = false;
    std::string rulesText, mapText;
    if (!platform::readContentFile(manifest_.getStr("rules", "rules.json"), rulesText) || !platform::readContentFile(m.map.file, mapText)) {
        netError_ = tr("lobby.map_missing", Args().str("map", m.map.file));
        if (netMatch_) leaveNetMatch();
        else net_->leaveMatch();
        return;
    }
    Json map;
    try {
        selection_.clear();
        for (auto& g : groups_) g.clear();
        if (viewScripts_.active()) viewScripts_.clear();
        city_.reset(); sim_.reset(); // MatchStart already dropped the previous session
        Json rules;
        std::string terr;
        if (!netMatchData(rules, map, mapText, terr)) throw std::runtime_error(terr);   // the same data the desync replay uses
        mapCamera_ = map["camera"];   // per-map top-down framing (directControlConfigure)
        sim_ = std::make_unique<Simulation>(net_->simConfig(), std::make_unique<GameCore>());
        sim_->setup(rules, map);
        attachNoticeEvents(true);
        // The match payload already identifies spectators (slot zero) before human_ is updated.
        startMatchView(rules, map, m.localSlot);
        configurePrisma(map);
        natureStart(map);
    } catch (const std::exception& e) {
        netError_ = e.what();
        if (netMatch_) leaveNetMatch();
        else {
            net_->leaveMatch();
            clearMatchView();
            noticeEvents_.reset();
            city_.reset(); sim_.reset();
        }
        return;
    }
    net_->attach(*sim_);
    if (m.resumed && net_->matchPayload() && std::getenv("AIVERSE_FRAME_TRACE"))
        std::fprintf(stderr, "[battle] resumed from tick %u\n", unsigned(sim_->tick()));
    if (net_->matchPayload())   // hosted battles: the frozen outcome bytes every client must agree on
        net_->setResultReporter([this] { return sim_ ? mod().outcomeBlob(*sim_) : std::vector<uint8_t>{}; });
    if (!netMatch_) prevSpectator_ = spectator_;
    netMatch_ = true;
    human_ = m.localSlot;            // 0 = spectator: no commands, full vision
    spectator_ = m.localSlot == 0;
    bots_.clear();                   // bots hosted by this client (slots it controls besides its own)
    for (uint8_t sl : m.controlled)
        if (sl != human_) bots_.emplace_back(sl, m.seed, AIConfig{});
    mapIndex_ = 0;
    for (size_t i = 0; i < maps_.size(); ++i) if (maps_[i].file == m.map.file) mapIndex_ = i;
    try { view_->setTerrainDetail(Json::parse(mapText)); } catch (...) {}
    const Json* gm = mod().generatedMap();   // generated maps: world / material of the map the sim was built from
    if (gm) view_->setTerrainMaterial((*gm)["terrainMaterial"], mod().state(*sim_).grid.w, mod().state(*sim_).grid.h);
    if (mod().surface(*sim_)) view_->setSimWorld(mod().state(*sim_).grid.surf, mod().state(*sim_).grid, gm ? *gm : Json());   // planets
    else view_->setWorld(gm && (*gm)["world"].isObject() ? *gm : Json());
    view_->buildTerrain(*dev_, mod().state(*sim_).grid);
    sceneFromSim(*sim_, *scene_, 0, spectator_ ? 0 : human_);
    view_->applyEntityLooks(*scene_);
    fitCamera();
    buildMinimap(map);
    fxStartMatch();
    mode_ = Mode::Normal;
    notices_.clear();
    setScreen(Screen::Playing);
    beginMapLoading();
}

void GameClient::leaveNetMatch() {
    mapLoading_ = false; loadingTypes_.clear(); loadingSplash_.shutdown();
    if (net_) { net_->leaveMatch(); if (!battle_) net_->refreshRooms(); }   // detach before the simulation goes away
    if (battle_) { net_.reset(); battle_ = false; }   // a battle has no lobby to return to
    clearMatchView();
    natureStop();
    fxStopMatch();
    noticeEvents_.reset();
    city_.reset(); sim_.reset();
    bots_.clear();
    selection_.clear();
    netMatch_ = false;
    markupWantsNetPause_ = false;
    if (netPauseNotice_ < notices_.size()) notices_[netPauseNotice_].until = time_;
    netPauseNotice_ = SIZE_MAX;
    spectator_ = prevSpectator_;
    human_ = 1;
    setScreen(net_ ? Screen::Lobby : Screen::Menu);
}

// ------------------------------------------------------------------ lobby model

// Map titles in rooms come from whoever created the room, in their language: show ours when the
// map is in this game, else the server's text (which may be a "@key").
std::string GameClient::mapTitle(const std::string& file, const std::string& serverTitle) const {
    for (auto& m : maps_) if (m.file == file) return m.title;
    return loc_.text(serverTitle);
}

void GameClient::buildLobby(UiState& s) {
#ifndef __EMSCRIPTEN__
    s.lanSupported = true;
    if (!net_ || net_->phase() == net::NetClient::Phase::Disconnected) {
        for (const auto& [address,host] : lanDiscovery_.hosts()) {
            UiAction row;
            row.label = host.label.empty() ? address : host.label + " (" + address + ")";
            row.id = addAction([this,address] { netAddress_ = address; netAction("connect", -1); });
            s.lanHosts.push_back(std::move(row));
        }
    }
#endif
    s.netError = netError_;
    s.netMatch = netMatch_;
    if (!net_) { s.lobby = "connect"; return; }
    if (net_->phase() == net::NetClient::Phase::Disconnected) { s.lobby = "connect"; return; }
    if (net_->phase() == net::NetClient::Phase::Connecting) {
        s.lobby = "connecting";
        s.netStatus = tr("lobby.connecting", Args().str("address", netAddress_));
        return;
    }
    s.netStatus = tr("lobby.status", Args().str("server", net_->serverName()).num("ms", net_->rttMs()));
    s.chat = chat_;

    const auto& room = net_->room();
    if (!room) {
        s.lobby = "browse";
        net::QueueStatusMsg qs = net_->queueStatus();
        if (qs.state == 2 && !net_->inMatch()) qs.state = 0; // "found" is stale once that match is over
        s.searching = qs.state != 0;
        for (auto& q : net_->queues()) {
            UiAction a;
            a.label = loc_.text(q.title);   // server config titles may be "@net.queue.x" keys
            const bool mine = qs.state != 0 && qs.queueId == q.id;
            a.active = mine;
            if (mine) a.cost = qs.state == 2 ? tr("lobby.found")
                                             : tr("lobby.searching", Args().str("time", clockText(qs.waitedSec)).num("count", qs.inQueue));
            const std::string id = q.id;
            a.id = addAction([this, id] { net_->joinQueue(id, netMaps_); }, qs.state == 0);
            a.enabled = qs.state == 0;
            s.queues.push_back(a);
        }
        for (auto& r : net_->rooms()) {
            uint64_t hash = 0;
            for (auto& m : netMaps_) if (m.file == r.mapFile) hash = m.dataHash;
            UiAction a;
            a.label = loc_.text(r.name);
            a.cost = tr("lobby.room_line", Args().str("map", mapTitle(r.mapFile, r.mapTitle)).num("occupied", r.occupied).num("slots", r.slots));
            if (r.phase != net::RoomPhase::Lobby) a.tip = tr("lobby.in_game");
            const uint32_t id = r.id;
            a.enabled = hash != 0 && r.phase == net::RoomPhase::Lobby && r.occupied < r.slots;
            a.id = addAction([this, id, hash] { net_->joinRoom(id, hash, false); }, a.enabled);
            a.altLabel = tr("lobby.watch");
            a.alt = addAction([this, id, hash] { net_->joinRoom(id, hash, true); }, hash != 0);
            s.rooms.push_back(a);
        }
        for (size_t i = 0; i < netMaps_.size(); ++i) {
            UiAction a;
            a.label = mapTitle(netMaps_[i].file, netMaps_[i].title);
            a.cost = std::to_string(netMaps_[i].players());
            a.id = addAction([this, i] { netAction("create", int(i)); });
            s.createMaps.push_back(a);
        }
        return;
    }

    s.lobby = "room";
    s.isHost = net_->isHost();
    s.roomTitle = loc_.text(room->name);
    s.roomInfo = mapTitle(room->map.file, room->map.title);
    bool allReady = true, anyHuman = false;
    for (size_t i = 0; i < room->slots.size(); ++i) {
        const net::SlotEntry& sl = room->slots[i];
        const uint8_t slot = uint8_t(i + 1);
        UiAction a;
        const bool mine = sl.clientId != 0 && sl.clientId == net_->clientId();
        a.active = mine;
        a.label = sl.kind == net::SlotKind::Human ? net::displayName(loc_, sl.name, slot)
                : sl.kind == net::SlotKind::Bot ? (sl.name.empty() ? tr("lobby.slot_bot") : net::displayName(loc_, sl.name, slot))
                : sl.kind == net::SlotKind::Closed ? tr("lobby.slot_closed") : tr("lobby.slot_open");
        if (sl.kind == net::SlotKind::Human && sl.clientId == room->hostId) a.hotkey = tr("lobby.host");
        a.cost = tr("lobby.team", Args().num("team", i < room->map.slotTeams.size() ? room->map.slotTeams[i] : int64_t(i + 1)));
        if (sl.kind == net::SlotKind::Human && sl.ready) a.tip = tr("lobby.is_ready");
        if (sl.kind == net::SlotKind::Human) {
            anyHuman = true;
            if (!sl.ready && sl.clientId != room->hostId) allReady = false;
        }
        a.enabled = sl.kind == net::SlotKind::Open;
        a.id = addAction([this, slot] { net_->takeSlot(slot); }, a.enabled);
        if (s.isHost && sl.kind != net::SlotKind::Human) { // host cycles open -> bot -> closed -> open
            const net::SlotKind next = sl.kind == net::SlotKind::Open ? net::SlotKind::Bot
                                     : sl.kind == net::SlotKind::Bot ? net::SlotKind::Closed : net::SlotKind::Open;
            a.altLabel = tr(next == net::SlotKind::Bot ? "lobby.make_bot" : next == net::SlotKind::Closed ? "lobby.make_closed" : "lobby.make_open");
            a.alt = addAction([this, slot, next] { net_->setSlotKind(slot, next); });
        }
        if (mine) s.myReady = sl.ready;
        s.slots.push_back(a);
    }
    std::string specs;
    for (auto& sp : room->spectators) specs += (specs.empty() ? "" : ", ") + net::displayName(loc_, sp.name, 0);
    if (!specs.empty()) s.spectators = tr("lobby.spectators", Args().str("list", specs));
    s.canStart = s.isHost && anyHuman && allReady;
    if (!s.canStart) s.waitHint = tr("lobby.waiting");
}

} // namespace aiverse::client
