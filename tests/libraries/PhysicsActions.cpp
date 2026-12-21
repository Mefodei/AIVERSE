#include "aiverselib/mechanics/project/PhysicsActions.h"
#include "aiverselib/mechanics/project/ProjectMechanics.h"
#include "tests/AlwaysCheck.h"
#include <iostream>

namespace {
using namespace aiverse;
namespace m = lib::mechanics;
using namespace m::authoring;
constexpr std::string_view actions[]{"polaris_engage","polaris_release","resonance_drive",
                                     "resonance_stop","umbra_pin","umbra_release"};
enum Action { Engage,Release,Drive,Stop,Pin,Unpin };

struct Installer {
    static void setup(Simulation& sim, const Json&) {
        const auto bindings = readBindings(sim.world(),game::hostOf(sim).matchMap(),game::mapPlaced(sim.world()));
        installPhysics(sim,bindings);
        installPhysicsActions(sim,bindings);
        auto access = *sim.commandAccess();
        sim.setCommandAccess(access.include(physicsActionAccess()));
        AIVERSE_TEST_CHECK(sim.registerSharedCommandHandler(43000,[](Simulation& current,const Command& cmd) {
            AIVERSE_TEST_CHECK(cmd.param>=0 && uint64_t(cmd.param)<std::size(actions));
            AIVERSE_TEST_CHECK(physicsAction(current,actions[cmd.param],cmd));
        }));
    }
};
std::unique_ptr<Simulation> start() {
    std::vector<game::NativeDefinition> defs{{"physics_fixture",1,game::NativeSystem::installer<Installer>}};
    auto s = std::make_unique<Simulation>(SimConfig{41,20,0,true},std::make_unique<game::GameCore>(std::move(defs)));
    auto rules = Json::parse(R"({
        "victory":{"mode":"survive","seconds":300},"fogOfWar":{"mode":"none"},
        "ai":{"controller":"scripted"},"nativeModules":[{"id":"physics_fixture"}],
        "types":{"runner":{"health":{"max":100},"move":{"speed":4,"radius":0.25}},
                 "stand":{"health":{"max":100}}}
    })");
    auto map = Json::parse(R"({
        "size":[24,16],
        "players":[{"controller":"human","start":[4,4],"team":1},
                   {"controller":"computer","start":[19,12],"team":2}],
        "entities":[
            {"type":"stand","owner":1,"pos":[4,8],"components":{
              "Polaris":{"radiusCm":600},"Resonance":{"naturalHz":160},
              "Umbra":{"lightXcm":75,"halfWidthCm":500}}},
            {"type":"runner","owner":1,"pos":[4,4],"components":{"Polaris":{"pole":-1,"radiusCm":600}}},
            {"type":"runner","owner":2,"pos":[5,7],"components":{"Polaris":{"pole":-1,"radiusCm":600}}},
            {"type":"runner","owner":1,"pos":[20,14],"components":{"Polaris":{"radiusCm":600}}}
        ]
    })");
    s->setup(rules,map);
    s->setAccessAudit(true);
    return s;
}
Command command(Simulation& sim, Action action, Entity target={}, int hz=0) {
    Command c;
    c.player = 1;
    c.type = 43000;
    c.param = action;
    c.tick = sim.tick();
    c.units = {game::mapPlaced(sim.world())[0]};
    c.target = target;
    if (hz) c.args.push_back(hz);
    return c;
}
void checkAccess(const Simulation& sim) {
    for (const auto& error : sim.accessViolations()) std::cerr << error.system << " " << error.typeName() << "\n";
    AIVERSE_TEST_CHECK(sim.accessViolations().empty());
}
void send(Simulation& sim, Action action, Entity target={}, int hz=0) {
    sim.submit(command(sim,action,target,hz));
    sim.step();
    checkAccess(sim);
}
void compare(Simulation& first,int ticks) {
    const auto bytes = first.serialize();
    auto second = start();
    AIVERSE_TEST_CHECK(!bytes.empty() && second->deserialize(bytes));
    AIVERSE_TEST_CHECK(second->checksum()==first.checksum());
    for (int i=0;i<ticks;++i) {
        first.step();
        second->step();
        AIVERSE_TEST_CHECK(second->checksum()==first.checksum());
    }
    checkAccess(first);
    checkAccess(*second);
}
void magnetic() {
    auto s = start();
    auto& w = s->world();
    const auto ids = game::mapPlaced(w);
    const auto source = ids[0], target = ids[1];
    const auto before = s->checksum();
    for (auto e : {source,ids[2],ids[3]}) {
        AIVERSE_TEST_CHECK(!physicsAction(*s,actions[Engage],command(*s,Engage,e)));
        AIVERSE_TEST_CHECK(!physicsAction(*s,actions[Pin],command(*s,Pin,e)));
    }
    AIVERSE_TEST_CHECK(!physicsAction(*s,actions[Drive],command(*s,Drive,{},20001)));
    AIVERSE_TEST_CHECK(before==s->checksum());
    const auto z = [&]{ return w.get<Transform>(target).pos.z; };
    const Real initial = z();
    send(*s,Engage,target);
    AIVERSE_TEST_CHECK(w.get<MagnetGrip>(source).target==target && z()>initial);
    AIVERSE_TEST_CHECK(!physicsAction(*s,actions[Pin],command(*s,Pin,target)));
    compare(*s,22);
    AIVERSE_TEST_CHECK(w.get<MagnetGrip>(source).held);
    const auto held = z();
    compare(*s,3);
    AIVERSE_TEST_CHECK(z()==held);
    send(*s,Release);
    AIVERSE_TEST_CHECK(!w.get<MagnetGrip>(source).target.valid());
    send(*s,Engage,target);
    send(*s,Drive,{},160);
    compare(*s,5);
    AIVERSE_TEST_CHECK(w.get<ResonanceDrive>(source).rises==1);
    AIVERSE_TEST_CHECK(w.get<m::polaris::Magnet>(source).pole==m::polaris::Pole::South);
    AIVERSE_TEST_CHECK(!w.get<MagnetGrip>(source).held && z()<held);
    send(*s,Release);
    const auto released = z();
    compare(*s,6);
    AIVERSE_TEST_CHECK(z()==released && w.get<ResonanceDrive>(source).rises==1);
    send(*s,Stop);
    compare(*s,50);
    AIVERSE_TEST_CHECK(w.get<ResonanceDrive>(source).level==0_fx);
    send(*s,Drive,{},100);
    compare(*s,5);
    AIVERSE_TEST_CHECK(w.get<ResonanceDrive>(source).rises==1);
    send(*s,Drive,{},160);
    compare(*s,4);
    AIVERSE_TEST_CHECK(w.get<ResonanceDrive>(source).rises==2);
}
void shadow() {
    auto s = start();
    auto& w = s->world();
    const auto ids = game::mapPlaced(w);
    const auto source = ids[0], target = ids[1];
    const auto position = w.get<Transform>(target).pos;
    send(*s,Pin,target);
    AIVERSE_TEST_CHECK(w.get<ShadowHold>(source).target==target);
    AIVERSE_TEST_CHECK(!physicsAction(*s,actions[Engage],command(*s,Engage,target)));
    Command walk;
    walk.player = 1;
    walk.type = game::kCmdMove;
    walk.point = {10_fx,{},4_fx};
    walk.units = {target};
    s->submit(walk);
    s->step();
    compare(*s,8);
    AIVERSE_TEST_CHECK(w.get<Transform>(target).pos==position);
    send(*s,Unpin);
    compare(*s,2);
    AIVERSE_TEST_CHECK(w.get<Transform>(target).pos.x>position.x);
    send(*s,Pin,target);
    w.get<m::umbra::Projection>(source).source.x = 100_fx;
    s->step();
    AIVERSE_TEST_CHECK(!w.get<ShadowHold>(source).target.valid());
    checkAccess(*s);
}
void ownership() {
    auto s = start();
    auto& w = s->world();
    const auto ids = game::mapPlaced(w);
    const auto source = ids[0], target = ids[1];
    send(*s,Engage,target);
    const auto before = w.get<Transform>(target).pos;
    game::hostOf(*s).setUnitOwner(*s,target,2);
    s->step();
    AIVERSE_TEST_CHECK(!w.get<MagnetGrip>(source).target.valid());
    AIVERSE_TEST_CHECK(w.get<Transform>(target).pos==before);
    AIVERSE_TEST_CHECK(!physicsAction(*s,actions[Engage],command(*s,Engage,target)));
    checkAccess(*s);
}
void deletion() {
    auto s = start();
    auto& w = s->world();
    const auto ids = game::mapPlaced(w);
    const auto source = ids[0], target = ids[1];
    send(*s,Engage,target);
    w.destroy(target);
    const auto other = w.create();
    AIVERSE_TEST_CHECK(other.index==target.index && other!=target);
    s->step();
    AIVERSE_TEST_CHECK(!w.get<MagnetGrip>(source).target.valid());
    AIVERSE_TEST_CHECK(!physicsAction(*s,actions[Pin],command(*s,Pin,target)));
    checkAccess(*s);
}
}
int main() {
    magnetic();
    shadow();
    deletion();
    ownership();
    std::cout << "PASS GameCore magnetic movement, grip, threshold reversal, pin, queued order, "
                 "release, generation checks and active save replay\n";
}
