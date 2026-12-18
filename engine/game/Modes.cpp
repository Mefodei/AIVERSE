// Match modes: rule-level victory modes and match clocks as generic data (ModesData.h, docs/game-format.md § Match modes):
//   modes.domination (hold timer per point; holdAny for free-for-all, holdAll for teams), modes.kingOfTheHill (a
//   score per side counting down while it holds the hill), modes.timeLimit (speed steps, decision by points),
//   modes.suddenDeath (counter, slowed preview, a status for everyone, optional end by points), modes.zones (a
//   rect chain per player, points outside turn neutral), timedRules (player statuses switched by time slots),
//   resource "levels" (level mods, decay after a quiet period), matchStats.
// Clocks: the simulation tick stays fixed. speedScale() makes the client run that many ticks per real tick, gameplay
// timers use sim time, zones / sudden death / time slots use realTime (sum of dt / speed), so a speed-up shortens
// them in game time but not in real time. Outcomes are deterministic: every value is Fixed and part of hashState.
#include "Internal.h"
#include <algorithm>

namespace aiverse::game {

using namespace detail;
namespace detail { void changeUnitType(GameCore& m, Simulation& sim, Entity e, uint16_t type); }   // Effects.cpp

namespace {

bool inRect(const ModeRect& r, Vec3 p) { return p.x >= r.x && p.x < r.x + r.w && p.z >= r.z && p.z < r.z + r.h; }
ModeRect lerpRect(const ModeRect& a, const ModeRect& b, Real t) {
    return {a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t, a.h + (b.h - a.h) * t};
}
bool isWavePlayer(const GameState& gs, uint8_t slot) {
    return std::find(gs.wavePlayers.begin(), gs.wavePlayers.end(), slot) != gs.wavePlayers.end();
}
bool neutralOwner(uint8_t p) { return p == 0 || p == kHostileNeutral; }

// Rect of a zone chain at `t` seconds.
void zoneAt(const ModesRules& m, ZoneState& z, Real t) {
    if (z.start < 0) return;
    const ZoneStep* el = &m.zoneStart[size_t(z.start)];
    int cur = -1;
    ModeRect rect = el->rect;
    Real d = t;
    while (d > Real{}) {
        d -= el->stay;
        if (d <= Real{}) break;                                    // stays on the current rect
        if (d - el->move < Real{}) {                             // fading to the next rect
            const ZoneStep* nx = el->next < 0 ? el : &m.zoneSteps[size_t(el->next)];
            rect = lerpRect(el->rect, nx->rect, d / el->move);
            break;
        }
        if (el->next == -1) break;                                // the last rect: stays
        d -= el->move;
        cur = el->next;
        el = &m.zoneSteps[size_t(cur)];
        rect = el->rect;
    }
    z.cur = cur;
    z.rect = rect;
}
} // namespace

// ================================================================= setup

void GameCore::modesSetup(Simulation& sim, const Json& rulesJson, const Json& map) {
    std::string preset;
    const Json eff = effectiveModes(rulesJson, map, &preset);
    auto parsed = std::make_shared<ModesRules>(parseModes(*rules_, eff));
    parsed->any = parsed->any || rules_->modes.any;
    modes_ = parsed;
    sim.world().setResource<ModesConfig>(ModesConfig{modes_});
    GameState& gs = state(sim);
    if (!preset.empty() && !map.has("victory"))
        if (const Json& v = rulesJson["matchModes"][preset]["victory"]; !v.isNull()) gs.victory = loadVictory(v, gs.victory);
    if (!parsed->any) return;
    World& w = sim.world();
    ModesState& ms = gs.modes;
    const size_t np = sideEconomySlots(w);
    ms.timeLeft = parsed->timeSeconds;

    // ---- mode points: map entities / types with "modePoint"
    // a name or a list of names (a point can be both a domination and a king of the hill point): a mask, 1 | 2
    auto kindOf = [](const Json& v) -> uint8_t {
        auto one = [](const std::string& s) -> uint8_t { return s == "domination" ? 1 : s == "kingOfTheHill" ? 2 : 0; };
        if (!v.isArray()) return one(v.str());
        uint8_t m = 0;
        for (auto& x : v.items()) { const uint8_t k = one(x.str()); if (!k) return 0; m |= k; }
        return m;
    };
    std::vector<uint8_t> typeKind(rules_->types.size(), 0);
    for (auto& [id, tj] : rulesJson["types"].members())
        if (tj.has("modePoint")) {
            int t = rules_->findType(id);
            uint8_t k = kindOf(tj["modePoint"]);
            if (!k) throw std::runtime_error("type '" + id + "': modePoint must be domination or kingOfTheHill");
            if (t >= 0) typeKind[size_t(t)] = k;
        }
    struct Marked { uint16_t type; Vec3 pos; uint8_t kind; };
    std::vector<Marked> marked;
    for (auto& ej : map["entities"].items()) {
        if (!ej.has("modePoint")) continue;
        uint8_t k = kindOf(ej["modePoint"]);
        if (!k) throw std::runtime_error("map entity: modePoint must be domination or kingOfTheHill");
        int t = rules_->findType(ej.getStr("type"));
        if (t >= 0) marked.push_back({uint16_t(t), mapPos(sim, ej.has("at") ? ej["at"] : ej["pos"]), k});
    }
    std::vector<std::pair<Entity, uint8_t>> found;
    w.each<Unit, Transform>([&](Entity e, Unit& u, Transform& tr) {
        if (!rules_->types[u.type].structure) return;
        uint8_t k = typeKind[u.type];
        for (auto& mk : marked) if (mk.type == u.type && dist2D(mk.pos, tr.pos) < Real::fromRatio(1, 2)) k = mk.kind;
        if ((k & 1) && parsed->domination) found.push_back({e, 1});
        else if ((k & 2) && parsed->koh) found.push_back({e, 2});
    });
    for (auto& [e, k] : found) {
        const uint16_t to = k == 1 ? parsed->domType : parsed->kohType;
        if (to != 0xFFFF) changeUnitType(*this, sim, e, to);
        const int garrison = k == 1 ? parsed->domGarrison : parsed->kohGarrison;
        if (auto* g = w.tryGet<Garrison>(e); g && garrison >= 0) g->count = garrison;
        ModePoint p; p.e = e; p.kind = k; p.lastOwner = w.get<Owner>(e).player;
        if (!neutralOwner(p.lastOwner)) p.hold = parsed->domHold;   // the first owner set on load starts the timer
        ms.points.push_back(p);
    }

    // ---- king of the hill: one score per team (COOP shares it; FFA teams have one player)
    int maxTeam = 0;
    std::vector<int> teamSize(256, 0);
    for (auto& p : sim.players()) { maxTeam = std::max(maxTeam, int(p.team)); ++teamSize[p.team]; }
    bool coop = false;
    for (int t = 0; t <= maxTeam; ++t) coop = coop || teamSize[size_t(t)] > 1;
    ms.kohScore.assign(size_t(maxTeam) + 1, coop ? parsed->kohTeamScore : parsed->kohScore);
    ms.kohAlarmed.assign(size_t(maxTeam) + 1, 0);

    // ---- zones: each player's chain starts at the start rect holding its first structure
    assignSides<SideMatch>(w, SideMatch{});   // per-side mode state on the seat entities (ECS-only E1.6)
    if (parsed->zones)
        for (size_t p = 1; p < np; ++p) {
            bool done = false;
            w.each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& tr) {
                if (done || o.player != p || !rules_->types[u.type].structure) return;
                done = true;
                for (size_t i = 0; i < parsed->zoneStart.size(); ++i)
                    if (inRect(parsed->zoneStart[i].rect, tr.pos)) {
                        ZoneState& z = sideOf<SideMatch>(w, p).zone;
                        z.on = true; z.start = int(i); z.rect = parsed->zoneStart[i].rect;
                        break;
                    }
            });
        }

    // ---- custom rule sets chosen for this match (map "ruleSets": e.g. picked by the lobby)
    for (auto& id : map["ruleSets"].items()) {
        const Json& rs = rulesJson["ruleSets"][id.str()];
        if (!rs.isArray()) throw std::runtime_error("map ruleSets: unknown rule set '" + id.str() + "'");
        for (auto& r : parseTimedRules(*rules_, "ruleSets." + id.str(), rs)) parsed->timedRules.push_back(std::move(r));
    }
    // ---- sudden death custom configs: one rule set for everyone, slots shifted on zone maps
    if (!parsed->sdRuleSets.empty()) {
        ms.sdRuleSet = int(sim.rng().below(uint32_t(parsed->sdRuleSets.size())));
        const Real shift = parsed->zones ? parsed->zoneSdDelay : Real{};
        for (TimedRule r : parsed->sdRuleSets[size_t(ms.sdRuleSet)]) {
            for (auto& s : r.slots) if (s.checkTime) { s.from += shift; s.to += shift; }
            parsed->timedRules.push_back(std::move(r));
        }
    }
    for (size_t p = 0; p < np; ++p) sideOf<SideMatch>(w, p).ruleOn.assign(parsed->timedRules.size(), 0);

    // ---- resource levels, statistics, outcomes
    const size_t nl = parsed->levels.size();
    for (size_t p = 0; p < np; ++p) {
        SideMatch& sm = sideOf<SideMatch>(w, p);
        sm.level.assign(nl, -1);
        sm.decayTimer.assign(nl, Real{});
        sm.lastStock.assign(nl, Real{});
        sm.lastGain.assign(nl, 0);
    }
    for (size_t l = 0; l < nl; ++l)
        for (size_t p = 0; p < np; ++p) {
            sideOf<SideMatch>(w, p).lastStock[l] = sideEconomy(w, p).stock[size_t(parsed->levels[l].res)];
            sideOf<SideMatch>(w, p).level[l] = int16_t(modeLevel(sim, uint8_t(p), int16_t(l)));
        }
    for (size_t p = 0; p < np; ++p) {
        SideMatch& sm = sideOf<SideMatch>(w, p);
        sm.stats.assign(kMsCount, 0);
        sm.abilityUses.assign(rules_->playerAbilities.size(), 0);
        sm.outcome = 0;
    }
}

