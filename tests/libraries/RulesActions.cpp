#include "aiverselib/mechanics/project/RulesActions.h"
#include "engine/game/NativeSystem.h"
#include "tests/AlwaysCheck.h"
#include "tests/RuntimeAccess.h"
#include <iostream>

namespace {
using namespace aiverse;
namespace a=lib::mechanics::authoring;
namespace m=lib::mechanics;
namespace s=lib::systems;

struct Receipt { uint32_t accepted=0; };
void io(Archive& ar,Receipt& receipt) { ar(receipt.accepted); }

// Exercise the real kCmdScript validation and GameCore handlers. The receipt is
// test instrumentation only. Network duplicate filtering belongs to the dispatcher.
struct Workshop {
    using State=Receipt;
    static constexpr auto schema="test.action.receipt";
    static constexpr uint32_t version=1;
    static SystemAccess tickAccess() { return {}; }
    static SystemAccess commandAccess() { return a::rulesActionAccess(); }
    static void setup(Simulation& sim,State&,const Json& config) {
        const auto& ids=game::mapPlaced(sim.world());
        const a::Binding bindings[]={
            {ids[0],&a::rulesSpecs[0],Json::parse(R"({"shareBps":2500})")},
            {ids[1],&a::rulesSpecs[0],Json::object()},
            {ids[0],&a::rulesSpecs[1],Json::parse(R"({"durationTicks":90,"rewardBit":2})")},
            {ids[0],&a::rulesSpecs[2],Json::parse(R"({"topicBit":1})")},
            {ids[1],&a::rulesSpecs[2],Json::parse(R"({"topicBit":2,"credibility":800,"shareEvidence":1})")},
            {ids[0],&a::rulesSpecs[3],Json::parse(R"({"knownSigns":1})")}};
        a::installRules(sim,bindings);
        if(config.getBool("inventory",false)) {
            sim.registerPersistentComponent<m::InventoryEquipment>("test.host.equipment");
            sim.world().add<m::InventoryEquipment>(ids[0]);
        }
        a::installRulesActions(sim,bindings);
    }
    static bool scriptCommand(Simulation& sim,State& receipt,const game::ScriptCommandDef& def,
                              const Command& wire) {
        auto cmd=wire;
        if(cmd.args.size()==1) {
            cmd.target=Entity::fromPacked(uint64_t(cmd.args.front()));
            cmd.args.clear();
        }
        if(!a::rulesAction(sim,def.id,cmd))return false;
        ++receipt.accepted;
        return true;
    }
};

std::unique_ptr<Simulation> start(bool active=true,bool inventory=false) {
    auto rules=Json::parse(R"({
        "victory":{"mode":"survive","seconds":300},
        "fogOfWar":{"mode":"none"},"ai":{"controller":"scripted"},
        "nativeModules":[{"id":"project_mechanics"}],
        "commands":{
            "nexus_pulse":{"native":"project_mechanics","targets":"runner"},
            "oath_equip":{"native":"project_mechanics","targets":"runner"},
            "forensics_interview":{"native":"project_mechanics","targets":"runner","args":{"target":{"type":"unit"}}},
            "glyph_learn":{"native":"project_mechanics","targets":"runner","args":{"target":{"type":"unit"}}},
            "glyph_toggle":{"native":"project_mechanics","targets":"runner","args":{"target":{"type":"unit"}}}
        },
        "types":{
            "runner":{"health":{"max":100},"move":{"speed":4,"radius":0.25},"sight":10},
            "gate":{"health":{"max":100},"structure":{"footprint":[1,1]},"gate":"own"}
        }})");
    const auto map=Json::parse(R"({
        "size":[24,16],
        "players":[{"name":"Workshop","controller":"human","start":[4,4],"team":1},
                   {"name":"Observer","controller":"computer","start":[19,12],"team":2}],
        "entities":[{"type":"runner","owner":1,"pos":[4,4]},
                    {"type":"runner","owner":1,"pos":[7,4]},
                    {"type":"gate","owner":1,"pos":[5,6]},
                    {"type":"gate","owner":2,"pos":[4,7]},
                    {"type":"gate","owner":1,"pos":[17,9]}]})");
    if(!active)rules.erase("commands");
    if(inventory)rules.member("nativeModules").at(0).set("config",Json::parse(R"({"inventory":true})"));
    std::vector<game::NativeDefinition> defs{{"project_mechanics",1,game::NativeSystem::create<Workshop>}};
    auto sim=std::make_unique<Simulation>(SimConfig{41,20,0,true},
                                           std::make_unique<game::GameCore>(std::move(defs)));
    sim->setup(rules,map);
    runtime_test::traceAccess(*sim);
    sim->step();
    return sim;
}

void issue(Simulation& sim,const char* action,Entity source,bool accepted,Entity target=kNullEntity) {
    const auto before=sim.world().resourceConst<Receipt>()->accepted;
    Command cmd;
    cmd.player=1;
    cmd.type=game::kCmdScript;
    cmd.param=game::scriptCommandIndex(game::scriptCommands(sim.world()),action);
    AIVERSE_TEST_CHECK(cmd.param>=0);
    cmd.units={source};
    if(target.valid())cmd.args.push_back(int64_t(target.packed()));
    sim.submit(cmd);
    sim.step();
    AIVERSE_TEST_CHECK(sim.world().resourceConst<Receipt>()->accepted==before+unsigned(accepted));
    AIVERSE_TEST_CHECK(sim.accessViolations().empty());
}

