#include <aiverselib/mechanics/project/ProjectMechanics.h>
#include <aiverselib/mechanics/project/TimeView.h>
#include "tests/AlwaysCheck.h"
#include <iostream>

namespace {
using namespace aiverse;
using namespace aiverse::lib::mechanics;
using namespace aiverse::lib::mechanics::authoring;
using Body = game::NativeModule::Body;
constexpr const char* names[]{"echo_view","panel_view","board_view","seam_view","seam_closed_view"};

std::unique_ptr<Simulation> start(const std::string& root, bool prototypes = true) {
    auto rules = Json::parseFile(root+"/rules.json");
    auto& types = rules.member("types");
    for (const auto* name : names) {
        if (!prototypes) types.erase(name);
        else if (!types.has(name)) types.set(name,Json::parse(R"({"health":{"max":1}})"));
    }
    std::vector<game::NativeDefinition> defs{{"project_mechanics",1,createProjectMechanics}};
    auto sim = std::make_unique<Simulation>(SimConfig{41,20,0,true},
                                           std::make_unique<game::GameCore>(std::move(defs)));
    sim->setup(rules,Json::parseFile(root+"/maps/workshop.json"));
    sim->setAccessAudit(true);
    return sim;
}
void issue(Simulation& sim, Entity e, const char* id, std::vector<int64_t> args={}) {
    Command cmd;
    cmd.player=1;
    cmd.type=game::kCmdScript;
    cmd.param=game::scriptCommandIndex(game::scriptCommands(sim.world()),id);
    AIVERSE_TEST_CHECK(cmd.param>=0);
    cmd.tick=sim.tick();
    cmd.units={e};
    cmd.args=std::move(args);
    sim.submit(cmd);
    sim.step();
}
std::vector<Body> view(Simulation& sim, uint8_t player=1) {
    std::vector<Body> out;
    appendTimeView(game::hostOf(sim),sim.world(),player,out);
    return out;
}
bool same(const Body& a, const Body& b) {
    return a.type == b.type && a.pos == b.pos && a.facing == b.facing && a.moving == b.moving &&
           a.posed == b.posed && a.hasY == b.hasY && a.rotX == b.rotX && a.rotZ == b.rotZ &&
           std::equal(a.scale,a.scale+3,b.scale);
}
void limit(Simulation& sim) {
    auto& w=sim.world();
    for (size_t i=0; i<timeViewBodyLimit+2; ++i) {
        const auto e=w.create();
        w.add<Owner>(e,Owner{1});
        w.add<Transform>(e);
        w.add<game::Unit>(e).hp=1_fx;
        w.add<ParallaxPolicy>(e);
        auto& prop=w.add<CarryableDef>(e);
        prop.id=int64_t(i)+100;
        prop.collider=1;
        w.add<CarryObjectPose>(e,CarryObjectPose{prop.id,{}});
    }
    std::vector<Body> output(1);
    output[0].type=UINT16_MAX;
    appendTimeView(game::hostOf(sim),w,1,output);
    AIVERSE_TEST_CHECK(output.size()==timeViewBodyLimit+1 && output[0].type==UINT16_MAX);
}
} // namespace

