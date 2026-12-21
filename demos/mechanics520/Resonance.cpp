#include "Lab.h"
#include "engine/world/ResonanceLinks.h"
#include <cmath>

namespace lab {
namespace {
using namespace lib::mechanics::resonance;

struct Bench {
    Entity driver{}, neck{}, coupling{}, low{}, high{};
};
struct Fork {
    Resonator tuning;
    Real level{};
    uint32_t lastRise = UINT32_MAX;
};

void setup(Simulation& sim) {
    auto& w = sim.world();
    auto member = [&]{
        const auto e = w.create();
        w.add<fracture::Member>(e,fracture::Member{true});
        return e;
    };
    auto join = [&](Entity a, Entity b) {
        const auto bond = w.create();
        w.add<fracture::Bond>(bond,fracture::Bond{a,b,100});
        return bond;
    };
    const auto source = member(), neck = member(), a = member(), b = member();
    w.setResource<Bench>(Bench{source,neck,join(source,neck),a,b});
    join(neck,a);
    join(neck,b);
    w.add<Drive>(source,Drive{80_fx,1_fx});
    auto fork = [&](Entity e,Real hz) {
        w.add<Fork>(e,Fork{{hz,6_fx,Real::fromRatio(1,10),Real::fromRatio(1,10)}});
    };
    fork(a,80_fx);
    fork(b,160_fx);
    sim.setCommandAccess(SystemAccess::named("commands").readResource<Bench>().write<Drive,fracture::Bond>());
    sim.addSystem(SystemAccess::named("lab.resonance.forks").include(linkAccess()).readResource<Bench>()
        .read<Drive>().write<Fork>().stage("resonance"), [](Simulation& s) {
        auto& world = s.world();
        const auto bench = *world.resourceConst<Bench>();
        const auto arrivals = propagate(world,bench.driver,*world.tryGetConst<Drive>(bench.driver),1_fx,2);
        for (auto e : {bench.low,bench.high}) {
            Drive pulse;
            if (arrivals) for (const auto& arrival : *arrivals)
                if (arrival.member == e) pulse = arrival.drive;
            auto& target = world.get<Fork>(e);
            const auto response = advance(pulse,target.tuning,target.level);
            if (response.crossed) target.lastRise = s.tick();
            target.level = response.level;
        }
    });
}
void act(Simulation& sim,int action) {
    auto& w = sim.world();
    const auto ids = *w.resourceConst<Bench>();
    if (action == 0) {
        auto& f = w.get<Drive>(ids.driver).frequencyHz;
        f = f == 80_fx ? 160_fx : 80_fx;
    } else {
        auto& link = w.get<fracture::Bond>(ids.coupling);
        link.enabled = !link.enabled;
    }
}

std::string status(const World& world,bool ru) {
    const auto& ids = *world.resourceConst<Bench>();
    const auto hz = world.tryGetConst<Drive>(ids.driver)->frequencyHz;
    auto active = [&](Entity e) {
        const auto& fork = *world.tryGetConst<Fork>(e);
        return fork.level >= fork.tuning.threshold;
    };
    const bool joined = world.tryGetConst<fracture::Bond>(ids.coupling)->enabled;
    std::string text = std::to_string(hz.toInt()) + (ru ? " Гц · " : " Hz · ");
    if (!joined) text += ru ? "Связь разомкнута · " : "Link open · ";
    if (active(ids.low)) return text + (ru ? "Отклик слева" : "Left resonating");
    if (active(ids.high)) return text + (ru ? "Отклик справа" : "Right resonating");
    return text + (ru ? "Ниже порога" : "Below threshold");
}

void draw(const World& world,Canvas& c) {
    const auto ids = *world.resourceConst<Bench>();
    const bool joined = world.tryGetConst<fracture::Bond>(ids.coupling)->enabled;
    const auto hz = world.tryGetConst<Drive>(ids.driver)->frequencyHz.toInt();
    const float t = float(c.seconds);
    const auto unit = c.tr(" Гц"," Hz");
    // A sliding clutch connects the exciter to a common steel bar.
    c.box(78,301,644,34,0x07121f,13);
    c.box(75,293,650,32,0x344c6c,10);
    c.box(75,293,650,6,steel,3);
    c.box(383,216,34,79,steel,7);
    c.box(390,217,20,78,0x374865,4);
    c.box(382,143,36,39,steel,7);
    c.box(373,172,54,10,amber,4);
    c.box(373,210,54,10,joined ? amber : coral,4);
    if (joined) c.box(389,181,22,30,amber,3);
    else {
        c.line(390,187,410,205,coral,4);
        c.line(410,187,390,205,coral,4);
    }
    const float phase = t*(hz==80 ? 16 : 32);
    if (joined) {
        for (int i=0;i<5;++i) {
            const float distance = (i+std::fmod(t*3,1.f))*64;
            if (distance<88) c.disc(400,218+distance,5,amber);
            else for (int d : {-1,1}) c.disc(400+d*(distance-88),306,5,amber);
        }
    }
    c.disc(400,96,60,ink);
    c.ring(400,96,55,amber,5);
    c.disc(400,96,43,0x392f2a);
    c.ring(400,96,34+6*std::sin(phase),amber,4);
    c.disc(400,96,16,amber);
    c.disc(395,91,5,white);
    c.label(400,361,std::to_string(hz)+unit,amber,28);

    auto fork = [&](float x,Entity id,uint32_t color) {
        const auto& f = *world.tryGetConst<Fork>(id);
        const float strength = float(f.level.toDouble())*6; // maximum local share in this topology
        const bool active = f.level >= f.tuning.threshold;
        const float wave = std::sin(t*(id == ids.low ? 16 : 32))*strength;
        const auto metal = active ? color : steel;
        c.box(x-47,279,94,14,metal,4);
        c.box(x-12,222,24,60,metal,6);
        c.box(x-63,214,126,25,metal,10);
        for (int d : {-1,1}) {
            const float tip = x+d*(51+wave*14);
            c.line(x+d*51,226,tip,109,metal,23);
            c.disc(tip,109,11.5f,metal);
            c.line(x+d*51-4,212,tip-4,111,active ? white : 0xb9cbe1,4);
            if (strength>0.04f) {
                for (int k=0;k<2;++k) {
                    const float u = x+d*(83+k*15+wave*7);
                    c.line(u,122,u+d*7,148,color,3);
                    c.line(u+d*7,148,u,174,color,3);
                }
            }
        }
        c.disc(x,162,20,ink);
        c.disc(x,162,13,active ? color : 0x384766);
        if (active && f.lastRise != UINT32_MAX) {
            const float age = t - float(f.lastRise)/60;
            if (age >= 0 && age < 0.6f) c.ring(x,162,18+age*40,color,3);
        }
        c.label(x,53,std::to_string(f.tuning.naturalHz.toInt())+unit,metal,27);
        for (int i=0;i<10;++i)
            c.box(x-80+16*i,353,12,17,strength*10>i+.5f ? color : 0x344664,3);
        c.line(x+14,347,x+14,375,white,2);
    };
    fork(157,ids.low,mint);
    fork(643,ids.high,violet);
}
} // namespace

const Exhibit resonance{
    "resonance", {"Два камертона","Two tuning forks"},
    {"Смените частоту и найдите отклик. Разомкните связь, чтобы погасить колебания.",
     "Switch the frequency to excite each fork. Open the link and watch the vibration fade."},
    {"Сменить частоту","Switch frequency"}, {"Разомкнуть / замкнуть","Open / close link"},
    setup,act,status,draw
};
} // namespace lab
