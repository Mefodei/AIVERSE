#include "Lab.h"
#include "engine/mechanics/Polaris.h"
#include <cmath>

namespace lab {
namespace {
using namespace lib::mechanics::polaris;

struct Rail { Entity left{}, right{}, sled{}; };
struct Slide { Vec3 position{}; Real thrust{}; };

Real pull(const World& world, Rail rail, Real x) {
    auto field = [&](Entity e, Real centre) {
        return force(*world.tryGetConst<Magnet>(rail.sled),*world.tryGetConst<Magnet>(e),
                     {centre-x,{}, {}}).x;
    };
    return field(rail.left,-5_fx) + field(rail.right,5_fx);
}

void setup(Simulation& sim) {
    auto& w = sim.world();
    const auto ids = w.setResource<Rail>(Rail{w.create(),w.create(),w.create()});
    w.add<Magnet>(ids.left,Magnet{Pole::North,1_fx,12_fx,8_fx});
    w.add<Magnet>(ids.right,Magnet{Pole::South,1_fx,12_fx,8_fx});
    w.add<Magnet>(ids.sled,Magnet{Pole::North,1_fx,12_fx,18_fx});
    w.add<Slide>(ids.sled).thrust = pull(w,ids,{});
    sim.setCommandAccess(SystemAccess::named("commands").readResource<Rail>().write<Magnet,Slide>());
    sim.addSystem(SystemAccess::named("lab.polaris.rail").readResource<Rail>().read<Magnet>()
        .write<Slide>().stage("movement"), [](Simulation& s) {
        auto& world = s.world();
        const auto rail = *world.resourceConst<Rail>();
        auto& slide = world.get<Slide>(rail.sled);
        slide.thrust = pull(world,rail,slide.position.x);
        // A guided, speed-controlled drive. Mobility is one metre per second per newton.
        const Vec3 stop{slide.thrust < 0_fx ? -3_fx : 3_fx,{},{}};
        moveTowards(slide.position,stop,fxAbs(slide.thrust)*s.dt());
    });
}
void act(Simulation& sim, int action) {
    auto& w = sim.world();
    const auto rail = *w.resourceConst<Rail>();
    auto& a = w.get<Magnet>(rail.left);
    auto& b = w.get<Magnet>(rail.right);
    if (action == 0) std::swap(a.pole,b.pole);
    else {
        a.maxForceN = b.maxForceN = a.maxForceN == 8_fx ? 18_fx : 8_fx;
        w.get<Slide>(rail.sled).position = {}; // repeat from the same measuring mark
    }
}

std::string status(const World& w, bool ru) {
    const auto& rail = *w.resourceConst<Rail>();
    const auto& left = *w.tryGetConst<Magnet>(rail.left);
    const auto& slide = *w.tryGetConst<Slide>(rail.sled);
    const bool west = left.pole == Pole::South;
    const bool stopped = slide.position.x == (west ? -3_fx : 3_fx);
    const char* direction = west ? (ru ? "влево" : "left") : (ru ? "вправо" : "right");
    return std::string(ru ? "Тяга " : "Pull ") + direction + " · " + std::to_string(left.maxForceN.toInt())
        + (ru ? " Н на полюс" : " N per pole") + (stopped ? (ru ? " · Упор" : " · At stop") : "");
}

void draw(const World& w, Canvas& c) {
    const auto ids = *w.resourceConst<Rail>();
    const auto& slide = *w.tryGetConst<Slide>(ids.sled);
    const float x = 400 + 52*float(slide.position.x.toDouble());
    const float sign = slide.thrust < 0_fx ? -1.f : 1.f;
    const float forceN = float(fxAbs(slide.thrust).toDouble());
    const auto& left = *w.tryGetConst<Magnet>(ids.left);
    const bool high = left.maxForceN > 8_fx;
    // Field lines flow from N to S. Bead speed follows the selected field strength.
    for (int i=0;i<2;++i) {
        const float h = i ? 64 : 105;
        auto y = [h](float u) {return 190 - h*4*u*(1-u);};
        for (int j=0;j<40;++j)
            c.line(114+j*14.3f,y(j/40.f),114+(j+1)*14.3f,y((j+1)/40.f),high ? 0x397596 : 0x294863,3);
        for (int j=0;j<6;++j) {
            float u = (j+float(std::fmod(c.seconds*(high ? 2.4 : 1.2),1.0)))/6;
            if (sign < 0) u = 1-u;
            c.disc(114+572*u,y(u),high ? 5 : 3,high ? mint : blue);
        }
    }
    c.box(34,274,732,35,0x071120,12);
    c.box(32,262,736,32,0x385676,8);
    c.box(32,259,736,7,steel,3);
    for (int i=0;i<=30;++i)
        c.line(166+i*15.6f,272,166+i*15.6f,i%5 ? 280 : 290,steel,2);

    auto coil = [&](float cx,Pole pole) {
        const bool north = pole == Pole::North;
        const uint32_t color = north ? coral : blue;
        c.box(cx-58,127,116,132,0x061021,15);
        c.box(cx-54,121,108,130,0x456182,13);
        c.box(cx-48,127,96,118,ink,10);
        for(int i=0;i<6;++i) c.box(cx-43,133+i*18,86,12,color,5);
        c.disc(cx,186,37,ink);
        c.disc(cx,186,31,color);
        c.label(cx,186,north ? "N" : "S",ink,34);
        c.box(cx-56,245,112,14,steel,5);
        c.label(cx,336,north ? c.tr("Толкает","Push") : c.tr("Тянет","Pull"),color,24);
    };
    coil(98,left.pole);
    coil(702,w.tryGetConst<Magnet>(ids.right)->pole);
    for (int d : {-1,1}) {
        const float stop = 400+d*225;
        c.box(stop-11,219,22,40,steel,4);
        c.box(stop-7,222,14,22,amber,3);
        c.disc(stop,251,4,ink);
    }
    c.box(x-58,196,116,50,0x061120,8);
    for (int side : {-1,1}) {
        c.disc(x+side*35,244,15,ink);
        c.disc(x+side*35,244,9,steel);
        c.disc(x+side*35,244,4,ink);
    }
    c.box(x-58,183,116,51,white,9);
    c.box(x-53,188,106,41,coral,6);
    c.label(x,209,"N",ink,28);
    // Keep the traction arrow inside the rail even at a stop.
    const float end = 400 + sign*(48+forceN*3);
    c.line(400-sign*42,344,end,344,mint,7);
    for (int side : {-1,1}) c.line(end-sign*17,344+side*14,end,344,mint,7);
    c.label(400,41,std::to_string(int(std::lround(forceN))) + c.tr(" Н тяги"," N pull"),white,28);
}
} // namespace

const Exhibit polaris{
    "polaris", {"Магнитная каретка","Magnetic shuttle"},
    {"Смените полюса. Измените силу поля, чтобы повторить заезд от центра.",
     "Reverse the poles. Change the field strength to repeat the run from the centre."},
    {"Сменить полюса","Reverse poles"}, {"Изменить силу","Change strength"},
    setup,act,status,draw
};
} // namespace lab
