#pragma once
#include "engine/core/Fixed.h"
#include <cstdint>

namespace aiverse::lib::mechanics::polaris {

enum class Pole : int8_t { South = -1, Passive = 0, North = 1 };

// Passive material responds to a magnet when susceptibility is positive.
template<class S> struct BasicMagnet {
    Pole pole = Pole::Passive;
    S susceptibility{};
    S radiusM = S::fromInt(1);
    S maxForceN = S::fromInt(1);
};
using Magnet = BasicMagnet<Real>;

template<class S> constexpr bool valid(const BasicMagnet<S>& m) {
    return (m.pole == Pole::Passive || m.pole == Pole::North || m.pole == Pole::South)
        && m.susceptibility >= S{} && m.susceptibility <= S::fromInt(1)
        && m.radiusM >= S::fromRatio(1, 1000) && m.radiusM <= S::fromInt(10000)
        && m.maxForceN >= S::fromRatio(1, 1000) && m.maxForceN <= S::fromInt(1000000);
}

namespace detail {
template<class S> struct Pair {
    BasicVec3<S> delta{};
    S radius = S::fromInt(1);
    S signedLimit{};
    S responseA{}, responseB{};
};

// Shared admission for scalar calls and GPU uploads. Reject extreme coordinates
// before absolute value, squaring or division. A rejected packet has zero gain.
template<class S> Pair<S> prepare(const BasicMagnet<S>& a, const BasicMagnet<S>& b, BasicVec3<S> delta) {
    if (!valid(a) || !valid(b) || (a.pole == Pole::Passive && b.pole == Pole::Passive)) return {};
    const S r = fxMin(a.radiusM, b.radiusM);
    const auto within = [r](S v) { return -r < v && v < r; };
    if (!within(delta.x) || !within(delta.y) || !within(delta.z)) return {};
    const S limit = fxMin(a.maxForceN, b.maxForceN);
    return {delta, r, a.pole == b.pole ? -limit : limit, a.susceptibility, b.susceptibility};
}
} // namespace detail

// One candidate at a time. delta = positionB - positionA in metres.
// Force on A in newtons. Apply its exact negation to B, never re-evaluate the pair.
// SIMD: exempt — scalar query of one pair, no CPU traversal or batch loop.
template<class S> BasicVec3<S> force(const BasicMagnet<S>& a, const BasicMagnet<S>& b, BasicVec3<S> delta) {
    const auto p = detail::prepare(a, b, delta);
    if (p.signedLimit == S{}) return {};
    const auto u = p.delta / p.radius;
    // Trim eight Q16 steps from squared reach. Division truncates each axis,
    // so even a 3:4:5 point can round inside the unit sphere otherwise.
    const S envelope = S::fromRatio(8191, 8192) - u.lengthSq();
    if (envelope <= S{}) return {};
    const S strength = fxAbs(p.signedLimit) * (p.responseA * p.responseB);
    const S scale = strength * (envelope + envelope);
    // Apply signs after rounding so fixed-point half-way cases stay antisymmetric.
    const auto component = [&](S x) {
        const S magnitude = fxAbs(x) * scale;
        return (x < S{}) != (p.signedLimit < S{}) ? -magnitude : magnitude;
    };
    return {component(u.x), component(u.y), component(u.z)};
}

} // namespace aiverse::lib::mechanics::polaris
