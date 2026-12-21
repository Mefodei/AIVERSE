#include <aiverselib/mechanics/project/ProjectMechanics.h>
#include "engine/sim/Replay.h"
#include "examples/native/mechanics520/WorkshopIntent.h"
#include <aiverselib/BehaviorData.h>
#include "tests/AlwaysCheck.h"
#include "engine/core/SaveFormat.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>

namespace {
using namespace aiverse;
namespace m=lib::mechanics;
namespace ma=m::authoring;

std::unique_ptr<Simulation> start(const Replay& rep,bool cow) {
    std::vector<game::NativeDefinition> defs{{"project_mechanics",1,ma::createProjectMechanics}};
    auto sim=std::make_unique<Simulation>(SimConfig{rep.seed,rep.tickRate,rep.inputDelay,true},
                                          std::make_unique<game::GameCore>(std::move(defs)));
    sim->setup(Json::parseFile(rep.rulesPath),Json::parseFile(rep.mapPath));
    sim->world().enableCowSnapshots(cow);
    sim->setAccessAudit(true);
    return sim;
}

void audit(const Simulation& sim) {
    for (const auto& issue:sim.accessViolations())
        std::cerr<<issue.system<<" "<<issue.typeName()<<" at "<<issue.tick<<"\n";
    AIVERSE_TEST_CHECK(sim.accessViolations().empty());
}

Command card(Simulation& sim,const std::string& id,Entity source,
             std::vector<int64_t> args={},uint8_t player=1) {
    const auto& cards=game::scriptCommands(sim.world());
    const auto index=game::scriptCommandIndex(cards,id);
    AIVERSE_TEST_CHECK(index>=0 && cards[index].native=="project_mechanics" && cards[index].card);
    Command cmd;
    cmd.player=player;
    cmd.type=game::kCmdScript;
    cmd.tick=sim.tick();
    cmd.param=index;
    cmd.units={source};
    cmd.args=std::move(args);
    return cmd;
}

void checkAdmission(const Replay& rep) {
    auto owner=start(rep,false);
    auto& sim=*owner;
    auto& world=sim.world();
    const auto ids=game::mapPlaced(world);
    const auto seat=sim.playerEntity(1);
    sim.step();
    // A forged selection, empty controller and dead seat must never consume the receipt.
    sim.submit(card(sim,"nexus_pulse",ids[0],{},2));
    sim.step();
    auto& info=world.get<PlayerInfo>(seat);
    info.controller=SeatController::Empty;
    sim.submit(card(sim,"nexus_pulse",ids[0]));
    sim.step();
    world.get<PlayerInfo>(seat).controller=SeatController::Human;
    world.get<PlayerInfo>(seat).alive=false;
    sim.submit(card(sim,"nexus_pulse",ids[0]));
    sim.step();
    AIVERSE_TEST_CHECK(!world.get<ma::ActionCursor>(seat).accepted);
    AIVERSE_TEST_CHECK(world.get<game::Unit>(ids[0]).hp==100_fx);
    audit(sim);

    // Check the original map-only installer remains dormant in a project without cards.
    auto rules=Json::parseFile(rep.rulesPath);
    rules.erase("commands");
    std::vector<game::NativeDefinition> defs{{"project_mechanics",1,ma::createProjectMechanics}};
    auto passive=std::make_unique<Simulation>(SimConfig{41,20,0,true},
                                            std::make_unique<game::GameCore>(std::move(defs)));
    passive->setup(rules,Json::parseFile(rep.mapPath));
    const auto& w=passive->world();
    AIVERSE_TEST_CHECK(!w.has<ma::ActionCursor>(passive->playerEntity(1)));
    AIVERSE_TEST_CHECK(!w.has<ma::MagnetGrip>(game::mapPlaced(w)[2]));
    AIVERSE_TEST_CHECK(w.has<m::polaris::Magnet>(game::mapPlaced(w)[2]));
}

void checkPriority(const Replay& rep,const lib::AiPlanningDefinition& tree,const std::string& expected) {
    auto owner=start(rep,false);
    auto& sim=*owner;
    const auto& world=sim.world();
    const auto runner=game::mapPlaced(world).at(0);
    const auto move=card(sim,"chronos_move",runner,{q16(5_fx),q16(4_fx)});
    const auto echo=card(sim,"chronos_echo",runner);
    const auto before=sim.checksum();
    auto choose=[&](std::initializer_list<Command> offers) {
        return workshop::propose(tree,world,1,sim.tick(),{offers.begin(),offers.size()});
    };
    AIVERSE_TEST_CHECK(expected=="chronos_move" || expected=="chronos_echo");
    const auto& chosen=expected=="chronos_move" ? move : echo;
    AIVERSE_TEST_CHECK(choose({echo,move})==chosen && choose({move,echo})==chosen);
    AIVERSE_TEST_CHECK(!choose({}) && !choose({echo,echo}));
    auto invalid=move;
    invalid.player=2;
    AIVERSE_TEST_CHECK(!choose({invalid}));
    invalid=move;
    ++invalid.tick;
    AIVERSE_TEST_CHECK(!choose({invalid}));
    invalid=move;
    invalid.param=-1;
    AIVERSE_TEST_CHECK(!choose({invalid}));
    auto missing=tree;
    const auto first=std::find(missing.edges.begin(),missing.edges.end(),1u);
    AIVERSE_TEST_CHECK(first!=missing.edges.end());
    std::iter_swap(first,missing.edges.begin());
    missing.actions.front().requiresFacts={};
    AIVERSE_TEST_CHECK(!workshop::propose(missing,world,1,sim.tick(),std::span(&echo,1)));
    AIVERSE_TEST_CHECK(sim.checksum()==before && sim.executedCommands().empty());
}

void play(Replay& rep,bool cow,const lib::AiPlanningDefinition* tree=nullptr) {
    auto owner=start(rep,cow);
    auto& sim=*owner;
    auto& w=sim.world();
    const auto placed=game::mapPlaced(w);
    const auto runner=placed.at(0), witness=placed.at(1), stand=placed.at(2);
    const auto panel=placed.at(3), opponent=placed.at(4), gate=placed.at(5);
    const auto seat=sim.playerEntity(1);
    std::set<std::string> accepted;
    uint32_t seq=0;
    auto step=[&] {
        sim.step();
        audit(sim);
        rep.checksums.emplace_back(sim.tick(),sim.checksum());
    };
    auto send=[&](const std::string& id,Entity source,std::vector<int64_t> args={},
                  bool expect=true,bool duplicate=false) {
        auto cmd=card(sim,id,source,std::move(args));
        cmd.seq=++seq;
        // An unrelated top-level field must never replace a validated target argument.
        if (id=="forensics_interview") cmd.target=opponent;
        if (tree) {
            const auto planned=workshop::propose(*tree,w,1,sim.tick(),std::span(&cmd,1));
            AIVERSE_TEST_CHECK(planned && *planned==cmd);
            cmd=*planned;
        }
        sim.submit(cmd);
        if (duplicate) sim.inject(cmd);
        step();
        const auto& cursor=w.get<ma::ActionCursor>(seat);
        const bool ok=cursor.accepted && cursor.sequence==seq && cursor.tick==cmd.tick;
        if (ok!=expect) std::cerr<<"Unexpected command admission "<<id<<" at tick "<<cmd.tick<<"\n";
        AIVERSE_TEST_CHECK(ok==expect);
        if (ok) accepted.insert(id);
    };
    auto target=[](Entity e){return std::vector<int64_t>{int64_t(e.packed())};};
    step();
    send("nexus_pulse",runner,{},true,true);
    AIVERSE_TEST_CHECK(w.get<game::Unit>(runner).hp==85_fx && w.get<game::Unit>(witness).hp==95_fx);
    send("oath_equip",runner);
    AIVERSE_TEST_CHECK(w.get<game::Unit>(runner).hp==75_fx && !w.get<lib::systems::OathState>(runner).count);
    send("forensics_interview",runner,target(witness));
    AIVERSE_TEST_CHECK(w.get<society::Person>(runner).knowledge==6);
    send("glyph_learn",runner,target(gate));
    send("glyph_toggle",runner,target(gate));
    AIVERSE_TEST_CHECK(!w.get<game::BridgeLaid>(gate).laid);
    send("polaris_engage",stand,target(runner));
    for (int i=0;i<3;++i) step();
    AIVERSE_TEST_CHECK(w.get<ma::MagnetGrip>(stand).target==runner && w.get<Transform>(runner).pos.z>4_fx);
    send("polaris_release",stand);
    send("resonance_drive",stand,{160});
    send("umbra_pin",stand,target(runner));
    AIVERSE_TEST_CHECK(w.get<ma::ShadowHold>(stand).target==runner);
    step();
    AIVERSE_TEST_CHECK(w.get<ma::ResonanceDrive>(stand).rises==1);
    send("umbra_release",stand);
    send("resonance_stop",stand);
    send("chronos_move",runner,{q16(5_fx),q16(4_fx)});
    send("palimpsest_break",panel);
    send("parallax_far",panel);
    send("fold_toggle",panel);
    send("fold_cross",witness,target(panel),false);
    AIVERSE_TEST_CHECK(w.get<Transform>(witness).pos.x==7_fx);
    send("fold_toggle",panel);
    send("fold_cross",witness,target(panel));
    AIVERSE_TEST_CHECK(w.get<Transform>(witness).pos.x>19_fx);
    while (sim.tick()<30) step();
    send("chronos_echo",runner);
    AIVERSE_TEST_CHECK(w.countExisting<ma::TimeDouble>()==1 && w.get<Transform>(runner).pos.x>4_fx);
    AIVERSE_TEST_CHECK(w.get<m::StructureState>(panel).pieces.empty());
    AIVERSE_TEST_CHECK(w.get<m::CarryableDef>(panel).half.x==2_fx);
    send("palimpsest_restore",panel);
    send("parallax_near",panel);
    AIVERSE_TEST_CHECK(w.get<m::StructureState>(panel).pieces.at(1).health==80);
    AIVERSE_TEST_CHECK(w.get<m::CarryableDef>(panel).half.x==1_fx);
    send("glyph_toggle",runner,target(gate));
    AIVERSE_TEST_CHECK(w.get<game::BridgeLaid>(gate).laid);
    send("resonance_drive",stand,{20001},false);
    send("polaris_engage",stand,target(opponent),false);
    send("nexus_pulse",witness,{},false);
    send("nexus_pulse",opponent,{},false);
    AIVERSE_TEST_CHECK(w.get<game::Unit>(runner).hp==75_fx);
    AIVERSE_TEST_CHECK(accepted.size()==19 && accepted.size()==game::scriptCommands(w).size());
    while (sim.tick()<160) step();
    rep.endTick=sim.tick();
    rep.finalChecksum=sim.checksum();
    rep.commands=sim.executedCommands();
}

#include "mechanics520_persistence.inc"

void verify(const Replay& rep,bool cow) {
    auto live=start(rep,cow);
    for (const auto& cmd:rep.commands) live->submit(cmd);
    for (const auto& [tick,expected]:rep.checksums) {
        live->step();
        audit(*live);
        AIVERSE_TEST_CHECK(live->tick()==tick && live->checksum()==expected);
        if (tick!=8 && tick!=13 && tick!=31) continue;
        // Recreate while the magnet, pin and resonator, or double and broken panel are live.
        const auto bytes=live->serialize();
        auto disk=start(rep,cow);
        AIVERSE_TEST_CHECK(disk->deserialize(bytes) && disk->checksum()==expected);
        AIVERSE_TEST_CHECK(!disk->deserialize(bytes.substr(0,bytes.size()/2)) && disk->checksum()==expected);
        SimSnapshot snap;
        live->saveState(snap);
        live->step();
        live->loadState(snap);
        AIVERSE_TEST_CHECK(live->checksum()==expected);
        live->step();
        audit(*live);
        AIVERSE_TEST_CHECK(live->checksum()==rep.checksums.at(tick).second);
        live=std::move(disk);
    }
    AIVERSE_TEST_CHECK(live->checksum()==rep.finalChecksum);
}
} // namespace

