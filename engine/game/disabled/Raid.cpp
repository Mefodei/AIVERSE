// Packaged clients only. Keep the inactive raid contract; generic items,
// inventories and the shared raider queries remain available.
#include "../Systems.h"
#include "../GameData.h"
#include "../ScriptInternal.h"
#include <stdexcept>

namespace aiverse::game {
namespace {
[[noreturn]] void missingRaid(){
    throw std::runtime_error("Raid rules require the raid module; add raid (or auto) to packaging.engineModules");
}
}
void loadRaidRules(Rules&,const Json& j){if(!j["raid"].isNull())missingRaid();}
RaidRules raidRulesForMap(const Rules& r,const Json& map){
    if(r.raid.enabled||!map["raid"].isNull())missingRaid();
    return r.raid;
}
void setupRaid(Simulation& sim,GameCore& m,const Json& map){sim.world().setResource<RaidRules>(raidRulesForMap(m.rules(),map));}
void tickRaid(Simulation&,GameCore&){}
void hashRaid(Simulation&,Hasher&){}
void ioRaid(Simulation&,Archive&){}
bool raidCommand(Simulation&,GameCore&,const Command&){return true;}
RaidStore* raidStore(Simulation&){return nullptr;}
bool raidCanUsePoint(Simulation&,GameCore&,uint8_t,int){return false;}
bool raidObjectiveDone(Simulation&,uint8_t,int){return false;}
int64_t raidSecuredValue(const World&,const RaidPlayer& p){
    int64_t value=0;
    for(size_t i=0;i<p.securedRes.size();++i)value+=p.securedRes[i].toInt();
    return value;
}
std::string raidReceiptJson(Simulation&,GameCore&,const RaidPlayer&){missingRaid();}
bool raidExtract(Simulation&,GameCore&,uint8_t,int){return false;}
bool raidResolve(Simulation&,GameCore&,uint8_t,RaidStatus){return false;}
void raidProgress(Simulation&,uint8_t,int,int){}
int raidSpawnLoot(Simulation&,GameCore&,int,Vec3,uint8_t){return 0;}
bool raidGive(Simulation&,GameCore&,uint8_t,int,int,bool){return false;}
void raidBotThink(Simulation&,GameCore&,uint8_t){}
namespace script {
namespace {
int inactive(lua_State* L,Vm&){lua_pushboolean(L,0);return 1;}
int nilValue(lua_State* L,Vm&){lua_pushnil(L);return 1;}
int empty(lua_State* L,Vm&){lua_newtable(L);return 1;}
int unavailable(lua_State*,Vm& vm){return fail(vm,"the game has no raid (rules \"raid\")");}
}
void openRaidApi(Vm& vm){
    lua_State* L=vm.L;
    static const luaL_Reg queries[]={
        {"active",bindQ<inactive>},{"phase",bindQ<nilValue>},{"time_left",bindQ<nilValue>},
        {"players",bindQ<empty>},{"player",bindQ<unavailable>},{"points",bindQ<empty>},
        {"point",bindQ<unavailable>},{"can_use",bindQ<unavailable>},{"receipt",bindQ<unavailable>},{nullptr,nullptr}};
    static const luaL_Reg actions[]={
        {"extract",bind<unavailable>},{"fail",bind<unavailable>},{"progress",bind<unavailable>},
        {"complete",bind<unavailable>},{"give",bind<unavailable>},{"spawn_loot",bind<unavailable>},{nullptr,nullptr}};
    luaL_newlib(L,queries);
    if(vm.mode==Mode::Sim)luaL_setfuncs(L,actions,0);
    lua_setglobal(L,"raid");
}
}
} // namespace aiverse::game