// ================================================================= queries

double GameCore::speedScale(Simulation& sim) {
    if (systems_) return 1.0;
    if (!modes_->any) return 1.0;
    auto* gs = sim.world().resource<GameState>();
    return gs ? gs->modes.speed.toDouble() : 1.0;
}

bool GameCore::modeZone(Simulation& sim, uint8_t player, ModeRect& out) const {
    auto* gs = sim.world().resource<GameState>();
    const World& w = sim.world();
    if (!gs || !modes_->zones || player >= sideCount<SideMatch>(w) || !sideOf<SideMatch>(w, player).zone.on) return false;
    out = sideOf<SideMatch>(w, player).zone.rect;
    return true;
}

int64_t GameCore::matchStat(Simulation& sim, uint8_t player, MatchStat key) const {
    auto* gs = sim.world().resource<GameState>();
    const World& w = sim.world();
    if (!gs || player >= sideCount<SideMatch>(w) || key >= kMsCount) return 0;
    return sideOf<SideMatch>(w, player).stats[key];
}

// level index of `player` in levels entry `l`: the last level reached, -1 below the first
int GameCore::modeLevel(Simulation& sim, uint8_t player, int16_t l) const {
    auto* gs = sim.world().resource<GameState>();
    if (!gs || l < 0 || size_t(l) >= modes_->levels.size() || player >= sideEconomySlots(sim.world())) return -1;
    const ResourceLevels& rl = modes_->levels[size_t(l)];
    const Real v = sideEconomy(sim.world(), player).stock[size_t(rl.res)];
    int idx = -1;
    for (size_t i = 0; i < rl.levels.size(); ++i) { if (v < rl.levels[i].at) break; idx = int(i); }
    return idx;
}