#include "mechanics520_host_checks.h"

int main(int argc,char** argv) {
    const bool requireCompiled = argc > 1 && std::string_view(argv[1]) == "--require-compiled";
    if (requireCompiled) {
        --argc;
        ++argv;
    }
    AIVERSE_TEST_CHECK(argc==2 || argc==3 || (!requireCompiled && argc==4 && std::string(argv[2])=="--priority"));
    Replay rep;
    rep.module="game";
    rep.rulesPath=std::string(argv[1])+"/rules.json";
    rep.mapPath=std::string(argv[1])+"/maps/workshop.json";
    rep.dataHash=hashGameData(rep.rulesPath,rep.mapPath);
    rep.seed=41;
    rep.inputDelay=0;
    rep.checksumInterval=1;
    const auto graph=lib::readAiPlanning(Json::parseFile(std::string(argv[1])+"/ai/workshop.json"));
    AIVERSE_TEST_CHECK(graph.definitions.size()==1);
    const auto& tree=graph.definitions.front();
    checkPriority(rep,tree,argc==4 ? argv[3] : "chronos_move");
    if (argc==4) return 0;
    checkAdmission(rep);
    Replay authored=rep;
    play(rep,false);
    checkCompiledHost(rep,requireCompiled);
    play(authored,true,&tree);
    AIVERSE_TEST_CHECK(authored.commands==rep.commands && authored.checksums==rep.checksums);
    std::cout<<"PASS Workshop AI graph, 19 offers and 160 matching ticks\n";
    Replay decoded;
    AIVERSE_TEST_CHECK(decoded.decode(rep.encode()) && decoded.playableHere());
    for (bool cow:{false,true}) {
        verifyHistoricalSaves(decoded,cow);
        verify(decoded,cow);
    }
    if (argc==3) AIVERSE_TEST_CHECK(rep.save(argv[2]));
    std::cout<<"PASS Workshop 19 cards, duplicate and denied commands, "<<rep.commands.size()
             <<" recorded, 3 active saves, full and COW, 160 checksums\n";
}
