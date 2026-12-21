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

void draw(const World& w,Canvas& c) {
    const auto ids = *w.resourceConst<Stage>();
    const auto& light = *w.tryGetConst<Lamp>(ids.light);
    const auto& screen = *w.tryGetConst<Screen>(ids.caster);
    const auto shape = shadow(light,screen);
    const auto px = [](Real value){return 400+53*float(value.toDouble());};
    const float l = px(light.position.x);
    const float x = px(w.tryGetConst<Walker>(ids.rider)->foot.x);
    const float a = px(shape[0].x), b = px(shape[1].x);
    const bool held = w.tryGetConst<Pin>(ids.rider)->owner.valid();
    const auto color = held ? coral : mint;
    // The side view aligns light, screen edges and the projected base.
    c.box(201,29,398,10,0x405778,5);
    for (int stop : {-1,1}) c.disc(400+stop*159,34,8,steel);
    c.box(l-18,22,36,26,steel,6);
    for (int i=0;i<=26;++i) {
        const float u = i/26.f;
        c.line(l,57,a+(b-a)*u,307,i==0 || i==26 ? amber : 0x524937,i==0 || i==26 ? 3 : 1.5f);
    }
    c.ring(l,57,33,0x73532b,3);
    c.disc(l,57,24,amber);
    c.disc(l,57,15,0xfff0c2);
    c.disc(l-4,52,6,white);
    c.label(l<400 ? 630 : 170,78,c.tr("Источник света","Light source"),amber,24);

    c.box(310,171,180,28,ink,8);
    c.box(317,171,166,19,steel,5);
    c.box(323,174,154,6,white,3);
    for (int stop : {-1,1}) c.disc(400+stop*70,183,4,ink);

    // Silhouette and leading edge of the walkable section.
    c.box(41,300,718,30,0x6a7599,8);
    c.box(41,300,718,7,0xb7bedb,4);
    c.box(a,295,b-a,35,0x1d1947,8);
    c.box(a,295,b-a,7,violet,3);
    for (int i=0;i<12;++i) c.line(a+9+25*i,324,a+19+25*i,309,0x544985,4);
    const float stride = held ? 0.f : float(std::sin(c.seconds*10))*8;
    c.line(x-6,270,x-10+stride,294,white,8);
    c.line(x+6,270,x+10-stride,294,white,8);
    c.line(x-15,247,x-21-stride,264,color,7);
    c.line(x+15,247,x+21+stride,264,color,7);
    c.box(x-15,239,30,35,color,8);
    c.box(x-8,248,16,8,ink,4);
    c.disc(x,224,20,ink);
    c.disc(x,224,17,white);
    c.box(x-13,217,26,13,ink,6);
    c.disc(x-6,223,3,color);
    c.disc(x+6,223,3,color);
    if (held) {
        c.box(x-29,266,58,8,coral,3);
        for (int d : {-1,1}) {
            c.line(x+25*d,270,x+33*d,294,coral,5);
            c.disc(x+33*d,294,7,coral);
        }
    }
    c.label((a+b)/2,365,held ? c.tr("Приколот","Pinned") : c.tr("Идёт по тени","Walking on shadow"),color,25);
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
