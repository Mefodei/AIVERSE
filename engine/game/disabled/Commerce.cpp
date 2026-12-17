// City economy adapter for packaged clients built without the "commerce" engine module
// (packaging.engineModules, CMake AIVERSE_GAME_WITH_COMMERCE=OFF). Commerce stays inactive: no system,
// hash, save block or command handling, exactly like rules without "commerce". Rules with a "commerce"
// block fail at match start with a readable error. The Lua table `commerce` keeps only active() (false).
#include "../Commerce.h"
#include "../ScriptInternal.h"
#include <stdexcept>

namespace aiverse::game {
namespace {
[[noreturn]] void missingModule() {
    throw std::runtime_error("rules.commerce: this client was built without the commerce module; "
                             "add \"commerce\" (or \"auto\") to packaging.engineModules in game.json");
}
} // namespace

CommerceRules parseCommerce(const Json& j, const std::vector<std::string>&, uint32_t, const std::vector<std::string>&) {
    if (j.isObject()) missingModule();
    return {};
}
void setupCommerce(Simulation&, GameCore&, const Json& rulesJson, const Json&) {   // nothing is set: commerceRules() stays null
    if (rulesJson["commerce"].isObject()) missingModule();
}
const CommerceRules* commerceRules(const World&) { return nullptr; }
CommerceStore* commerceStore(Simulation&) { return nullptr; }
const CommerceStore* commerceStore(const World&) { return nullptr; }
bool commerceCommand(Simulation&, GameCore&, const Command&) { return false; }
void tickCommerce(Simulation&, GameCore&) {}
void hashCommerce(Simulation&, Hasher&) {}
void ioCommerce(Simulation&, Archive&) {}
const char* commerceRefusal(Simulation&, GameCore&, uint8_t, CommerceOp, int, int64_t) { return "commerce is not part of this build"; }
bool commerceAct(Simulation&, GameCore&, uint8_t, CommerceOp, int, int64_t) { return false; }
void commerceFine(Simulation&, GameCore&, uint8_t, Real) {}
Real commerceCash(Simulation&, uint8_t) { return {}; }
bool commerceBind(Simulation&, uint8_t, uint64_t) { return false; }
void commerceUnbind(Simulation&, uint8_t) {}
bool commerceSellOut(Simulation&, GameCore&, uint64_t) { return false; }
const CommerceAccount* commerceAccount(Simulation&, uint8_t) { return nullptr; }
const CommerceAccount* commerceAccountById(Simulation&, uint64_t) { return nullptr; }
Json commerceExportAccount(Simulation&, uint64_t) { return Json(); }
bool commerceImportAccount(Simulation&, uint64_t, const Json&) { return false; }
uint8_t commerceSlotOf(Simulation&, uint16_t) { return 0; }
Real commerceCreditLimit(Simulation&, uint8_t) { return {}; }
int commercePremise(Simulation&, const std::string&) { return -1; }
int commerceBusiness(const World&, const std::string&) { return -1; }
int commerceOffer(const World&, const std::string&) { return -1; }
bool commerceVisit(Simulation&, GameCore&, int) { return false; }
Real commerceExpectedToday(const World&, const Premise&) { return {}; }
uint32_t commerceDay(const Simulation&) { return 0; }

namespace script {
namespace {
int cActive(lua_State* L, Vm&) { lua_pushboolean(L, 0); return 1; }
} // namespace
void openCommerceApi(Vm& vm) {
    lua_State* L = vm.L;
    static const luaL_Reg queries[] = {{"active", bindQ<cActive>}, {nullptr, nullptr}};
    luaL_newlib(L, queries);
    lua_setglobal(L, "commerce");
}
} // namespace script

} // namespace aiverse::game