int main(int argc, char** argv) {
    AIVERSE_TEST_CHECK(argc==2);
    auto absent=start(argv[1],false);
    AIVERSE_TEST_CHECK(view(*absent).empty());
    auto sim=start(argv[1]);
    auto& w=sim->world();
    const auto ids=game::mapPlaced(w);
    const auto runner=ids.at(0), stand=ids.at(3);
    const auto& rules=game::hostOf(*sim).rules();
    const int echo=rules.findType(names[0]), panel=rules.findType(names[1]),
        board=rules.findType(names[2]), gate=rules.findType(names[3]), shut=rules.findType(names[4]);
    const auto before=sim->serialize();
    const auto initial=view(*sim);
    AIVERSE_TEST_CHECK(initial.size()==8 && view(*sim,0).empty() && view(*sim,2).empty());
    AIVERSE_TEST_CHECK(view(*sim,255).empty() && !before.empty() && before==sim->serialize());
    const auto half=Real::fromRatio(1,2);
    const Vec3 piece{7_fx+half,{},8_fx+half}, near{11_fx,{},8_fx}, far{15_fx,{},8_fx};
    AIVERSE_TEST_CHECK(initial[0].type==panel && initial[0].pos==piece);
    AIVERSE_TEST_CHECK(initial[1].type==board && initial[1].pos==near && initial[1].scale[2]==2.f);
    AIVERSE_TEST_CHECK(initial[1].scale[1]==0.5f && initial[1].scale[0]==1.f);
    for (size_t i=2;i<initial.size();++i)
        AIVERSE_TEST_CHECK(initial[i].type==gate && initial[i].posed && initial[i].hasY);
    AIVERSE_TEST_CHECK(initial[4].pos.x==7_fx && initial[4].pos.y==3_fx && initial[4].scale[0]>2.f);
    AIVERSE_TEST_CHECK(initial[7].pos.x==19_fx && initial[7].pos.z==8_fx && initial[7].scale[2]>2.f);
    auto& unit=w.get<game::Unit>(stand);
    const auto flags=unit.flags;
    unit.flags |= game::kUnitHidden;
    AIVERSE_TEST_CHECK(view(*sim).empty());
    unit.flags=flags;
    w.get<Owner>(stand).player=2;
    AIVERSE_TEST_CHECK(view(*sim).empty() && view(*sim,2).size()==8);
    w.get<Owner>(stand).player=1;

    issue(*sim,runner,"chronos_move",{q16(5_fx),q16(4_fx)});
    issue(*sim,stand,"palimpsest_break");
    issue(*sim,stand,"parallax_far");
    issue(*sim,stand,"fold_toggle");
    for (int i=0;i<10;++i) sim->step();
    issue(*sim,runner,"chronos_echo");
    const auto active=view(*sim);
    AIVERSE_TEST_CHECK(active.size()==10 && active[0].type==echo && active[0].moving);
    AIVERSE_TEST_CHECK(active[0].pos.x>4_fx && active[0].facing.x>Real{});
    AIVERSE_TEST_CHECK(active[1].type==board && active[1].pos==far);
    AIVERSE_TEST_CHECK(active[1].scale[0]==2.f && active[1].scale[1]==1.f && active[1].scale[2]==4.f);
    for (size_t i=2;i<active.size();++i) AIVERSE_TEST_CHECK(active[i].type==shut);
    AIVERSE_TEST_CHECK(view(*sim,2).empty());
    w.get<Owner>(runner).player=2;
    AIVERSE_TEST_CHECK(view(*sim).size()==9 && view(*sim,2).empty());
    w.get<Owner>(runner).player=1;
    const auto bytes=sim->serialize();
    auto restored=start(argv[1]);
    AIVERSE_TEST_CHECK(!bytes.empty() && restored->deserialize(bytes));
    const auto reloaded=view(*restored);
    AIVERSE_TEST_CHECK(std::equal(active.begin(),active.end(),reloaded.begin(),reloaded.end(),same));
    for (auto* run : {sim.get(),restored.get()}) {
        issue(*run,stand,"palimpsest_restore");
        AIVERSE_TEST_CHECK(view(*run).front().pos.x>active[0].pos.x);
        issue(*run,stand,"parallax_near");
        issue(*run,stand,"fold_toggle");
        for (int i=0;i<20;++i) run->step();
        const auto final=view(*run);
        AIVERSE_TEST_CHECK(std::equal(initial.begin(),initial.end(),final.begin(),final.end(),same));
        AIVERSE_TEST_CHECK(run->accessViolations().empty());
    }
    AIVERSE_TEST_CHECK(sim->checksum()==restored->checksum());
    limit(*restored);
    std::cout << "Time view passed authorized projection, game commands, active restore, cleanup and cap\n";
}
