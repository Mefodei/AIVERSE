// Training range: the rules commands "enable_oaks" / "disable_oaks" ("native": "selection_range") switch
// the player's oaks between the scenery type and the selectable type. Project C++ module
// (docs/native-modules.md), ported from the former scripts/selection.lua (2026-12-05).
#include "engine/game/GameCore.h"
#include "engine/game/NativeSystem.h"
#include <memory>
#include <stdexcept>
#include <string>

namespace {
using namespace aiverse;
using namespace aiverse::game;

struct SelectionRules {
    struct State { int64_t marked = 0, plain = 0; };
    static void fields(auto& v, auto emit) {
        emit("marked", v.marked);
        emit("plain", v.plain);
    }
    static SystemAccess tickAccess() { return {}; }
    static SystemAccess commandAccess() { return nativeOpsAccess(NativeOps::Match | NativeOps::Units | NativeOps::World); }
    static void setup(Simulation& sim, State& v, const Json& config) {
        const auto& game = sim.module().as<const GameCore>();
        auto type = [&](const char* key, const char* def) {
            const int t = game.rules().findType(config.getStr(key, def));
            if (t < 0) throw std::runtime_error(std::string("native module 'selection_range': unknown type in '") + key + "'");
            return int64_t(t);
        };
        v.plain = type("plain", "oak");
        v.marked = type("marked", "markedOak");
    }
    static bool scriptCommand(Simulation& sim, State& v, const ScriptCommandDef& def, const Command& cmd) {
        auto& game = sim.module().as<GameCore>();
        int64_t from, to;
        if (def.id == "enable_oaks") { from = v.plain; to = v.marked; }
        else if (def.id == "disable_oaks") { from = v.marked; to = v.plain; }
        else return false;
        for (Entity oak : game.unitsOf(sim, cmd.player, int(from))) game.transformUnit(sim, oak, uint16_t(to));
        return true;
    }
};
} // namespace

std::unique_ptr<aiverse::game::NativeModule> createSelectionRules() { return NativeSystem::ported<SelectionRules>(); }
