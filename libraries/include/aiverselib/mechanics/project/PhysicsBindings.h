#pragma once
#include "engine/mechanics/PhysicsFields.h"
#include "engine/mechanics/Polaris.h"
#include "engine/mechanics/Resonance.h"
#include "engine/mechanics/Umbra.h"
#include "engine/sim/Simulation.h"
#include <array>
#include <charconv>
#include <string_view>

namespace aiverse::lib::mechanics::polaris {
inline void io(Archive& ar, Magnet& m) {
    ar(m.pole,m.susceptibility,m.radiusM,m.maxForceN);
    if (!ar.writing() && !valid(m)) ar.fail();
}
}
namespace aiverse::lib::mechanics::resonance {
inline void io(Archive& ar, Resonator& r) {
    ar(r.naturalHz,r.halfWidthHz,r.damping,r.threshold);
    if (!ar.writing() && !valid(Drive{},r,0_fx)) ar.fail();
}
}
namespace aiverse::lib::mechanics::umbra {
inline void io(Archive& ar, Projection& p) {
    ar(p.source,p.caster[0],p.caster[1],p.caster[2],p.receiverY);
    if (!ar.writing() && !project(p)) ar.fail();
}
}

namespace aiverse::lib::mechanics::authoring {
namespace physics_detail {
// The shared map loader normalizes fields first. Keep native callers inside
// the descriptor bounds before converting integer values into Real units.
inline bool values(const Json& config, const Field (&fields)[4], std::array<int,4>& out) {
    if (!config.isObject()) return false;
    for (size_t i=0; i<out.size(); ++i) {
        const auto& f = fields[i];
        if (!config.has(f.key)) { out[i] = f.initial; continue; }
        const auto& item = config[f.key];
        if (!item.isNumber()) return false;
        const auto& text = item.numberLiteral();
        const auto end = text.data()+text.size();
        const auto parsed = std::from_chars(text.data(),end,out[i]);
        if (parsed.ec != std::errc{} || parsed.ptr != end || out[i] < f.low || out[i] > f.high) return false;
    }
    return true;
}

template<class T>
void attach(Simulation& sim, Entity e, const char* schema, bool& ready, const T& value) {
    if (!ready) {
        for (const auto& current : sim.persistentSchemas())
            if (current.id == schema) ready = true;
        if (!ready) sim.registerPersistentComponent<T>(schema,1);
        ready = true;
    }
    // Preserve components supplied by an earlier owner or a previous setup batch.
    if (!sim.world().has<T>(e)) sim.world().add<T>(e,value);
}
} // namespace physics_detail

// Setup only. No systems, resources or empty schemas for maps without these features.
inline void installPhysics(Simulation& sim, std::span<const Binding> bindings) {
    bool magnets = false, resonators = false, projections = false;
    for (const auto& binding : bindings) {
        const auto e = binding.entity;
        if (!binding.spec || !binding.spec->id || !sim.world().alive(e)) continue;
        const std::string_view id = binding.spec->id;
        std::array<int,4> v{};
        if (id == "Polaris" && physics_detail::values(binding.config,polarisFields,v)) {
            const polaris::Magnet m{static_cast<polaris::Pole>(v[0]),Real::fromRatio(v[1],100),
                                    Real::fromRatio(v[2],100),Real::fromInt(v[3])};
            physics_detail::attach(sim,e,"polaris.magnet",magnets,m);
        } else if (id == "Resonance" && physics_detail::values(binding.config,resonanceFields,v)) {
            const resonance::Resonator r{Real::fromInt(v[0]),Real::fromInt(v[1]),
                                         Real::fromRatio(v[2],100),Real::fromRatio(v[3],100)};
            physics_detail::attach(sim,e,"resonance.resonator",resonators,r);
        } else if (id == "Umbra" && physics_detail::values(binding.config,umbraFields,v)) {
            const Real y = Real::fromRatio(v[2],100), h = Real::fromRatio(v[3],100);
            umbra::Projection p;
            p.source = {Real::fromRatio(v[0],100),Real::fromRatio(v[1],100),{}};
            p.caster = {{{-h,y,-h},{h,y,-h},{{},y,h}}};
            physics_detail::attach(sim,e,"umbra.projection",projections,p);
        }
    }
}
} // namespace aiverse::lib::mechanics::authoring