// stat mods of the player's current levels
Real GameCore::modesLevelStat(Simulation& sim, uint8_t player, uint16_t type, Stat s, Real& mul) const {
    Real add{};
    for (size_t l = 0; l < modes_->levels.size(); ++l) {
        int lv = modeLevel(sim, player, int16_t(l));
        if (lv < 0) continue;
        const LevelDef& d = modes_->levels[l].levels[size_t(lv)];
        for (size_t k = 0; k < d.modStat.size(); ++k) {
            if (Stat(d.modStat[k]) != s || (d.modTags[k] && !(rules_->types[type].tags & d.modTags[k]))) continue;
            add += d.modAdd[k];
            mul = mul * d.modMul[k];
        }
    }
    return add;
}

// ================================================================= tick

void sysModes(Simulation& sim) {
    GameCore& core = hostOf(sim);
    World& w = sim.world();
    const Rules& rules = *gameRules(w);
    GameState& gs = *w.resource<GameState>();
    ModesState& ms = gs.modes;
    const ModesRules& M = modesRules(w);
    const Real dt = sim.dt();
    const size_t np = sideEconomySlots(w);
    ms.realTime += dt / fxMax(ms.speed, Real::fromRatio(1, 100));   // one tick lasts 1 / speed real ticks
    const Real T = ms.realTime;

    auto teamOfSlot = [&](uint8_t p) { return int(matchTeam(sim, p)); };
    auto isPoint = [&](Entity e) {
        const Unit& u = w.get<Unit>(e);
        if (u.hp <= Real{}) return false;
        return M.garrisonPoints ? w.has<Garrison>(e) : (rules.types[u.type].structure && rules.types[u.type].countsForVictory);
    };
    auto inZone = [&](uint8_t owner, Vec3 pos) {   // a point outside its owner's zone / screen does not count
        if (!M.zones) return core.onScreen(sim, pos);   // multiscreen / map scroller (Routes.cpp)
        if (owner >= sideCount<SideMatch>(w) || !sideOf<SideMatch>(w, owner).zone.on) return true;
        return inRect(sideOf<SideMatch>(w, owner).zone.rect, pos);
    };
    // sides still playing (non-wave players), ascending team id
    std::vector<int> teams;
    for (auto& p : sim.players())
        if (!isWavePlayer(gs, p.slot) && std::find(teams.begin(), teams.end(), int(p.team)) == teams.end()) teams.push_back(int(p.team));
    std::sort(teams.begin(), teams.end());
    const bool decided0 = gs.winnerTeam >= 0;
    auto defeatTeam = [&](int team) {
        for (auto& p : sim.players())
            if (int(p.team) == team && !isWavePlayer(gs, p.slot)) {
                if (!core.defeatAllowed(sim, p.slot)) continue;   // game code may keep a side in the match (DefeatGuard)
                if (p.slot < sideCount<SideMatch>(w) && sideOf<SideMatch>(w, p.slot).outcome == 0) sideOf<SideMatch>(w, p.slot).outcome = 2;
                if (!p.alive) continue;
                p.alive = false;
                sim.emit({kEvPlayerDefeated, p.slot, kNullEntity, kNullEntity, kDefeatMode, {}});
            }
    };
    auto markTeam = [&](int team, int8_t outcome) {
        for (auto& p : sim.players()) if (int(p.team) == team && p.slot < sideCount<SideMatch>(w)) sideOf<SideMatch>(w, p.slot).outcome = outcome;
    };
    auto winTeam = [&](int team) {
        gs.winnerTeam = team;
        markTeam(team, 1);
        for (int t : teams) if (t != team) defeatTeam(t);
    };
    auto drawAll = [&]() {
        gs.winnerTeam = 0;
        for (int t : teams) markTeam(t, 3);
    };
    auto pointsOfTeams = [&]() {   // team -> points owned, only teams owning any
        std::vector<std::pair<int, int>> n;
        w.each<Unit, Owner>([&](Entity e, Unit&, Owner& o) {
            if (neutralOwner(o.player) || !isPoint(e)) return;
            int t = teamOfSlot(o.player);
            auto it = std::find_if(n.begin(), n.end(), [&](auto& x) { return x.first == t; });
            if (it == n.end()) n.push_back({t, 1}); else ++it->second;
        });
        std::sort(n.begin(), n.end());
        return n;
    };

    // ---- mode points: hold timers, king of the hill score
    for (auto& mp : ms.points) {
        if (!w.alive(mp.e) || !w.has<Owner>(mp.e)) continue;
        const uint8_t owner = w.get<Owner>(mp.e).player;
        if (owner != mp.lastOwner) { mp.lastOwner = owner; mp.hold = M.domHold; }
        if (neutralOwner(owner)) continue;
        if (mp.kind == 1) { if (mp.hold > Real{}) mp.hold = mp.hold - dt; }
        else if (mp.kind == 2 && inZone(owner, w.get<Transform>(mp.e).pos)) {
            const size_t t = size_t(teamOfSlot(owner));
            if (t >= ms.kohScore.size()) continue;
            const Real old = ms.kohScore[t];
            ms.kohScore[t] = fxMax(Real{}, old - dt * M.kohRate);
            if (old > M.kohAlarm && ms.kohScore[t] <= M.kohAlarm && !ms.kohAlarmed[t]) {
                ms.kohAlarmed[t] = 1;
                sim.emit({kEvModePhase, owner, mp.e, kNullEntity, kModeKohAlarm, w.get<Transform>(mp.e).pos});
            }
        }
    }

    // king of the hill scores as trigger variables for scripts and computer players (koth_<slot>, koth_max)
    if (M.koh) {
        for (auto& p : sim.players()) {
            const size_t t = size_t(teamOfSlot(p.slot));
            if (t < ms.kohScore.size()) triggerState(w).vars["koth_" + std::to_string(p.slot)] = ms.kohScore[t];
        }
        triggerState(w).vars["koth_max"] = ms.kohScore.empty() ? Real{} : fxMax(M.kohScore, M.kohTeamScore);
    }

    // ---- zones: the rect chain follows real time; points outside their owner's rect turn neutral
    if (M.zones) {
        for (size_t p = 1; p < np; ++p) {
            ZoneState& z = sideOf<SideMatch>(w, p).zone;
            if (!z.on) continue;
            const int before = z.cur;
            zoneAt(M, z, T);
            if (z.cur != before) sim.emit({kEvModePhase, uint8_t(p), kNullEntity, kNullEntity, kModeZoneChanged, {}});
        }
        std::vector<Entity> out;
        w.each<Unit, Owner, Transform>([&](Entity e, Unit&, Owner& o, Transform& tr) {
            if (!neutralOwner(o.player) && isPoint(e) && !inZone(o.player, tr.pos)) out.push_back(e);
        });
        for (Entity e : out) {
            Owner& o = w.get<Owner>(e);
            const uint8_t old = o.player;
            const uint16_t ty = w.get<Unit>(e).type;
            if (old < sideEconomySlots(w) && !sideEconomy(w, old).typeCountAll.empty() && sideEconomy(w, old).typeCountAll[ty] > 0) sideEconomy(w, old).typeCountAll[ty]--;
            o.player = 0;
            if (auto* pr = w.tryGet<Production>(e)) pr->queue.clear();
            const Vec3 pos = w.get<Transform>(e).pos;
            sim.emit({kEvCaptured, 0, e, kNullEntity, old, pos});
            sim.emit({kEvModePhase, old, e, kNullEntity, kModeZoneLost, pos});
            if (M.zoneNeutralType != 0xFFFF) changeUnitType(core, sim, e, M.zoneNeutralType);
        }
    }

    // ---- timed rules: player statuses on / off by time slots
    if (!M.timedRules.empty()) {
        int best = -1;
        for (size_t r = 0; r < M.timedRules.size(); ++r) {
            const TimedRule& tr = M.timedRules[r];
            if (tr.levelRes >= 0) { best = -1; for (size_t p = 1; p < np; ++p) best = std::max(best, core.modeLevel(sim, uint8_t(p), tr.levelRes)); }
            for (size_t p = 1; p < np; ++p) {
                const auto* pi = sim.player(uint8_t(p));
                bool valid = pi && pi->alive;
                if (valid && !tr.slots.empty()) {
                    valid = false;
                    for (const TimeSlot& s : tr.slots) {
                        bool ok = true, decided = false;
                        if (s.everyAbilities > 0) {
                            int64_t v = sideCount<SideMatch>(w) == 0 ? 0 : sideOf<SideMatch>(w, p).stats[kMsAbilities];
                            if (v <= 0 || v % s.everyAbilities != 0) { ok = false; decided = true; }
                        }
                        if (!decided && s.levelBehind && s.behind != best - core.modeLevel(sim, uint8_t(p), tr.levelRes)) { ok = false; decided = true; }
                        if (!decided && s.checkTime) {
                            if (s.inverse) { if (T < s.from || T > s.to) { ok = false; decided = true; } }
                            else if (T >= s.from && T <= s.to) { ok = true; decided = true; }
                        }
                        if (!decided && s.iterate && T > Real{} && fromQ16(q16(T) % q16(s.every)) <= s.duration) { ok = true; decided = true; }
                        if (!decided) ok = !s.checkTime && !s.iterate;
                        if (ok) { valid = true; break; }
                    }
                }
                uint8_t& on = sideOf<SideMatch>(w, p).ruleOn[r];
                if (valid && !on) {
                    on = 1;
                    EffectCtx ctx; ctx.owner = 0;
                    core.addPlayerStatus(sim, uint8_t(p), tr.status, Real{}, ctx);
                } else if (!valid && on) {
                    on = 0;
                    for (auto& in : sideEconomy(w, p).statuses)
                        if (in.def == uint16_t(tr.status) && in.owner == 0 && !in.source.valid() && in.until == UINT32_MAX) { in.until = sim.tick(); break; }
                }
            }
        }
    }

    // ---- resource levels: decay after a quiet period (Player.UpdateMorale / SubtractMoralePoints(checkTime))
    for (size_t l = 0; l < M.levels.size(); ++l) {
        const ResourceLevels& rl = M.levels[l];
        const Real floor = rules.resources[size_t(rl.res)].min;
        for (size_t p = 1; p < np; ++p) {
            Real& stock = sideEconomy(w, p).stock[size_t(rl.res)];
            if (stock > sideOf<SideMatch>(w, p).lastStock[l]) sideOf<SideMatch>(w, p).lastGain[l] = sim.tick();
            const int lv = core.modeLevel(sim, uint8_t(p), int16_t(l));
            if (lv >= 0) {
                const LevelDef& d = rl.levels[size_t(lv)];
                if (d.decayEvery > Real{}) {
                    sideOf<SideMatch>(w, p).decayTimer[l] += dt;
                    if (sideOf<SideMatch>(w, p).decayTimer[l] >= d.decayEvery) {
                        sideOf<SideMatch>(w, p).decayTimer[l] -= d.decayEvery;
                        const Real quiet = dt * int64_t(sim.tick() - sideOf<SideMatch>(w, p).lastGain[l]);
                        if (quiet > d.decayAfter && stock > floor) stock = fxMax(floor, stock - d.decayAmount);
                    }
                }
            }
            const int now = core.modeLevel(sim, uint8_t(p), int16_t(l));
            if (sideCount<SideMatch>(w) != 0 && now != sideOf<SideMatch>(w, p).level[l]) {
                sideOf<SideMatch>(w, p).stats[now > sideOf<SideMatch>(w, p).level[l] ? kMsLevelUps : kMsLevelDowns] += std::abs(now - sideOf<SideMatch>(w, p).level[l]);
                sideOf<SideMatch>(w, p).stats[kMsMaxLevel] = std::max<int64_t>(sideOf<SideMatch>(w, p).stats[kMsMaxLevel], now);
            }
            sideOf<SideMatch>(w, p).level[l] = int16_t(now);
            sideOf<SideMatch>(w, p).lastStock[l] = stock;
        }
    }

    // ---- time limit (TimeMod): countdown in game time, speed steps, the side with most points wins at zero
    if (M.timeLimit) {
        if (ms.timeLeft > Real{}) {
            ms.timeLeft -= dt;
            for (size_t i = 0; i < M.timeSpeed.size(); ++i)
                if (int(i) > ms.timeIndex && ms.timeLeft <= M.timeSpeed[i].first) {
                    ms.timeIndex = int(i);
                    ms.timeSpeed = M.timeSpeed[i].second;
                    sim.emit({kEvModePhase, 0, kNullEntity, kNullEntity, kModeTimeStep, {}});
                }
            if (ms.timeIndex < 0) ms.timeSpeed = kOne;
            if (ms.timeLeft <= Real{} && gs.winnerTeam < 0) {
                sim.emit({kEvModePhase, 0, kNullEntity, kNullEntity, kModeTimeUp, {}});
                auto n = pointsOfTeams();
                int mx = -1;
                for (auto& [t, c] : n) mx = std::max(mx, c);
                if (M.timeWin == TimeWin::MaxPoints) {
                    int cnt = 0, win = -1;
                    for (auto& [t, c] : n) if (c == mx) { ++cnt; win = t; }
                    if (cnt > 1) drawAll();
                    else if (cnt == 1) {
                        gs.winnerTeam = win; markTeam(win, 1);
                        for (auto& [t, c] : n) if (t != win) defeatTeam(t);
                    }
                } else if (!n.empty()) {
                    int cnt = 0, win = -1;
                    for (auto& [t, c] : n) if (M.timeCoef * int64_t(c) > Real::fromInt(mx)) { ++cnt; win = t; }
                    if (cnt != 1) drawAll();   // several or none qualifying: a draw
                    else {
                        gs.winnerTeam = win; markTeam(win, 1);
                        for (auto& [t, c] : n) if (t != win) defeatTeam(t);
                    }
                }
            }
        } else if (!M.timeSpeed.empty()) {
            ms.timeSpeed = M.timeSpeed.back().second;
        }
    }

    // ---- domination: every domination point held (timers run out) -> sides holding none are out (free-for-all) /
    //      one side holding them all wins (teams)
    if (M.domination && gs.winnerTeam < 0) {
        bool ready = false, abort = false;
        std::vector<int> held;
        for (auto& mp : ms.points) {
            if (mp.kind != 1 || !w.alive(mp.e) || !w.has<Owner>(mp.e)) continue;
            ready = true;
            if (mp.hold > Real{}) { abort = true; break; }
            const uint8_t owner = w.get<Owner>(mp.e).player;
            if (!inZone(owner, w.get<Transform>(mp.e).pos)) continue;
            if (neutralOwner(owner)) { abort = true; break; }
            const int t = teamOfSlot(owner);
            if (std::find(held.begin(), held.end(), t) == held.end()) held.push_back(t);
        }
        if (ready && !abort && !held.empty()) {
            DominationRule rule = M.domRule;
            if (rule == DominationRule::Auto) {
                bool ffa = true;
                for (int t : teams) { int n = 0; for (auto& p : sim.players()) if (int(p.team) == t) ++n; ffa = ffa && n <= 1; }
                rule = ffa ? DominationRule::HoldAny : DominationRule::HoldAll;
            }
            if (rule == DominationRule::HoldAny) {
                for (int t : teams) if (std::find(held.begin(), held.end(), t) == held.end()) defeatTeam(t);
            } else if (held.size() == 1) {
                sim.emit({kEvModePhase, 0, kNullEntity, kNullEntity, kModeDomHeld, {}});
                winTeam(held[0]);
            }
        }
    }

    // ---- king of the hill: the first side whose score reaches zero wins
    if (M.koh && gs.winnerTeam < 0) {
        int win = -1;
        for (int t : teams)
            if (size_t(t) < ms.kohScore.size() && ms.kohScore[size_t(t)] <= Real{} &&
                (win < 0 || ms.kohScore[size_t(t)] < ms.kohScore[size_t(win)])) win = t;
        if (win >= 0) winTeam(win);
    }

    // ---- sudden death: counter, slowed preview, factor status for everyone, optional end by points
    if (M.suddenDeath) {
        const Real at = M.sdAt + (M.zones ? M.zoneSdDelay : Real{});
        const Real start = at + M.sdPreview, end = start + M.sdEnd;
        if (ms.sdPhase == 0) {
            if (M.sdCounter > Real{} && !ms.sdCounter && T >= at - M.sdCounter && T < at) {
                ms.sdCounter = true;
                sim.emit({kEvModePhase, 0, kNullEntity, kNullEntity, kModeSdCounter, {}});
            }
            if (T >= at) {
                ms.sdPhase = 1; ms.sdCounter = false; ms.sdSpeed = M.sdPreviewSpeed;
                sim.emit({kEvModePhase, 0, kNullEntity, kNullEntity, kModeSdPreview, {}});
            }
        }
        if (ms.sdPhase == 1 && T >= start) {
            ms.sdPhase = 2; ms.sdSpeed = kOne;
            if (M.sdStatus >= 0)
                for (size_t p = 1; p < np; ++p) { EffectCtx ctx; ctx.owner = 0; core.addPlayerStatus(sim, uint8_t(p), M.sdStatus, Real{}, ctx); }
            sim.emit({kEvModePhase, 0, kNullEntity, kNullEntity, kModeSdStart, {}});
        }
        if (ms.sdPhase == 2 && M.sdEnd > Real{}) {
            if (M.sdCounter > Real{} && !ms.sdCounter && T >= end - M.sdCounter && T < end) {
                ms.sdCounter = true;
                sim.emit({kEvModePhase, 0, kNullEntity, kNullEntity, kModeSdCounter, {}});
            }
            if (T >= end) {
                ms.sdPhase = 3; ms.sdCounter = false;
                sim.emit({kEvModePhase, 0, kNullEntity, kNullEntity, kModeSdEnd, {}});
                if (gs.winnerTeam < 0) {
                    // sides with the most points win; all equal -> draw; a tie of some ->
                    // they win and the others draw (one winning team here: the match result is a draw)
                    std::vector<std::pair<int, int>> sum;
                    for (int t : teams) sum.push_back({t, 0});
                    for (auto& [t, c] : pointsOfTeams())
                        for (auto& s : sum) if (s.first == t) s.second = c;
                    int mx = -1; for (auto& s : sum) mx = std::max(mx, s.second);
                    std::vector<int> win;
                    for (auto& s : sum) if (s.second == mx) win.push_back(s.first);
                    if (win.size() == sum.size()) drawAll();
                    else if (win.size() > 1) {
                        gs.winnerTeam = 0;
                        for (auto& s : sum) markTeam(s.first, std::find(win.begin(), win.end(), s.first) != win.end() ? 1 : 3);
                    } else if (win.size() == 1) winTeam(win[0]);
                }
            }
        }
    }
    (void)decided0;
    ms.speed = ms.timeSpeed * ms.sdSpeed;
    if (auto it = triggerState(w).vars.find("timeScale"); it != triggerState(w).vars.end() && it->second > Real{}) ms.speed = ms.speed * it->second;   // trigger timeScale

    // ---- HUD / script / AI view of the modes as trigger variables (overlays: "{var:mode_time_left}", conditions)
    auto& V = triggerState(w).vars;
    if (M.timeLimit || M.suddenDeath) V["mode_speed"] = ms.speed;
    if (M.timeLimit) V["mode_time_left"] = fxMax(Real{}, ms.timeLeft);
    if (M.suddenDeath) {
        const Real at = M.sdAt + (M.zones ? M.zoneSdDelay : Real{});
        const Real next = ms.sdPhase == 0 ? at : ms.sdPhase == 1 ? at + M.sdPreview : M.sdEnd > Real{} ? at + M.sdPreview + M.sdEnd : Real{};
        V["mode_sd_phase"] = Real::fromInt(ms.sdPhase);
        V["mode_sd_left"] = next > Real{} && ms.sdPhase < 3 ? fxMax(Real{}, next - T) : Real{};
        V["mode_sd_counter"] = Real::fromInt(ms.sdCounter ? 1 : 0);
    }
    if (M.domination) {
        std::vector<int> held(np, 0);
        for (auto& mp : ms.points)
            if (mp.kind == 1 && w.alive(mp.e) && w.has<Owner>(mp.e) && w.get<Owner>(mp.e).player < np && mp.hold <= Real{}) ++held[w.get<Owner>(mp.e).player];
        for (size_t p = 1; p < np; ++p) V["dom_" + std::to_string(p)] = Real::fromInt(held[p]);
    }
    if (M.zones)
        for (size_t p = 1; p < np; ++p) {
            const ZoneState& z = sideOf<SideMatch>(w, p).zone;
            if (!z.on) continue;
            const std::string k = "zone_" + std::to_string(p) + "_";
            V[k + "x"] = z.rect.x; V[k + "z"] = z.rect.z; V[k + "w"] = z.rect.w; V[k + "h"] = z.rect.h;
        }
}

