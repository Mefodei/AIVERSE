// Compile with engine/sim/Simulation.cpp, Fixed.cpp, FixedMath.cpp,
// engine/data/Json.cpp and JsonCompose.cpp.
#include "engine/sim/SceneHierarchySystem.h"
#include "engine/render/SceneHierarchyRender.h"
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <memory>
using namespace aiverse;
static LocalTransform at(int x){
    LocalTransform value;
    value.position.x=Real::fromInt(x);
    return value;
}
class HierarchyModule {
public:
    std::shared_ptr<SceneHierarchy> hierarchy=std::make_shared<SceneHierarchy>();
    Entity root=kNullEntity,child=kNullEntity;
    std::string name() const {return "hierarchy-example";}
    void setup(Simulation& sim,const Json&,const Json&) {
        auto& w=sim.world();
        root=w.create();child=w.create();
        hierarchy->attach(w,root,at(10));
        hierarchy->attach(w,child,at(2));
        hierarchy->setParent(w,child,root);
        // Called after movement systems. This also registers an automatic
        // restore hook for SimSnapshot and successfully loaded binary states.
        installSceneHierarchy(sim,hierarchy);
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation& sim,Hasher& h) {
        auto* pos=sim.world().tryGetConst<WorldTransform>(child);
        AIVERSE_TEST_CHECK(pos);h.fx(pos->position.x);
    }
    int result(Simulation&) {return 0;}
};
int main(){
    auto module=std::make_unique<HierarchyModule>();
    auto* game=module.get();
    Simulation sim({1,20,0,true},std::move(module));
    sim.setAccessAudit(true);
    sim.setAccessDiscovery(true);
    sim.setup(Json::object(),Json::object());
    AIVERSE_TEST_CHECK(sim.systemCount()==1 && sim.systemDeclared(0));
    const auto& access=sim.systemAccess(0);
    AIVERSE_TEST_CHECK(access.reads.size()==2 && access.writes.size()==1 && access.structural);
    AIVERSE_TEST_CHECK(access.resourceReads.empty() && access.resourceWrites.empty());
    AIVERSE_TEST_CHECK(game->hierarchy->lastUpdated()==2);
    auto check=[&](int x) {
        const auto* world=sim.world().tryGetConst<WorldTransform>(game->child);
        AIVERSE_TEST_CHECK(world && world->position.x==Real::fromInt(x));
        auto matrix=render::hierarchyMatrix(*world);
        AIVERSE_TEST_CHECK(matrix.at(0,3)==float(x));
    };
    check(12);
    SimSnapshot before;
    sim.saveState(before);
    game->hierarchy->setLocal(sim.world(),game->root,at(20));
    sim.step();
    check(22);
    const auto& observed=sim.discoveredAccess().at("scene-hierarchy");
    AIVERSE_TEST_CHECK(observed.declared && observed.structural);
    AIVERSE_TEST_CHECK(observed.reads.size()==access.reads.size() && observed.writes==access.writes);
    for(auto id:observed.reads) AIVERSE_TEST_CHECK(SystemAccess::contains(access.reads,id));
    AIVERSE_TEST_CHECK(sim.accessViolations().empty());
    sim.loadState(before); // automatic hierarchy rebuild and recomputation
    check(12);
    AIVERSE_TEST_CHECK(game->hierarchy->lastUpdated()==2);
    sim.step();
    check(12);
    AIVERSE_TEST_CHECK(game->hierarchy->lastUpdated()==0);
    AIVERSE_TEST_CHECK(sim.accessViolations().empty());
    std::cout<<"PASS Simulation parent transforms, presentation matrix and snapshot restoration\n";
}
