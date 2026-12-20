#pragma once
#include "engine/mechanics/EcsTransmute.h"
#include "engine/core/Archive.h"

namespace aiverse::lib::mechanics::transmute {

template<class Property>
Result leaseExchange(World& world, Transfer command, uint32_t tick, uint32_t duration) {
    if (!duration) return Result::InvalidDuration;
    return detail::commit<Property>(world, Operation::Exchange, command, tick, duration);
}

template<class Property>
Result leaseTransfer(World& world, Transfer command, uint32_t tick, uint32_t duration) {
    if (!duration) return Result::InvalidDuration;
    return detail::commit<Property>(world, Operation::Transfer, command, tick, duration);
}

template<class Property>
Result leaseCopy(World& world, Transfer command, uint32_t tick, uint32_t duration) {
    if (!duration) return Result::InvalidDuration;
    return detail::commit<Property>(world, Operation::Copy, command, tick, duration);
}

namespace detail {

template<class Property>
bool matches(const Lease<Property>& slot, const Lease<Property>* peer) {
    return peer && peer->source == slot.source && peer->target == slot.target &&
           peer->sequence == slot.sequence && peer->started == slot.started && peer->expires == slot.expires;
}

// No structural writes. A recycled index cannot receive a previous generation's value.
template<class Property>
void restore(World& world, Entity entity, const Lease<Property>& token) {
    if (!matches(token, world.tryGetConst<Lease<Property>>(entity))) return;
    auto& slot = world.get<Lease<Property>>(entity);
    if (auto* owner = world.tryGet<typename Property::Component>(entity))
        owner->*Property::member = slot.original;
    slot = {};
}

} // namespace detail

template<class Property>
Result cancel(World& world, Entity source, uint64_t sequence) {
    const auto* slot = world.tryGetConst<Lease<Property>>(source);
    if (!sequence || !slot || slot->source != source || slot->sequence != sequence)
        return Result::NotActive;
    const auto token = *slot;
    detail::restore(world, token.source, token);
    detail::restore(world, token.target, token);
    return Result::Allowed;
}

// Run at the command boundary before new requests. A lease is active on
// [started, expires). Expiry, orphan cleanup and repeated calls are idempotent.
// GPU-TWIN: exempt — discrete lease lifecycle and generational handle checks.
// SIMD: exempt — dependent peer checks and sparse component writes.
template<class Property>
void advanceEndpoint(World& world, Entity entity, uint32_t tick) {
    using Slot = Lease<Property>;
    using Owner = typename Property::Component;
    const auto* slot = world.tryGetConst<Slot>(entity);
    if (!slot || !slot->sequence) return;
    const Entity peer = entity == slot->source ? slot->target : slot->source;
    if (tick >= slot->expires || !detail::matches(*slot, world.tryGetConst<Slot>(peer)) ||
        !world.has<Owner>(entity) || !world.has<Owner>(peer)) {
        const auto token = *slot;
        detail::restore(world, entity, token);
        detail::restore(world, peer, token);
    }
}

template<class Property>
void advance(World& world, uint32_t tick) {
    // Read through the const pool. Only expiring rows detach a shared COW page.
    world.eachExistingConst<Lease<Property>>([&](Entity entity, const Lease<Property>& slot) {
        if (slot.sequence) advanceEndpoint<Property>(world, entity, tick);
    });
}

// The persistent ECS registry supplies schema version, owner handle and numeric
// mode. Use the same field order for save, hash and load. Decode into a temporary.
template<class Owner, Real Owner::* Field, units::Unit Unit, bool Copyable>
void io(Archive& a, Rule<Owner, Field, Unit, Copyable>& value) {
    auto item = value;
    uint8_t enabled = item.enabled;
    a(item.minimum, item.maximum, enabled);
    if (!a.ok() || enabled > 1 || !detail::finite(item.minimum) ||
        !detail::finite(item.maximum) || item.minimum > item.maximum) return a.fail();
    item.enabled = enabled != 0;
    if (!a.writing()) value = item;
}

template<class Property>
void io(Archive& a, TransferAccess<Property>& value) {
    auto item = value;
    uint8_t send = item.send, receive = item.receive, copyable = item.allowCopy;
    a(send, receive, item.lastSent, copyable);
    if (!a.ok() || send > 1 || receive > 1 || copyable > 1 || (copyable && !Property::copyable))
        return a.fail();
    item.send = send != 0;
    item.receive = receive != 0;
    item.allowCopy = copyable != 0;
    if (!a.writing()) value = item;
}

template<class Property>
void io(Archive& a, Lease<Property>& value) {
    auto item = value;
    a(item.source, item.target, item.sequence, item.started, item.expires, item.original);
    if (!a.ok() || !detail::finite(item.original)) return a.fail();
    if (item.sequence) {
        if (!item.source.valid() || !item.target.valid() || item.source == item.target ||
            item.expires <= item.started) return a.fail();
    } else if (item.source != kNullEntity || item.target != kNullEntity ||
               item.started || item.expires || item.original != Real{}) {
        return a.fail();
    }
    if (!a.writing()) value = item;
}

} // namespace aiverse::lib::mechanics::transmute
