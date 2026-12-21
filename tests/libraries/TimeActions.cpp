#include <aiverselib/mechanics/project/ProjectMechanics.h>
#include <aiverselib/mechanics/project/TimeActions.h>
#include "tests/AlwaysCheck.h"
#include <iostream>

using namespace aiverse;
using namespace aiverse::lib::mechanics;
using namespace aiverse::lib::mechanics::authoring;

namespace {
constexpr uint16_t actionType = 45800;
constexpr std::string_view names[]{"chronos_move", "chronos_echo", "palimpsest_break",
    "palimpsest_restore", "parallax_far", "parallax_near", "fold_toggle", "fold_cross"};

struct Fixture {
    static void setup(Simulation& sim, const Json&) {
        const auto bindings = readBindings(sim.world(),game::hostOf(sim).matchMap(),game::mapPlaced(sim.world()));
        installTime(sim,bindings);
        installTimeActions(sim,bindings);
        auto access = timeActionAccess();
        if (sim.commandAccess()) access.include(*sim.commandAccess());
        sim.setCommandAccess(std::move(access));
        const auto ok = sim.registerSharedCommandHandler(actionType,[](Simulation& current,const Command& cmd) {
            AIVERSE_TEST_CHECK(cmd.param>=0 && size_t(cmd.param)<std::size(names));
            (void)timeAction(current,names[cmd.param],cmd);
        });
        AIVERSE_TEST_CHECK(ok);
    }
};
std::unique_ptr<Simulation> start(const std::string& root) {
    std::vector<game::NativeDefinition> defs{{"project_mechanics",1,game::NativeSystem::installer<Fixture>}};
    auto sim = std::make_unique<Simulation>(SimConfig{41,20,0,true},
        std::make_unique<game::GameCore>(std::move(defs)));
    sim->setup(Json::parseFile(root+"/rules.json"),Json::parseFile(root+"/maps/workshop.json"));
    sim->setAccessAudit(true);
    return sim;
}
void issue(Simulation& sim, Entity e, int action, Entity target = {}, Vec3 point = {}) {
    Command cmd;
    cmd.player=1;
    cmd.type=actionType;
    cmd.param=action;
    cmd.point=point;
    cmd.target=target;
    cmd.units={e};
    sim.submit(cmd);
    sim.step();
}
}

int main(int argc, char** argv) {
    const std::string root = argc>1 ? argv[1] : "examples/native/mechanics520";
    auto live = start(root);
    auto& w = live->world();
    const auto placed = game::mapPlaced(w);
    const auto runner = placed.at(0), walker = placed.at(1), mount = placed.at(3);
    const auto startPoint = w.get<Transform>(runner).pos;
    const auto walkPoint = w.get<Transform>(walker).pos;
    issue(*live,runner,0,{}, {50_fx,{},4_fx});
    AIVERSE_TEST_CHECK(!w.has<ChronosClip>(runner));
    issue(*live,runner,0,{}, {5_fx,{},4_fx});
    issue(*live,mount,2);
    AIVERSE_TEST_CHECK(w.get<StructureState>(mount).pieces.empty());
    issue(*live,mount,4);
    AIVERSE_TEST_CHECK(w.get<CarryableDef>(mount).half.x == 2_fx);
    issue(*live,mount,6);
    issue(*live,walker,7,mount);
    AIVERSE_TEST_CHECK(w.get<Transform>(walker).pos == walkPoint);
    AIVERSE_TEST_CHECK(!w.has<FoldBudget>(walker));
    issue(*live,walker,7,placed.at(4));
    AIVERSE_TEST_CHECK(w.get<Transform>(walker).pos == walkPoint);
    for (int i=0; i<10; ++i) live->step();
    AIVERSE_TEST_CHECK(w.get<Transform>(runner).pos.x > startPoint.x);
    issue(*live,runner,1);
    Entity echo{};
    w.eachExistingConst<TimeDouble>([&](Entity e,const TimeDouble&){echo = e;});
    AIVERSE_TEST_CHECK(w.alive(echo) && w.get<Transform>(echo).pos.x > startPoint.x);
    const auto bytes = live->serialize();
    auto restored = start(root);
    AIVERSE_TEST_CHECK(!bytes.empty() && restored->deserialize(bytes));
    AIVERSE_TEST_CHECK(restored->checksum() == live->checksum());
    for (auto* run : {live.get(),restored.get()}) {
        auto& world = run->world();
        AIVERSE_TEST_CHECK(world.get<TimeClaim>(mount).debris>0);
        AIVERSE_TEST_CHECK(world.get<CarryObjectPose>(mount).position.z == 8_fx);
        AIVERSE_TEST_CHECK(!mapFoldPoint(world.get<FoldPair>(mount).gates,1,{}));
        const auto x = world.get<Transform>(echo).pos.x;
        world.get<Owner>(mount).player = 2;
        issue(*run,mount,3);
        AIVERSE_TEST_CHECK(world.has<TimeClaim>(mount));
        world.get<Owner>(mount).player = 1;
        issue(*run,mount,3);
        AIVERSE_TEST_CHECK(world.get<StructureState>(mount).pieces.at(1).health == 80);
        AIVERSE_TEST_CHECK(!world.has<TimeClaim>(mount) && world.get<StructureState>(mount).debris.empty());
        issue(*run,mount,5);
        AIVERSE_TEST_CHECK(world.get<CarryableDef>(mount).half.x == 1_fx);
        AIVERSE_TEST_CHECK(world.get<Transform>(echo).pos.x > x);
        issue(*run,mount,6);
        world.get<Owner>(mount).player = 2;
        issue(*run,walker,7,mount);
        AIVERSE_TEST_CHECK(!world.has<FoldBudget>(walker) && world.get<Transform>(walker).pos == walkPoint);
        world.get<Owner>(mount).player = 1;
        issue(*run,walker,7,mount);
        AIVERSE_TEST_CHECK(world.get<Transform>(walker).pos.x > 19_fx);
        AIVERSE_TEST_CHECK(world.get<FoldBudget>(walker).used == 1);
        issue(*run,walker,7,mount);
        AIVERSE_TEST_CHECK(world.get<Transform>(walker).pos.x == 7_fx);
        AIVERSE_TEST_CHECK(world.get<Transform>(walker).pos.z == 7_fx);
        for (int i=0; i<24; ++i) run->step();
        AIVERSE_TEST_CHECK(!world.alive(echo));
        AIVERSE_TEST_CHECK(run->accessViolations().empty());
    }
    AIVERSE_TEST_CHECK(restored->checksum()==live->checksum());
    std::cout << "Time actions passed GameCore orders, active restore, crossing and cleanup\n";
}