bool locked(const Simulation& sim,Entity gate) {
    const auto& world=sim.world();
    const auto& grid=world.resourceConst<game::GameState>()->grid;
    const auto& f=*world.tryGetConst<game::Footprint>(gate);
    const bool isLocked=!world.tryGetConst<game::BridgeLaid>(gate)->laid;
    AIVERSE_TEST_CHECK(isLocked==(grid.blocked.at(grid.index(f.x,f.y))!=0));
    return isLocked;
}
}

int main() {
    auto passive=start(false);
    const auto actor=game::mapPlaced(passive->world())[0];
    AIVERSE_TEST_CHECK(!passive->world().has<m::InventoryEquipment>(actor));
    AIVERSE_TEST_CHECK(!passive->world().has<society::Contact>(actor));
    AIVERSE_TEST_CHECK(!passive->world().has<s::GlyphGateCursor>(actor));

    auto foreign=start(true,true);
    const auto bearer=game::mapPlaced(foreign->world())[0];
    issue(*foreign,"oath_equip",bearer,false);
    AIVERSE_TEST_CHECK(foreign->world().get<m::InventoryEquipment>(bearer).slots.empty());
    AIVERSE_TEST_CHECK(s::oathRewardTags(foreign->world().get<s::OathState>(bearer))==4);

    auto first=start();
    auto& w=first->world();
    const auto ids=game::mapPlaced(w);
    const auto hero=ids[0],peer=ids[1],gate=ids[2];
    AIVERSE_TEST_CHECK(!locked(*first,gate));
    issue(*first,"glyph_toggle",hero,false,gate);
    issue(*first,"glyph_learn",hero,false,ids[3]);
    issue(*first,"glyph_learn",hero,false,ids[4]);
    issue(*first,"glyph_learn",hero,true,gate);
    issue(*first,"glyph_learn",hero,false,gate);
    issue(*first,"glyph_toggle",hero,true,gate);
    AIVERSE_TEST_CHECK(locked(*first,gate));
    auto& share=w.get<society::DisclosureScope>(peer);
    share.shareTopics=0;
    issue(*first,"forensics_interview",hero,false,peer);
    w.get<society::DisclosureScope>(peer).shareTopics=4;
    w.get<society::Person>(hero).acceptance=800001;
    issue(*first,"forensics_interview",hero,false,peer);
    w.get<society::Person>(hero).acceptance=800000;
    w.get<society::Person>(peer).knowledge|=8;
    issue(*first,"forensics_interview",hero,true,peer);
    AIVERSE_TEST_CHECK(!w.get<society::Contact>(hero).enabled && w.get<society::Person>(hero).knowledge==6);
    issue(*first,"forensics_interview",hero,false,peer);
    issue(*first,"nexus_pulse",hero,true);
    AIVERSE_TEST_CHECK(w.get<game::Unit>(hero).hp==85_fx && w.get<game::Unit>(peer).hp==95_fx);
    AIVERSE_TEST_CHECK(s::oathRewardTags(w.get<s::OathState>(hero))==4);
    w.get<m::InventoryEquipment>(hero).slots.push_back({0,777});
    issue(*first,"oath_equip",hero,false);
    AIVERSE_TEST_CHECK(w.get<m::InventoryEquipment>(hero).slots[0].type==777);
    w.get<m::InventoryEquipment>(hero).slots.clear();
    w.get<s::OathState>(hero).active[0].breachEffect=72;
    issue(*first,"oath_equip",hero,false);
    AIVERSE_TEST_CHECK(w.get<m::InventoryEquipment>(hero).slots.empty());
    AIVERSE_TEST_CHECK(s::oathRewardTags(w.get<s::OathState>(hero))==4);
    w.get<s::OathState>(hero).active[0].breachEffect=1;
    issue(*first,"oath_equip",hero,true);
    AIVERSE_TEST_CHECK(w.get<game::Unit>(hero).hp==75_fx && !s::oathRewardTags(w.get<s::OathState>(hero)));
    const auto bytes=first->serialize();
    auto next=start();
    AIVERSE_TEST_CHECK(!bytes.empty() && next->deserialize(bytes) && first->checksum()==next->checksum());
    AIVERSE_TEST_CHECK(!next->deserialize(bytes.substr(0,bytes.size()-1)) && first->checksum()==next->checksum());
    for(auto* sim:{first.get(),next.get()}) {
        auto& world=sim->world();
        AIVERSE_TEST_CHECK(world.get<m::InventoryEquipment>(hero).slots.size()==1);
        AIVERSE_TEST_CHECK(world.get<society::Person>(hero).knowledge==6);
        AIVERSE_TEST_CHECK(locked(*sim,gate));
        AIVERSE_TEST_CHECK(world.get<s::GlyphGateCursor>(hero).lastEvent==1);
        issue(*sim,"oath_equip",hero,false);
        issue(*sim,"glyph_toggle",hero,true,gate);
        AIVERSE_TEST_CHECK(!locked(*sim,gate));
        issue(*sim,"nexus_pulse",hero,true);
        AIVERSE_TEST_CHECK(world.get<game::Unit>(hero).hp==60_fx && world.get<game::Unit>(peer).hp==90_fx);
        AIVERSE_TEST_CHECK(world.resourceConst<m::NexusDamageCursor>()->lastEventId==2);
        runtime_test::checkAccess(*sim,{"project.forensics.close","project.forensics.knowledge"});
    }
    AIVERSE_TEST_CHECK(first->checksum()==next->checksum());
    w.get<Owner>(peer).player=2;
    issue(*first,"nexus_pulse",hero,false);
    AIVERSE_TEST_CHECK(w.get<game::Unit>(hero).hp==60_fx && w.get<game::Unit>(peer).hp==90_fx);
    std::cout<<"PASS GameCore rule actions, ownership, range, privacy, equipment, grid, restore and resume\n";
}
