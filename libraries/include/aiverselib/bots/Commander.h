#pragma once
#include "engine/bots/Config.h"
#include "engine/game/ComputerPlayer.h"
namespace aiverse::lib::bots {
inline game::AIConfig commanderConfig(const Json& j) {
    keys(j,{"preset","thinkTicks","workersPerBase","firstAttackArmy","armyGrowth","maxAttackArmy","aggression","towers","scouts"});
    game::AIConfig c;auto p=preset(j);
    if(!game::applyAIPreset(c,p))throw JsonError("bots.preset: unknown commander preset '"+p+"'");   // same table as map players[i].ai
    c.thinkTicks=uint32_t(integer(j,"thinkTicks",c.thinkTicks,1,3600));
    c.workersPerBase=int(integer(j,"workersPerBase",c.workersPerBase,1,100));
    c.firstAttackArmy=int(integer(j,"firstAttackArmy",c.firstAttackArmy,1,1000));
    c.armyGrowth=int(integer(j,"armyGrowth",c.armyGrowth,0,100));
    c.maxAttackArmy=int(integer(j,"maxAttackArmy",c.maxAttackArmy,c.firstAttackArmy,1000));
    c.aggression=number(j,"aggression",c.aggression,Real::fromRatio(1,10),4_fx);
    c.towers=int(integer(j,"towers",c.towers,0,100));c.scouts=int(integer(j,"scouts",c.scouts,0,100));return c;
}
// Host descriptor. Mutable decisions belong to the simulation player entity.
// Updates submit existing commands; the original unit AI retains its existing knowledge policy.
class CommanderBot {
public:
    CommanderBot(uint8_t player,uint64_t seed,const Json& settings):player_(player),seed_(seed),settings_(settings.dump(-1)),ai_(player,seed,commanderConfig(settings)) {
        if(!player)throw JsonError("bots: player must be positive");
    }
    void update(Simulation& sim) const {ai_.update(sim);}
    std::string save(const Simulation& sim) const {
        std::string bytes;Archive a(&bytes);uint32_t version=1;auto player=player_;auto seed=seed_;auto settings=settings_;auto body=ai_.saveState(sim);a(version,player,seed,settings,body);return bytes;
    }
    bool load(Simulation& sim,const std::string& bytes) const {
        if(bytes.size()>16*1024*1024)return false;
        Archive a(bytes);uint32_t version=0;uint8_t player=0;uint64_t seed=0;std::string settings,body;a(version,player,seed,settings,body);
        if(!a.ok()||a.remaining()||version!=1||player!=player_||seed!=seed_||settings!=settings_)return false;
        return ai_.loadState(sim,body);
    }
private:
    uint8_t player_;uint64_t seed_;std::string settings_;game::ComputerPlayer ai_;
};
}
