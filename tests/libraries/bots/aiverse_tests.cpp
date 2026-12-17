#include <aiverselib/bots/Commander.h>
#include "engine/game/Script.h"
#include "engine/game/Tiles.h"
#include "engine/net/LockstepMode.h"
#include "engine/net/Rollback.h"
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace aiverse;using namespace aiverse::lib::bots;
#define CHECK(x) do{if(!(x))throw std::runtime_error(std::string(__FILE__)+":"+std::to_string(__LINE__)+": " #x);}while(false)
namespace {
using game::ComputerPlayer;
using game::ComputerPlayerState;

struct CountingController {
    CountingController(uint8_t, uint64_t) {}
    uint32_t decisions = 0;
};
void decide(Simulation&, CountingController& state) { ++state.decisions; }
void archiveDecision(Archive& a, CountingController& state, uint8_t) { io(a, state.decisions); }

void checkSnapshots(const Json& rules, const Json& map, bool cow) {
    Simulation sim({3,20,0}, std::make_unique<game::GameCore>());
    sim.setup(rules,map);
    sim.world().enableCowSnapshots(cow);
    const ComputerPlayer bot(1,3), other(2,3);
    const auto copy = bot;
    const auto seat = sim.playerEntity(1);
    SimSnapshot empty, before;
    sim.saveState(empty);
    CHECK(!sim.world().has<ComputerPlayerState>(seat));
    const auto initial = bot.saveState(sim);
    const auto shared = sim.serialize();
    CHECK(!shared.empty());
    // An untouched v4 ends with two empty vectors and the absent controller flag.
    for (unsigned v=1; v<4; ++v) {
        auto legacy=initial.substr(0,initial.size()-(v==1 ? 9 : v==2 ? 5 : 1));
        legacy[0]=char(v);
        CHECK(bot.loadState(sim,legacy));
        CHECK(bot.saveState(sim)==initial);
    }
    CHECK(bot.loadState(sim,initial));
    CHECK(sim.serialize()==shared);
    for (int i=0;i<50;++i) { bot.update(sim); other.update(sim); sim.step(); }
    CHECK(sim.world().countExisting<ComputerPlayerState>()==2);
    CHECK(sim.world().has<ComputerPlayerState>(seat));
    const auto bytes=copy.saveState(sim);
    CHECK(bytes!=initial);
    CHECK(!bot.loadState(sim,other.saveState(sim)));
    CHECK(!bot.loadState(sim,initial+"x"));
    CHECK(!bot.loadState(sim,initial.substr(0,initial.size()-1)));
    CHECK(!ComputerPlayer(250,3).loadState(sim,bytes));
    CHECK(copy.saveState(sim)==bytes);
    sim.saveState(before);
    std::vector<uint64_t> hashes;
    for (int i=0;i<90;++i) {
        copy.update(sim); other.update(sim); sim.step();
        hashes.push_back(sim.checksum());
    }
    const auto commands=sim.executedCommands();
    const auto after=bot.saveState(sim);
    CHECK(after!=bytes);
    sim.loadState(before);
    CHECK(bot.saveState(sim)==bytes);
    for (auto expected : hashes) {
        bot.update(sim); other.update(sim); sim.step();
        CHECK(sim.checksum()==expected);
    }
    CHECK(sim.executedCommands()==commands);
    CHECK(copy.saveState(sim)==after);
    const auto disk=sim.serialize();
    CHECK(!disk.empty());
    CHECK(!sim.deserialize(disk.substr(0,disk.size()-1)));
    CHECK(bot.saveState(sim)==after);
    bot.release(sim);
    CHECK(!sim.world().has<ComputerPlayerState>(seat));
    CHECK(sim.world().countExisting<ComputerPlayerState>()==1);
    CHECK(sim.serialize()==disk);
    CHECK(sim.deserialize(disk));
    CHECK(sim.world().countExisting<ComputerPlayerState>()==0);
    sim.loadState(empty);
    CHECK(copy.saveState(sim)==initial);
    CHECK(!sim.world().has<ComputerPlayerState>(seat));
}

void checkController(Json rules, const Json& map, bool cow) {
    const ComputerPlayer bot(1,3);
    Simulation builtin({3,20,0},std::make_unique<game::GameCore>());
    builtin.setup(rules,map);
    bot.update(builtin);
    const auto untouched=bot.saveState(builtin);
    rules.member("ai").set("controller",Json::string("e8test"));
    Simulation sim({3,20,0},std::make_unique<game::GameCore>());
    sim.setup(rules,map);
    sim.world().enableCowSnapshots(cow);
    bot.update(sim); sim.step();
    SimSnapshot before;
    sim.saveState(before);
    const auto first=bot.saveState(sim);
    bot.update(sim); sim.step();
    const auto second=bot.saveState(sim);
    CHECK(second!=first);
    CHECK(second.size() >= 4 && second.substr(second.size()-4) == std::string("\x02\0\0\0", 4));
    CHECK(!bot.loadState(sim,second.substr(0,second.size()-1)));
    CHECK(bot.saveState(sim)==second);
    CHECK(!bot.loadState(builtin,second));
    CHECK(bot.saveState(builtin)==untouched);
    sim.loadState(before);
    CHECK(bot.saveState(sim)==first);
    bot.update(sim);
    CHECK(bot.saveState(sim)==second);
    CHECK(bot.loadState(sim,first));
    CHECK(bot.saveState(sim)==first);

    rules.member("ai").set("controller",Json::string("scripted"));
    Simulation scripted({3,20,0},std::make_unique<game::GameCore>());
    scripted.setup(rules,map);
    bot.update(scripted);
    CHECK(!scripted.world().has<ComputerPlayerState>(scripted.playerEntity(1)));
    CHECK(!bot.loadState(scripted,second));
}

void checkCorrection(const Json& rules, const Json& map, bool cow) {
    if constexpr (!net::lockstepSupported()) return;
    Simulation sim({3,20,0},std::make_unique<game::GameCore>());
    sim.setup(rules,map);
    net::SessionConfig cfg;
    cfg.incrementalWorldSnapshots=cow;
    cfg.rollbackWindow=16;
    net::RollbackSession session(sim,cfg,{1},[](uint32_t,const auto&){},[](uint32_t,uint64_t){});
    game::AIConfig fast;
    fast.thinkTicks=1;
    const ComputerPlayer bot(1,3,fast);
    // Predict before control arrives. A late remote input rewinds past that point.
    session.update(0.055,0);
    CHECK(sim.tick()==1);
    for (int i=0;i<4;++i) { bot.update(sim); session.update(0.055,0); }
    const auto frontier=bot.saveState(sim);
    Command remote{};
    remote.tick=0; remote.player=2;
    session.confirm(0,1,{remote});
    session.update(0,0);
    CHECK(!session.broken() && session.stats().rollbacks==1);
    CHECK(sim.world().has<ComputerPlayerState>(sim.playerEntity(1)));
    CHECK(bot.saveState(sim)==frontier);
    bot.release(sim);
    remote.tick=1;
    session.confirm(1,1,{remote});
    session.update(0,0);
    CHECK(!session.broken() && session.stats().rollbacks==2);
    CHECK(!sim.world().has<ComputerPlayerState>(sim.playerEntity(1)));
}
}
int main(int argc,char** argv){try{
    CHECK(argc==2);std::filesystem::path root=argv[1];auto manifest=Json::parseFile((root/"game.json").string());
    auto rules=Json::parseFile((root/"rules.json").string());auto map=Json::parseFile((root/manifest["maps"][size_t(0)].getStr("file")).string());std::string error;
    auto read=[&](const std::string& p,std::string& bytes){std::ifstream f(root/p,std::ios::binary);if(!f)return false;bytes.assign(std::istreambuf_iterator<char>(f),{});return true;};
    CHECK(game::applyTilesToMap(map,read,&error));CHECK(game::embedScripts(rules,map,read,&error));
    game::registerAIController(game::makeAIController<CountingController, decide, archiveDecision>("e8test"));
    for (bool cow : {false,true}) {
        checkSnapshots(rules,map,cow);
        checkController(rules,map,cow);
        checkCorrection(rules,map,cow);
    }
    std::cout<<"Seat memory, archive v1-4, deep/COW snapshots and registered controller: OK\n";
    if constexpr (net::lockstepSupported()) std::cout<<"Late network corrections, takeover and release: OK\n";
    for(auto preset:{"easy","normal","hard","rush","defender","economist"})CHECK(commanderConfig(Json::parse(std::string("{\"preset\":\"")+preset+"\"}")).thinkTicks>0);
    auto settings=Json::parse(R"({"preset":"rush"})");
    Simulation a({3,20,0},std::make_unique<game::GameCore>()),b({3,20,0},std::make_unique<game::GameCore>());a.setup(rules,map);b.setup(rules,map);
    CommanderBot one(1,3,settings),two(2,3,settings),restoreOne(1,3,settings),restoreTwo(2,3,settings);
    for(int i=0;i<300;++i){one.update(a);two.update(a);a.step();}
    CHECK(!a.executedCommands().empty());CHECK(b.deserialize(a.serialize(),&error));auto saved=one.save(a);CHECK(restoreOne.load(b,saved));CHECK(restoreTwo.load(b,two.save(a)));
    CHECK(!restoreOne.load(b,saved.substr(0,saved.size()-1)));CHECK(!restoreOne.load(b,saved+"x"));CHECK(!restoreTwo.load(b,saved));CHECK(restoreOne.save(b)==saved);
    for(int i=0;i<300;++i){one.update(a);two.update(a);restoreOne.update(b);restoreTwo.update(b);a.step();b.step();CHECK(a.checksum()==b.checksum());CHECK(one.save(a)==restoreOne.save(b));CHECK(two.save(a)==restoreTwo.save(b));}
    std::cout<<"RTS bot presets, command production and 300-tick fresh restore: OK\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