// ================================================================= match statistics

void sysMatchStats(Simulation& sim, bool pointStats) {
    World& w = sim.world();
    GameState& gs = *w.resource<GameState>();
    const Rules& rules = *gameRules(w);
    const ModesRules& modes = modesRules(w);
    ModesState& ms = gs.modes;
    if (sideCount<SideMatch>(w) == 0) return;
    const size_t np = sideCount<SideMatch>(w);
    auto ok = [&](uint8_t p) { return p > 0 && p < np; };
    for (const SimEvent& ev : sim.events()) {
        switch (ev.type) {
        case kEvDied: {
            if (ev.value < 0 || size_t(ev.value) >= rules.types.size() || rules.types[size_t(ev.value)].structure) break;
            if (ok(ev.player)) ++sideOf<SideMatch>(w, ev.player).stats[kMsLost];
            if (w.alive(ev.b))
                if (auto* o = w.tryGet<Owner>(ev.b); o && ok(o->player) && o->player != ev.player) ++sideOf<SideMatch>(w, o->player).stats[kMsKills];
            if (pointStats && w.alive(ev.b) && w.has<Garrison>(ev.b)) {   // a tower's kills (controllers with pointStats)
                if (auto* ps = w.tryGet<ModePointStats>(ev.b)) ++ps->kills;
                else w.add<ModePointStats>(ev.b, ModePointStats{0, 1});
            }
            break;
        }
        case kEvTrainDone: if (ok(ev.player)) ++sideOf<SideMatch>(w, ev.player).stats[kMsProduced]; break;
        case kEvCaptured:
            if (w.alive(ev.a)) {   // a captured point starts counting again
                if (auto* ps = w.tryGet<ModePointStats>(ev.a)) *ps = ModePointStats{};
            }
            if (ok(ev.player)) ++sideOf<SideMatch>(w, ev.player).stats[ev.value == 0 ? kMsCapturedNeutral : kMsCaptured];
            if (ev.value > 0 && ev.value < int64_t(np) && ev.value != ev.player) ++sideOf<SideMatch>(w, size_t(ev.value)).stats[kMsStructuresLost];
            break;
        case kEvUpgraded: if (ok(ev.player)) ++sideOf<SideMatch>(w, ev.player).stats[kMsUpgrades]; break;
        case kEvPlayerAbility:
            if (!ok(ev.player)) break;
            ++sideOf<SideMatch>(w, ev.player).stats[kMsAbilities];
            if (ev.value >= 0 && size_t(ev.value) < sideOf<SideMatch>(w, ev.player).abilityUses.size()) ++sideOf<SideMatch>(w, ev.player).abilityUses[size_t(ev.value)];
            break;
        default: break;
        }
    }
    std::vector<int64_t> units(np, 0), points(np, 0);
    w.each<Unit, Owner>([&](Entity e, Unit& u, Owner& o) {
        if (!ok(o.player) || u.hp <= Real{}) return;
        const UnitType& t = rules.types[u.type];
        if (!t.structure) { if (!(u.flags & kUnitOffMap)) ++units[o.player]; return; }
        if (modes.garrisonPoints ? w.has<Garrison>(e) : t.countsForVictory) ++points[o.player];
    });
    for (size_t p = 1; p < np; ++p) {
        auto& s = sideOf<SideMatch>(w, p).stats;
        s[kMsMaxUnits] = std::max(s[kMsMaxUnits], units[p]);
        s[kMsPoints] = points[p];
        s[kMsMaxPoints] = std::max(s[kMsMaxPoints], points[p]);
        const size_t t = size_t(matchTeam(sim, uint8_t(p)));
        if (modes.koh && t < ms.kohScore.size()) s[kMsModeScore] = q16(ms.kohScore[t]);
    }
}

