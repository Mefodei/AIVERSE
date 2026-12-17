// Hero weapon adapter for packaged clients built without the "arsenal" engine module
// (packaging.engineModules, CMake AIVERSE_GAME_WITH_ARSENAL=OFF). The arsenal stays inactive, exactly
// like rules without "arsenal"; rules with that block fail at match start with a readable error.
#include "../Arsenal.h"
#include <stdexcept>

namespace aiverse::game {
namespace {
[[noreturn]] void missingModule() {
    throw std::runtime_error("rules.arsenal: this client was built without the arsenal module; "
                             "add \"arsenal\" (or \"auto\") to packaging.engineModules in game.json");
}
} // namespace

ArsenalRules parseArsenal(const Json& j, const std::vector<std::string>&, const std::vector<std::string>&) {
    if (j.isObject()) missingModule();
    return {};
}
void setupArsenal(Simulation&, GameCore&, const Json& rulesJson) {   // nothing is set: arsenalRules() stays null
    if (rulesJson["arsenal"].isObject()) missingModule();
}
const ArsenalRules* arsenalRules(const World&) { return nullptr; }
ArsenalStore* arsenalStore(Simulation&) { return nullptr; }
const ArsenalStore* arsenalStore(const World&) { return nullptr; }
bool arsenalCommand(Simulation&, const Command&) { return false; }
void tickArsenal(Simulation&, GameCore&) {}
void hashArsenal(Simulation&, Hasher&, bool) {}
void ioArsenal(Simulation&, Archive&) {}
const ArsenalHand* arsenalHand(Simulation&, uint8_t) { return nullptr; }
bool arsenalIsCrate(Simulation&, Entity) { return false; }
void arsenalNeutralKill(Simulation&, GameCore&, Entity, uint8_t) {}

} // namespace aiverse::game
