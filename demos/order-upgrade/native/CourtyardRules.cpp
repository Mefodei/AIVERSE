// Watchtower orders: the guard house upgrade of player 1 starts `delaySeconds` into the match, and the
// rules command "restart_upgrade" (HUD button, "native": "courtyard") replays it. Project C++ module
// (docs/native-modules.md), ported from the former scripts/courtyard.lua (2026-12-05).
#include "engine/game/GameCore.h"
#include "engine/game/NativeSystem.h"
#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace aiverse;
using namespace aiverse::game;

struct CourtyardRules {
    struct State {
        int64_t delay = 0, house = 0, player = 1, started = 0, tower = 0, upgradeAt = -1;
    };
    static void fields(auto& v, auto emit) {
        emit("delay", v.delay);
        emit("house", v.house);
        emit("player", v.player);
        emit("started", v.started, 0, 1);
        emit("tower", v.tower);
        emit("upgradeAt", v.upgradeAt, -1, INT64_MAX);
    }
    static SystemAccess tickAccess() { return nativeOpsAccess(NativeOps::Match | NativeOps::Units | NativeOps::World); }
    static SystemAccess commandAccess() { return nativeOpsAccess(NativeOps::Match | NativeOps::Units | NativeOps::World); }
    static void setup(Simulation& sim, State& v, const Json& config) {
        const auto& game = sim.module().as<const GameCore>();
        auto type = [&](const char* key, const char* def) {
            const int t = game.rules().findType(config.getStr(key, def));
            if (t < 0) throw std::runtime_error(std::string("native module 'courtyard': unknown type in '") + key + "'");
            return int64_t(t);
        };
        v.player = config.getInt("player", 1);
        v.house = type("house", "outpost");
        v.tower = type("tower", "watchtower");
        v.delay = q16(config.getFx("delaySeconds", Real::fromInt(2)));
        v.started = 0;
        v.upgradeAt = -1;   // tick of the scheduled first upgrade (-1: none)
    }
    static void tick(Simulation& sim, State& v) {
        auto& game = sim.module().as<GameCore>();
        if (!v.started) {   // first tick (the Lua on_start)
            v.started = 1;
            game.postMessage(sim, uint8_t(v.player),
                "Select the scout and right-click the ground to issue orders. The guard house upgrades in two seconds.");
            const Real delay = fromQ16(v.delay);
            v.upgradeAt = int64_t(sim.tick()) + std::max<int64_t>(1, (delay * int64_t(sim.tickRate())).toInt());
        }
        if (v.upgradeAt >= 0 && int64_t(sim.tick()) >= v.upgradeAt) {
            v.upgradeAt = -1;
            startUpgrade(game, sim, v);
        }
    }
    static bool scriptCommand(Simulation& sim, State& v, const ScriptCommandDef& def, const Command& cmd) {
        auto& game = sim.module().as<GameCore>();
        if (cmd.player != v.player || def.id != "restart_upgrade") return false;
        const auto houses = game.unitsOf(sim, cmd.player, int(v.house));
        const auto towers = game.unitsOf(sim, cmd.player, int(v.tower));
        if (!houses.empty()) issue(game, sim, cmd.player, kCmdCancelTrain, houses[0], 0);   // stop the running upgrade
        else if (!towers.empty()) game.transformUnit(sim, towers[0], uint16_t(v.house));
        startUpgrade(game, sim, v);
        return true;
    }
private:
    static void issue(GameCore& game, Simulation& sim, uint8_t player, uint16_t type, Entity unit, int64_t param) {
        Command c;
        c.tick = sim.tick(); c.player = player; c.type = type; c.units = {unit}; c.param = param;
        game.applyCommand(sim, c);
    }
    static void startUpgrade(GameCore& game, Simulation& sim, const State& v) {
        const auto player = uint8_t(v.player);
        const auto houses = game.unitsOf(sim, player, int(v.house));
        if (!houses.empty()) issue(game, sim, player, kCmdUpgrade, houses[0], v.tower);
    }
};
} // namespace

std::unique_ptr<aiverse::game::NativeModule> createCourtyardRules() { return NativeSystem::ported<CourtyardRules>(); }
