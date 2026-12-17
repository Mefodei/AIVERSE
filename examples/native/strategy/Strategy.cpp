#include "Definitions.h"
#include "engine/game/NativeSystem.h"
#include <stdexcept>

namespace {
using namespace aiverse;
using namespace aiverse::lib::strategy;
struct StrategyDemo {
    using State = strategy_demo::State;
    static SystemAccess tickAccess() { return SystemAccess{}.hasOrderedEffects(); }
    static SystemAccess commandAccess() { return SystemAccess{}.hasOrderedEffects(); }
    static void setup(Simulation& sim, State& s, const Json& config) {
        s.rate = config.getInt("rate", 1);
        if (s.rate < 1 || s.rate > 1000) throw std::runtime_error("strategy_demo.rate: expected 1..1000");
        s.machine = beginMachine(strategy_demo::program());
        auto run = generateRun(strategy_demo::run(), [&](int64_t n) { return int64_t(sim.rng().below(uint32_t(n))) + 1; });
        auto zones = beginZones(strategy_demo::zones(), 0);
        auto rhythm = beginRhythm(strategy_demo::rhythm());
        auto turns = beginTurns({{1,1,10,3,0,true},{2,2,5,3,0,true}});
        auto cards = makeCards(strategy_demo::cardRules(), {{1,1,1},{2,2,2}}, 2);
        if (!run || !zones || !rhythm || !turns || !cards) throw std::runtime_error("strategy_demo: state initialization failed");
        s.run = std::move(*run);
        s.zones = std::move(*zones);
        s.rhythm = std::move(*rhythm);
        s.turns = std::move(*turns);
        s.cards = std::move(*cards);
    }
    // One field order for both the v4 archive and streaming checksums.
    static void records(const State& s, auto scalar, auto array) {
        scalar("rate", s.rate);
        if (s.rhythmOrigin) scalar("rhythmOrigin", *s.rhythmOrigin);
        if (s.runReward) scalar("runReward", *s.runReward);
        array("cards", s.cards);
        array("factory", s.factory);
        array("machine", s.machine);
        array("number", s.number);
        array("offline", s.offline);
        array("puzzle", s.puzzle);
        array("rhythm", s.rhythm);
        array("run", s.run);
        array("turns", s.turns);
        array("zones", s.zones);
    }
    static game::NativeState encode(const State& s) {
        game::NativeState out;
        records(s, [&](const char* key, int64_t n) { out.values.emplace(key,n); },
            [&](const char* key, const auto& value) {
                if (!storeState(out,key,value)) throw std::logic_error("strategy_demo: invalid state");
            });
        return out;
    }
    static void hashEncoded(const State& s, Hasher& hash) {
        // GPU-TWIN: exempt — existing ordered archive stream. SIMD: exempt — serial hash dependency.
        hash.u32(1u + s.rhythmOrigin.has_value() + s.runReward.has_value());
        bool first = true;
        records(s, [&](const char* key, int64_t n) { hash.str(key); hash.i64(n); },
            [&](const char* key, const auto& value) {
                if (first) { hash.u32(10); first = false; }
                const auto bytes = save(value);
                if (bytes.empty()) throw std::logic_error("strategy_demo: invalid state");
                hash.str(key);
                hash.u32(uint32_t(bytes.size()+1));
                hash.i64(1); // NativeBytes version
                for (unsigned char byte : bytes) hash.i64(byte);
            });
    }
    static bool decode(const game::NativeState& in, State& s) {
        s.rhythmOrigin.reset();
        s.runReward.reset();
        if (auto it = in.values.find("rhythmOrigin"); it != in.values.end()) {
            if (it->second < 0 || it->second > UINT32_MAX) return false;
            s.rhythmOrigin = it->second;
        }
        if (auto it = in.values.find("runReward"); it != in.values.end()) {
            if (it->second < 0) return false;
            s.runReward = it->second;
        }
        return restoreState(in,"machine",s.machine) && restoreState(in,"run",s.run) && restoreState(in,"zones",s.zones) &&
            restoreState(in,"rhythm",s.rhythm) && restoreState(in,"turns",s.turns) && restoreState(in,"cards",s.cards) &&
            restoreState(in,"puzzle",s.puzzle) && restoreState(in,"factory",s.factory) && restoreState(in,"offline",s.offline) &&
            restoreState(in,"number",s.number);
    }
    static void tick(Simulation& sim, State& s) {
        runMachine(strategy_demo::program(), s.machine, 1);
        if (s.rhythmOrigin) advanceRhythm(strategy_demo::rhythm(), s.rhythm, 1000000 + (int64_t(sim.tick()) - *s.rhythmOrigin) * 50000);
        const uint64_t nextTick = uint64_t(sim.tick()) + 1;
        auto offline = s.offline;
        auto factory = s.factory;
        if (!advanceOffline(strategy_demo::law(uint32_t(s.rate)), offline, nextTick) ||
            !stepFactory(strategy_demo::factoryRules(), factory, nextTick)) return;
        auto next = s.number.plus(BigNumber{1});
        if (!next) return;
        s.offline = std::move(offline);
        s.factory = std::move(factory);
        s.number = std::move(*next);
    }
    static void command(Simulation& sim, State& s, const Command& cmd) {
        if (cmd.player < 1 || cmd.player > 2) return;
        if (cmd.param == 13 && cmd.player == 1) { machineInput(s.machine, {3,4}); return; }
        if (cmd.param >= 10 && cmd.param <= 12 && cmd.player == 1) {
            auto& run = s.run;
            if (run.lastCommand == UINT64_MAX) return;
            if (cmd.param == 10) finishRunRoom(run, true, run.lastCommand + 1);
            if (cmd.param == 11) {
                if (run.path.empty() || run.rooms[run.path.back()].offers.empty()) return;
                const auto reward = run.rooms[run.path.back()].offers.front();
                claimRunReward(run, reward, run.lastCommand + 1, [&](int64_t id) {
                    const int64_t total = s.runReward.value_or(0);
                    if (total > INT64_MAX - id) return false;
                    s.runReward = total + id;
                    return true;
                });
            }
            if (cmd.param == 12 && !run.path.empty() && !run.edges[run.path.back()].empty())
                travelRun(run, run.edges[run.path.back()].front(), run.lastCommand + 1);
            return;
        }
        if (cmd.param >= 6 && cmd.param <= 8 && cmd.player == 1) {
            auto& zones = s.zones;
            if (zones.lastCommand == UINT64_MAX) return;
            if (cmd.param == 7) respawnZone(strategy_demo::zones(), zones, zones.lastCommand + 1);
            else moveZone(strategy_demo::zones(), zones, cmd.param == 6 ? 1 : 2, zones.lastCommand + 1);
            return;
        }
        if (cmd.param == 9 && cmd.player == 1 && !s.rhythmOrigin) {
            if (rhythmInput(strategy_demo::rhythm(), s.rhythm, 0, true, 1000000, 1)) s.rhythmOrigin = sim.tick();
            return;
        }
        if (cmd.param == 1 && cmd.player == 1) pushMove(strategy_demo::board(), s.puzzle, 1);
        else if (cmd.param == 2 || cmd.param == 3) {
            auto& cards = s.cards;
            if (cards.lastCommand == UINT64_MAX) return;
            const auto player = int32_t(cmd.player) - 1;
            if (cmd.param == 3) passCards(strategy_demo::cardRules(), cards, player, cards.lastCommand + 1);
            else if (!cards.seats[size_t(player)].zones[1].empty())
                playCard(strategy_demo::cardRules(), cards, player, cards.seats[size_t(player)].zones[1].back(), 1-player, cards.lastCommand+1);
        } else if (cmd.param == 4) {
            if (s.turns.lastSequence == UINT64_MAX) return;
            const int64_t actor = cmd.player;
            TurnAction action{s.turns.lastSequence + 1, actor, 3-actor, 1, 1, false};
            queueAction(s.turns, cmd.player, action, [](const auto&, const auto&) { return true; });
        } else if (cmd.param == 5 && cmd.player == 1) resolveAction(s.turns);
    }
};
}
std::unique_ptr<aiverse::game::NativeModule> createStrategyDemo() { return aiverse::game::NativeSystem::encoded<StrategyDemo>(); }