// ================================================================= hash / save

void GameCore::hashModes(Simulation& sim, Hasher& h) {
    World& w = sim.world();
    const ModesState& ms = state(sim).modes;
    h.fx(ms.realTime); h.fx(ms.speed); h.fx(ms.timeSpeed); h.fx(ms.sdSpeed); h.fx(ms.timeLeft);
    h.i32(ms.timeIndex); h.u32(ms.sdPhase); h.u32(ms.sdCounter); h.i32(ms.sdRuleSet);
    for (auto& p : ms.points) { h.u64(p.e.packed()); h.u32(p.lastOwner); h.fx(p.hold); }
    for (auto s : ms.kohScore) h.fx(s);
    // per-side state in the former slot-ordered layouts ([rule][slot], [levels entry][slot], [slot][stat])
    const World& cw = w;
    const size_t ns = sideCount<SideMatch>(cw);
    auto side = [&](size_t p) -> const SideMatch& { return sideOf<SideMatch>(cw, p); };
    for (size_t p = 0; p < ns; ++p) { const ZoneState& z = side(p).zone; h.u32(z.on); h.i32(z.cur); h.fx(z.rect.x); h.fx(z.rect.z); h.fx(z.rect.w); h.fx(z.rect.h); }
    const size_t nr = ns ? side(0).ruleOn.size() : 0, nl = ns ? side(0).level.size() : 0;
    for (size_t r = 0; r < nr; ++r) for (size_t p = 0; p < ns; ++p) h.u32(side(p).ruleOn[r]);
    for (size_t l = 0; l < nl; ++l) for (size_t p = 0; p < ns; ++p) h.i32(side(p).level[l]);
    for (size_t l = 0; l < nl; ++l) for (size_t p = 0; p < ns; ++p) h.fx(side(p).decayTimer[l]);
    for (size_t l = 0; l < nl; ++l) for (size_t p = 0; p < ns; ++p) h.u32(side(p).lastGain[l]);
    for (size_t p = 0; p < ns; ++p) for (auto x : side(p).stats) h.u64(uint64_t(x));
    for (Entity e : entitiesByIndex<ModePointStats>(w)) {   // per point counters (pointStats controllers)
        const ModePointStats& ps = *w.tryGetConst<ModePointStats>(e);
        h.u32(e.index); h.u64(uint64_t(ps.produced)); h.u64(uint64_t(ps.kills));
    }
    for (size_t p = 0; p < ns; ++p) h.i32(side(p).outcome);
}

