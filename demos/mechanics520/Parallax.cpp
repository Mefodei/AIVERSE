#include "Lab.h"
#include <aiverselib/mechanics/Parallax.h>

namespace lab {
namespace {
using namespace lib::mechanics;
struct Gap {
    world::SpatialWorld space{};
    nav::NavLink route{19};
    bool denied = false;
    bool spans() const {
        return route.enabled && route.from.x <= -2_fx && route.to.x >= 2_fx &&
               route.from.z == 8_fx && route.to.z == 8_fx;
    }
};
void setup(Simulation& sim) {
    auto& w = sim.world();
    const auto plank = w.create();
    auto& gap = w.add<Gap>(plank);
    auto& prop = w.add<CarryableDef>(plank);
    prop.id = 1;
    prop.collider = 11;
    prop.half = {1_fx, Real::fromRatio(1,4), Real::fromRatio(1,2)};
    const auto& pose = w.add<CarryObjectPose>(plank, CarryObjectPose{1, {{}, prop.half.y, 4_fx}});
    gap.route.enabled = false;
    gap.route.bidirectional = true;
    gap.space.add({prop.collider, physBox(pose.position, prop.half)});
    gap.space.add({2, {{-1_fx,-1_fx,3_fx},{1_fx,{},5_fx}}});
    const Real half = Real::fromRatio(1,2);
    gap.space.add({3, {{-half,-2_fx,7_fx},{half,{},9_fx}}});
    gap.space.add({4, {{-4_fx,-2_fx,7_fx},{-2_fx,1_fx,9_fx}}});
    gap.space.add({5, {{2_fx,-2_fx,7_fx},{4_fx,1_fx,9_fx}}});
    sim.setCommandAccess(SystemAccess::named("lab.plank")
        .write<Gap, CarryableDef, CarryObjectPose>().hasOrderedEffects());
}
void act(Simulation& sim, int action) {
    auto& w = sim.world();
    w.eachExisting<Gap>([&](Entity id, Gap& gap) {
        const auto* prop = w.tryGetConst<CarryableDef>(id);
        const auto* pose = w.tryGetConst<CarryObjectPose>(id);
        if (!prop || !pose) return;
        const Real depth = action ? 4_fx : 8_fx;
        if (pose->position.z == depth) return;
        ParallaxView from, to;
        from.eye.y = pose->position.y;
        to.eye.y = depth / 16_fx;
        const auto gen = gap.space.colliderGeneration(prop->collider);
        const auto review = checkParallaxPlacement(gap.space, gen, *prop, *pose, from, to, depth);
        if (!review.placement) {
            gap.denied = true;
            return;
        }
        const ParallaxRequest request{id, gen, review.support, review.supportGeneration, depth};
        const auto placed = confirmParallaxPlacement(w, gap.space, request, from, to, {},
            ParallaxMass::KeepDensity, gap.route, [](const World& world, Entity e) {
                return world.has<Gap>(e) && world.has<CarryObjectPose>(e);
            });
        gap.denied = !placed.placement;
    });
}
std::string status(const World& world, bool ru) {
    Text text{"Доска на ближней опоре. Прохода нет", "Board on near stand. Gap open"};
    world.eachExistingConst<Gap>([&](Entity, const Gap& gap) {
        if (gap.denied) text = {"Нельзя поставить доску", "Placement refused"};
        else if (gap.spans()) text = {"Доска стала вдвое длиннее. Мост готов", "Twice the length. Bridge complete"};
    });
    return text.get(ru);
}
void draw(const World& world, Canvas& c) {
    world.eachExistingConst<Gap>([&](Entity id, const Gap& gap) {
        const auto& prop = *world.tryGetConst<CarryableDef>(id);
        const auto& pose = *world.tryGetConst<CarryObjectPose>(id);
        const bool far = pose.position.z == 8_fx;
        const auto light = gap.spans() ? mint : amber;
        // Front elevation. The near stand sits below the gap so both scales remain legible.
        c.label(400,34,far ? c.tr("Мост готов","Bridge complete") : c.tr("Разрыв 4 м","4 m gap"),light,30);
        for (int i=0;i<2;++i) {
            const float x = i ? 592 : 0;
            c.box(x,82,208,112,0x263e60,6);
            c.box(x,105,208,18,0x486488,5);
            c.box(x,82,208,13,blue,4);
            for (int j=0;j<4;++j) {
                const float beam = x+14+48*j;
                c.box(beam,134,34,50,0x11223b,5);
                c.line(beam+5,178,beam+29,140,0x456082,5);
            }
            c.disc(x+104,55,14,ink);
            c.ring(x+104,55,11,light,4);
            c.disc(x+104,55,5,light);
        }
        c.box(351,138,98,63,0x3b5477,7);
        c.box(340,132,120,18,steel,4);
        for (int i=0;i<3;++i) c.box(370+i*26,159,9,30,ink,4);
        for (int side : {-1,1}) {
            c.line(400+side*96,273,400+side*192,138,0x486384,3);
            c.box(400+side*96-4,274,8,55,0x527095,3);
        }
        c.box(291,275,218,49,0x3b5272,7);
        c.box(282,275,236,14,steel,4);
        c.label(153,233,c.tr("Дальше · 8 м","Far · 8 m"),far ? mint : steel,24);
        c.label(646,300,c.tr("Ближе · 4 м","Near · 4 m"),far ? steel : mint,24);
        for (int i=0;i<(far?8:16);++i)
            c.box((far?304:208)+i*24,far?257:108,12,4,0x8d99a7,2);
        const float width = 192.f*float(prop.half.x.toDouble());
        const float h = 100.f*float(prop.half.y.toDouble());
        const float x = 400-width/2, y = (far?132.f:275.f)-h;
        c.box(x+3,y+8,width,h,0x081525,4);
        c.box(x,y,width,h,0xba692e,5);
        c.box(x,y,width,h*0.68f,amber,5);
        for (int j=1;j<8;++j) c.line(x+j*width/8,y+1,x+j*width/8,y+h-1,0x935633,3);
        for (float end : {x+12,x+width-12}) c.disc(end,y+h/2,4,ink);
        const auto mass = std::to_string(prop.mass.toInt()) + c.tr(" кг"," kg");
        const auto size = std::to_string((prop.half.x*2).toInt()) + c.tr(" м"," m");
        c.label(400,365,size+"   /   "+mass,white,30);
    });
}
} // namespace
const Exhibit parallax{"parallax", {"Мост в перспективе","Perspective bridge"},
    {"Перенесите доску вдвое дальше. Сохраните видимый размер и сравните массу.",
     "Move the board twice as far. Keep its apparent size and compare mass."},
    {"Положить дальше","Place farther"},{"Вернуть ближе","Bring closer"},setup,act,status,draw};
} // namespace lab
