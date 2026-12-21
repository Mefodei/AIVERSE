// Running matches: the input relay. A tick is confirmed when every connected player sent input
// for it, or when its deadline (its nominal time + lagToleranceMs) passes; input that arrives
// after its tick was confirmed is moved to the next unconfirmed tick, so nobody waits on a
// lagging player for longer than the tolerance.
#include "ServerInternal.h"
#include <utility>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <set>
#include "../../data/Json.h"
#include "../../sim/Replay.h"

namespace aiverse::net {

Member* Server::Impl::member(Room& r, uint32_t clientId) {
    if (!r.match) return nullptr;
    for (auto& m : r.match->members) if (m.clientId == clientId) return &m;
    return nullptr;
}

void Server::Impl::startMatch(Room& r) {
    auto m = std::make_unique<Match>();
    m->seed = r.hosted && r.hosted->alloc.seed ? r.hosted->alloc.seed : rng() >> 1;
    m->startMs = now;
    m->clockMs = now;
    Member* host = nullptr;
    for (size_t i = 0; i < r.slots.size(); ++i) {
        const SlotEntry& s = r.slots[i];
        const auto controller = s.kind == SlotKind::Human ? SeatController::Human :
                                s.kind == SlotKind::Bot ? SeatController::Computer : SeatController::Empty;
        m->carry.push_back(seatControllerCommand(uint8_t(i + 1), controller, true));
        if (s.kind != SlotKind::Human && s.kind != SlotKind::Bot) continue;
        MatchPlayer p;
        p.slot = uint8_t(i + 1); p.team = r.map.slotTeams[i]; p.kind = s.kind; p.clientId = s.kind == SlotKind::Human ? s.clientId : 0;
        p.name = s.name;
        m->players.push_back(p);
        if (Client* c = client(s.clientId); c && s.kind == SlotKind::Human) m->keyBySlot[p.slot] = c->key;
        if (s.kind == SlotKind::Human) {
            Member mb;
            mb.clientId = s.clientId; mb.slot = p.slot; mb.slots.push_back(p.slot); mb.nextFrame = r.settings.inputDelay;
            if (r.hosted && !s.clientId) mb.connected = false;   // allocated but not here yet: may join late
            m->members.push_back(std::move(mb));
        }
    }
    for (uint32_t id : r.spectators) { Member mb; mb.clientId = id; m->members.push_back(std::move(mb)); }
    if(cfg.systemInputFactory&&cfg.systemInputType&&cfg.systemInputType!=kSetSeatController&&cfg.systemInputType!=kLiveEditCommand){
        try{
            m->systemInput=cfg.systemInputFactory({r.id,r.gameId,r.map,r.settings,m->seed,m->players});
            if(m->systemInput){
                auto slots=m->systemInput->systemOwnedSlots();
                std::sort(slots.begin(),slots.end());
                if(slots.size()>m->players.size()||std::adjacent_find(slots.begin(),slots.end())!=slots.end()||
                    std::any_of(slots.begin(),slots.end(),[&](auto slot){
                        return !slot||std::none_of(m->players.begin(),m->players.end(),[&](const auto& p){
                            return p.slot==slot&&p.kind==SlotKind::Bot;
                        });
                    }))m->systemInput.reset();
                else m->systemOwnedSlots=std::move(slots);
            }
        }catch(const std::exception& e){m->systemInput.reset();log("room #%u system input disabled: %s",r.id,e.what());}
        catch(...){m->systemInput.reset();log("room #%u system input disabled",r.id);}
    }
    if (r.hosted && r.hosted->alloc.restore) {
        auto& cp = *r.hosted->alloc.restore;
        m->carry.clear(); // seat setup is already recorded at tick zero
        m->history = std::move(cp.history);
        m->clockTick = m->confirmedNext = cp.tick;
        m->agreed.emplace(cp.tick, cp.hash);
        // A confirmed-only session cannot step to send its first input until
        // the relay releases the delay prefix, just as on a fresh start.
        // Leave the speculative resume path and its pending inputs unchanged.
        for (auto& mb : m->members)
            mb.nextFrame = cp.tick + (r.settings.rollbackWindow == 0 ? r.settings.inputDelay : 0);
    }
    r.match = std::move(m);
    r.phase = RoomPhase::InMatch;
    for (auto& mb : r.match->members) if (mb.clientId == r.hostId && mb.slot && mb.connected) host = &mb;
    if (!host) for (auto& mb : r.match->members) if (mb.slot && mb.connected) { host = &mb; break; }
    for (auto& p : r.match->players) if (p.kind == SlotKind::Bot && host) host->slots.push_back(p.slot);
    ++counters.matchesStarted;
    log("match in room #%u: %zu players, seed %llu", r.id, r.match->players.size(), (unsigned long long)r.match->seed);
    broadcastRoom(r);
    for (auto& mb : r.match->members) sendMatchStart(r, mb, r.hosted && r.hosted->alloc.restore.has_value());
}

void Server::Impl::sendMatchStart(Room& r, Member& m, bool resumed) {
    Client* c = client(m.clientId);
    if (!c) return;
    sendPayload(r, *c);
    MatchStartMsg s;
    s.roomId = r.id; s.seed = r.match->seed; s.settings = r.settings; s.map = r.map; s.gameId = r.gameId;
    s.players = r.match->players; s.localSlot = m.slot; s.controlled = m.slots; s.resumed = resumed;
    send(*c, encode(s));
    if (r.match->clockRate != kClockRateOne) {   // joining a match whose clock already runs at another speed
        ClockRateMsg cr; cr.tick = r.match->nominal(now, r.settings.tickRate); cr.rate = r.match->clockRate;
        send(*c, encode(cr, true));
    }
    if (r.match->paused) {   // joining a paused match: stop at the same tick
        MatchPauseMsg p;
        p.paused = 1; p.tick = r.match->pauseAt; p.byClient = r.match->pausedBy; p.bySlot = r.match->pausedSlot;
        p.byName = r.match->pausedName; p.orphaned = r.match->pauserGone ? 1 : 0;
        send(*c, encode(p));
        sendLivePatch(r, *c);
    }
    m.sent = 0;
}


void Server::Impl::confirmNextTick(Match& M) {
    const uint32_t T = M.confirmedNext;
    std::vector<Command> cmds;
    for (auto& m : M.members) {
        auto it = m.frames.find(T);
        if (it == m.frames.end()) continue;
        for (auto& c : it->second) cmds.push_back(std::move(c));
        m.frames.erase(it);
    }
    for (auto& c : M.carry) cmds.push_back(std::move(c));
    M.carry.clear();
    // Client frames never admit this command type. The sole producer is
    // configured in-process by the server owner; no network endpoint exists.
    if(M.desync||M.concluding)M.systemInput.reset();
    if(M.systemInput){
        try{
            if(auto cmd=M.systemInput->take(T)){
                if(cmd->type!=cfg.systemInputType||cmd->player!=0||cmd->tick!=T||cmd->seq||
                   cmd->units.size()!=1||!cmd->units.front().valid()||cmd->args.size()>32)
                    M.systemInput.reset();
                else cmds.push_back(std::move(*cmd));
            }
        }catch(...){M.systemInput.reset();}
    }
    // Stage 50: edits accepted in MARKUP at this tick run first, exactly as the clients applied them at its boundary.
    if (!M.livePatch.empty() && M.livePatch.front().tick == T) {
        cmds.insert(cmds.begin(), M.livePatch.begin(), M.livePatch.end());
        M.livePatch.clear(); M.livePatchArgs = 0;
    }
    // Canonical order: by player, keeping each player's own order; seq becomes 1..n per player.
    std::stable_sort(cmds.begin(), cmds.end(), [](const Command& a, const Command& b) { return a.player < b.player; });
    std::map<uint8_t, uint32_t> seq;
    for (auto& c : cmds) { c.tick = T; c.seq = ++seq[c.player]; M.history.push_back(c); }
    ++M.confirmedNext;
    if(M.systemInput){
        try{if(!M.systemInput->observe(T,cmds))M.systemInput.reset();}
        catch(...){M.systemInput.reset();}
    }
}

void Server::Impl::matchUpdate(Room& r) {
    Match& M = *r.match;
    if (M.concluding) return;
    const RoomSettings& s = r.settings;
    // game speed: once every playing member asks for the same new rate, re-base the clock (continuous in ticks)
    {
        uint32_t want = 0; bool agree = true, any = false;
        for (auto& m : M.members) {
            if (!m.slot || !m.connected || m.left || !m.synced || m.slots.empty()) continue;
            if (!any) { want = m.clockRate; any = true; } else if (m.clockRate != want) agree = false;
        }
        if (any && agree && want != M.clockRate) {
            M.clockTick = M.nominal(now, s.tickRate); M.clockMs = now; M.clockRate = want;
            ClockRateMsg cr; cr.tick = M.clockTick; cr.rate = want;
            const Bytes out = encode(cr, true);
            for (auto& m : M.members)
                if (Client* c = client(m.clientId); c && c->conn && !m.left && c->roomId == r.id) send(*c, out);
        }
    }
    // MARKUP pause: the clock runs on to the stop tick, then stays there until the pausing client resumes.
    if (M.paused && !M.frozen && M.nominal(now, s.tickRate) >= M.pauseAt) {
        M.clockTick = M.pauseAt; M.clockMs = now; M.frozen = true;
    }
    const uint32_t nominal = M.nominal(now, s.tickRate);
    const uint32_t horizon = nominal + s.inputDelay + s.rollbackWindow + 2; // nobody can legitimately be further ahead

    // ---- confirm ticks
    // A reference simulation is real CPU work. Bound its catch-up burst per
    // relay update without changing confirmed tick order or deadlines.
    std::uint32_t systemSteps=0;
    while (M.confirmedNext <= horizon && (!M.paused || M.confirmedNext < M.pauseAt)) {
        if(M.systemInput&&systemSteps++>=8)break;
        const uint32_t T = M.confirmedNext;
        bool all = true;
        for (auto& m : M.members)
            if (m.slot && m.connected && !m.left && m.synced && !m.slots.empty() && m.nextFrame <= T) all = false;
        const uint64_t deadline = M.deadlineMs(T, s.tickRate) + s.lagToleranceMs;
        if (!all && now < deadline) break;
        confirmNextTick(M);
    }

    // ---- send confirmed input
    auto batch = [&](uint32_t from, uint32_t to, uint32_t serverTick) {
        TickBatchMsg b;
        b.serverTick = serverTick; b.first = from; b.count = to - from;
        auto lo = std::lower_bound(M.history.begin(), M.history.end(), from, [](const Command& c, uint32_t t) { return c.tick < t; });
        for (auto it = lo; it != M.history.end() && it->tick < to; ++it) b.commands.push_back(*it);
        return encode(b);
    };
    const bool clockTick = now - M.lastBroadcast >= 250;
    for (auto& m : M.members) {
        Client* c = client(m.clientId);
        if (!c || !c->conn || m.left || c->roomId != r.id) continue;
        if (m.slot) {
            if (m.sent < M.confirmedNext || clockTick) { send(*c, batch(m.sent, M.confirmedNext, nominal)); m.sent = M.confirmedNext; }
        } else {
            const uint32_t delayed = nominal > s.spectatorDelayTicks ? nominal - s.spectatorDelayTicks : 0;
            const uint32_t limit = std::min(delayed, M.confirmedNext);
            if (m.sent < limit || clockTick) { send(*c, batch(m.sent, std::max(m.sent, limit), delayed)); m.sent = std::max(m.sent, limit); }
        }
    }
    if (clockTick) M.lastBroadcast = now;

    // ---- desync detection
    for (auto it = M.checks.begin(); it != M.checks.end();) {
        // Never promote a partial vote to a recoverable checkpoint when a
        // peer is late or disconnected. Other rooms keep their timeout policy.
        const bool hosted = r.hosted && r.hosted->alloc.seed;
        bool missing = false;
        for (const auto& m : M.members)
            if (m.slot && !m.left && (hosted || (m.connected && m.synced)))
                missing |= !it->second.count(m.slot);
        const bool timedOut = it->first + 10 * s.tickRate < M.confirmedNext;
        if (missing && !timedOut) { ++it; continue; }
        std::set<uint64_t> distinct;
        for (auto& [slot, h] : it->second) distinct.insert(h);
        if (distinct.size() == 1 && !(hosted && missing)) M.agreed[it->first] = *distinct.begin();
        else if (distinct.size() > 1) reportDesync(r, it->first, it->second);
        it = M.checks.erase(it);
    }

    // ---- result: every player still in the game must report the same outcome
    bool anyReport = false, everyone = true, agree = true;
    int32_t result = 0;
    for (auto& m : M.members) {
        if (!m.slot || m.left || !m.connected) continue;
        if (!m.reported) { everyone = false; continue; }
        if (anyReport && m.result != result) agree = false;
        result = m.result; anyReport = true;
    }
    if (anyReport && everyone) {
        if (agree) {
            uint32_t tick = M.confirmedNext; uint64_t hash = 0;
            for (auto& m : M.members) if (m.reported && m.slot && !m.left) { tick = m.resultTick; hash = m.resultHash; break; }
            endMatch(r, result, NetText(), tick, hash, false);
        } else {
            M.desync = true;
            requestVerdict(r, NetText("net.end.result_mismatch"));   // players disagree: the server's simulation decides
        }
    }
}

void Server::Impl::onInputFrame(Client& c, Room& r, ByteReader& rd) {
    Member* m = member(r, c.id);
    InputFrameMsg f;
    if (!m || !m->slot || m->left || !decode(rd, f)) return;
    Match& M = *r.match;
    if (f.tick > M.confirmedNext + 2000) return;
    if (f.tick < m->nextFrame) return;   // already have it (resent after a reconnect) or stale
    std::vector<Command> ok;
    for (auto& cmd : f.commands) {
        if (ok.size() >= 64) break;   // flood guard: nobody issues more per tick
        if (!cmd.player || cmd.type==kSetSeatController || cmd.type==kLiveEditCommand || (cfg.systemInputType && cmd.type==cfg.systemInputType)) continue; // server-owned only
        if(std::binary_search(M.systemOwnedSlots.begin(),M.systemOwnedSlots.end(),cmd.player))continue;
        if (std::find(m->slots.begin(), m->slots.end(), cmd.player) == m->slots.end()) continue; // not theirs
        if (r.hosted && !filterHostedCommand(r, *m, cmd, ok.size())) continue;
        if (cmd.units.size() > 2000) cmd.units.resize(2000);
        cmd.tick = f.tick;
        ok.push_back(std::move(cmd));
    }
    if (f.tick < M.confirmedNext) { for (auto& cmd : ok) M.carry.push_back(std::move(cmd)); }
    else {
        auto& slot = m->frames[f.tick];
        for (auto& cmd : ok) slot.push_back(std::move(cmd));
        m->synced = true;
    }
    m->nextFrame = std::max(m->nextFrame, f.tick + 1);
}

void Server::Impl::onChecksum(Client& c, Room& r, ByteReader& rd) {
    Member* m = member(r, c.id);
    ChecksumMsg k;
    if (!m || !m->slot || !decode(rd, k) || k.tick > r.match->confirmedNext) return;
    if(r.match->systemInput){
        try{
            const auto expected=r.match->systemInput->checksumAt(k.tick);
            if(expected&&*expected!=k.hash){
                log("room #%u system input disabled: confirmed reference mismatch at tick %u",r.id,k.tick);
                r.match->systemInput.reset();
            }
        }catch(...){r.match->systemInput.reset();}
    }
    // A resuming player re-simulates from the start and re-sends old checksums: compare them with
    // what everyone agreed on back then (this is how a resumed game is proven to be in sync).
    if (auto it = r.match->agreed.find(k.tick); it != r.match->agreed.end()) {
        if (it->second != k.hash) reportDesync(r, k.tick, {{0, it->second}, {m->slot, k.hash}});
        return;
    }
    if (r.match->checks.size() < 10000) r.match->checks[k.tick][m->slot] = k.hash;
}

void Server::Impl::reportDesync(Room& r, uint32_t tick, const std::map<uint8_t, uint64_t>& hashes) {
    Match& M = *r.match;
    if (!M.desync) ++counters.desyncs;
    M.desync = true;
    DesyncMsg d; d.tick = tick;
    for (auto& [slot, h] : hashes) d.hashes.emplace_back(slot, h);
    Bytes b = encode(d);
    for (auto& m : M.members) if (Client* c = client(m.clientId)) send(*c, b);
    log("room #%u: DESYNC at tick %u", r.id, tick);
}

void Server::Impl::onMatchResult(Client& c, Room& r, ByteReader& rd) {
    Member* m = member(r, c.id);
    MatchResultMsg res;
    if (!m || !m->slot || !decode(rd, res)) return;
    m->reported = true; m->result = res.result; m->resultTick = res.tick; m->resultHash = res.hash;
}

void Server::Impl::memberResumed(Room& r, Client& c, uint64_t resumeSeed, uint32_t resumeTick) {
    Member* m = member(r, c.id);
    if (!m || m->left) return;
    if (m->slot && !m->connected)
        r.match->carry.push_back(seatControllerCommand(m->slot, SeatController::Human));
    m->connected = true; m->synced = false;
    if (r.match->paused && r.match->pausedBy == c.id && r.match->pauserGone) r.match->pauserGone = false;
    if (resumeSeed == r.match->seed && resumeTick <= r.match->confirmedNext && !r.match->concluding) {
        // The client still runs this match: continue from its last confirmed tick. Frames it already
        // sent stay; the ones lost with the old connection come again (duplicates are dropped).
        m->sent = resumeTick;
        log("room #%u: slot %u resumed at tick %u (server at %u)", r.id, m->slot, resumeTick, r.match->confirmedNext);
        // The MARKUP pause may have started or ended while the link was down: send where it stands now.
        MatchPauseMsg p;
        p.paused = r.match->paused ? 1 : 0; p.tick = r.match->pauseAt; p.byClient = r.match->pausedBy; p.bySlot = r.match->pausedSlot;
        p.byName = r.match->pausedName; p.orphaned = r.match->pauserGone ? 1 : 0;
        send(c, encode(p));
        sendLivePatch(r, c);   // edits accepted at the stop tick while the link was down
    } else {
        // Restarted game: everything from the start, the client re-simulates.
        m->frames.clear();
        sendMatchStart(r, *m, true);
    }
    PlayerStatusMsg ps; ps.slot = m->slot; ps.status = 0;
    Bytes b = encode(ps);
    for (auto& o : r.match->members) if (o.clientId != c.id) if (Client* oc = client(o.clientId)) send(*oc, b);
    broadcastRoom(r);
}

void Server::Impl::broadcastPause(Room& r) {
    const Match& M = *r.match;
    MatchPauseMsg p;
    p.paused = M.paused ? 1 : 0; p.tick = M.pauseAt; p.byClient = M.pausedBy; p.bySlot = M.pausedSlot;
    p.byName = M.pausedName; p.orphaned = M.pauserGone ? 1 : 0;
    const Bytes out = encode(p);
    for (auto& m : r.match->members)
        if (Client* c = client(m.clientId); c && c->conn && !m.left && c->roomId == r.id) send(*c, out);
}

void Server::Impl::sendLivePatch(Room& r, Client& c) {
    const Match& M = *r.match;
    if (M.livePatch.empty()) return;
    LivePatchMsg out; out.tick = M.pauseAt; out.byClient = M.pausedBy; out.first = 0; out.commands = M.livePatch;
    send(c, encode(out, true));
}

void Server::Impl::onLivePatchCommit(Client& c, Room& r, const LivePatchMsg& lp) {
    Match& M = *r.match;
    Member* m = member(r, c.id);
    // Only the client holding the pause, at the stop tick it reached: nothing of that tick is confirmed yet.
    if (!m || !m->slot || m->left || M.concluding || M.desync || !M.paused || M.pauserGone || M.pausedBy != c.id ||
        lp.tick != M.pauseAt || M.confirmedNext != M.pauseAt) {
        log("room #%u: live patch from client #%u refused (not the paused stop tick)", r.id, c.id);
        return;
    }
    // Idempotent: the client resends everything after a reconnect (first = its index); the overlap must match.
    if (lp.first > M.livePatch.size()) {
        log("room #%u: live patch from client #%u refused (gap)", r.id, c.id);
        return;
    }
    const size_t overlap = std::min(lp.commands.size(), M.livePatch.size() - lp.first);
    for (size_t i = 0; i < overlap; ++i)
        if (!sameLiveCommand(M.livePatch[lp.first + i], lp.commands[i])) {
            log("room #%u: live patch from client #%u refused (differs from the agreed commands)", r.id, c.id);
            return;
        }
    std::vector<Command> tail(lp.commands.begin() + std::ptrdiff_t(overlap), lp.commands.end());
    size_t args = 0;
    for (auto& cmd : tail) args += cmd.args.size() + cmd.units.size();
    if (M.livePatch.size() + tail.size() > 8 * kLivePatchMaxCommands || M.livePatchArgs + args > (size_t(1) << 20)) {
        log("room #%u: live patch from client #%u refused (too large)", r.id, c.id);
        return;
    }
    LivePatchMsg out; out.tick = M.pauseAt; out.byClient = c.id; out.first = uint32_t(M.livePatch.size());
    for (auto& cmd : tail) { cmd.tick = M.pauseAt; cmd.seq = 0; M.livePatch.push_back(cmd); }
    M.livePatchArgs += args;
    out.commands = std::move(tail);
    const Bytes b = encode(out, true);
    send(c, b);   // the pauser's acknowledgement: first + size = everything agreed so far
    if (out.commands.empty()) return;
    // Players are held at the stop tick and apply it there; spectators (behind) and anyone re-simulating get the
    // same commands as the first input of that tick.
    for (auto& o : M.members)
        if (o.slot && o.clientId != c.id && !o.left)
            if (Client* oc = client(o.clientId); oc && oc->conn && oc->roomId == r.id) send(*oc, b);
    log("room #%u: slot %u live patch at tick %u: %zu command(s)", r.id, m->slot, M.pauseAt, out.commands.size());
}

void Server::Impl::onMarkupPause(Client& c, Room& r, bool on) {
    Match& M = *r.match;
    Member* m = member(r, c.id);
    if (!m || !m->slot || m->left || M.concluding) return;   // players only; spectators never pause
    const RoomSettings& s = r.settings;
    if (on) {
        if (M.paused && !M.pauserGone) return;   // one pause at a time: the first MARKUP owns it
        if (M.paused) {   // orphaned: this player's MARKUP takes the pause over, the match stays where it is
            M.pauserGone = false; M.pausedBy = c.id; M.pausedSlot = m->slot; M.pausedName.clear();
            for (auto& p : M.players) if (p.slot == m->slot) M.pausedName = p.name.substr(0, 64);
            log("room #%u: slot %u took over the MARKUP pause at tick %u", r.id, m->slot, M.pauseAt);
            broadcastPause(r);
            return;
        }
        // Past every client's reach: nobody has simulated (or predicted) beyond this tick yet.
        const uint32_t horizon = M.nominal(now, s.tickRate) + s.inputDelay + s.rollbackWindow + 2;
        M.paused = true; M.frozen = false; M.pauserGone = false;
        M.pauseAt = std::max(horizon, M.confirmedNext);
        M.pausedBy = c.id; M.pausedSlot = m->slot;
        M.pausedName.clear();
        for (auto& p : M.players) if (p.slot == m->slot) M.pausedName = p.name.substr(0, 64);
        log("room #%u: slot %u paused the match for MARKUP at tick %u", r.id, m->slot, M.pauseAt);
    } else {
        if (!M.paused) return;
        // Only the client that paused; any player once it is gone.
        if (c.id != M.pausedBy && !M.pauserGone) return;
        const uint32_t at = M.frozen ? M.clockTick : M.nominal(now, s.tickRate);
        M.clockTick = at; M.clockMs = now; M.frozen = false; M.paused = false;
        M.pausedBy = c.id; M.pausedSlot = m->slot; M.pausedName.clear();   // the resume message names who resumed
        for (auto& p : M.players) if (p.slot == m->slot) M.pausedName = p.name.substr(0, 64);
        log("room #%u: slot %u resumed the match at tick %u", r.id, m->slot, at);
    }
    broadcastPause(r);
}

void Server::Impl::memberDropped(Room& r, uint32_t clientId, bool left) {
    Member* m = member(r, clientId);
    if (!m || m->left) return;
    if (r.match->paused && r.match->pausedBy == clientId && !r.match->pauserGone) {
        r.match->pauserGone = true;   // any remaining player may resume now
        broadcastPause(r);
    }
    if (m->slot && m->connected)
        r.match->carry.push_back(seatControllerCommand(m->slot, SeatController::Empty));
    if (left) m->left = true; else m->connected = false;
    if (!m->slot) return; // spectator
    PlayerStatusMsg ps; ps.slot = m->slot; ps.status = left ? 2 : 1;
    Bytes b = encode(ps);
    for (auto& o : r.match->members) if (o.clientId != clientId) if (Client* oc = client(o.clientId)) send(*oc, b);
    if (m->slots.size() > 1) reassignBots(r);
    if (!left) return;
    if (cfg.surrenderCommand) {
        // Leaving = surrendering, in the input stream: every client and the replay see the same defeat,
        // and the simulation decides who won. Nobody left to report it: the server re-simulates.
        Command c;
        c.player = m->slot;
        c.type = cfg.surrenderCommand;
        r.match->carry.push_back(c);
        bool anyHuman = false;
        for (auto& o : r.match->members) anyHuman |= o.slot && !o.left;
        if (!anyHuman) requestVerdict(r, NetText("net.end.everyone_left"));
        return;
    }
    // Leaving counts as giving up: end the match when only one team has anyone left in it.
    std::set<uint8_t> activeTeams, startTeams;
    bool anyHuman = false;
    for (auto& p : r.match->players) startTeams.insert(p.team);
    for (auto& o : r.match->members)
        if (o.slot && !o.left) { anyHuman = true; for (auto& p : r.match->players) if (p.slot == o.slot) activeTeams.insert(p.team); }
    if (anyHuman) for (auto& p : r.match->players) if (p.kind == SlotKind::Bot) activeTeams.insert(p.team);
    if (!anyHuman || (activeTeams.size() == 1 && startTeams.size() > 1)) {
        if (!r.match->carry.empty()) confirmNextTick(*r.match);
        endMatch(r, anyHuman ? *activeTeams.begin() : 0,
                 NetText(anyHuman ? "net.end.opponents_left" : "net.end.everyone_left"), r.match->confirmedNext, 0, false);
    }
}

void Server::Impl::reassignBots(Room& r) {
    Match& M = *r.match;
    std::vector<uint8_t> bots;
    for (auto& p : M.players) if (p.kind == SlotKind::Bot) bots.push_back(p.slot);
    if (bots.empty()) return;
    Member* target = nullptr;
    for (auto& m : M.members) if (m.slot && m.connected && !m.left && m.clientId == r.hostId) target = &m;
    if (!target) for (auto& m : M.members) if (m.slot && m.connected && !m.left) { target = &m; break; }
    for (auto& m : M.members) {
        if (!m.slot) continue;
        std::vector<uint8_t> want = {m.slot};
        if (&m == target) want.insert(want.end(), bots.begin(), bots.end());
        if (want == m.slots) continue;
        m.slots = want;
        if (Client* c = client(m.clientId); c && m.connected && !m.left) {
            Writer w(Msg::SlotControl);
            w.u32(uint32_t(want.size()));
            for (auto s : want) w.u8(s);
            send(*c, w.buf);
        }
    }
}

MatchRecord Server::Impl::record(Room& r) {
    Match& M = *r.match;
    MatchRecord rec;
    rec.roomId = r.id; rec.gameId = r.gameId; rec.queueId = r.queueId; rec.matchmade = r.matchmade; rec.desync = M.desync;
    rec.map = r.map; rec.settings = r.settings; rec.seed = M.seed; rec.players = M.players;
    rec.keyBySlot = M.keyBySlot;
    rec.history = M.history; rec.agreed = M.agreed; rec.confirmedNext = M.confirmedNext;
    rec.externalId = r.externalId; rec.startMs = M.startMs;
    return rec;
}

// Ratings and the replay: everything about the outcome that does not need the room.
std::vector<std::pair<uint8_t, int32_t>> Server::Impl::applyOutcome(const MatchRecord& rec, int32_t result, uint32_t endTick, uint64_t endHash,
                                                                   bool verified) {
    const std::string replayFile = saveReplay(rec, endTick, endHash);
    if (!rec.externalId.empty() && cfg.onExternalMatchEnd) {
        ExternalMatchEnd e;
        e.externalId = rec.externalId; e.started = true; e.result = result; e.endTick = endTick; e.endHash = endHash;
        e.startMs = rec.startMs; e.endMs = now; e.verified = verified; e.desync = rec.desync; e.replayFile = replayFile;
        e.gameId = rec.gameId; e.mapFile = rec.map.file; e.seed = rec.seed; e.dataHash = rec.map.dataHash;
        e.tickRate = rec.settings.tickRate; e.inputDelay = rec.settings.inputDelay;
        for (auto& c : rec.history) if (c.tick < endTick) e.commands.push_back(c);
        for (auto& p : rec.players) {
            ExternalSeatResult s;
            s.slot = p.slot; s.team = p.team; s.bot = p.kind == SlotKind::Bot; s.joined = !s.bot;
            auto k = rec.keyBySlot.find(p.slot);
            s.userId = k != rec.keyBySlot.end() ? k->second : 0;   // external matches key humans by backend user id
            e.seats.push_back(s);
        }
        cfg.onExternalMatchEnd(e);
    }
    std::vector<std::pair<uint8_t, int32_t>> deltas;
    if (rec.matchmade && rec.queueId != kHostedQueue && rec.externalId.empty() && result > 0 && (verified || !rec.desync)) {   // hosted / external: meta rates
        // Elo against the average rating of the other teams' humans (bots count as 1000).
        std::map<uint8_t, std::vector<int>> teamRatings;
        for (auto& p : rec.players) {
            auto k = rec.keyBySlot.find(p.slot);
            teamRatings[p.team].push_back(k != rec.keyBySlot.end() ? rating(rec.queueId, k->second).value : 1000);
        }
        for (auto& p : rec.players) {
            auto k = rec.keyBySlot.find(p.slot);
            if (k == rec.keyBySlot.end()) continue;
            Rating& mine = rating(rec.queueId, k->second);
            double opp = 0; int n = 0;
            for (auto& [team, list] : teamRatings) if (team != p.team) for (int v : list) { opp += v; ++n; }
            if (!n) continue;
            const double expected = 1.0 / (1.0 + std::pow(10.0, (opp / n - mine.value) / 400.0));
            const double k2 = mine.games < 20 ? 40 : 24;
            const int delta = int(std::lround(k2 * ((p.team == result ? 1.0 : 0.0) - expected)));
            mine.value += delta;
            ++mine.games;
            deltas.emplace_back(p.slot, delta);
        }
        saveRatings();
    }
    ++counters.matchesFinished;
    log("room #%u: match over, result %d (ticks %u, desync %d%s)", rec.roomId, result, endTick, int(rec.desync), verified ? ", server verdict" : "");
    return deltas;
}

void Server::Impl::requestVerdict(Room& r, const NetText& fallback) {
    Match& M = *r.match;
    if (M.concluding) return;
    if (!M.carry.empty()) confirmNextTick(M);   // e.g. the surrender of the last player who left
    if (!cfg.arbiter) { endMatch(r, 0, fallback, M.confirmedNext, 0, false); return; }
    PendingVerdict v;
    v.rec = record(r);
    v.fallback = fallback;
    ArbiterJob job;
    job.gameId = r.gameId; job.mapFile = r.map.file; job.dataHash = r.map.dataHash; job.seed = M.seed;
    job.tickRate = r.settings.tickRate; job.inputDelay = r.settings.inputDelay; job.endTick = M.confirmedNext;
    job.commands = M.history;
    for (auto& a : M.agreed) job.checkpoints.push_back(a);
    // A long match takes seconds to re-simulate: never on the network thread.
    v.result = std::async(std::launch::async, cfg.arbiter, std::move(job));
    M.concluding = true;
    log("room #%u: no agreed result, re-simulating %u ticks", r.id, M.confirmedNext);
    verdicts.push_back(std::move(v));
}

void Server::Impl::pollVerdicts() {
    for (size_t i = 0; i < verdicts.size();) {
        if (verdicts[i].result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) { ++i; continue; }
        PendingVerdict v = std::move(verdicts[i]);
        verdicts.erase(verdicts.begin() + long(i));
        ArbiterResult res;
        try { res = v.result.get(); } catch (const std::exception& e) { res.error = e.what(); }
        ++counters.verdicts;
        if (!res.ok) { log("room #%u: verdict failed: %s", v.rec.roomId, res.error.c_str()); res = ArbiterResult{}; res.tick = v.rec.confirmedNext; }
        if (res.mismatchTick) log("room #%u: server simulation disagrees with the players at tick %u", v.rec.roomId, res.mismatchTick);
        const NetText reason = res.result ? NetText() : v.fallback;
        Room* r = room(v.rec.roomId);
        if (r && r->match && r->match->concluding && r->match->seed == v.rec.seed) endMatch(*r, res.result, reason, res.tick, res.hash, res.ok);
        else applyOutcome(v.rec, res.result, res.tick, res.hash, res.ok);   // everyone is gone: ratings and replay only
    }
}

void Server::Impl::endMatch(Room& r, int32_t result, const NetText& reason, uint32_t endTick, uint64_t endHash, bool verified) {
    Match& M = *r.match;
    MatchEndMsg end;
    end.result = result;
    end.reason = reason;
    end.ratingDelta = applyOutcome(record(r), result, endTick, endHash, verified);
    if (r.hosted) hostedReport(r, result, reason, endTick, endHash, verified, false);
    // Spectators lag behind: give them the rest so they can watch the ending.
    for (auto& m : M.members) {
        Client* c = client(m.clientId);
        if (m.left || !c || c->roomId != r.id || m.sent >= M.confirmedNext) continue;
        TickBatchMsg tb;
        tb.serverTick = M.confirmedNext; tb.first = m.sent; tb.count = M.confirmedNext - m.sent;
        for (auto& cmd : M.history) if (cmd.tick >= m.sent) tb.commands.push_back(cmd);
        send(*c, encode(tb));
        m.sent = M.confirmedNext;
    }
    Bytes b = encode(end);
    for (auto& m : M.members) if (Client* c = client(m.clientId); c && c->roomId == r.id) send(*c, b);

    r.match.reset();
    r.phase = RoomPhase::Lobby;
    for (auto& s : r.slots) if (s.kind == SlotKind::Human) s.ready = false;
    std::vector<uint32_t> inRoom;
    for (auto& [id, c] : clients) if (c->roomId == r.id) inRoom.push_back(id);
    const uint32_t roomId = r.id;
    for (uint32_t id : inRoom) {
        Client* c = client(id);
        if (!c) continue;
        if (!c->conn) dropClient(id);              // dropped players do not come back to a finished match
        else if (room(roomId) && room(roomId)->matchmade) leaveRoom(*c);
    }
    if (Room* still = room(roomId)) broadcastRoom(*still);
}

std::string Server::Impl::saveReplay(const MatchRecord& M, uint32_t endTick, uint64_t endHash) {
    if (cfg.replayDir.empty()) return {};
    Replay rep;
    std::string dir;
    if (auto it = cfg.gameDirs.find(M.gameId); it != cfg.gameDirs.end()) dir = it->second + "/";
    rep.module = "game";
    std::string rules = "rules.json";
    try {
        if (!dir.empty()) {
            Json manifest = Json::parseFile(dir + "game.json");
            rep.module = manifest.getStr("module", "game");
            rules = manifest.getStr("rules", rules);
        }
    } catch (const std::exception&) {}
    rep.rulesPath = dir + rules;
    rep.mapPath = dir + M.map.file;
    rep.dataHash = M.map.dataHash;
    rep.seed = M.seed;
    rep.tickRate = M.settings.tickRate;
    rep.inputDelay = M.settings.inputDelay;
    rep.endTick = endTick;
    rep.finalChecksum = endHash;
    rep.checksumInterval = M.settings.checksumInterval;
    for (auto& c : M.history) if (c.tick < endTick) rep.commands.push_back(c);
    for (auto& a : M.agreed) if (a.first <= endTick) rep.checksums.push_back(a);
    std::error_code ec;
    std::filesystem::create_directories(cfg.replayDir, ec);
    const std::time_t t = std::time(nullptr);
    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", std::gmtime(&t));
    const std::string path = cfg.replayDir + "/" + stamp + "-room" + std::to_string(M.roomId) + (M.desync ? "-desync" : "") + ".rpl";
    if (!rep.save(path)) return {};
    log("replay %s", path.c_str());
    lastReplayPath = path;
    return path;
}

} // namespace aiverse::net
