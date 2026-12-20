#pragma once
#include "engine/mechanics/EcsTransmuteBody.h"
#include "engine/sim/Simulation.h"

namespace aiverse::lib::mechanics::transmute {

namespace detail {

template<class Property>
bool validEndpoint(const World& world, Entity entity, Real minimum, Real maximum) {
    const auto* body = world.tryGetConst<BodyProperties>(entity);
    const auto* rule = world.tryGetConst<Property>(entity);
    const auto* access = world.tryGetConst<TransferAccess<Property>>(entity);
    const auto* slot = world.tryGetConst<Lease<Property>>(entity);
    if (!body || !rule || !access || !slot || rule->minimum < minimum || rule->maximum > maximum ||
        !accepts(*rule, body->*Property::member)) return false;
    if (!slot->sequence) return true;
    if (entity != slot->source && entity != slot->target) return false;
    if (entity == slot->source && access->lastSent != slot->sequence) return false;
    if (!accepts(*rule, slot->original)) return false;
    const Entity peer = entity == slot->source ? slot->target : slot->source;
    // A snapshot between entity destruction and cleanup legitimately has one orphan.
    return !world.alive(peer) || matches(*slot, world.tryGetConst<Lease<Property>>(peer));
}

template<class Property>
bool complete(const World& world, size_t count) {
    return world.countExisting<Property>() == count &&
           world.countExisting<TransferAccess<Property>>() == count &&
           world.countExisting<Lease<Property>>() == count;
}

inline bool validateBodies(const World& world, std::string& error) {
    const auto count = world.countExisting<BodyProperties>();
    bool valid = complete<Mass>(world, count) && complete<Restitution>(world, count);
    world.eachExistingConst<BodyProperties>([&](Entity entity, const BodyProperties& body) {
        valid = valid && validBody(body) &&
            validEndpoint<Mass>(world, entity, Real::fromRatio(1, 1000), 10000_fx) &&
            validEndpoint<Restitution>(world, entity, Real{}, 1_fx);
    });
    if (!valid) error = "inconsistent property bounds, permissions or lease pair";
    return valid;
}

} // namespace detail

// Register once at setup, before body consumers. Opting in changes the set of
// persistent schemas. Existing worlds do not receive them implicitly.
inline void registerBodies(Simulation& sim) {
    sim.registerPersistentComponent<BodyProperties>("transmute.body");
    sim.registerPersistentComponent<Mass>("transmute.mass.rule");
    sim.registerPersistentComponent<Restitution>("transmute.restitution.rule");
    sim.registerPersistentComponent<TransferAccess<Mass>>("transmute.mass.access");
    sim.registerPersistentComponent<TransferAccess<Restitution>>("transmute.restitution.access");
    sim.registerPersistentComponent<Lease<Mass>>("transmute.mass.lease");
    sim.registerPersistentComponent<Lease<Restitution>>("transmute.restitution.lease");
    sim.addPersistentLoadValidator("transmute", detail::validateBodies);
    sim.addSystem(SystemAccess::named("transmute.return")
        .write<BodyProperties, Lease<Mass>, Lease<Restitution>>().stage("transmute.return"),
        [](Simulation& current) { advanceBodies(current.world(), current.tick()); });
}

inline void io(Archive& a, ActionBudget& budget) {
    auto item = budget;
    a(item.credits, item.cost, item.maxDurationTicks);
    if (!a.writing() && a.ok()) budget = item;
}

// Optional eighth schema. Leave it unregistered on projects without budgets.
inline void registerActionBudget(Simulation& sim) {
    sim.registerPersistentComponent<ActionBudget>("transmute.budget");
}

enum class BodyField : uint8_t { Mass, Restitution };
enum class BodyAction : uint8_t { Exchange, Transfer, Copy, Cancel };

// The host allocates the command type. The transfer sequence is the operation
// identity, separate from the transport's per-player ordering. For cancellation
// retain both original handles and the original sequence.
inline Command bodyCommand(uint16_t type, uint8_t player, BodyField field, BodyAction action,
                           Transfer request, uint32_t duration = 0) {
    Command c;
    c.type = type;
    c.player = player;
    c.units = {request.source};
    c.target = request.target;
    c.param = int64_t(action);
    c.args = {int64_t(field), int64_t(request.amount.bits()), int64_t(request.sequence), int64_t(duration)};
    return c;
}

namespace detail {

template<class Property>
Result apply(World& world, BodyAction action, Transfer request, uint32_t tick, uint32_t duration) {
    // Simulation dispatches commands before systems. Resolve touched slots at
    // the same boundary, without scanning every entity for every command.
    advanceEndpoint<Property>(world, request.source, tick);
    advanceEndpoint<Property>(world, request.target, tick);
    switch (action) {
    case BodyAction::Exchange:
        return duration ? leaseExchange<Property>(world, request, tick, duration)
                        : exchange<Property>(world, request);
    case BodyAction::Transfer:
        return duration ? leaseTransfer<Property>(world, request, tick, duration)
                        : transfer<Property>(world, request);
    case BodyAction::Copy:
        return duration ? leaseCopy<Property>(world, request, tick, duration)
                        : copy<Property>(world, request);
    case BodyAction::Cancel: {
        const auto* slot = world.tryGetConst<Lease<Property>>(request.source);
        if (!slot || slot->target != request.target) return Result::NotActive;
        return cancel<Property>(world, request.source, request.sequence);
    }
    }
    return Result::InvalidOperation;
}

} // namespace detail

// Invoke from the host's applyCommand callback. Authorization must check both
// handles and the operation against this player's current rights.
template<class Authorize>
Result applyBodyCommand(Simulation& sim, const Command& c, uint16_t type, Authorize authorize) {
    if (!type || type == kLiveEditCommand || type == kSetSeatController || c.type != type ||
        c.tick != sim.tick() || !c.player || c.flags || c.units.size() != 1 || c.args.size() != 4 ||
        c.param < 0 || c.param > int64_t(BodyAction::Cancel) ||
        c.args[0] < 0 || c.args[0] > int64_t(BodyField::Restitution) ||
        c.args[2] <= 0 || c.args[3] < 0 || c.args[3] > UINT32_MAX) return Result::InvalidOperation;
    const auto action = BodyAction(c.param);
    const Transfer request{c.units.front(), c.target, realFromBits(uint64_t(c.args[1])), uint64_t(c.args[2])};
    const auto duration = uint32_t(c.args[3]);
    if (action == BodyAction::Cancel && (duration || request.amount != Real{}))
        return Result::InvalidOperation;
    World& world = sim.world();
    if (!world.alive(request.source) || !world.alive(request.target)) return Result::InvalidEntity;
    if (request.source == request.target) return Result::SameEntity;
    if (!authorize(std::as_const(world), c)) return Result::TransferDenied;
    return BodyField(c.args[0]) == BodyField::Mass
        ? detail::apply<Mass>(world, action, request, sim.tick(), duration)
        : detail::apply<Restitution>(world, action, request, sim.tick(), duration);
}

// Call once during GameModule setup, after declaring existing command access
// and before registering contact consumers. The caller reserves its command ID.
template<class Authorize>
bool installBodies(Simulation& sim, uint16_t type, Authorize authorize, SystemAccess rights = {}) {
    if (!type || type == kLiveEditCommand || type == kSetSeatController) return false;
    for (const auto& schema : sim.persistentSchemas())
        if (schema.id.starts_with("transmute.") && schema.id != "transmute.budget") return false;
    if (!sim.registerSharedCommandHandler(type, [type, authorize = std::move(authorize)]
        (Simulation& current, const Command& command) {
            applyBodyCommand(current, command, type, authorize);
        })) return false;

    registerBodies(sim);
    SystemAccess access = sim.commandAccess() ? *sim.commandAccess()
        : SystemAccess::named("commands").stage("commands");
    access.include(rights).read<Mass, Restitution>()
        .write<BodyProperties, Lease<Mass>, Lease<Restitution>,
               TransferAccess<Mass>, TransferAccess<Restitution>, ActionBudget>().hasOrderedEffects();
    sim.setCommandAccess(std::move(access));
    return true;
}

} // namespace aiverse::lib::mechanics::transmute
