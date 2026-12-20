#pragma once
#include "engine/mechanics/EcsTransmuteLease.h"

namespace aiverse::lib::mechanics::transmute {

// Canonical inputs for the host's contact policy. Do not simultaneously derive
// these values from a Box3D body or shadow them on the presentation entity.
struct BodyProperties {
    Real massKg = 1_fx;
    Real restitution{};
};
using Mass = Rule<BodyProperties, &BodyProperties::massKg, units::Unit::Kilogram>;
using Restitution = Rule<BodyProperties, &BodyProperties::restitution, units::Unit::Ratio, true>;

inline bool validBody(const BodyProperties& body) {
    return body.massKg >= Real::fromRatio(1, 1000) && body.massKg <= 10000_fx &&
           body.restitution >= Real{} && body.restitution <= 1_fx;
}

inline void io(Archive& a, BodyProperties& body) {
    auto item = body;
    a(item.massKg, item.restitution);
    if (!a.ok() || !validBody(item)) return a.fail();
    if (!a.writing()) body = item;
}

template<class Property>
bool hasBodyRule(const World& world, Entity entity) {
    return world.has<Property>(entity) || world.has<TransferAccess<Property>>(entity) ||
           world.has<Lease<Property>>(entity);
}

// Setup only. Validate untrusted authored numbers before any scalar conversion.
// The caller owns entity creation and authorization. Never reset a live stream.
template<class Config>
bool installBody(World& world, Entity entity, const Config& config) {
    if (!world.alive(entity) || world.has<BodyProperties>(entity) ||
        hasBodyRule<Mass>(world, entity) || hasBodyRule<Restitution>(world, entity))
        return false;
    if (!(0.001 <= config.minMassKg && config.minMassKg <= config.massKg &&
          config.massKg <= config.maxMassKg && config.maxMassKg <= 10000.0 &&
          0.0 <= config.minRestitution && config.minRestitution <= config.restitution &&
          config.restitution <= config.maxRestitution && config.maxRestitution <= 1.0))
        return false;
    world.add<BodyProperties>(entity, BodyProperties{
        realFromDouble(config.massKg), realFromDouble(config.restitution)});
    world.add<Mass>(entity, Mass{realFromDouble(config.minMassKg), realFromDouble(config.maxMassKg),
                                  config.massEnabled});
    world.add<Restitution>(entity, Restitution{realFromDouble(config.minRestitution),
        realFromDouble(config.maxRestitution), config.restitutionEnabled});
    world.add<TransferAccess<Mass>>(entity, TransferAccess<Mass>{config.send, config.receive});
    world.add<TransferAccess<Restitution>>(entity,
        TransferAccess<Restitution>{config.send, config.receive, 0, config.allowCopy});
    world.add<Lease<Mass>>(entity);
    world.add<Lease<Restitution>>(entity);
    return true;
}

inline void advanceBodies(World& world, uint32_t tick) {
    advance<Mass>(world, tick);
    advance<Restitution>(world, tick);
}

} // namespace aiverse::lib::mechanics::transmute
