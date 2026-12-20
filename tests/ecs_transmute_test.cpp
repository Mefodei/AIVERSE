#include "engine/mechanics/EcsTransmuteLease.h"
#include "tests/AlwaysCheck.h"
#include <limits>

using namespace aiverse;
namespace tx = aiverse::lib::mechanics::transmute;

namespace {
struct Prop {
    Real mass{};
    Real bounce{};
    bool operator==(const Prop&) const = default;
};
using Mass = tx::Rule<Prop, &Prop::mass, units::Unit::Kilogram>;
using Bounce = tx::Rule<Prop, &Prop::bounce, units::Unit::Ratio, true>;

void exercise(bool cow) {
    World world;
    world.enableCowSnapshots(cow);
    const Entity coin = world.create();
    const Entity weight = world.create();
    const Prop light{1_fx, 0_fx};
    const Prop heavy{9_fx, 1_fx};
    world.add<Prop>(coin, light);
    world.add<Prop>(weight, heavy);
    world.add<Mass>(coin, Mass{1_fx, 9_fx, true});
    world.add<Bounce>(weight, Bounce{0_fx, 1_fx, true});
    world.trackComponentChanges<Prop>();
    const auto checkOriginal = [&](const World& state) {
        AIVERSE_TEST_CHECK(*state.tryGetConst<Prop>(coin) == light);
        AIVERSE_TEST_CHECK(*state.tryGetConst<Prop>(weight) == heavy);
        AIVERSE_TEST_CHECK(state.peekComponentChanges<Prop>().entities.empty());
    };
    using enum tx::Result;
    const auto reject = [&](tx::Result expected) {
        AIVERSE_TEST_CHECK(tx::preview<Mass>(world, coin, weight) == expected);
        AIVERSE_TEST_CHECK(tx::exchange<Mass>(world, coin, weight) == expected);
        checkOriginal(world);
    };
    reject(MissingRule);
    world.add<Mass>(weight, Mass{1_fx, 9_fx, false});
    reject(Disabled);
    world.get<Mass>(weight).enabled = true;
    AIVERSE_TEST_CHECK(tx::preview<Mass>(world, coin, weight) == Allowed);
    world.get<Mass>(weight).minimum = 2_fx;
    reject(OutOfRange); // The earlier preview cannot bypass the receiving limit.
    world.get<Mass>(weight).minimum = 10_fx;
    reject(InvalidRange);
    world.get<Mass>(weight).minimum = 1_fx;
    world.get<Mass>(coin).maximum = 8_fx;
    reject(OutOfRange);
    world.get<Mass>(coin).minimum = 2_fx;
    reject(InvalidValue);
#if AIVERSE_NUMERIC_FLOAT
    world.get<Mass>(coin).maximum = Real::fromDouble(std::numeric_limits<double>::infinity());
    reject(InvalidRange);
#endif
    world.get<Mass>(coin) = Mass{1_fx, 9_fx, true};
    AIVERSE_TEST_CHECK(tx::exchange<Mass>(world, coin, coin) == SameEntity);
    AIVERSE_TEST_CHECK(tx::exchange<Mass>(world, coin, world.create()) == MissingProperty);
    AIVERSE_TEST_CHECK(tx::exchange<Mass>(world, coin, kNullEntity) == InvalidEntity);
    const World before = world;
    AIVERSE_TEST_CHECK(tx::exchange<Mass>(world, coin, weight) == Allowed);
    AIVERSE_TEST_CHECK((*world.tryGetConst<Prop>(coin) == Prop{9_fx, 0_fx}));
    AIVERSE_TEST_CHECK((*world.tryGetConst<Prop>(weight) == Prop{1_fx, 1_fx}));
    const auto changed = world.drainComponentChanges<Prop>();
    AIVERSE_TEST_CHECK(changed.entities.size() == 2 && changed.entities.contains(coin.packed())
        && changed.entities.contains(weight.packed()));
    checkOriginal(before);
    AIVERSE_TEST_CHECK(tx::exchange<Mass>(world, weight, coin) == Allowed);
    world.drainComponentChanges<Prop>();
    checkOriginal(world);
    world.destroy(weight);
    const Entity replacement = world.create();
    AIVERSE_TEST_CHECK(replacement.index == weight.index && replacement != weight);
    world.add<Prop>(replacement, heavy);
    world.add<Mass>(replacement, Mass{1_fx, 9_fx, true});
    world.drainComponentChanges<Prop>();
    AIVERSE_TEST_CHECK(tx::exchange<Mass>(world, coin, weight) == InvalidEntity);
    AIVERSE_TEST_CHECK(*world.tryGetConst<Prop>(replacement) == heavy);
    AIVERSE_TEST_CHECK(*world.tryGetConst<Prop>(coin) == light);
    AIVERSE_TEST_CHECK(world.peekComponentChanges<Prop>().entities.empty());
}

void exerciseTransfer(bool cow) {
    using enum tx::Result;
    using Access = tx::TransferAccess<Mass>;
    World world;
    world.enableCowSnapshots(cow);
    const Entity source = world.create();
    const Entity target = world.create();
    world.add<Prop>(source, Prop{8_fx, 1_fx});
    world.add<Prop>(target, Prop{2_fx, 0_fx});
    world.add<Mass>(source, Mass{1_fx, 9_fx, true});
    world.add<Mass>(target, Mass{1_fx, 9_fx, true});
    world.add<Access>(source, Access{true, false});
    world.trackComponentChanges<Prop>();
    world.trackComponentChanges<Access>();
    const auto reject = [&](tx::Transfer command, tx::Result expected) {
        const auto beforeSource = *world.tryGetConst<Prop>(source);
        const auto beforeTarget = *world.tryGetConst<Prop>(target);
        const auto beforeSeq = world.tryGetConst<Access>(source)->lastSent;
        world.drainComponentChanges<Prop>();
        world.drainComponentChanges<Access>();
        AIVERSE_TEST_CHECK(tx::previewTransfer<Mass>(world, command) == expected);
        AIVERSE_TEST_CHECK(tx::transfer<Mass>(world, command) == expected);
        AIVERSE_TEST_CHECK(*world.tryGetConst<Prop>(source) == beforeSource);
        AIVERSE_TEST_CHECK(*world.tryGetConst<Prop>(target) == beforeTarget);
        AIVERSE_TEST_CHECK(world.tryGetConst<Access>(source)->lastSent == beforeSeq);
        AIVERSE_TEST_CHECK(world.peekComponentChanges<Prop>().entities.empty());
        AIVERSE_TEST_CHECK(world.peekComponentChanges<Access>().entities.empty());
    };
    const tx::Transfer first{source, target, Real::fromRatio(3, 2), 7};
    reject(first, TransferDenied);
    world.add<Access>(target, Access{false, true});
    reject({target, source, 1_fx, 1}, TransferDenied);
    reject({source, source, 1_fx, 1}, SameEntity);
    reject({source, target, 1_fx, 0}, StaleSequence);
    reject({source, target, 0_fx, 1}, InvalidAmount);
    reject({source, target, -1_fx, 1}, InvalidAmount);
    reject({source, target, 8_fx, 1}, InsufficientQuantity);
    AIVERSE_TEST_CHECK(tx::previewTransfer<Mass>(world, first) == Allowed);
    world.get<Mass>(target).maximum = 3_fx;
    reject(first, InsufficientCapacity);
    world.get<Mass>(target).maximum = 9_fx;
    const World before = world;
    AIVERSE_TEST_CHECK(tx::transfer<Mass>(world, first) == Allowed);
    AIVERSE_TEST_CHECK(world.tryGetConst<Prop>(source)->mass == Real::fromRatio(13, 2));
    AIVERSE_TEST_CHECK(world.tryGetConst<Prop>(target)->mass == Real::fromRatio(7, 2));
    AIVERSE_TEST_CHECK(world.tryGetConst<Access>(source)->lastSent == 7);
    AIVERSE_TEST_CHECK(world.tryGetConst<Access>(target)->lastSent == 0);
    AIVERSE_TEST_CHECK(world.peekComponentChanges<Prop>().entities.size() == 2);
    AIVERSE_TEST_CHECK(world.peekComponentChanges<Access>().entities.size() == 1);
    reject(first, StaleSequence);
    reject({source, target, 1_fx, 6}, StaleSequence);
    world = before;
    AIVERSE_TEST_CHECK(tx::transfer<Mass>(world, first) == Allowed);
    AIVERSE_TEST_CHECK(tx::transfer<Mass>(world, {source, target, Real::fromRatio(11, 2), 8}) == Allowed);
    AIVERSE_TEST_CHECK((*world.tryGetConst<Prop>(source) == Prop{1_fx, 1_fx}));
    AIVERSE_TEST_CHECK((*world.tryGetConst<Prop>(target) == Prop{9_fx, 0_fx}));

#if AIVERSE_NUMERIC_FLOAT
    const auto high = Real::fromDouble(std::numeric_limits<double>::max());
    const auto low = -high;
    reject({source, target, Real::fromDouble(std::numeric_limits<double>::quiet_NaN()), 9}, InvalidAmount);
    reject({source, target, Real::fromDouble(std::numeric_limits<double>::infinity()), 9}, InvalidAmount);
#else
    const auto high = Real::fromRaw(std::numeric_limits<int64_t>::max());
    const auto low = Real::fromRaw(std::numeric_limits<int64_t>::min());
#endif
    world.get<Mass>(source) = Mass{low, high, true};
    world.get<Mass>(target) = Mass{low, high, true};
    world.get<Prop>(source).mass = low;
    world.get<Prop>(target).mass = 0_fx;
    reject({source, target, high, 9}, Overflow);
    world.get<Prop>(source).mass = high;
    world.get<Prop>(target).mass = high;
    reject({source, target, high, 9}, Overflow);
#if AIVERSE_NUMERIC_FLOAT
    world.get<Prop>(source).mass = 2_fx;
    reject({source, target, 1_fx, 9}, Inexact);
    world.get<Prop>(target).mass = 1_fx;
    world.get<Prop>(source).mass = high;
    reject({source, target, 1_fx, 9}, Inexact);
#endif
}

template<class T>
T throughArchive(T input) {
    std::string bytes;
    Archive out(&bytes);
    out(input);
    AIVERSE_TEST_CHECK(out.ok());
    T copy{};
    Archive in(bytes);
    in(copy);
    AIVERSE_TEST_CHECK(in.ok() && in.remaining() == 0);
    bytes.pop_back();
    Archive truncated(bytes);
    truncated(copy);
    AIVERSE_TEST_CHECK(!truncated.ok());
    return copy;
}

void exerciseLease(bool cow) {
    using enum tx::Result;
    using Slot = tx::Lease<Mass>;
    using Access = tx::TransferAccess<Mass>;
    World world;
    world.enableCowSnapshots(cow);
    const Entity a = world.create();
    const Entity b = world.create();
    const Entity c = world.create();
    for (Entity e : {a, b, c}) {
        world.add<Prop>(e, e == a ? Prop{8_fx, 1_fx} : Prop{2_fx, 0_fx});
        world.add<Mass>(e, Mass{1_fx, 9_fx, true});
        world.add<Access>(e, Access{true, true});
        world.add<Bounce>(e, Bounce{0_fx, 1_fx, true});
        world.add<tx::TransferAccess<Bounce>>(e, tx::TransferAccess<Bounce>{true, true, 0, true});
        world.add<tx::Lease<Bounce>>(e);
    }
    const auto mass = [&](Entity e) { return world.tryGetConst<Prop>(e)->mass; };
    const auto bounce = [&](Entity e) { return world.tryGetConst<Prop>(e)->bounce; };
    const tx::Transfer move{a, b, 3_fx, 1};
    const tx::Transfer swap{a, b, {}, 2};
    world.add<Slot>(a);
    AIVERSE_TEST_CHECK(tx::leaseTransfer<Mass>(world, move, 10, 4) == MissingLease);
    world.add<Slot>(b);
    AIVERSE_TEST_CHECK(tx::leaseTransfer<Mass>(world, move, 10, 0) == InvalidDuration);
    AIVERSE_TEST_CHECK(tx::leaseTransfer<Mass>(world, move, UINT32_MAX - 2, 4) == InvalidDuration);
    AIVERSE_TEST_CHECK(tx::copy<Mass>(world, swap) == CopyDenied);
    AIVERSE_TEST_CHECK(tx::leaseTransfer<Mass>(world, move, 10, 4) == Allowed);
    AIVERSE_TEST_CHECK(mass(a) == 5_fx && mass(b) == 5_fx);
    AIVERSE_TEST_CHECK(tx::exchange<Mass>(world, c, a) == Locked);
    AIVERSE_TEST_CHECK(tx::transfer<Mass>(world, {b, c, 1_fx, 3}) == Locked);
    AIVERSE_TEST_CHECK(tx::leaseExchange<Mass>(world, swap, 11, 3) == Locked);
    AIVERSE_TEST_CHECK(tx::leaseCopy<Bounce>(world, swap, 10, 2) == Allowed);
    AIVERSE_TEST_CHECK(bounce(a) == 1_fx && bounce(b) == 1_fx);
    AIVERSE_TEST_CHECK(tx::cancel<Mass>(world, b, 1) == NotActive);
    AIVERSE_TEST_CHECK(tx::cancel<Mass>(world, a, 2) == NotActive);
    const World checkpoint = world;
    tx::advance<Bounce>(world, 12);
    tx::advance<Mass>(world, 13);
    AIVERSE_TEST_CHECK(bounce(b) == 0_fx && mass(b) == 5_fx);
    for (Entity e : {a, b}) {
        world.get<Slot>(e) = throughArchive(*world.tryGetConst<Slot>(e));
        world.get<Access>(e) = throughArchive(*world.tryGetConst<Access>(e));
        world.get<Mass>(e) = throughArchive(*world.tryGetConst<Mass>(e));
    }
    tx::advance<Mass>(world, 14);
    AIVERSE_TEST_CHECK(tx::cancel<Mass>(world, a, 1) == NotActive);
    AIVERSE_TEST_CHECK(mass(a) == 8_fx && mass(b) == 2_fx);
    AIVERSE_TEST_CHECK(tx::leaseTransfer<Mass>(world, move, 15, 2) == StaleSequence);
    AIVERSE_TEST_CHECK(tx::leaseExchange<Mass>(world, swap, 15, 3) == Allowed);
    AIVERSE_TEST_CHECK(mass(a) == 2_fx && mass(b) == 8_fx);
    AIVERSE_TEST_CHECK(tx::cancel<Mass>(world, a, 1) == NotActive);
    AIVERSE_TEST_CHECK(tx::cancel<Mass>(world, a, 2) == Allowed);
    AIVERSE_TEST_CHECK(tx::exchange<Mass>(world, {a, b, {}, 3}) == Allowed);
    tx::advance<Mass>(world, 18);
    AIVERSE_TEST_CHECK(mass(a) == 2_fx && mass(b) == 8_fx);
    AIVERSE_TEST_CHECK(tx::copy<Bounce>(world, swap) == StaleSequence);
    world.get<tx::TransferAccess<Bounce>>(b).allowCopy = false;
    AIVERSE_TEST_CHECK(tx::copy<Bounce>(world, {a, b, {}, 3}) == CopyDenied);
    world.get<tx::TransferAccess<Bounce>>(b).allowCopy = true;
    AIVERSE_TEST_CHECK(tx::copy<Bounce>(world, {a, b, {}, 3}) == Allowed);
    AIVERSE_TEST_CHECK(bounce(a) == 1_fx && bounce(b) == 1_fx);
    for (Entity lost : {a, b}) {
        world = checkpoint;
        world.destroy(lost);
        const Entity replacement = world.create();
        AIVERSE_TEST_CHECK(replacement.index == lost.index && replacement != lost);
        world.add<Prop>(replacement, Prop{7_fx, 1_fx});
        world.add<Slot>(replacement);
        tx::advance<Mass>(world, 11);
        const Entity survivor = lost == a ? b : a;
        AIVERSE_TEST_CHECK(mass(survivor) == (lost == a ? 2_fx : 8_fx));
        AIVERSE_TEST_CHECK(!tx::locked<Mass>(world, survivor) && mass(replacement) == 7_fx);
    }
    world = checkpoint;
    tx::advance<Mass>(world, 14);
    AIVERSE_TEST_CHECK(mass(a) == 8_fx && mass(b) == 2_fx);
    auto malformed = *checkpoint.tryGetConst<Slot>(a);
    malformed.expires = malformed.started;
    std::string bytes;
    Archive bad(&bytes);
    bad(malformed);
    AIVERSE_TEST_CHECK(!bad.ok());
}

void exerciseBudget() {
    using enum tx::Result;
    World world;
    const auto a = world.create(), b = world.create();
    for (auto e : {a, b}) {
        world.add<Prop>(e, Prop{e == a ? 8_fx : 2_fx, 1_fx});
        world.add<Mass>(e, Mass{1_fx, 9_fx, true});
        world.add<tx::TransferAccess<Mass>>(e, tx::TransferAccess<Mass>{true, true});
        world.add<tx::Lease<Mass>>(e);
    }
    world.add<tx::ActionBudget>(a, tx::ActionBudget{3, 2, 4});
    world.add<tx::ActionBudget>(b, tx::ActionBudget{0, 0, 2});
    const tx::Transfer move{a, b, 3_fx, 1};
    const auto balance = [&] { return world.tryGetConst<tx::ActionBudget>(a)->credits; };
    world.trackComponentChanges<tx::ActionBudget>();
    AIVERSE_TEST_CHECK(tx::transfer<Mass>(world, move) == InvalidDuration);
    AIVERSE_TEST_CHECK(tx::exchange<Mass>(world, b, a) == InvalidDuration);
    AIVERSE_TEST_CHECK(tx::leaseTransfer<Mass>(world, move, 10, 3) == InvalidDuration);
    AIVERSE_TEST_CHECK(tx::previewAction<Mass>(world, tx::Operation::Transfer, move, 10, 2) == Allowed);
    AIVERSE_TEST_CHECK(tx::leaseTransfer<Mass>(world, {a, b, 8_fx, 1}, 10, 2) == InsufficientQuantity);
    AIVERSE_TEST_CHECK(world.peekComponentChanges<tx::ActionBudget>().entities.empty());
    AIVERSE_TEST_CHECK(tx::leaseTransfer<Mass>(world, move, 10, 2) == Allowed);
    AIVERSE_TEST_CHECK(balance() == 1);
    AIVERSE_TEST_CHECK(tx::cancel<Mass>(world, a, 1) == Allowed);
    AIVERSE_TEST_CHECK(tx::leaseTransfer<Mass>(world, move, 11, 2) == StaleSequence);
    AIVERSE_TEST_CHECK(tx::leaseTransfer<Mass>(world, {a, b, 1_fx, 2}, 11, 2) == InsufficientCredits);
    tx::advance<Mass>(world, 12);
    AIVERSE_TEST_CHECK(balance() == 1 && world.tryGetConst<Prop>(a)->mass == 8_fx);
    world.get<tx::ActionBudget>(a) = tx::ActionBudget{UINT64_MAX, UINT64_MAX, 0};
    world.get<tx::ActionBudget>(b).maxDurationTicks = 0;
    AIVERSE_TEST_CHECK(tx::exchange<Mass>(world, a, b) == Allowed);
    AIVERSE_TEST_CHECK(balance() == 0);
    AIVERSE_TEST_CHECK(tx::exchange<Mass>(world, a, b) == InsufficientCredits);
}
} // namespace

int main() {
    exercise(false);
    exercise(true);
    exerciseTransfer(false);
    exerciseTransfer(true);
    exerciseLease(false);
    exerciseLease(true);
    exerciseBudget();
}