void io(Archive& a, ModeRect& r) { a(r.x, r.z, r.w, r.h); }
void io(Archive& a, ModePoint& p) { a(p.e, p.kind, p.lastOwner, p.hold); }
void io(Archive& a, ZoneState& z) { a(z.start, z.cur, z.rect, z.on); }

bool ioModesState(GameCore& m, Simulation& sim, Archive& a) {
    if (!m.modes_->any) return true;   // games without modes keep their save format
    ModesState& s = m.state(sim).modes;
    World& w = sim.world();
    // Per-side state is SideMatch components (ECS-only E1.6); the stream keeps the former layouts:
    // [slot] zone, [rule * slots + slot] ruleOn, [levels entry][slot] level / decay / stock / gain, [slot][..] stats,
    // ability uses, [slot] outcome.
    const size_t ns = sideCount<SideMatch>(w);
    std::vector<ZoneState> zone;
    std::vector<uint8_t> ruleOn;
    std::vector<std::vector<int16_t>> level;
    std::vector<std::vector<Real>> decayTimer, lastStock;
    std::vector<std::vector<uint32_t>> lastGain;
    std::vector<std::vector<int64_t>> stats;
    std::vector<std::vector<int32_t>> abilityUses;
    std::vector<int8_t> outcome;
    if (a.writing() && ns) {
        auto side = [&](size_t p) -> const SideMatch& { return sideOf<SideMatch>(static_cast<const World&>(w), p); };
        const size_t nr = side(0).ruleOn.size(), nl = side(0).level.size();
        for (size_t r = 0; r < nr; ++r) for (size_t p = 0; p < ns; ++p) ruleOn.push_back(side(p).ruleOn[r]);
        level.assign(nl, {}); decayTimer.assign(nl, {}); lastStock.assign(nl, {}); lastGain.assign(nl, {});
        for (size_t l = 0; l < nl; ++l)
            for (size_t p = 0; p < ns; ++p) {
                level[l].push_back(side(p).level[l]); decayTimer[l].push_back(side(p).decayTimer[l]);
                lastStock[l].push_back(side(p).lastStock[l]); lastGain[l].push_back(side(p).lastGain[l]);
            }
        for (size_t p = 0; p < ns; ++p) {
            zone.push_back(side(p).zone); stats.push_back(side(p).stats);
            abilityUses.push_back(side(p).abilityUses); outcome.push_back(side(p).outcome);
        }
    }
    a(s.realTime, s.speed, s.timeSpeed, s.sdSpeed, s.timeLeft, s.timeIndex, s.sdPhase, s.sdCounter, s.sdRuleSet, s.points, s.kohScore,
      s.kohAlarmed, zone, ruleOn, level, decayTimer, lastStock, lastGain, stats, abilityUses, outcome);
    if (a.ok()) ioByIndex<ModePointStats>(a, w, [&](ModePointStats& ps) { a(ps.produced, ps.kills); });   // ECS-only E2.6
    if (!a.writing() && a.ok()) {
        const size_t slots = sideEconomySlots(w);
        if (zone.empty()) { clearSides<SideMatch>(w); return true; }
        if (zone.size() != slots || stats.size() != slots || abilityUses.size() != slots || outcome.size() != slots ||
            ruleOn.size() % slots != 0) { a.fail(); return false; }
        for (const auto& row : level) if (row.size() != slots) { a.fail(); return false; }
        if (decayTimer.size() != level.size() || lastStock.size() != level.size() || lastGain.size() != level.size()) { a.fail(); return false; }
        for (size_t l = 0; l < level.size(); ++l)
            if (decayTimer[l].size() != slots || lastStock[l].size() != slots || lastGain[l].size() != slots) { a.fail(); return false; }
        assignSides<SideMatch>(w, SideMatch{});
        const size_t nr = ruleOn.size() / slots;
        for (size_t p = 0; p < slots; ++p) {
            SideMatch& sm = sideOf<SideMatch>(w, p);
            sm.zone = zone[p]; sm.stats = std::move(stats[p]); sm.abilityUses = std::move(abilityUses[p]); sm.outcome = outcome[p];
            for (size_t r = 0; r < nr; ++r) sm.ruleOn.push_back(ruleOn[r * slots + p]);
            for (size_t l = 0; l < level.size(); ++l) {
                sm.level.push_back(level[l][p]); sm.decayTimer.push_back(decayTimer[l][p]);
                sm.lastStock.push_back(lastStock[l][p]); sm.lastGain.push_back(lastGain[l][p]);
            }
        }
    }
    return a.ok();
}

} // namespace aiverse::game
