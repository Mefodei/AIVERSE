#pragma once
#include "engine/core/Fixed.h"
#include <array>
#include <optional>

namespace aiverse::lib::mechanics::umbra {

// Positions in metres in one local simulation frame. Authored selections,
// light eligibility and transforms are resolved before projection.
template<class S> struct BasicProjection {
    BasicVec3<S> source{};
    std::array<BasicVec3<S>,3> caster{};
    S receiverY{};
};
template<class S> using BasicContour = std::array<BasicVec2<S>,3>; // (x,z) at receiverY
using Projection = BasicProjection<Real>;
using Contour = BasicContour<Real>;

template<class S> bool valid(const BasicProjection<S>& p) {
    const auto inside = [](S v) { return v >= S::fromInt(-128) && v <= S::fromInt(128); };
    const auto local = [&](BasicVec3<S> v) { return inside(v.x) && inside(v.y) && inside(v.z); };
    if (!local(p.source) || !inside(p.receiverY) || p.source.y <= p.receiverY) return false;
    const auto eligible = [&](BasicVec3<S> v) {
        if (!local(v) || v.y < p.receiverY || v.y >= p.source.y) return false;
        const S depth = p.source.y - v.y;
        return depth >= S::fromRatio(1,1000) && depth * S::fromInt(16) >= p.source.y - p.receiverY;
    };
    return eligible(p.caster[0]) && eligible(p.caster[1]) && eligible(p.caster[2]);
}

// Shared postcondition for CPU and decoded GPU contours. Check bounds before
// products so even malformed readback cannot overflow deterministic arithmetic.
template<class S> std::optional<BasicContour<S>> checkedContour(const BasicContour<S>& c) {
    const auto inside = [](S v) { return v >= S::fromInt(-4224) && v <= S::fromInt(4224); };
    const auto finite = [&](BasicVec2<S> v) { return inside(v.x) && inside(v.y); };
    if (!finite(c[0]) || !finite(c[1]) || !finite(c[2])) return {};
    const auto a = c[1] - c[0], b = c[2] - c[0];
    if (fxAbs(a.x * b.y - a.y * b.x) < S::fromRatio(1,1000)) return {};
    return c;
}

// One point light and one triangular occluder. No renderer or shadow-map reads.
// SIMD: exempt — single primitive, no CPU traversal or batch loop.
template<class S> std::optional<BasicContour<S>> project(const BasicProjection<S>& p) {
    if (!valid(p)) return {};
    const S height = p.source.y - p.receiverY;
    const auto vertex = [&](BasicVec3<S> v) {
        const S scale = height / (p.source.y - v.y);
        return p.source.xz() + (v.xz() - p.source.xz()) * scale;
    };
    return checkedContour<S>({vertex(p.caster[0]),vertex(p.caster[1]),vertex(p.caster[2])});
}

} // namespace aiverse::lib::mechanics::umbra
