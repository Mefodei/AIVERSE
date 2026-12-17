// Computer player controllers by name (rules ai.controller). The core knows "builtin" and "scripted"; any other
// controller registers itself here (a game's native module, an optional engine module) and the core never names it.
// A registered kind validates / loads its rules + map settings, creates one controller per bot slot and may ask for
// optional simulation counters (pointStats: per capture point produced / killed counts in the match stats).
#pragma once
#include <cstdint>
#include <any>
#include <utility>
#include <memory>
#include <string>
#include <vector>
#include "../../engine/core/ECS.h"
#include "../../engine/data/Json.h"

namespace aiverse { class Simulation; class Archive; }

namespace aiverse::game {

struct Rules;

// E4.4. The only mutable value lives inside the E8 ComputerPlayerState on the seat.
// Copying the component copies the concrete value, including on COW page detachment.
// A registered policy produces local commands before step. Replays consume the commands.
struct AIControllerKind {
    std::string name;
    // A null world validates the rules only. Setup installs immutable settings in the world.
    void (*load)(World*, const Json& rulesAi, const Json& map, const Rules& rules) = nullptr;
    std::any (*create)(uint8_t player, uint64_t seed) = nullptr;
    void (*update)(Simulation&, std::any&) = nullptr;
    bool (*archive)(Archive&, std::any&, uint8_t player) = nullptr;
    bool pointStats = false;
};

// State must have value semantics. Keep pointers to world data out of it.
// GPU-TWIN: exempt — input dispatch and sidecar I/O. SIMD: exempt — one seat.
template<class State, void (*Update)(Simulation&, State&), void (*ArchiveState)(Archive&, State&, uint8_t)>
AIControllerKind makeAIController(std::string name) {
    AIControllerKind kind;
    kind.name = std::move(name);
    kind.create = [](uint8_t player, uint64_t seed) { return std::any(std::in_place_type<State>, player, seed); };
    kind.update = [](Simulation& sim, std::any& slot) { Update(sim, std::any_cast<State&>(slot)); };
    kind.archive = [](Archive& a, std::any& slot, uint8_t player) {
        auto* value = std::any_cast<State>(&slot);
        if (!value) return false;
        ArchiveState(a, *value, player);
        return true;
    };
    return kind;
}

void registerAIController(AIControllerKind kind);             // replaces a kind of the same name
const AIControllerKind* findAIController(const std::string& name);
std::vector<std::string> aiControllerNames();                  // builtin, scripted, then registered kinds
// A game's native module registers its controllers at static initialization:
//   namespace { const aiverse::game::AIControllerRegistrar registrar{makeKind()}; }
// The engine core never names a controller kind.
struct AIControllerRegistrar {
    explicit AIControllerRegistrar(AIControllerKind kind) { registerAIController(std::move(kind)); }
};

} // namespace aiverse::game
