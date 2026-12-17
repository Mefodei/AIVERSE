#include "engine/game/GameCore.h"
#include "engine/game/GameQueries.h"
#include "engine/game/NativeSystem.h"
#include <stdexcept>
#include <utility>

namespace {
using namespace aiverse;
using namespace aiverse::game;

struct Income {
    struct State { int64_t amount = 0, resource = 0; };

    static SystemAccess tickAccess() {
        return SystemAccess{}.read<PlayerInfo>().readResource<PlayerRoster, SideRoster>().write<PlayerEconomy>();
    }
    static State configure(const Rules& rules, const Json& config) {
        const auto resource = config.getStr("resource", "gold");
        const int id = rules.findResource(resource);
        if (id < 0) throw std::runtime_error("native module 'income': unknown resource '" + resource + "'");
        const Real amount = config.getFx("amount", Real::fromInt(5));
        if (amount < Real{}) throw std::runtime_error("native module 'income': amount must be non-negative");
        return {q16(amount), id};
    }
    static void setup(Simulation& sim, State& state, const Json& config) {
        state = configure(*gameRules(sim.world()), config);
    }
    template<class S, class Visit>
    static void fields(S& state, Visit visit) {
        visit("amount", state.amount);
        visit("resource", state.resource);
    }
    static bool due(const Simulation& sim) { return sim.tick() % sim.tickRate() == 0; }
    static void tick(Simulation& sim, const State& state) {
        if (due(sim)) grant(sim, state);
    }
    static void grant(Simulation& sim, const State& state) {
        const auto amount = fromQ16(state.amount);
        for (const auto& player : std::as_const(sim).players())
            if (player.alive) sideEconomy(sim.world(), player.slot).stock.at(size_t(state.resource)) += amount;
    }
};

// LivePatch and Lua twins own the v1 maps. The temporary settings below never
// enter World as another resource. Keep the existing hot module access contract.
struct IncomeLivePatch {
    static SystemAccess tickAccess() { return nativeOpsAccess(NativeOps::Match | NativeOps::Economy); }
    static void setup(GameCore& game, Simulation&, NativeState& raw, const Json& config) {
        const auto settings = Income::configure(game.rules(), config);
        Income::fields(settings, [&](const char* key, int64_t value) { raw.values[key] = value; });
    }
    static void tick(GameCore&, Simulation& sim, NativeState& raw) {
        if (!Income::due(sim)) return;
        Income::State settings;
        Income::fields(settings, [&](const char* key, int64_t& value) { value = raw.values.at(key); });
        Income::grant(sim, settings);
    }
};
}

std::unique_ptr<aiverse::game::NativeModule> createIncomeModule() {
    return aiverse::game::NativeModule::bind<IncomeLivePatch>();
}

#if !defined(AIVERSE_NATIVE_HOT)
// Optional static ENTRY. Code or setting changes require a rebuild or match restart.
std::unique_ptr<aiverse::game::NativeModule> createTypedIncomeModule() {
    return aiverse::game::NativeSystem::ported<Income>();
}
#endif

#if defined(AIVERSE_NATIVE_HOT)   // Debug hot-reload library / web side module (docs/livepatch.md Stage 35, livepatch-web-code)
#include "engine/game/NativeAbi.h"
AIVERSE_NATIVE_MODULE_EXPORT(income, 1, createIncomeModule)
#endif
