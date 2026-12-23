// Numeric mode (owner rule 2026-12-12: fixed point optional per project). Built twice by CMake:
// aiverse_numeric_mode_test (deterministic, AIVERSE_NUMERIC_FLOAT=0) and aiverse_numeric_mode_float_test
// (AIVERSE_NUMERIC_FLOAT=1). The same source checks that code written against Real / Vec2 / Vec3 compiles and
// behaves in both modes: bit-exact goldens in the deterministic mode, tolerance against double in the float mode.
#include "engine/core/Archive.h"
#include "engine/core/FixedMath.h"
#include "engine/core/FixedNumerical.h"
#include "tests/AlwaysCheck.h"
#include <cmath>
#include <cstdio>
#include <type_traits>

using namespace aiverse;

namespace {

bool near(Real a, double b, double tol) { return std::fabs(a.toDouble() - b) <= tol; }

// A small mode-agnostic "simulation" step: integrate a body toward a target with a turn-based heading.
uint64_t simulate(Vec3& pos, int ticks) {
    const Vec3 target{Real::fromInt(10), Real::fromRatio(1, 2), Real::fromInt(-4)};
    const Real step = Real::fromRatio(3, 10);
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < ticks; ++i) {
        const Real turns = Real::fromRatio(i, 64);
        const Vec3 wobble{fxCosTurns(turns) * Real::fromRatio(1, 20), {}, fxSinTurns(turns) * Real::fromRatio(1, 20)};
        moveTowards(pos, target + wobble, step);
        for (uint64_t b : {pos.x.bits(), pos.y.bits(), pos.z.bits()}) { h ^= b; h *= 1099511628211ull; }
    }
    return h;
}

} // namespace

