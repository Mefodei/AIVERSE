// Boss encounter adapter for packaged clients built without the "encounters" engine module
// (packaging.engineModules, CMake AIVERSE_GAME_WITH_ENCOUNTERS=OFF). Encounters stay inactive, so no
// system, hash or save block is registered - games without rules "encounters" run as with the full
// module. Rules with an "encounters" block fail at match start with a readable error. The Lua table
// `encounters` keeps only active() (false).
#include "../Encounters.h"
#include "../ScriptInternal.h"
#include <stdexcept>

namespace aiverse::game {
namespace {
[[noreturn]] void missingModule() {
    throw std::runtime_error("rules.encounters: this client was built without the encounters module; "
                             "add \"encounters\" (or \"auto\") to packaging.engineModules in game.json");
}
} // namespace

EncounterRules parseEncounters(const Json& j, const Rules&, uint32_t) {
    if (j.isObject()) missingModule();
    return {};
}
void setupEncounters(Simulation&, GameCore&, const Json& rulesJson, const Json&) {
    if (rulesJson["encounters"].isObject()) missingModule();
}
const EncounterConfig* encounterConfig(const World&) { return nullptr; }
EncounterStore* encounterStore(Simulation&) { return nullptr; }
void tickEncounters(Simulation&, GameCore&) {}
void hashEncounters(Simulation&, Hasher&) {}
void ioEncounters(Simulation&, Archive&) {}
bool encMonsterPlayer(const World&, uint8_t) { return false; }
bool encDrives(const World&, uint8_t, uint16_t) { return false; }
int64_t encTeamKey(Simulation&, GameCore&, uint8_t) { return 0; }
Real encSpeedMul(Simulation&, Entity) { return Real::fromInt(1); }
Real encDamageMul(Simulation&, Entity) { return Real::fromInt(1); }
void encOnAbility(Simulation&, GameCore&, Entity, int, Entity, Vec3) {}
bool encCast(Simulation&, GameCore&, Entity, int, Vec3, Entity, int64_t) { return false; }
lg::TelegraphView encView(const World&, const EncCast&, uint32_t) { return {}; }
EncStatusKind encStatusKind(const World&, int) { return {}; }
bool encWavesAllowed(Simulation&, uint8_t) { return true; }
bool encRequestWaveRest(Simulation&, uint8_t, uint32_t) { return false; }
bool encWaveChallengeAllowed(Simulation&, uint8_t) { return false; }

namespace script {
namespace {
int eActive(lua_State* L, Vm&) { lua_pushboolean(L, 0); return 1; }
} // namespace
void openEncounterApi(Vm& vm) {
    lua_State* L = vm.L;
    static const luaL_Reg queries[] = {{"active", bindQ<eActive>}, {nullptr, nullptr}};
    luaL_newlib(L, queries);
    lua_setglobal(L, "encounters");
}
} // namespace script

} // namespace aiverse::game
