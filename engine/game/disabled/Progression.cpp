// Packaged clients only. Match the inactive full module's public behavior,
// including command consumption and Lua query shape, without perk machinery.
#include "../Progression.h"
#include "../GameCore.h"
#include "../ScriptInternal.h"
#include "../../core/Archive.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::game {
namespace {
[[noreturn]] void missingModule(){
    throw std::runtime_error("rules.progression: this client was built without the progression module; "
                             "add \"progression\" (or \"auto\") to packaging.engineModules in game.json");
}
}
void loadProgressionRules(Rules&,const Json& rules,EffectParser&){
    if(!rules["progression"].isNull())missingModule();
}
void setupProgression(Simulation&,GameCore& m,const Json&){   // nothing is set: progressionConfig() stays null
    if(m.rules().progression&&m.rules().progression->enabled)missingModule();
}
const ProgressionConfig* progressionConfig(const World&){return nullptr;}
const ProgressionRules* progressionRules(const World&){return nullptr;}
void tickProgression(Simulation&,GameCore&){}
void hashProgression(Simulation&,Hasher&){}
void ioProgression(Simulation&,Archive&){}   // no block in the save (GameCore no longer guards the call)
bool progressionCommand(Simulation&,GameCore&,const Command& cmd){return cmd.type==kCmdProgression;}
ProgressionStore* progressionStore(Simulation&){return nullptr;}
bool progressionBotCommand(Simulation&,GameCore&,uint8_t,Command&){return false;}
bool progressionBotGoal(Simulation&,GameCore&,uint8_t,Vec3&,Real&,Real){return false;}
void progressionModStat(Simulation&,const GameCore&,Entity,Stat,Real&){}
Real progressionDamage(Simulation&,Entity,Entity,Real amount,bool* critical){
    if(critical)*critical=false;
    return amount;
}
int16_t progressionHitPayload(Simulation&,Entity){return -1;}
void progressionBeforeShot(Simulation&,Projectile&){}
void progressionAfterShot(Simulation&,Projectile&){}
void progressionOnShot(Simulation&,Entity){}
int progressionFireCount(Simulation&,Entity){return 1;}
bool progressionPausesGameplay(Simulation&){return false;}
const projectile::ProjectileFlight* progressionVariantFlight(const World&,int){return nullptr;}
const lib::mechanics::PlayerProgress* progressionProgress(Simulation&,uint8_t){return nullptr;}
Entity progressionHeroOf(Simulation&,uint8_t){return {};}
int64_t progressionStatOf(Simulation&,Entity,int64_t,int64_t base){return base;}
bool progressionGrantXp(Simulation&,GameCore&,uint8_t,int64_t,bool){return false;}
bool progressionGrantPerk(Simulation&,GameCore&,uint8_t,int64_t,int){return false;}
bool progressionChoose(Simulation&,GameCore&,uint8_t,uint32_t,int){return false;}
bool progressionReroll(Simulation&,GameCore&,uint8_t,uint32_t){return false;}
bool progressionOpen(Simulation&,GameCore&,uint8_t){return false;}
bool progressionClose(Simulation&,uint8_t){return false;}
Entity progressionSpawnSlot(Simulation&,GameCore&,uint8_t,int,Vec3,bool){return {};}
bool progressionAtCircle(Simulation&,GameCore&,uint8_t){return false;}

namespace script {
namespace {
int inactive(lua_State* L,Vm&){lua_pushboolean(L,0);return 1;}
int empty(lua_State* L,Vm&){lua_newtable(L);return 1;}
int noUnit(lua_State* L,Vm&){lua_pushnil(L);return 1;}
int unavailable(lua_State*,Vm& vm){return fail(vm,"the game has no progression (rules \"progression\")");}
}
void openProgressionApi(Vm& vm){
    lua_State* L=vm.L;
    static const luaL_Reg queries[]={
        {"active",bindQ<inactive>},{"players",bindQ<empty>},{"player",bindQ<unavailable>},
        {"offer",bindQ<unavailable>},{"orbs",bindQ<empty>},{"points",bindQ<empty>},
        {"stat",bindQ<unavailable>},{"unit",bindQ<noUnit>},{nullptr,nullptr}};
    static const luaL_Reg actions[]={
        {"grant_xp",bind<unavailable>},{"grant_perk",bind<unavailable>},
        {"clear_perks",bind<unavailable>},{"choose",bind<unavailable>},
        {"reroll",bind<unavailable>},{"open",bind<unavailable>},{"close",bind<unavailable>},
        {"magnet",bind<unavailable>},{"spawn_orb",bind<unavailable>},{nullptr,nullptr}};
    luaL_newlib(L,queries);
    if(vm.mode==Mode::Sim)luaL_setfuncs(L,actions,0);
    lua_setglobal(L,"progression");
}
}
}
