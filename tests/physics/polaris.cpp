#include "engine/mechanics/Polaris.h"
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace aiverse;
using namespace aiverse::lib::mechanics::polaris;

static void check(bool result, const char* message) {
    if (!result) throw std::runtime_error(message);
}

template<class S> void testPairs() {
    using M = BasicMagnet<S>;
    using V = BasicVec3<S>;
    const S one = S::fromInt(1);
    const V x{one, {}, {}};
    const M a{Pole::North, one, S::fromInt(2), S::fromInt(12)};
    M b{Pole::South, one, S::fromInt(4), S::fromInt(8)};
    const S reference = S::fromRatio(6143, 1024);
    M diagonal = a;
    diagonal.radiusM = S::fromInt(5);
    check(force(diagonal, diagonal, V{S::fromInt(3), S::fromInt(4), {}}) == V{}, "diagonal boundary");
    check(valid(a) && valid(b), "valid magnet");
    check(force(a, b, x) == x * reference, "unlike attraction and bilateral bounds");
    check(force(a, b, V{}) == V{}, "coincidence");
    check(force(a, b, x * S::fromInt(2)) == V{}, "boundary");
    check(force(a, b, V{one, one, S::fromRatio(3,2)}) == V{}, "outside sphere");
    b.pole = Pole::North;
    check(force(a, b, x) == x * -reference, "like repulsion");
    b.pole = Pole::Passive;
    b.susceptibility = S::fromRatio(1,2);
    check(force(a, b, x) == x * (reference / S::fromInt(2)), "susceptible passive");
    check(force(b, b, x) == V{}, "no external field");
    b.susceptibility = {};
    check(force(a, b, x) == V{}, "inert");
    b = a;
    b.pole = static_cast<Pole>(8);
    check(!valid(b) && force(a,b,x) == V{}, "malformed pole");
    b = a;
    b.radiusM = {};
    check(!valid(b) && force(a,b,x) == V{}, "zero radius");
    b = a;
    b.susceptibility = S::fromInt(2);
    check(!valid(b) && force(a,b,x) == V{}, "susceptibility bounds");
    b = a;
    b.maxForceN = S::fromInt(1000001);
    check(!valid(b) && force(a,b,x) == V{}, "force bounds");

    uint32_t state = 513;
    const auto next = [&]() {
        state = state * 1664525u + 1013904223u;
        return S::fromRatio(int(state >> 16) - 32768, 16384);
    };
    b = a;
    for (int i = 0; i < 8192; ++i) {
        b.pole = static_cast<Pole>((i % 3) - 1);
        b.susceptibility = S::fromRatio(i % 101, 100);
        const V delta{next(), next(), next()};
        const V f = force(a,b,delta);
        check(f == V{} - force(b,a,V{} - delta), "antisymmetry");
        check(f.lengthSq() <= a.maxForceN * a.maxForceN, "bounded force");
    }
}

int main() {
    testPairs<Fixed>();
    testPairs<FloatReal>();
    const Fixed minValue = Fixed::fromRaw(INT64_MIN);
    const BasicMagnet<Fixed> a{Pole::South, Fixed::fromInt(1)};
    check(force(a,a,{minValue,{},{}}) == FxVec3{}, "extreme displacement");
    BasicMagnet<FloatReal> m{Pole::North, FloatReal::fromInt(1)};
    for (double d : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
        const FloatReal v = FloatReal::fromDouble(d);
        check(force(m,m,{v,{},{}}) == FloatVec3{}, "nonfinite displacement");
        auto bad = m;
        bad.maxForceN = v;
        check(!valid(bad) && force(m,bad,{{},v,{}}) == FloatVec3{}, "nonfinite limit");
    }
    std::cout << "POLARIS pair checks passed in both numeric modes\n";
}
