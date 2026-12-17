// Agent playtest on the GameCore host (PlaytestHost.h, docs/playtest.md).
// A match driver loop: control code outside the GPU-twin rule (the simulation and bots it drives keep their own twins;
// the observer's exemption is catalogued for engine/playtest/Playtest.cpp).
#include "PlaytestHost.h"
#include <algorithm>
#include <cmath>
#include <exception>
#include "ComputerPlayer.h"
#include "GameCore.h"
#include "Script.h"

namespace aiverse::game {

std::vector<uint8_t> passiveSlotsOfMap(const Json& map) {
    std::vector<uint8_t> out;
    const auto& players = map["players"].items();
    for (size_t i = 0; i < players.size(); ++i) {
        const Json& p = players[i];
        auto truthy = [](const Json& v) { return !v.isNull() && !(v.type() == Json::Type::Bool && !v.boolean()); };
        if (p.isObject() && (truthy(p["waves"]) || truthy(p["monsters"]))) out.push_back(uint8_t(i + 1));
    }
    return out;
}

PlaytestMatchResult runPlaytestMatch(Simulation& sim, uint64_t seed, const PlaytestMatchOptions& o, const std::string& framePrefix) {
    PlaytestMatchResult res;
    playtest::Observer obs(o.observer);
    Replay& rep = res.replay;
    rep.module = o.module; rep.rulesPath = o.rulesPath; rep.mapPath = o.mapPath; rep.dataHash = o.dataHash;
    rep.seed = seed; rep.tickRate = sim.tickRate(); rep.inputDelay = sim.config().inputDelayTicks;
    auto* core = sim.module().getIf<GameCore>();
    const Rules* rules = core ? &core->rules() : nullptr;
    AIConfig ai;
    ai.thinkTicks = o.difficulty <= 0 ? 20 : o.difficulty >= 2 ? 6 : 10;
    std::vector<ComputerPlayer> bots;
    for (auto& p : sim.players()) bots.emplace_back(p.slot, seed, ai);
    obs.begin(sim);
    auto playerIndex = [&](uint8_t slot) -> playtest::PlayerStats* {
        for (auto& p : obs.players()) if (p.slot == slot) return &p;
        return nullptr;
    };
    auto typeId = [&](int64_t t) -> std::string {
        return rules && t >= 0 && size_t(t) < rules->types.size() ? rules->types[size_t(t)].id : std::string();
    };
    int scriptErrors = (core && core->scripts()) ? core->scripts()->errorCount() : 0;
    const uint32_t limit = uint32_t(std::max(0.0, o.seconds) * double(sim.tickRate()));
    bool crashed = false;
    try {
        while (sim.tick() < limit && sim.result() == 0) {
            for (auto& b : bots) b.update(sim);
            sim.step();
            for (auto& ev : sim.events()) {
                auto* ps = ev.player ? playerIndex(ev.player) : nullptr;
                if (!ps) continue;
                switch (ev.type) {
                    case kEvTrainDone: ps->counters["trained"]++; if (auto id = typeId(ev.value); !id.empty()) ps->counters["trained:" + id]++; break;
                    case kEvBuildDone: ps->counters["built"]++; if (auto id = typeId(ev.value); !id.empty()) ps->counters["built:" + id]++; break;
                    case kEvDied: ps->counters["lost"]++; if (auto id = typeId(ev.value); !id.empty()) ps->counters["lost:" + id]++; break;
                    case kEvGathered: ps->counters["gathered"]++; break;
                    case kEvResearched: ps->counters["researched"]++; break;
                    default: break;
                }
            }
            if (core && core->scripts() && core->scripts()->errorCount() > scriptErrors) {
                scriptErrors = core->scripts()->errorCount();
                std::string text = "script error";
                const auto& log = core->scripts()->log();
                for (auto it = log.rbegin(); it != log.rend(); ++it) if (it->error) { text = it->text; break; }
                obs.noteScriptError(sim, text);
            }
            obs.afterStep(sim);
            if (sim.tick() % rep.checksumInterval == 0) rep.checksums.emplace_back(sim.tick(), sim.checksum());
            if (o.onSecond && sim.tick() % sim.tickRate() == 0) {
                rep.commands = sim.executedCommands();
                rep.endTick = sim.tick();
                rep.finalChecksum = sim.checksum();
                o.onSecond(sim, rep);
            }
        }
    } catch (const std::exception& e) {
        crashed = true;
        obs.noteCrash(sim, std::string("exception: ") + e.what());
    } catch (...) {
        crashed = true;
        obs.noteCrash(sim, "unknown exception");
    }
    obs.finish(sim, !crashed && sim.tick() >= limit);
    rep.endTick = sim.tick();
    rep.commands = sim.executedCommands();
    uint64_t checksum = 0;
    try { checksum = sim.checksum(); } catch (...) {}
    rep.finalChecksum = checksum;
    // determinism: the recorded commands must reproduce the same end state in a fresh simulation
    int deterministic = -1;
    if (!crashed && o.makeTwin) {
        try {
            auto twin = o.makeTwin();
            for (auto& c : rep.commands) twin->inject(c);
            while (twin->tick() < rep.endTick) twin->step();
            deterministic = twin->checksum() == checksum ? 1 : 0;
        } catch (const std::exception& e) {
            deterministic = 0;
            playtest::Incident in; in.kind = playtest::IncidentKind::Nondeterministic; in.tick = sim.tick();
            in.detail = std::string("replay re-simulation threw: ") + e.what();
            obs.addIncident(sim, in);
        }
        if (deterministic == 0 && std::none_of(obs.incidents().begin(), obs.incidents().end(), [](auto& i) { return i.kind == playtest::IncidentKind::Nondeterministic; })) {
            playtest::Incident in; in.kind = playtest::IncidentKind::Nondeterministic; in.tick = sim.tick();
            in.detail = "re-simulating the recorded commands in a fresh simulation ended with a different checksum (tools/determinism/diff.py)";
            obs.addIncident(sim, in);
        }
    }
    res.run = obs.toJson(sim, framePrefix);
    res.run.set("seed", Json::number(int64_t(seed)));
    int result = 0;
    try { result = crashed ? 0 : sim.result(); } catch (...) {}
    std::string winner = crashed ? "none (crash)" : result == 0 ? "none (time limit)" : result < 0 ? "draw" : "?";
    if (result > 0) for (auto& p : sim.players()) if (p.team == result && p.alive) { winner = p.name; break; }
    res.run.set("winner", Json::string(winner));
    char hex[20];
    std::snprintf(hex, sizeof hex, "%016llx", (unsigned long long)checksum);
    res.run.set("checksum", Json::string(hex));
    res.run.set("commands", Json::number(int64_t(rep.commands.size())));
    if (deterministic >= 0) res.run.set("deterministic", Json::fromBool(deterministic == 1));
    res.frames = obs.frames();
    return res;
}

} // namespace aiverse::game
