// Border outpost: campaign messages for possession and first-person fights, and the capture of a scout
// that loses a fight (it joins the captor's player). Project C++ module (docs/native-modules.md), ported
// from the former scripts/encounter.lua (2026-12-05).
#include "engine/game/GameCore.h"
#include "engine/game/NativeSystem.h"
#include <memory>
#include <string>
#include <vector>

namespace {
using namespace aiverse;
using namespace aiverse::game;

bool livingUnit(Simulation& sim, Entity e) {
    World& w = sim.world();
    return e.valid() && w.alive(e) && w.has<Unit>(e) && w.has<Transform>(e) && w.get<Unit>(e).hp > Real{};
}

struct OutpostRules {
    struct State { int64_t started = 0; };
    static void fields(auto& v, auto emit) { emit("started", v.started, 0, 1); }
    static SystemAccess tickAccess() { return nativeOpsAccess(NativeOps::Match | NativeOps::Units | NativeOps::World); }
    static void setup(Simulation&, State&, const Json&) {}
    static void tick(Simulation& sim, State& v) {
        auto& game = sim.module().as<GameCore>();
        if (!v.started) {   // first tick (the Lua on_start)
            v.started = 1;
            game.postMessage(sim, 1, "Select a scout to see its portrait. Use Possess to enter the outpost in first person.");
        }
        static const char* const parts[] = {"head", "torso", "leg"};   // kEvCampaignWound value 1..3
        World& w = sim.world();
        const std::vector<SimEvent> events = sim.events();   // copy: messages emit events
        for (const SimEvent& ev : events) {
            if (ev.type == kEvPossessed) {
                if (ev.a.valid())
                    game.postMessage(sim, ev.player, "Move with WASD, look with the mouse, crouch with Ctrl. Escape returns to the campaign.");
            } else if (ev.type == kEvCampaignWound) {
                if (ev.value >= 1 && ev.value <= 3)
                    game.postMessage(sim, ev.player, std::string("Scout wounded: ") + parts[ev.value - 1]);
            } else if (ev.type == kEvCampaignFightEnd) {
                if (ev.value == 1 && ev.b.valid() && livingUnit(sim, ev.a)) {
                    if (!livingUnit(sim, ev.b)) continue;   // no captor left to take the scout
                    const uint8_t captor = w.get<Owner>(ev.b).player;
                    if (captor != 0 && !sim.player(captor)) continue;
                    game.setUnitOwner(sim, ev.a, captor);
                    game.postMessage(sim, ev.player, "The watch captured the scout.");
                } else {
                    game.postMessage(sim, ev.player, "The scout retreated.");
                }
            }
        }
    }
};
} // namespace

std::unique_ptr<aiverse::game::NativeModule> createEncounterRules() { return NativeSystem::ported<OutpostRules>(); }
