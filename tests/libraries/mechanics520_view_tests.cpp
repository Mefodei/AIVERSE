#include <aiverselib/mechanics/project/ProjectMechanics.h>
#include "engine/view/game/ScenePoseLift.h"
#include "engine/game/GameState.h"
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <map>

namespace {
using namespace aiverse;
using namespace lib::mechanics::authoring;
std::unique_ptr<Simulation> start(const std::string& root) {
    std::vector<game::NativeDefinition> defs{{"project_mechanics",1,createProjectMechanics}};
    auto sim = std::make_unique<Simulation>(SimConfig{41,20,0,true},
                                           std::make_unique<game::GameCore>(std::move(defs)));
    sim->setup(Json::parseFile(root+"/rules.json"),Json::parseFile(root+"/maps/workshop.json"));
    sim->setAccessAudit(true);
    return sim;
}
using Counts = std::map<std::string,int>;
Counts inspect(Simulation& sim,uint8_t viewer) {
    const auto checksum=sim.checksum();
    const auto bytes=sim.serialize();
    game::GameScene scene;
    game::sceneFromSim(sim,scene,0.5f,viewer);
    Counts counts;
    const auto& rules=game::hostOf(sim).rules();
    for (const char* id : {"seam_view","seam_closed_view","panel_view","board_view","echo_view","nexus_view",
             "oath_view","interview_view","glyph_view","pull_view","north_view","south_view","resonance_view","umbra_view"}) {
        const int type=rules.findType(id);
        AIVERSE_TEST_CHECK(type>=0);
        for (const auto& obj:scene.objects) if (obj.type==type) {
            AIVERSE_TEST_CHECK(obj.visible && obj.owner==0);
            ++counts[id];
        }
    }
    AIVERSE_TEST_CHECK(sim.checksum()==checksum && sim.serialize()==bytes);
    AIVERSE_TEST_CHECK(!sim.world().resourceConst<game::NativeStore>());
    return counts;
}
} // namespace

int aiverseMain(int argc,char** argv) {
    AIVERSE_TEST_CHECK(argc==2);
    auto owner=start(argv[1]);
    auto& sim=*owner;
    sim.step();
    auto ids=game::mapPlaced(sim.world());
    const auto runner=ids.at(0), witness=ids.at(1), stand=ids.at(2), panel=ids.at(3), gate=ids.at(5);
    game::SceneObject reused;
    reused.poseY=3.f;
    AIVERSE_TEST_CHECK(game::scenePoseLift(reused,0.f,true,0.f)==3.f);
    reused.poseY=0.f;
    AIVERSE_TEST_CHECK(game::scenePoseLift(reused,0.f,true,3.f)==0.f);
    reused.entity=runner;
    AIVERSE_TEST_CHECK(game::scenePoseLift(reused,1.f,true,3.f)==3.f);
    auto before=inspect(sim,1);
    AIVERSE_TEST_CHECK(before["nexus_view"]==7 && before["oath_view"]==1 && before["seam_view"]==6);
    AIVERSE_TEST_CHECK(before["panel_view"]==1 && before["board_view"]==1);
    AIVERSE_TEST_CHECK(before["north_view"]==1 && before["south_view"]==2);
    AIVERSE_TEST_CHECK(!before["glyph_view"] && !before["interview_view"] && !before["pull_view"]);
    uint32_t seq=0;
    auto issue=[&](Entity source,const char* id,std::vector<int64_t> args={}) {
        Command cmd;
        cmd.player=1;
        cmd.type=game::kCmdScript;
        cmd.param=game::scriptCommandIndex(game::scriptCommands(sim.world()),id);
        AIVERSE_TEST_CHECK(cmd.param>=0);
        cmd.tick=sim.tick();
        cmd.seq=++seq;
        cmd.units={source};
        cmd.args=std::move(args);
        sim.submit(cmd);
        sim.step();
        const auto& cursor=sim.world().get<ActionCursor>(sim.playerEntity(1));
        AIVERSE_TEST_CHECK(cursor.accepted && cursor.sequence==seq && cursor.tick==cmd.tick);
    };
    issue(runner,"oath_equip");
    issue(runner,"forensics_interview",{int64_t(witness.packed())});
    issue(runner,"glyph_learn",{int64_t(gate.packed())});
    issue(panel,"fold_toggle");
    issue(panel,"palimpsest_break");
    issue(stand,"polaris_engage",{int64_t(runner.packed())});
    AIVERSE_TEST_CHECK(inspect(sim,1)["pull_view"]==7);
    issue(stand,"polaris_release");
    issue(stand,"resonance_drive",{160});
    issue(stand,"umbra_pin",{int64_t(runner.packed())});
    auto active=inspect(sim,1);
    AIVERSE_TEST_CHECK(!active.contains("pull_view") && active["resonance_view"]==1 && active["umbra_view"]==1);
    AIVERSE_TEST_CHECK(active["interview_view"]==1 && active["glyph_view"]==1 && active["seam_closed_view"]==8);
    AIVERSE_TEST_CHECK(!active.contains("panel_view") && !active.contains("oath_view") && !active.contains("seam_view"));
    AIVERSE_TEST_CHECK(inspect(sim,0).empty() && inspect(sim,2).empty());
    auto& cells=game::sideOf<game::SideVision>(sim.world(),1).cells;
    const auto visible=cells;
    std::fill(cells.begin(),cells.end(),1);
    game::GameScene fog;
    game::sceneFromSim(sim,fog,0.5f,1);
    int masked=0;
    for (const auto& obj:fog.objects) if (obj.type==game::hostOf(sim).rules().findType("seam_closed_view")) {
        AIVERSE_TEST_CHECK(!obj.visible);
        ++masked;
    }
    AIVERSE_TEST_CHECK(masked==8);
    cells=visible;
    auto restored=start(argv[1]);
    AIVERSE_TEST_CHECK(restored->deserialize(sim.serialize()));
    AIVERSE_TEST_CHECK(inspect(*restored,1)==active);
    issue(stand,"umbra_release");
    issue(stand,"resonance_stop");
    auto released=inspect(sim,1);
    AIVERSE_TEST_CHECK(!released["pull_view"] && !released["umbra_view"]);
    // The resonator can still be ringing after Stop.
    const auto& decay=sim.world().get<ResonanceDrive>(stand);
    AIVERSE_TEST_CHECK(!decay.player && released["resonance_view"]==int(decay.level>Real{}));
    sim.world().get<PlayerInfo>(sim.playerEntity(1)).alive=false;
    AIVERSE_TEST_CHECK(inspect(sim,1).empty());
    AIVERSE_TEST_CHECK(sim.accessViolations().empty());
    std::cout<<"Workshop GameView: viewer isolation, read-only projection, commands and restored markers OK\n";
    return 0;
}
