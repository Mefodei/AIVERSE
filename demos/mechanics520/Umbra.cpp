#include "Lab.h"
#include "engine/mechanics/UmbraSupport.h"
#include <cmath>

namespace lab {
namespace {
using namespace lib::mechanics;
using namespace lib::mechanics::umbra;

struct Stage { Entity light{}, caster{}, rider{}; };
struct Lamp { Vec3 position{-3_fx,8_fx,{}}; bool right = false; };
struct Screen { std::array<Vec3,3> vertices; };
struct Walker { Vec2 foot{3_fx,-1_fx}; bool toggle = false; };

Contour shadow(const Lamp& lamp, const Screen& screen) {
    // The light rail is horizontal and the screen stays halfway to the fixed floor.
    return *project(Projection{lamp.position,screen.vertices,{}});
}
Real centre(const Contour& s) { return (s[0].x+s[1].x)/2_fx; }

void setup(Simulation& sim) {
    auto& w = sim.world();
    const auto ids = w.setResource<Stage>(Stage{w.create(),w.create(),w.create()});
    w.add<Lamp>(ids.light);
    const auto edge = Real::fromRatio(3,2);
    w.add<Screen>(ids.caster,Screen{{{{-edge,4_fx,-1_fx},{edge,4_fx,-1_fx},{{},4_fx,2_fx}}}});
    w.add<Walker>(ids.rider);
    w.add<Pin>(ids.rider);
    w.add<LocomotionStateComponent>(ids.rider);
    w.add<LocomotionOutputComponent>(ids.rider);
    w.add<LocomotionInputComponent>(ids.rider).value.wish.x = 1_fx;
    w.add<LocomotionParametersComponent>(ids.rider).value.groundSpeed = 2_fx;
    sim.setCommandAccess(SystemAccess::named("commands").readResource<Stage>().write<Lamp,Walker>());
    sim.addSystem(SystemAccess::named("lab.umbra.walk").include(riderAccess())
        .readResource<Stage>().read<Screen>().write<Lamp,Walker>().stage("movement"), [](Simulation& s) {
        auto& world = s.world();
        const auto stage = *world.resourceConst<Stage>();
        auto& lamp = world.get<Lamp>(stage.light);
        const auto& screen = *world.tryGetConst<Screen>(stage.caster);
        const auto before = shadow(lamp,screen);
        moveTowards(lamp.position,{lamp.right ? 3_fx : -3_fx,8_fx,{}},8_fx*s.dt());
        const auto after = shadow(lamp,screen);
        auto& walker = world.get<Walker>(stage.rider);
        const Layer layer{stage.caster,stage.light,{before,after,walker.foot,Real::fromRatio(1,5)},0_fx,true};
        auto& wish = world.get<LocomotionInputComponent>(stage.rider).value.wish.x;
        const Real offset = walker.foot.x-centre(before);
        if (fxAbs(offset) >= Real::fromRatio(3,2)) wish = offset > 0_fx ? -1_fx : 1_fx;
        const bool held = world.tryGetConst<Pin>(stage.rider)->owner.valid();
        SupportFrame frame{s.tick(),{},{},false,walker.toggle && !held,walker.toggle && held,{&layer,1}};
        walker.toggle = false;
        // The lab track has no obstructions between the end stops.
        const bool accepted = stepRider(world,stage.rider,s.tick(),s.dt(),frame,[&](Vec3 delta) {
            const auto next = walker.foot+delta.xz();
            if (fxAbs(next.x) > 6_fx) return false;
            walker.foot = next;
            return true;
        });
        if (accepted)
            walker.foot += world.tryGetConst<LocomotionOutputComponent>(stage.rider)->value.velocity.xz()*s.dt();
    });
}

void act(Simulation& sim,int action) {
    auto& w = sim.world();
    const auto ids = *w.resourceConst<Stage>();
    if (action == 0) {
        auto& right = w.get<Lamp>(ids.light).right;
        right = !right;
    } else {
        auto& pin = w.get<Walker>(ids.rider).toggle;
        pin = !pin;
    }
}

std::string status(const World& world,bool ru) {
    const auto ids = *world.resourceConst<Stage>();
    const bool west = world.tryGetConst<Lamp>(ids.light)->right;
    const bool held = world.tryGetConst<Pin>(ids.rider)->owner.valid();
    const bool settled = world.tryGetConst<Lamp>(ids.light)->position.x == (west ? 3_fx : -3_fx);
    const auto side = west ? (ru ? "Тень слева" : "Shadow left") : (ru ? "Тень справа" : "Shadow right");
    const auto travel = west ? (ru ? "Тень движется влево" : "Shadow moving left")
                              : (ru ? "Тень движется вправо" : "Shadow moving right");
    return std::string(settled ? side : travel)
        + (held ? (ru ? " · Приколот" : " · Pinned") : (ru ? " · Идёт" : " · Walking"));
}

void draw(const World& w,Set& s) {
    const auto ids = *w.resourceConst<Stage>();
    const auto& light = *w.tryGetConst<Lamp>(ids.light);
    const auto& screen = *w.tryGetConst<Screen>(ids.caster);
    const auto shape = shadow(light,screen);
    const auto& walker = *w.tryGetConst<Walker>(ids.rider);
    const bool held = w.tryGetConst<Pin>(ids.rider)->owner.valid();
    const auto at = [](Vec3 p) {return float3{num(p.x),num(p.y)*.72f,num(p.z)};};
    const float3 lamp = at(light.position);
    // The lamp runs on a rail over the plate that casts the shadow.
    for (float x : {-4.6f,4.6f}) s.rod({x,0,-3.4f},{x,6.3f,-3.4f},.1f,slate);
    s.rod({-4.6f,6.3f,-3.4f},{4.6f,6.3f,-3.4f},.08f,{steel,0,1,.7f});
    s.rod({lamp.x,6.3f,-3.4f},{lamp.x,6.05f,0},.06f,{steel,0,1,.7f});
    s.cone({lamp.x,5.72f,0},{lamp.x,6.35f,0},.42f,ink);
    s.ball(lamp,.27f,{0xffedb0,1});
    std::array<float3,3> plate,ground;
    for (size_t i = 0; i < 3; ++i) {
        plate[i] = at(screen.vertices[i]);
        ground[i] = {num(shape[i].x),.09f,num(shape[i].y)};
    }
    s.wedge(plate[0],plate[1],plate[2],.12f,{steel,0,.97f,.7f}); // the lamp makes its shadow, not the sun
    for (size_t i = 0; i < 3; ++i) {
        s.rod(plate[i],{plate[i].x,6.3f,-3.4f},.012f,white); // wires
        s.rod(lamp,ground[i],.02f,{amber,.8f,.55f});
        s.rod(ground[i],ground[(i+1)%3],.05f,{violet,.8f});
    }
    // The shadow is a floor that carries the walker over water.
    s.box({0,.02f,1},{13.4f,.05f,7.2f},{0x2f6f98,.05f,1,.9f});
    for (float x : {-6.4f,6.4f}) s.box({x,.05f,1},{.7f,.12f,7.2f},stone);
    s.wedge(ground[0],ground[1],ground[2],.05f,{0x3a3270,.15f});
    const float x = num(walker.foot.x), z = num(walker.foot.y);
    const bool right = w.tryGetConst<LocomotionInputComponent>(ids.rider)->value.wish.x > 0_fx;
    s.robot({x,.09f,z},held ? 0 : right ? demo::kPi/2 : -demo::kPi/2,held ? coral : mint,held ? 0 : float(s.seconds)*9,.95f);
    if (held) for (float a : {.8f,2.3f,3.9f,5.5f}) {
        const float3 pin{x+.6f*std::cos(a),.09f,z+.6f*std::sin(a)};
        s.cone({pin.x,.55f,pin.z},pin,.07f,{white,.1f,1,.8f});
        s.ball({pin.x,.6f,pin.z},.12f,{coral,.7f});
    }
}
} // namespace

const Exhibit umbra{
    "umbra", {"Мост из тени","Shadow bridge"},
    {"Сдвиньте свет. Приколите тень путника и переместите его вместе с мостом.",
     "Move the light. Pin the walker to the shadow and carry them across on the bridge."},
    {"Сдвинуть свет","Move light"}, {"Приколоть / отпустить","Pin / release"},
    setup,act,status,draw
};
} // namespace lab
