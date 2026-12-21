#pragma once

#include "Chronos.h"
#include "engine/sim/Simulation.h"

namespace aiverse::lib::mechanics {

// Include in the host's command access alongside its own action/initialization writes.
inline SystemAccess chronosCommandAccess() {
    return SystemAccess::named("chronos.commands").write<ChronosClip>()
        .changesStructure().hasOrderedEffects();
}

// Trusted setup or command barrier. The host resolves the controlling seat.
[[nodiscard]] inline bool beginChronosRecording(Simulation& sim, Entity source, uint8_t player) {
    auto& world = sim.world();
    if (!player || !world.alive(source) || world.has<ChronosClip>(source) ||
        !sim.tickRate() || sim.tickRate() > kChronosMaxRate) return false;
    auto& clip = world.add<ChronosClip>(source);
    clip.source = source;
    clip.player = player;
    clip.tickRate = sim.tickRate();
    clip.firstTick = sim.tick();
    return true;
}

// Call only after ordinary admission. A false result skips recording, never
// cancels the real action. Only the first eligible action in a tick is retained.
[[nodiscard]] inline bool captureChronosAction(Simulation& sim, const Command& accepted) {
    if (accepted.units.size() != 1) return false;
    auto* clip = sim.world().tryGet<ChronosClip>(accepted.units.front());
    return clip && clip->tickRate == sim.tickRate() &&
           recordChronos(*clip, sim.world(), sim.tick(), &accepted);
}

// Create only at an authorized structural barrier. The host adds the allowed
// gameplay components before playback. No inventory or rights are cloned.
[[nodiscard]] inline Entity spawnChronosDouble(Simulation& sim, Entity source, uint8_t player,
                                              uint32_t limit) {
    auto& world = sim.world();
    const auto* recording = world.tryGetConst<ChronosClip>(source);
    if (!recording || recording->source != source || recording->actor.valid() ||
        recording->player != player || recording->tickRate != sim.tickRate() ||
        !limit || limit > 8 || recording->frames.empty() || !valid(*recording)) return {};
    const uint64_t end = uint64_t(recording->firstTick) + recording->frames.size();
    // The trigger may follow another accepted source action in the command phase.
    if (end < sim.tick() || end > uint64_t(sim.tick()) + 1 ||
        end + recording->frames.size() > uint64_t(UINT32_MAX) + 1) return {};
    uint32_t active = 0;
    world.eachExistingConst<ChronosClip>([&](Entity, const ChronosClip& item) {
        if (item.source == source && item.actor.valid()) ++active;
    });
    if (active >= limit) return {};
    auto copy = *recording;
    const auto actor = world.create();
    if (!startChronos(copy, world, actor, uint32_t(end))) {
        world.destroyLater(actor);
        return {};
    }
    world.add<ChronosClip>(actor, std::move(copy));
    return actor;
}

// Opt in per recording source. Register the component for persistence and
// declare its write access at the command barrier. A retry can carry a new
// transport seq, so the accepted application serial belongs to the source.
struct ChronosAdmission { uint32_t accepted = 0; };
inline void io(Archive& ar, ChronosAdmission& state) { ar(state.accepted); }

[[nodiscard]] inline Command chronosSpawnRequest(uint16_t type, uint8_t player,
        Entity source, uint32_t issued, uint32_t serial) {
    Command cmd;
    cmd.type = type;
    cmd.player = player;
    cmd.tick = issued;
    cmd.units = {source};
    cmd.args = {issued, serial};
    return cmd;
}

// Use in the real command handler only, never the playback callback. The
// transport authenticates player, the host rechecks control at the due tick.
// GPU-TWIN: exempt — ordered admission of one structural command.
// SIMD: exempt — application serials and ownership are sequential checks.
template<class Authorize>
[[nodiscard]] Entity confirmChronosSpawn(Simulation& sim, const Command& cmd,
        uint16_t type, uint32_t limit, Authorize authorize) {
    if (!type || cmd.type != type || !cmd.player || cmd.units.size() != 1 || cmd.flags ||
        cmd.target != kNullEntity || cmd.point != Vec3{} || cmd.param || cmd.args.size() != 2 ||
        cmd.args[0] < 0 || cmd.args[0] > UINT32_MAX || cmd.args[1] <= 0 ||
        cmd.args[1] > UINT32_MAX || cmd.tick != sim.tick() ||
        uint64_t(cmd.args[0]) + sim.config().inputDelayTicks != cmd.tick) return {};
    auto& world = sim.world();
    const auto source = cmd.units.front();
    const auto* receipt = world.tryGetConst<ChronosAdmission>(source);
    if (!receipt || int64_t(receipt->accepted) + 1 != cmd.args[1] ||
        !authorize(static_cast<const World&>(world), source, cmd.player)) return {};
    const auto actor = spawnChronosDouble(sim, source, cmd.player, limit);
    if (actor.valid()) world.get<ChronosAdmission>(source).accepted = uint32_t(cmd.args[1]);
    return actor;
}

inline bool chronosSourcePresent(const World& world, const ChronosClip& c) {
    const auto* recording = world.tryGetConst<ChronosClip>(c.source);
    return recording && !recording->actor.valid() && recording->source == c.source &&
           recording->player == c.player && recording->tickRate == c.tickRate;
}

// Host-authorized command boundary. Keep the actor and all leases alive
// until the registered cleanup has released every device exactly once.
[[nodiscard]] inline bool cancelChronosDouble(Simulation& sim, Entity source, Entity actor, uint8_t player) {
    auto& world = sim.world();
    if (!world.alive(source) || !world.alive(actor) || !player) return false;
    auto* clip = world.tryGet<ChronosClip>(actor);
    if (!clip || clip->actor != actor || clip->source != source || clip->player != player ||
        !chronosSourcePresent(world, *clip) || clip->cursor >= clip->frames.size()) return false;
    clip->cursor = uint32_t(clip->frames.size());
    return true;
}

// Register once during setup, before movement and interaction consumers.
// Dispatch is the same checked owner function used by player commands. It
// consumes or refuses an intent now, without injecting a second replay input.
// The callback may not mutate the clip pool. Defer structural work.
// GPU-TWIN: exempt — ordered per-command admission and ECS lifetime management.
// SIMD: exempt — serial callbacks can compete for the same item or device.
template<class Dispatch>
void addChronosPlayback(Simulation& sim, Dispatch dispatch, SystemAccess owner) {
    sim.registerPersistentComponent<ChronosClip>("chronos.clip", 1);
    sim.addSystem(SystemAccess::named("chronos.playback").write<ChronosClip>()
        .include(owner).hasOrderedEffects().stage("input"),
        [dispatch = std::move(dispatch)](Simulation& current) {
            auto& world = current.world();
            const auto tick = current.tick();
            std::vector<Entity> actors;
            world.eachExisting<ChronosClip>([&](Entity entity, ChronosClip& c) {
                if (c.tickRate != current.tickRate()) return;
                if (!c.actor.valid()) {
                    if (c.source == entity && uint64_t(c.firstTick) + c.frames.size() == tick)
                        (void)recordChronos(c, world, tick, nullptr);
                    return;
                }
                if (entity == c.actor && chronosSourcePresent(world, c)) actors.push_back(entity);
            });
            // A sparse pool's dense order can change on deletion and restore.
            // Live commands have already run. Let the ordinary action owner
            // arbitrate conflicting doubles in ascending generational order.
            std::sort(actors.begin(), actors.end(), [](Entity a, Entity b) {
                return a.packed() < b.packed();
            });
            for (auto entity : actors) {
                auto& clip = world.get<ChronosClip>(entity);
                auto result = stepChronos(clip, world, tick);
                if (result.proposal) dispatch(current, *result.proposal);
            }
        });
}

// Register after all consumers. Release held devices before the structural flush.
template<class Release>
void addChronosCleanup(Simulation& sim, Release release, SystemAccess owner) {
    sim.addSystem(SystemAccess::named("chronos.cleanup").read<ChronosClip>()
        .include(owner).hasOrderedEffects().changesStructure().stage("cleanup"),
        [release = std::move(release)](Simulation& current) {
            auto& world = current.world();
            world.eachExistingConst<ChronosClip>([&](Entity entity, const ChronosClip& c) {
                if (!c.actor.valid() || c.actor != entity) return;
                if (c.tickRate == current.tickRate() && chronosSourcePresent(world, c) &&
                    c.cursor < c.frames.size() && uint64_t(c.startTick) + c.cursor > current.tick()) return;
                release(current, entity);
                world.destroyLater(entity);
            });
        });
}

} // namespace aiverse::lib::mechanics