int main() {
    // The mode is a build-time choice and Real follows it.
#if AIVERSE_NUMERIC_FLOAT
    static_assert(std::is_same_v<Real, FloatReal>);
    static_assert(kNumericMode == NumericMode::Float && !kDeterministicSimulation);
#else
    static_assert(std::is_same_v<Real, Fixed>);
    static_assert(std::is_same_v<Vec3, FxVec3>);
    static_assert(kNumericMode == NumericMode::Deterministic && kDeterministicSimulation);
#endif
    static_assert(sizeof(Real) == 8, "Real keeps the 8-byte layout of Fixed in both modes");
    static_assert(sizeof(Vec3) == 24);

    // Shared interface.
    const Real a = Real::fromRatio(5, 4), b = Real::fromInt(2);
    AIVERSE_TEST_CHECK(near(a * b, 2.5, 1e-9));
    AIVERSE_TEST_CHECK(near(a / b, 0.625, 1e-4));
    AIVERSE_TEST_CHECK(near(a - b, -0.75, 1e-9));
    AIVERSE_TEST_CHECK((a + b).toInt() == 3 && (-a).floorInt() == -2 && (-a).toInt() == -1);
    AIVERSE_TEST_CHECK(near(a * 3, 3.75, 1e-9) && near(a / 5, 0.25, 1e-4));
    AIVERSE_TEST_CHECK(fxMin(a, b) == a && fxMax(a, b) == b && fxAbs(-a) == a);
    AIVERSE_TEST_CHECK(fxClamp(Real::fromInt(7), a, b) == b);
    AIVERSE_TEST_CHECK(near(fxSqrt(Real::fromInt(2)), std::sqrt(2.0), 1e-4));
    AIVERSE_TEST_CHECK(fxSqrt(-a) == Real{});
    AIVERSE_TEST_CHECK(Real::fromInt(1) / Real{} > Real::fromInt(1000000)); // division by zero saturates
    bool ok = false;
    AIVERSE_TEST_CHECK(near(Real::parse("-3.125", &ok), -3.125, 1e-9) && ok);
    Real::parse("1e5", &ok);
    AIVERSE_TEST_CHECK(!ok);
    AIVERSE_TEST_CHECK(a.toString() == "1.2500");
    AIVERSE_TEST_CHECK(Real::fromRatio(1, 3).bits() == Real::fromRatio(1, 3).bits());

    // Fixed stays available by name in every mode and converts into Real exactly.
    const Fixed f = Fixed::fromRatio(3, 8);
    const Real fromFixed = f;
    AIVERSE_TEST_CHECK(fromFixed.toDouble() == 0.375);
    AIVERSE_TEST_CHECK(Real{2_fx} == b);
    AIVERSE_TEST_CHECK(FloatReal::fromDouble(0.375).toFixed() == f);
    AIVERSE_TEST_CHECK(FloatReal::fromDouble(-0.0).bits() == FloatReal{}.bits());

    // Vectors and trigonometry (turns), compared with double.
    const Vec3 v{Real::fromInt(3), Real::fromInt(4), Real::fromInt(12)};
    AIVERSE_TEST_CHECK(near(v.length(), 13.0, 1e-4) && near(v.xz().length(), std::sqrt(153.0), 1e-4));
    AIVERSE_TEST_CHECK(near(fxNormalize(v).z, 12.0 / 13.0, 1e-4));
    const Vec3 c = fxCross(Vec3{Real::fromInt(1), {}, {}}, Vec3{{}, Real::fromInt(1), {}});
    AIVERSE_TEST_CHECK(c == (Vec3{{}, {}, Real::fromInt(1)}));
    for (int i = -40; i <= 40; ++i) {
        const Real t = Real::fromRatio(i, 37);
        const double rad = t.toDouble() * 6.283185307179586;
        AIVERSE_TEST_CHECK(near(fxSinTurns(t), std::sin(rad), 1e-4));
        AIVERSE_TEST_CHECK(near(fxCosTurns(t), std::cos(rad), 1e-4));
        const Real y = Real::fromRatio(i, 9), x = Real::fromRatio(17 - i, 11);
        AIVERSE_TEST_CHECK(near(fxAtan2Turns(y, x), std::atan2(y.toDouble(), x.toDouble()) / 6.283185307179586, 1e-4));
    }
    AIVERSE_TEST_CHECK(fxAtan2Turns(Real{}, Real{}) == Real{});
    AIVERSE_TEST_CHECK(near(fxAtan2Turns(Real{}, Real::fromInt(-1)), 0.5, 1e-4));
    AIVERSE_TEST_CHECK(near(fxAsinTurns(Real::fromInt(2)), 0.25, 1e-4) && near(fxAcosTurns(Real::fromInt(-2)), 0.5, 1e-4));

    // A mode-agnostic step: deterministic mode must stay bit-exact (golden), float mode must agree within tolerance.
    Vec3 pos{};
    const uint64_t h = simulate(pos, 200);
    AIVERSE_TEST_CHECK(near(pos.x, 10.0, 0.06) && near(pos.y, 0.5, 1e-3) && near(pos.z, -4.0, 0.06));
    if constexpr (!AIVERSE_NUMERIC_FLOAT) {
        AIVERSE_TEST_CHECK(h == 0x4834ac59671684b1ull);  // golden; identical with AIVERSE_FORCE_PORTABLE_MUL
    }
    // Explicit Fixed math is unchanged by the mode: a FxVec3 step gives the same bits in both builds.
    FxVec3 fp{};
    moveTowards(fp, FxVec3{Fixed::fromInt(1), Fixed::fromRatio(1, 3), {}}, Fixed::fromRatio(1, 7));
    AIVERSE_TEST_CHECK(fp.x.bits() == 0x22b1ull);
    (void)h;
    // Archive: Real round-trips in the build's mode; a deterministic stream (Q47.16 raw) reads into FloatReal exactly;
    // Fixed is always raw, so its bytes are the same in both modes.
    {
        std::string bytes;
        Archive w(&bytes);
        Vec3 out{Real::fromRatio(5, 4), -Real::fromInt(3), Real::fromRatio(1, 3)};
        Fixed fx = Fixed::fromRatio(7, 2);
        io(w, out); io(w, fx);
        AIVERSE_TEST_CHECK(bytes.size() == 32);
        Archive r(bytes);
        Vec3 in{}; Fixed fin{};
        io(r, in); io(r, fin);
        AIVERSE_TEST_CHECK(r.ok() && in == out && fin == fx);
        std::string det;
        Archive dw(&det);
        FxVec3 fv{Fixed::fromRatio(3, 8), Fixed::fromInt(-2), {}};
        io(dw, fv);
        Archive dr(det);
        dr.numericMode = NumericMode::Deterministic;
        FloatVec3 conv{};
        io(dr, conv);
        AIVERSE_TEST_CHECK(dr.ok() && conv.x.toDouble() == 0.375 && conv.y.toDouble() == -2.0 && conv.z == FloatReal{});
        std::string fl;
        Archive fw(&fl);
        FloatReal third = FloatReal::fromRatio(1, 3);
        io(fw, third);
        Archive fr(fl);
        fr.numericMode = NumericMode::Float;
        FloatReal back{};
        io(fr, back);
        AIVERSE_TEST_CHECK(back.bits() == third.bits());
    }
    // FixedNumerical.h holds templates: only a call compiles them.
    {
        const Real zero{}, one = Real::fromInt(1), two = Real::fromInt(2);
        auto square = [&](Real x) -> std::optional<Real> { return x * x - two; };
        auto line = [](Real x) -> std::optional<Real> { return x; };
        const auto root = fxBisect(square, zero, two);
        AIVERSE_TEST_CHECK(root && root->converged && near(root->value, std::sqrt(2.0), 1e-4));
        const auto falling = fxBisect([&](Real x) -> std::optional<Real> { return two - x * x; }, zero, two);
        AIVERSE_TEST_CHECK(falling && falling->converged && near(falling->value, std::sqrt(2.0), 1e-4));
        const auto low = fxBisect(line, zero, two), high = fxBisect(line, -two, zero), middle = fxBisect(line, -one, one);
        AIVERSE_TEST_CHECK(low && low->converged && low->value == zero);
        AIVERSE_TEST_CHECK(high && high->converged && high->value == zero);
        AIVERSE_TEST_CHECK(middle && middle->converged && middle->value == zero);
        const auto early = fxBisect(square, zero, two, fromQ16(1), 3);
        AIVERSE_TEST_CHECK(early && !early->converged && near(early->value, std::sqrt(2.0), 0.25));
        AIVERSE_TEST_CHECK(!fxBisect(line, one, two) && !fxBisect(line, two, -two) && !fxBisect(line, -one, two, zero));
        AIVERSE_TEST_CHECK(!fxBisect(line, -one, two, fromQ16(1), 0));
        auto gap = [&](Real x) -> std::optional<Real> { if (x == one) return {}; return x - Real::fromRatio(1, 2); };
        AIVERSE_TEST_CHECK(!fxBisect(gap, one, two) && !fxBisect(gap, zero, one) && !fxBisect(gap, zero, two));

        const auto area = fxIntegrateTrapezoid(line, zero, two);
        AIVERSE_TEST_CHECK(area && near(*area, 2.0, 1e-2));
        auto growth = [](Real, Real y) -> std::optional<Real> { return y; };
        for (FixedIntegrator mode : {FixedIntegrator::Euler, FixedIntegrator::Midpoint, FixedIntegrator::RungeKutta4}) {
            const auto y = fxOdeStep(growth, zero, one, Real::fromRatio(1, 8), mode);
            AIVERSE_TEST_CHECK(y && near(*y, std::exp(0.125), 1e-2));
        }
        const auto body = fxVerletStep({one, zero}, two, one);
        AIVERSE_TEST_CHECK(body && body->position == Real::fromInt(4) && body->previous == one);
    }
    std::printf("numeric mode %s: ok\n", numericModeName(kNumericMode));
    return 0;
}
