#include "NetClient.h"
#include "LockstepMode.h"
#include <algorithm>
#include "../data/Json.h"
#include "../sim/Replay.h"

namespace aiverse::net {

static constexpr uint64_t kPingIntervalMs = 2000;

MapInfo describeMap(const std::string& gameDir, const std::string& mapFile, const std::string& rulesFile, const std::string& title) {
    MapInfo m;
    m.file = mapFile;
    m.title = title.empty() ? mapFile : title;
    const std::string mapPath = gameDir + "/" + mapFile, rulesPath = gameDir + "/" + rulesFile;
    m.dataHash = hashGameData(rulesPath, mapPath);
    Json map = Json::parseFile(mapPath);
    const Json& ps = map["players"];
    for (size_t i = 0; i < ps.size(); ++i) m.slotTeams.push_back(uint8_t(ps[i].getInt("team", int64_t(i + 1))));
    return m;
}

std::vector<MapInfo> describeGameMaps(const std::string& gameDir) {
    Json manifest = Json::parseFile(gameDir + "/game.json");
    const std::string rules = manifest.getStr("rules", "rules.json");
    std::vector<MapInfo> out;
    const Json& maps = manifest["maps"];
    for (size_t i = 0; i < maps.size(); ++i) out.push_back(describeMap(gameDir, maps[i].getStr("file"), rules, maps[i].getStr("title")));
    return out;
}

NetClient::NetClient(std::unique_ptr<Conn> conn, ClientIdentity id, uint64_t reconnectToken)
    : conn_(std::move(conn)), id_(std::move(id)), reconnectToken_(reconnectToken) {
    if (!conn_) phase_ = Phase::Disconnected;
}

NetClient::NetClient(const std::string& address, ClientIdentity id, uint64_t reconnectToken)
    : NetClient(connectTo(address), std::move(id), reconnectToken) {
    if (conn_) setReconnect([address] { return connectTo(address); });
}

void NetClient::setReconnect(std::function<std::unique_ptr<Conn>()> connect, uint32_t reconnectWindowMs) {
    reconnect_ = std::move(connect);
    reconnectWindowMs_ = reconnectWindowMs;
}

NetClient::~NetClient() { session_.reset(); if (conn_) conn_->close(); }

std::vector<NetEvent> NetClient::takeEvents() {
    std::vector<NetEvent> out(events_.begin(), events_.end());
    events_.clear();
    return out;
}

void NetClient::update(uint64_t now) {
    now_ = now;
    if (phase_ == Phase::Disconnected) return;
    // The server never acknowledged our MARKUP edits (refused them): resume anyway; the desync check reports it.
    if (resumeWanted_ && phase_ == Phase::Online && conn_ && conn_->state() == ConnState::Connected && now - resumeSince_ > 15000) {
        liveAcked_ = liveAll_.size(); resumeWanted_ = false;
        event(NetEvent::Kind::LivePatchApplied, NetText("net.markup.patch_unsent"), 0);
        requestMarkupPause(false);
    }
    if (conn_) conn_->update(now);
    if (!conn_ || conn_->state() == ConnState::Closed) {
        lastPing_ = 0;
        pingPending_ = false;
        pongRttMs_ = 0;
        // Lost (or a retry failed): keep the session and try again while the server keeps our slot.
        const bool canRetry = reconnect_ && reconnectToken_ && (phase_ != Phase::Connecting || droppedAt_);
        if (!canRetry || (droppedAt_ && now - droppedAt_ > reconnectWindowMs_)) {
            phase_ = Phase::Disconnected;
            event(NetEvent::Kind::Disconnected, NetText("net.disconnected"));
            return;
        }
        if (!droppedAt_) { droppedAt_ = now; nextRetry_ = now; event(NetEvent::Kind::Reconnecting, NetText("net.reconnecting")); }
        phase_ = Phase::Reconnecting;
        if (now < nextRetry_) return;
        nextRetry_ = now + 2000;
        conn_ = reconnect_();
        helloSent_ = false;
        if (!conn_) return;
        conn_->update(now);
    }
    if (conn_->state() == ConnState::Connected && !helloSent_) {
        HelloMsg h; h.name = id_.name; h.gameId = id_.gameId; h.clientKey = id_.clientKey; h.reconnectToken = reconnectToken_;
        if (match_ && session_) { h.resumeSeed = match_->seed; h.resumeTick = session_->confirmedNext(); }
        send(encode(h));
        helloSent_ = true;
    }
    Bytes msg;
    while (conn_->recv(msg)) {
        lastMessage_ = now;
        handle(msg);
    }
    if (phase_ == Phase::Online && now - lastPing_ > kPingIntervalMs) {
        Writer w(Msg::Ping); w.u64(now); send(w.buf);
        lastPing_ = now;
        pingPending_ = true;
    }
    conn_->update(now); // flush replies right away
}

void NetClient::handle(const Bytes& b) {
    ByteReader r(b.data(), b.size());
    const Msg type = Msg(r.u8());
    switch (type) {
    case Msg::Welcome: {
        WelcomeMsg m;
        if (!decode(r, m)) return;
        clientId_ = m.clientId; reconnectToken_ = m.reconnectToken; serverName_ = m.serverName; queues_ = m.queues;
        phase_ = Phase::Online;
        droppedAt_ = 0;
        // Input sent while the link was dead may be lost: send every unconfirmed frame again (the
        // server drops the ones it already has). If the server cannot resume the match from here,
        // it answers with a full MatchStart instead and the game rebuilds the simulation.
        if (m.resumed && session_) session_->resendUnconfirmed();
        event(NetEvent::Kind::Connected, NetText("net.connected").str("server", m.serverName), m.resumed ? 1 : 0);
        break;
    }
    case Msg::Error: {
        ErrorMsg m;
        if (decode(r, m)) event(NetEvent::Kind::Error, m.text, int32_t(m.code));
        break;
    }
    case Msg::RoomList: decode(r, rooms_); break;
    case Msg::RoomState: {
        RoomStateMsg m;
        if (!decode(r, m)) return;
        if (m.id == 0) room_.reset(); else room_ = std::move(m);
        event(NetEvent::Kind::RoomChanged);
        break;
    }
    case Msg::QueueStatus: decode(r, queue_); event(NetEvent::Kind::QueueChanged); break;
    case Msg::MatchPayload: {
        MatchPayloadMsg m;
        if (decode(r, m)) payload_ = std::move(m);
        break;
    }
    case Msg::MatchStart: {
        MatchStartMsg m;
        if (!decode(r, m)) return;
        session_.reset();
        sim_ = nullptr;
        early_.clear();
        pause_.reset();   // a paused match sends its pause right after MatchStart
        liveTick_ = UINT32_MAX; liveAll_.clear(); liveApplied_ = 0; liveAcked_ = 0; resumeWanted_ = false;
        haveEarlyRate_ = false;
        resultSent_ = false;
        match_ = std::move(m);
        pendingMatch_ = true;
        event(NetEvent::Kind::MatchStarted);
        break;
    }
    case Msg::TickBatch: {
        TickBatchMsg m;
        if (!decode(r, m) || !match_) return;
        if (session_) {
            session_->confirm(m.first, m.count, m.commands);
            session_->serverTime(m.serverTick, rttMs(), now_);
        } else {
            early_.push_back(std::move(m));
        }
        break;
    }
    case Msg::SlotControl: {
        std::vector<uint8_t> slots;
        uint32_t n = r.u32();
        for (uint32_t i = 0; i < n && i < 64 && r.ok(); ++i) slots.push_back(r.u8());
        if (!r.ok() || !match_) return;
        match_->controlled = slots;
        if (session_) session_->setControlled(slots);
        event(NetEvent::Kind::ControlChanged);
        break;
    }
    case Msg::PlayerStatus: {
        PlayerStatusMsg m;
        if (!decode(r, m)) return;
        static const char* keys[] = {"net.player.back", "net.player.dropped", "net.player.left"};
        std::string name = "@net.player.unnamed";   // resolved by the client with the slot argument
        if (match_) for (auto& p : match_->players) if (p.slot == m.slot && !p.name.empty()) name = p.name;
        event(NetEvent::Kind::PlayerStatus, NetText(keys[std::min<uint8_t>(m.status, 2)]).str("name", name).num("slot", m.slot), m.slot);
        break;
    }
    case Msg::Desync: {
        DesyncMsg m;
        if (decode(r, m)) event(NetEvent::Kind::Desync, NetText("net.desync").num("tick", m.tick), int32_t(m.tick));
        break;
    }
    case Msg::MatchEnd: {
        MatchEndMsg m;
        if (!decode(r, m)) return;
        int32_t delta = 0;
        if (match_) for (auto& [s, d] : m.ratingDelta) if (s == match_->localSlot) delta = d;
        event(NetEvent::Kind::MatchEnded, m.reason, m.result);
        if (delta) event(NetEvent::Kind::RatingChanged, NetText(delta > 0 ? "net.rating_up" : "net.rating_down").num("delta", delta > 0 ? delta : -delta), delta);
        break;
    }
    case Msg::ChatMsg: {
        ChatMsg m;
        if (decode(r, m)) event(NetEvent::Kind::Chat, NetText("net.chat_line").str("name", m.name).str("text", m.text), int32_t(m.from));
        break;
    }
    case Msg::ClockRateSet: {   // the match clock changed speed (match modes): pace with it
        ClockRateMsg m;
        if (!decode(r, m)) break;
        if (session_) session_->clockRate(m.tick, m.rate, rttMs(), now_);
        else { earlyRate_ = m; haveEarlyRate_ = true; }   // before the session exists (resume / late spectator)
        break;
    }
    case Msg::VoiceRelayed:
        if (b.size() > 1 && b.size() <= kMaxConnDatagram + 1) {
            if (voiceIn_.size() >= 256) voiceIn_.pop_front();
            voiceIn_.emplace_back(b.begin() + 1, b.end());
        }
        break;
    case Msg::MatchPause: {   // a player's MARKUP paused the match (or it resumed)
        MatchPauseMsg m;
        if (!decode(r, m) || !match_) break;
        const bool was = bool(pause_);
        if (m.paused) pause_ = m; else pause_.reset();
        refreshStop();
        if (pausedByMe()) resendLivePatch();   // after a reconnect: edits the server may not have
        std::string name = m.byName.empty() ? std::string("@net.player.unnamed") : m.byName;
        if (m.paused)
            event(NetEvent::Kind::MatchPaused, NetText(m.orphaned ? "net.markup.paused_orphaned" : "net.markup.paused").str("name", name).num("slot", m.bySlot), 1);
        else if (was)
            event(NetEvent::Kind::MatchPaused, NetText("net.markup.resumed").str("name", name).num("slot", m.bySlot), 0);
        break;
    }
    case Msg::LivePatchApply: {   // another player's accepted MARKUP edits, for the stop tick
        LivePatchMsg m;
        if (!decode(r, m) || !match_) break;
        if (m.tick != liveTick_) { liveTick_ = m.tick; liveAll_.clear(); liveApplied_ = 0; liveAcked_ = 0; }
        if (m.byClient == clientId_ && pausedByMe()) {   // our own commit, acknowledged by the server
            liveAcked_ = std::max(liveAcked_, size_t(m.first) + m.commands.size());
            if (resumeWanted_ && liveAcked_ >= liveAll_.size()) { resumeWanted_ = false; requestMarkupPause(false); }
            break;
        }
        if (m.first > liveAll_.size()) break;   // a gap: the server resends everything on a resume
        if (liveAll_.size() < m.first + m.commands.size()) liveAll_.resize(m.first + m.commands.size());
        for (size_t i = 0; i < m.commands.size(); ++i) if (m.first + i >= liveApplied_) liveAll_[m.first + i] = m.commands[i];
        refreshStop();
        applyLivePatch();
        break;
    }
    case Msg::Pong: {
        const uint64_t sent = r.u64();
        r.u32(); // The server also echoes its nominal tick. TickBatch owns clock samples.
        if (!r.ok() || !pingPending_ || sent != lastPing_ || sent > now_) break;
        pingPending_ = false;
        const uint64_t elapsed = now_ - sent;
        if (!elapsed || elapsed > kPingIntervalMs) break; // ignore replies outside the ping interval
        // Smooth frame scheduling jitter. Seed directly from the first valid round trip.
        pongRttMs_ = uint32_t(pongRttMs_ ? (7 * pongRttMs_ + elapsed + 4) / 8 : elapsed);
        break;
    }
    default: break;
    }
}

// The session stops at the pause tick, and stays at the live patch tick until its commands ran here.
void NetClient::refreshStop() {
    if (!session_) return;
    uint32_t stop = pause_ ? pause_->tick : UINT32_MAX;
    if (liveApplied_ < liveAll_.size() && liveTick_ < stop) stop = liveTick_;
    session_->setStopTick(stop);
}

void NetClient::applyLivePatch() {
    if (!session_ || !sim_ || liveApplied_ >= liveAll_.size()) return;
    if (sim_->tick() > liveTick_) { liveApplied_ = liveAll_.size(); refreshStop(); return; }   // past it: the input carries them
    if (sim_->tick() != liveTick_ || session_->confirmedNext() < liveTick_) return;   // not there yet
    std::vector<Command> cmds(liveAll_.begin() + std::ptrdiff_t(liveApplied_), liveAll_.end());
    const bool ok = sim_->applyAgreedLiveCommands(cmds) == LiveEditResult::Ok;
    liveApplied_ = liveAll_.size();
    std::string name = pause_ && !pause_->byName.empty() ? pause_->byName : std::string("@net.player.unnamed");
    event(NetEvent::Kind::LivePatchApplied, NetText(ok ? "net.markup.patch_applied" : "net.markup.patch_refused")
          .str("name", name).num("slot", pause_ ? pause_->bySlot : 0), ok ? 1 : 0);
    refreshStop();
}

bool NetClient::commitLivePatch(const std::vector<Command>& commands) {
    if (!pausedByMe() || !pauseReached() || commands.empty() || commands.size() > kLivePatchMaxCommands) return false;
    for (auto& c : commands) if (c.player || c.type != kLiveEditCommand) return false;
    if (pause_->tick != liveTick_) { liveTick_ = pause_->tick; liveAll_.clear(); liveApplied_ = 0; liveAcked_ = 0; }
    LivePatchMsg m; m.tick = pause_->tick; m.byClient = clientId_; m.first = uint32_t(liveAll_.size()); m.commands = commands;
    liveAll_.insert(liveAll_.end(), commands.begin(), commands.end());
    liveApplied_ = liveAll_.size();   // already run here
    send(encode(m, false));
    return true;
}

void NetClient::resendLivePatch() {
    if (!pause_ || liveTick_ != pause_->tick || liveAcked_ >= liveAll_.size()) return;
    LivePatchMsg m; m.tick = liveTick_; m.byClient = clientId_; m.first = 0; m.commands = liveAll_;
    send(encode(m, false));
}

bool NetClient::sendVoice(const Bytes& packet) {
    if (!conn_ || phase_ != Phase::Online || packet.empty() || packet.size() > kMaxConnDatagram) return false;
    if (conn_->sendDatagram(packet)) return true;
    conn_->send(encodeVoiceMessage(Msg::Voice, packet.data(), packet.size()));
    return true;
}

bool NetClient::recvVoice(Bytes& packet) {
    if (!voiceIn_.empty()) { packet = std::move(voiceIn_.front()); voiceIn_.pop_front(); return true; }
    return conn_ && conn_->recvDatagram(packet);
}

void NetClient::requestMarkupPause(bool on) {
    if (!match_ || !match_->localSlot) return;     // spectators never pause
    if (!on && !canResumePause()) return;          // only the pausing client (or anyone once it is gone)
    if (on && pause_ && (!pause_->orphaned || pausedByMe())) return;   // already paused (an orphaned pause can be taken over)
    // Our edits of the stop tick must reach the server before the match runs on: resume once it acknowledged them.
    if (!on && pausedByMe() && liveTick_ == pause_->tick && liveAcked_ < liveAll_.size()) {
        if (!resumeWanted_) resumeSince_ = now_;
        resumeWanted_ = true;
        return;
    }
    MarkupPauseMsg m; m.on = on ? 1 : 0;
    send(encode(m));
}

void NetClient::refreshRooms() { Writer w(Msg::ListRooms); w.str(id_.gameId); send(w.buf); }

void NetClient::createRoom(const std::string& name, const MapInfo& map, const RoomSettings& settings) {
    Writer w(Msg::CreateRoom); w.str(name); write(w, map); write(w, settings); send(w.buf);
}
void NetClient::joinRoom(uint32_t roomId, uint64_t myDataHash, bool spectator) {
    Writer w(Msg::JoinRoom); w.u32(roomId); w.u64(myDataHash); w.boolean(spectator); send(w.buf);
}
void NetClient::leaveRoom() { Writer w(Msg::LeaveRoom); send(w.buf); }
void NetClient::setMap(const MapInfo& map) { Writer w(Msg::SetMap); write(w, map); send(w.buf); }
void NetClient::setSettings(const RoomSettings& s) { Writer w(Msg::SetSettings); write(w, s); send(w.buf); }
void NetClient::takeSlot(uint8_t slot) { Writer w(Msg::TakeSlot); w.u8(slot); send(w.buf); }
void NetClient::setSlotKind(uint8_t slot, SlotKind kind) { Writer w(Msg::SetSlotKind); w.u8(slot); w.u8(uint8_t(kind)); send(w.buf); }
void NetClient::setReady(bool ready) { Writer w(Msg::SetReady); w.boolean(ready); send(w.buf); }
void NetClient::startMatch() { Writer w(Msg::StartMatch); send(w.buf); }
void NetClient::chat(const std::string& text) { ChatMsg m; m.text = text.substr(0, 500); send(encode(Msg::Chat, m)); }
void NetClient::joinQueue(const std::string& queueId, const std::vector<MapInfo>& maps) {
    Writer w(Msg::QueueJoin); w.str(queueId); w.u32(uint32_t(maps.size()));
    for (auto& m : maps) write(w, m);
    send(w.buf);
}
void NetClient::leaveQueue() { Writer w(Msg::QueueLeave); send(w.buf); }

SimConfig NetClient::simConfig() const {
    SimConfig c;
    c.role = WorldRole::LockstepPeer;
    if (match_) { c.seed = match_->seed; c.tickRate = match_->settings.tickRate; c.inputDelayTicks = match_->settings.inputDelay; }
    return c;
}

void NetClient::attach(Simulation& sim) {
    if (!match_) return;
    if (!lockstepSupported()) {   // float build: no session, a clear error instead of a later desync
        event(NetEvent::Kind::Error, NetText("net.error.numeric_mode"), int32_t(ErrorCode::NumericMode));
        pendingMatch_ = false;
        return;
    }
    if (!sim.canAttachSession(WorldRole::LockstepPeer)) {
        event(NetEvent::Kind::Error, NetText("net.error.bad_request"), int32_t(ErrorCode::BadRequest));
        pendingMatch_ = false;
        return;
    }
    // Humans' own names replace the map's; bots ("@net.bot") and unnamed players keep the map's names.
    for (auto& p : match_->players)
        if (auto* pi = sim.player(p.slot); pi && !p.name.empty() && p.name != "@net.bot") pi->name = p.name.rfind("@@", 0) == 0 ? p.name.substr(1) : p.name;
    SessionConfig cfg;
    cfg.inputDelay = match_->settings.inputDelay;
    cfg.rollbackWindow = match_->settings.rollbackWindow;
    cfg.checksumInterval = match_->settings.checksumInterval;
    cfg.retainCheckpoints = payload_ && recoveryId_ && recoveryId_ == payload_->matchId;
    if (cfg.retainCheckpoints && match_->resumed && recovery_ && recoverySeed_ == match_->seed) {
        SimSnapshot initial;
        sim.saveState(initial);
        sim.loadState(*recovery_);
        if (sim.checksum() != recoveryHash_) sim.loadState(initial); // replay the full history instead
    }
    recovery_.reset();
    sim_ = &sim;
    session_ = std::make_unique<RollbackSession>(
        sim, cfg, match_->localSlot ? match_->controlled : std::vector<uint8_t>{},
        [this](uint32_t tick, const std::vector<Command>& cmds) { InputFrameMsg f; f.tick = tick; f.commands = cmds; send(encode(f)); },
        [this](uint32_t tick, uint64_t hash) { ChecksumMsg c; c.tick = tick; c.hash = hash; send(encode(c)); });
    session_->setClockRateSender([this](uint32_t tick, uint32_t rate) { ClockRateMsg c; c.tick = tick; c.rate = rate; send(encode(c, false)); });
    for (auto& m : early_) {
        session_->confirm(m.first, m.count, m.commands);
        session_->serverTime(m.serverTick, rttMs(), now_);
    }
    early_.clear();
    if (haveEarlyRate_) { session_->clockRate(earlyRate_.tick, earlyRate_.rate, rttMs(), now_); haveEarlyRate_ = false; }
    sim.setNetworkLiveEdits(true);   // agreed live commands (Stage 50) run in this session
    refreshStop();
    pendingMatch_ = false;
}

int NetClient::advance(double seconds) {
    if (!session_) return 0;
    applyLivePatch();
    int n = session_->update(seconds, now_);
    applyLivePatch();
    if (!resultSent_ && session_->confirmedResult() && match_ && match_->localSlot) {
        if (reporter_) { ResultReportMsg rr; rr.tick = session_->resultTick(); rr.blob = reporter_(); send(encode(rr)); }
        MatchResultMsg m; m.tick = session_->resultTick(); m.result = session_->confirmedResult(); m.hash = session_->resultHash();
        send(encode(m));
        resultSent_ = true;
    }
    if (conn_) conn_->update(now_); // inputs out without waiting for the next update()
    return n;
}

void NetClient::suspend(uint64_t now) {
    if (suspendedAt_) return;
    suspendedAt_ = now ? now : 1;
    if (conn_ && conn_->state() == ConnState::Connected && match_) { send(encodeAway(true)); conn_->update(now); }
}

void NetClient::resume(uint64_t now, uint32_t reconnectAfterMs) {
    if (!suspendedAt_) return;
    const uint64_t away = now > suspendedAt_ ? now - suspendedAt_ : 0;
    suspendedAt_ = 0;
    if (away >= reconnectAfterMs && reconnect_ && reconnectToken_ && conn_) {
        // The old link is most likely dead (socket reclaimed, NAT mapping expired): do not wait for
        // its silence timeout, reconnect now. update() then resumes the match with a delta.
        conn_->close();
        conn_.reset();
        if (phase_ == Phase::Online) phase_ = Phase::Reconnecting;
        nextRetry_ = 0;
    } else if (conn_ && conn_->state() == ConnState::Connected && match_) {
        send(encodeAway(false));
    }
}

void NetClient::leaveMatch() {
    payload_.reset();
    pause_.reset();
    liveTick_ = UINT32_MAX; liveAll_.clear(); liveApplied_ = 0; liveAcked_ = 0; resumeWanted_ = false;
    session_.reset();
    sim_ = nullptr;
    match_.reset();
    pendingMatch_ = false;
    early_.clear();
    leaveRoom();
}

} // namespace aiverse::net
