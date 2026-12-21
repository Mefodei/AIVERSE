#pragma once
#include "Umbra.h"
#include "engine/core/ECS.h"
#include "engine/mechanics/LocomotionModes.h"
#include "engine/mechanics/EcsLocomotionSystems.h"
#include <span>

namespace aiverse::lib::mechanics::umbra {

// A single support primitive tracked between two adjacent simulation ticks.
// The three caster vertices must retain their correspondence.
template<class S> struct BasicSupport {
    BasicContour<S> before{}, after{};
    BasicVec2<S> foot{};
    S halfWidth{}; // axis-aligned square footprint
};
using Support = BasicSupport<Real>;

template<class S> bool valid(const BasicSupport<S>& s) {
    const auto inside = [](S v) { return v >= S::fromInt(-4224) && v <= S::fromInt(4224); };
    return checkedContour(s.before) && checkedContour(s.after) && inside(s.foot.x) && inside(s.foot.y)
        && s.halfWidth >= S::fromRatio(1,100) && s.halfWidth <= S::fromInt(16);
}

namespace detail {
template<class S> S cross(BasicVec2<S> a, BasicVec2<S> b) { return a.x*b.y - a.y*b.x; }
template<class S> bool fits(const BasicContour<S>& c, BasicVec2<S> foot, S half, bool reversed) {
    const auto edge = [&](BasicVec2<S> a, BasicVec2<S> b) {
        const auto d = b - a;
        const S side = cross(d,foot - a);
        return (reversed ? -side : side) >= (fxAbs(d.x) + fxAbs(d.y)) * half;
    };
    return edge(c[0],c[1]) && edge(c[1],c[2]) && edge(c[2],c[0]);
}
} // namespace detail

// SIMD: exempt — a single contact with three dependent edge tests, no CPU traversal.
template<class S> std::optional<BasicVec2<S>> carry(const BasicSupport<S>& s) {
    if (!valid(s)) return {};
    const auto& a = s.before;
    const auto& b = s.after;
    const auto e = a[1]-a[0], f = a[2]-a[0], p = s.foot-a[0];
    const S area = detail::cross(e,f);
    const bool reversed = area < S{};
    if ((detail::cross(b[1]-b[0],b[2]-b[0]) < S{}) != reversed ||
        !detail::fits(a,s.foot,s.halfWidth,reversed)) return {};
    const S u = detail::cross(p,f) / area, v = detail::cross(e,p) / area;
    const auto d = b[0]-a[0];
    const auto delta = d + (b[1]-a[1]-d)*u + (b[2]-a[2]-d)*v;
    if (!detail::fits(b,s.foot+delta,s.halfWidth,reversed)) return {};
    return delta;
}

// Ordered contact reduction only. Feed the chosen delta through the host sweep
// before locomotion. A missing or blocked contact must not assert grounding.
// GPU-TWIN: exempt — ECS admission and ordered contact arbitration.
struct Contact { Entity owner{}; Real top{}; Vec3 delta{}; };
inline void consider(const World& world, Entity owner, const Support& s, Real top, Real previousFeet,
                     Real feet, Real velocityY, bool dropping, std::optional<Contact>& chosen) {
    if (!world.alive(owner) || !(top >= -128_fx && top <= 128_fx)
        || !oneWaySupports(top,previousFeet,feet,velocityY,dropping)) return;
    if (chosen && world.alive(chosen->owner) &&
        (chosen->top > top || (chosen->top == top && chosen->owner.packed() <= owner.packed()))) return;
    if (const auto delta = carry(s)) chosen = Contact{owner,top,{delta->x,{},delta->y}};
}

template<class Sweep>
bool applySupport(const World& world, const Contact& hit, LocomotionEnvironment& env, Sweep&& sweep) {
    if (!world.alive(hit.owner) || env.grounded || !sweep(hit.delta)) return false;
    env.grounded = env.groundOneWay = true;
    env.groundNormal = {{},1_fx,{}};
    return true;
}

struct Layer {
    Entity owner{}, light{};
    Support shape{};
    Real top{};
    bool lit{};
};
struct Pin { Entity owner{}, light{}; };
struct SupportFrame {
    uint32_t tick{};
    Real previousFeet{}, feet{};
    bool dropping{}, pinPressed{}, release{};
    std::span<const Layer> layers{};
};
inline auto riderAccess() {
    return SystemAccess::named("umbra.rider").read<LocomotionParametersComponent,NexusMotionLink>()
        .write<Pin,LocomotionInputComponent,LocomotionOutputComponent,LocomotionStateComponent>()
        .hasOrderedEffects().stage("movement");
}

// One opted-in motor tick instead of the normal locomotion pass on this
// rider. The collision owner sweeps carry before integrating the output.
// GPU-TWIN: exempt — ordered contact and pin selection over admitted offers.
// SIMD: exempt — dependent single-motor control flow.
template<class Sweep>
bool stepRider(World& world, Entity rider, uint32_t confirmed, Real dt, const SupportFrame& frame, Sweep&& sweep) {
    const auto* pin = world.tryGetConst<Pin>(rider);
    const auto* config = world.tryGetConst<LocomotionParametersComponent>(rider);
    const auto* state = world.tryGetConst<LocomotionStateComponent>(rider);
    const auto* command = world.tryGetConst<LocomotionInputComponent>(rider);
    if (!pin || !config || !state || !command || !world.has<LocomotionOutputComponent>(rider)
        || confirmed == UINT32_MAX || frame.tick != confirmed || !(dt > 0_fx && dt <= 1_fx)) return false;
    auto input = command->value;
    if (const auto* link = world.tryGetConst<NexusMotionLink>(rider))
        input = nexusMotionInput(world,input,*link);
    // Preflight tick monotonicity and ordinary motion before a sweep can move the rider.
    auto next = state->value;
    auto result = stepMotion(config->value,next,input,confirmed,dt);
    if (!result) return false;
    std::optional<Contact> hit;
    Entity light{};
    if (!input.grounded && !frame.dropping) for (const auto& layer : frame.layers) {
        if (!layer.lit || !world.alive(layer.light)) continue;
        std::optional<Contact> candidate;
        consider(world,layer.owner,layer.shape,layer.top,frame.previousFeet,frame.feet,
                 state->value.velocity.y,false,candidate);
        if (!candidate) continue;
        if (hit && (hit->top > candidate->top || (hit->top == candidate->top &&
            std::pair{hit->owner.packed(),light.packed()} <= std::pair{layer.owner.packed(),layer.light.packed()}))) continue;
        hit = candidate;
        light = layer.light;
    }
    Pin held{};
    if (hit) {
        const bool lock = !frame.release && (frame.pinPressed || (pin->owner == hit->owner && pin->light == light));
        auto supported = state->value;
        input.grounded = true;
        if (lock) {
            input.wish = {};
            input.jumpPressed = false;
            supported.buffered = false;
            supported.velocity.x = supported.velocity.z = {};
        }
        const auto motion = stepMotion(config->value,supported,input,confirmed,dt);
        if (!motion) return false;
        LocomotionEnvironment env{};
        if (applySupport(world,*hit,env,sweep)) {
            next = supported;
            result = motion;
            if (lock) held = {hit->owner,light};
        }
    }
    world.get<Pin>(rider) = held;
    world.get<LocomotionInputComponent>(rider).value.jumpPressed = false;
    world.get<LocomotionStateComponent>(rider).value = next;
    world.get<LocomotionOutputComponent>(rider) = {*result,confirmed,true};
    return true;
}
} // namespace aiverse::lib::mechanics::umbra
