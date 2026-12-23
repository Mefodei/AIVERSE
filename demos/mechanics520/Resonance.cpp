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

void draw(const World& world,Set& s) {
    const auto ids = *world.resourceConst<Bench>();
    const bool joined = world.tryGetConst<fracture::Bond>(ids.coupling)->enabled;
    const auto hz = world.tryGetConst<Drive>(ids.driver)->frequencyHz.toInt();
    const float t = float(s.seconds), phase = t*(hz == 80 ? 16 : 32);
    // A common steel bar carries the vibration from the exciter to both forks.
    for (float x : {-5.f,0.f,5.f}) s.box({x,.3f,0},{.8f,.6f,1.4f},slate,0,.08f);
    s.box({0,.72f,0},{11.2f,.24f,.8f},{steel,0,1,.8f});
    s.rod({0,.8f,0},{0,1.5f,0},.17f,{steel,0,1,.8f});
    const float gap = joined ? 0 : .5f; // the clutch lifts the exciter off the bar
    s.rod({0,1.45f,0},{0,1.62f,0},.34f,{joined ? amber : coral,.4f});
    s.rod({0,1.62f+gap,0},{0,1.8f+gap,0},.34f,{joined ? amber : coral,.4f});
    s.rod({0,1.8f+gap,0},{0,2.3f+gap,0},.17f,{steel,0,1,.8f});
    s.rod({0,3.1f+gap,-.45f},{0,3.1f+gap,.26f},.95f,{ink,0,1,.6f});
    s.ring({0,3.1f+gap,.32f},{0,0,1},.9f,.08f,{amber,.35f,1,.7f});
    const float push = .09f*std::sin(phase);
    s.rod({0,3.1f+gap,.2f},{0,3.1f+gap,.30f+push*.4f},.78f,{0x6a4a2c,0,1,.1f});
    s.ball({0,3.1f+gap,.34f+push},.26f,{amber,.6f});
    if (joined) for (int i = 0; i < 6; ++i) {
        const float d = (float(i)+s.beat(1.5f))*.95f;
        for (float side : {-1.f,1.f}) s.ball({side*d,.9f,.3f},.09f,{amber,1});
    }
    const auto fork = [&](float x,Entity id,uint32_t color) {
        const auto& f = *world.tryGetConst<Fork>(id);
        const float strength = num(f.level)*6; // maximum local share in this topology
        const bool active = f.level >= f.tuning.threshold;
        const float wave = std::sin(t*(id == ids.low ? 16 : 32))*strength;
        const Paint metal{active ? color : steel,active ? .25f : 0,1,.9f};
        const float tall = id == ids.low ? 3.2f : 2.3f; // a lower note needs a longer fork
        s.rod({x,.8f,0},{x,1.6f,0},.13f,metal);
        const auto arch = [&](float a) {return float3{x+.55f*std::cos(a),2.15f+.55f*std::sin(a),0};};
        for (int i = 0; i < 10; ++i) s.rod(arch(demo::kPi+float(i)*demo::kPi/10),arch(demo::kPi+float(i+1)*demo::kPi/10),.14f,metal);
        for (float d : {-1.f,1.f}) {
            const auto bend = [&](float u) {return float3{x+d*(.55f+wave*.22f*u*u),2.15f+tall*u,0};};
            for (int i = 0; i < 6; ++i) {
                s.rod(bend(float(i)/6),bend(float(i+1)/6),.14f,metal);
                s.ball(bend(float(i+1)/6),.14f,metal);
            }
        }
        // Air around a sounding fork.
        for (int i = 0; i < 3; ++i) if (strength > .04f) {
            const float grow = (float(i)+s.beat(1.4f))/3;
            s.ring({x,2.15f+tall*.8f,0},{0,1,0},.9f+grow*1.3f,.02f,{color,.8f,strength*(1-grow)});
        }
        for (int i = 0; i < 10; ++i)
            s.box({x-.99f+.22f*float(i),.16f,1.5f},{.17f,.32f,.3f},{strength*10 > float(i)+.5f ? color : ink,strength*10 > float(i)+.5f ? .7f : 0});
    };
    fork(-4.4f,ids.low,mint);
    fork(4.4f,ids.high,violet);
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
