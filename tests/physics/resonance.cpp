#include "engine/world/ResonanceLinks.h"
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace aiverse;
using namespace aiverse::lib::mechanics::resonance;

static void check(bool result, const char* message) {
    if (!result) throw std::runtime_error(message);
}

template<class S> void testEnvelope() {
    const S one = S::fromInt(1);
    const BasicDrive<S> on{S::fromInt(80),one};
    const BasicDrive<S> off{};
    BasicResonator<S> body{on.frequencyHz,S::fromInt(5),S::fromRatio(1,4),S::fromRatio(3,4)};
    const BasicDrive<S> outside{S::fromInt(130),one};
    S level{}, detuned{};
    int edges = 0;
    for (int tick = 0; tick < 64; ++tick) {
        const auto next = advance(on,body,level);
        const auto weak = advance(outside,body,detuned);
        check(next.level >= level && next.level <= one, "bounded rise");
        check(!weak.crossed && weak.level < S::fromRatio(1,100), "off-band isolation");
        if (next.crossed) ++edges;
        level = next.level;
        detuned = weak.level;
    }
    check(level == one && edges == 1, "saturated receiver triggers once");
    const auto saved = level;
    for (int tick = 0; tick < 64; ++tick) {
        const auto next = advance(off,body,level);
        check(!next.crossed && next.level >= S{} && next.level <= level, "ring down");
        level = next.level;
    }
    check(level == S{}, "rest");
    check(advance(off,body,saved).level == body.threshold, "resume from snapshot");
    body.damping = one;
    check(advance(on,body,level).crossed, "rearmed after release");
    for (int hz : {75,85}) {
        const BasicDrive<S> half{S::fromInt(hz),one};
        check(advance(half,body,level).level == S::fromRatio(1,2), "symmetric half-width");
    }
    body.halfWidthHz = {};
    check(!valid(on,body,saved) && advance(on,body,saved).level == saved, "bad width");
    body.halfWidthHz = S::fromInt(20000);
    body.naturalHz = S::fromInt(20000);
    check(advance(off,body,saved).level == S{}, "maximum detuning");
    body.damping = {};
    check(!valid(on,body,saved), "no damping");
}

static void testLinks() {
    World world;
    const auto node = [&] {
        Entity e = world.create();
        world.add<fracture::Member>(e,fracture::Member{});
        return e;
    };
    const auto link = [&](Entity a, Entity b, int damage = 0) {
        Entity e = world.create();
        world.add<fracture::Bond>(e,fracture::Bond{a,b,100,damage,true});
        return e;
    };
    const auto a = node(), b = node(), c = node(), d = node();
    const auto ab = link(a,b), bc = link(b,c,50), cd = link(c,d);
    const Drive input{80_fx,1_fx};
    const auto half = Real::fromRatio(1,2);
    auto run = [&](uint32_t depth){return propagate(world,a,input,half,depth);};
    auto path = run(10);
    check(path && path->size() == 4,"connected chain");
    check(path->at(0).drive.intensity == half && path->at(1).drive.intensity == Real::fromRatio(1,8)
        && path->at(2).drive.intensity == Real::fromRatio(1,64) && path->at(3).drive.intensity == Real::fromRatio(1,128),
        "attenuation and damaged coupling");
    check(run(0)->size() == 1 && run(1)->size() == 2, "hop budget");
    world.get<fracture::Bond>(bc).damage = 100;
    check(run(3)->size() == 2, "cut");
    world.get<fracture::Bond>(bc).damage = 0;
    link(d,a);
    link(a,b,50);
    auto ring = propagate(world,a,input,1_fx,10);
    check(ring && ring->size() == 4 && ring->at(1).member == b && ring->at(2).member == d
        && ring->at(3).member == c && ring->at(3).hops == 2, "loop and duplicate bond");
    Real total{};
    for (const auto& arrival : *ring) {
        total += arrival.drive.intensity;
        check(arrival.drive.frequencyHz == input.frequencyHz,"frequency preservation");
    }
    check(total <= 1_fx && total > Real::fromRatio(99,100),"conserved budget");
    world.get<fracture::Bond>(cd).enabled = false;
    world.get<fracture::Member>(b).detached = true;
    check(run(3)->size() == 2,"disabled link and detached vertex");
    world.destroy(b);
    const auto reused = node();
    check(reused.index == b.index && run(3)->size() == 2,"stale endpoint");
    check(!propagate(world,b,input,1_fx,2) && !propagate(world,a,input,2_fx,1),"invalid source or gain");
    check(world.get<fracture::Bond>(ab).second == b,"no structural edits");
    std::cout << "RESONANCE FRACTURE propagation passed\n";
}

int main() {
    testLinks();
    testEnvelope<Fixed>();
    testEnvelope<FloatReal>();
    const FloatReal nan = FloatReal::fromDouble(std::numeric_limits<double>::quiet_NaN());
    check(!valid(BasicDrive<FloatReal>{nan,{}}, BasicResonator<FloatReal>{}, FloatReal{}), "NaN drive");
    std::cout << "RESONANCE rise, detuning, threshold and decay passed in both modes\n";
}
