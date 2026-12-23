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

void draw(const World& w, Set& s) {
    const auto ids = *w.resourceConst<Rail>();
    const auto& slide = *w.tryGetConst<Slide>(ids.sled);
    const auto& left = *w.tryGetConst<Magnet>(ids.left);
    constexpr float axis = 1.9f, reach = 1.15f; // height of the field axis; metres of the scene for a metre of the rail
    const float x = num(slide.position.x) * reach, sign = slide.thrust < 0_fx ? -1.f : 1.f;
    const float newtons = num(fxAbs(slide.thrust));
    const bool strong = left.maxForceN > 8_fx;
    // Field lines leave N and enter S. Beads run faster in the stronger field.
    for (int i = 0; i < 6; ++i) {
        const float a = (float(i) + .5f) * demo::kPi / 6, wide = i % 2 ? 1.5f : 2.3f;
        const auto on = [&](float u) {
            const float h = .5f + wide * 4 * u * (1 - u);
            return float3{-5.f + 10 * u, axis + std::sin(a) * h, -std::cos(a) * h};
        };
        for (int j = 0; j < 22; ++j) s.rod(on(float(j) / 22), on(float(j + 1) / 22), strong ? .028f : .016f, {strong ? mint : blue, .5f, .7f});
        for (int j = 0; j < 4; ++j) {
            float u = (float(j) + s.beat(strong ? 1.2f : .6f)) / 4;
            if (sign < 0) u = 1 - u;
            s.ball(on(u), strong ? .085f : .06f, {strong ? mint : blue, 1});
        }
    }
    const auto coil = [&](float cx, Pole pole) {
        const Paint paint{pole == Pole::North ? coral : blue, .12f, 1, .6f};
        const float in = cx < 0 ? 1.f : -1.f;
        s.box({cx, .35f, 0}, {1.7f, .7f, 2.2f}, slate, 0, .1f);
        s.rod({cx - .75f, axis, 0}, {cx + .75f, axis, 0}, .62f, {ink, 0, 1, .6f});
        for (int i = 0; i < 7; ++i) s.ring({cx - .6f + .2f * float(i), axis, 0}, {1, 0, 0}, .86f, .12f, paint);
        for (float e : {-.8f, .8f}) s.rod({cx + e - .06f, axis, 0}, {cx + e + .06f, axis, 0}, 1.08f, {steel, 0, 1, .7f});
        // The letter of the pole on the face that looks at the shuttle and on the front.
        const demo::Shapes::Place face(s, demo::Shapes::at({cx, .36f, 1.14f}));
        if (pole == Pole::North) {
            s.rod({-.16f, -.2f, 0}, {-.16f, .2f, 0}, .04f, {white, .5f}); s.rod({.16f, -.2f, 0}, {.16f, .2f, 0}, .04f, {white, .5f});
            s.rod({-.16f, .2f, 0}, {.16f, -.2f, 0}, .04f, {white, .5f});
        } else {
            const float3 p[]{{.15f, .2f, 0}, {-.15f, .2f, 0}, {-.15f, 0, 0}, {.15f, 0, 0}, {.15f, -.2f, 0}, {-.15f, -.2f, 0}};
            for (int i = 0; i < 5; ++i) s.rod(p[i], p[i + 1], .04f, {white, .5f});
        }
        (void)in;
    };
    coil(-6.1f, left.pole);
    coil(6.1f, w.tryGetConst<Magnet>(ids.right)->pole);
    // The guide with two stops, and the shuttle: an N magnet on wheels.
    for (float z : {-.42f, .42f}) s.rod({-5.2f, .95f, z}, {5.2f, .95f, z}, .07f, {steel, 0, 1, .8f});
    for (int i = -5; i <= 5; ++i) {
        s.box({float(i), .85f, 0}, {.16f, .1f, 1.3f}, wood);
        if (i % 2) s.rod({float(i), 0, 0}, {float(i), .8f, 0}, .08f, slate);
    }
    for (float d : {-1.f, 1.f}) s.box({d * (3 * reach + .85f), 1.25f, 0}, {.2f, .55f, 1.1f}, {amber, .1f});
    for (float dx : {-.42f, .42f}) for (float z : {-.42f, .42f}) s.rod({x + dx, 1.12f, z - .07f}, {x + dx, 1.12f, z + .07f}, .15f, {ink, 0, 1, .5f});
    s.box({x, 1.5f, 0}, {1.4f, .55f, .9f}, white, 0, .1f);
    s.rod({x - .62f, axis + .12f, 0}, {x + .62f, axis + .12f, 0}, .34f, {coral, .1f, 1, .7f});
    // Pull of the field: the length of the arrow follows the force.
    s.arrow({x, 3.f, 0}, {x + sign * (.7f + newtons * .11f), 3.f, 0}, .09f, {mint, .7f});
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
