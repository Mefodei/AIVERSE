// Packaged clients only. Keep the inactive direct-control API and reject
// any authored active rules; shared input math is in DirectControlInput.cpp.
#include "engine/data/ProjectKeys.h"
#include "../DirectControl.h"
#include "../Systems.h"
#include <stdexcept>

namespace aiverse::game {
DirectControlRules parseDirectControl(const Json& j, const std::vector<std::string>&) {
    if (j.isObject()) throw std::runtime_error("rules.directControl: direct-control is not in this build; add direct-control (or auto) to packaging.engineModules");
    return {};
}
const DirectControlRules* directControlRules(const World&) { return nullptr; }
void setupDirectControl(Simulation& sim, GameCore&, const Json& rulesJson) { parseDirectControl(project_keys::control(rulesJson), {}); sim.world().eraseResource<DirectControlConfig>(); }
bool directControlCommand(Simulation&, GameCore&, const Command& cmd) { return cmd.type == kCmdDirectControl || cmd.type == kCmdDirectControlAbility; }
void tickDirectControl(Simulation&, GameCore&) {}
void hashDirectControl(Simulation&, Hasher&) {}
void ioDirectControl(Simulation&, Archive&) {}
DirectControlStore* directControlStore(Simulation&) { return nullptr; }
Entity directControlHeroOf(Simulation&, uint8_t) { return kNullEntity; }
bool directControlIsHero(Simulation&, Entity) { return false; }
bool directControlHeroVelocity(Simulation&, Entity, Vec3&) { return false; }
bool directControlBotCommand(Simulation&, GameCore&, uint8_t, Command&) { return false; }
bool directControlSteerCommand(Simulation&, GameCore&, uint8_t, Vec3, Real, Command&, Real) { return false; }
Real directControlBotOrbRange(Simulation&, GameCore&, uint8_t) { return {}; }
bool directControlBotPickupGoal(Simulation&, GameCore&, uint8_t, Vec3&, Real&) { return false; }
bool directControlReachable(Simulation&, GameCore&, Entity, Vec3) { return true; }
std::vector<Entity> directControlSquadOf(Simulation&, uint8_t) { return {}; }
bool directControlIsFollower(Simulation&, Entity) { return false; }
Real directControlEscapeBudget(Simulation&, GameCore&, uint8_t) { return {}; }
bool directControlEscapeAllowed(Simulation&, GameCore&, uint8_t, Vec3, std::string* why) { if (why) *why = "escape is off"; return false; }
uint32_t directControlEscapeReadyAt(Simulation&, uint8_t) { return 0; }
Vec3 directControlSquadSlot(Simulation&, GameCore&, Vec3 centre, int32_t, int, int, Real) { return centre; }
std::vector<DirectControlAimCandidate> directControlAimCandidates(Simulation&, GameCore&, uint8_t, Real) { return {}; }
} // namespace aiverse::game
