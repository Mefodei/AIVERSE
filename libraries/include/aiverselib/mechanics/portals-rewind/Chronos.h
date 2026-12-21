#pragma once

// CHRONOS records admitted semantic commands. Replaying a proposal still requires
// the host's normal ownership, action, resource and world checks on that tick.
#include "engine/mechanics/PolicyCommon.h"
#include "engine/sim/Command.h"
#include <algorithm>
#include <optional>

namespace aiverse::lib::mechanics {

// Type zero is an idle tick. Reserve a slot even when the actor did nothing.
struct ChronosFrame {
    uint16_t type = 0;
    uint8_t flags = 0;
    Entity target{};
    Vec3 point{};
    int64_t param = 0;
    bool operator==(const ChronosFrame&) const = default;
};

// Data-only component. Copy it once onto a double to detach its timeline.
struct ChronosClip {
    Entity source{};
    uint8_t player = 0;
    uint32_t tickRate = 0;
    uint32_t firstTick = 0;
    uint32_t oldest = 0;
    std::vector<ChronosFrame> frames;
    Entity actor{};
    uint32_t startTick = 0;
    uint32_t cursor = 0;
};

inline constexpr uint32_t kChronosMaxRate = 120;
inline constexpr uint32_t kChronosSeconds = 30;

inline bool valid(const ChronosFrame& f) {
    if (!f.type) return f == ChronosFrame{};
    return f.type != kSetSeatController && f.type != kLiveEditCommand &&
           !(f.flags & ~(kCmdQueue | kCmdAtPoint)) && (f.target.valid() || f.target == kNullEntity) &&
           policyBounded(f.point);
}

inline bool chronosShape(const ChronosClip& c) {
    if (!c.source.valid() || !c.player || !c.tickRate || c.tickRate > kChronosMaxRate) return false;
    const auto size = c.frames.size();
    const auto capacity = c.tickRate * kChronosSeconds;
    if (size > capacity || c.oldest >= capacity || (size < capacity && c.oldest != 0) ||
        uint64_t(c.firstTick) + size > uint64_t(UINT32_MAX) + 1) return false;
    if (!c.actor.valid()) return c.actor == kNullEntity && !c.cursor && !c.startTick;
    return size && c.actor != c.source && c.cursor <= size &&
           c.startTick >= uint64_t(c.firstTick) + size &&
           uint64_t(c.startTick) + size <= uint64_t(UINT32_MAX) + 1;
}

// GPU-TWIN: exempt — single command dispatch and bounded archive validation.
// SIMD: exempt — scalar control and save I/O, no bulk simulation kernel.
inline bool valid(const ChronosClip& c) {
    return chronosShape(c) && std::all_of(c.frames.begin(), c.frames.end(),
        [](const ChronosFrame& f) { return valid(f); });
}

// Pass nullptr for idle. Only already authorized single-actor commands without
// opaque scripts are supported. Refusal leaves the clip untouched.
[[nodiscard]] inline bool recordChronos(ChronosClip& c, const World& world, uint32_t tick, const Command* cmd) {
    if (!chronosShape(c) || c.actor.valid() || !world.alive(c.source) ||
        uint64_t(c.firstTick) + c.frames.size() != tick) return false;
    ChronosFrame frame;
    if (cmd) {
        if (cmd->tick != tick || cmd->player != c.player || cmd->units.size() != 1 ||
            cmd->units.front() != c.source || !cmd->type || !cmd->args.empty() ||
            (cmd->target.valid() && !world.alive(cmd->target))) return false;
        frame = {cmd->type, cmd->flags, cmd->target, cmd->point, cmd->param};
        if (!valid(frame)) return false;
    }
    const auto capacity = c.tickRate * kChronosSeconds;
    if (c.frames.empty()) c.frames.reserve(capacity);
    if (c.frames.size() < capacity) {
        c.frames.push_back(frame);
    } else {
        c.frames[c.oldest] = frame;
        c.oldest = (c.oldest + 1) % capacity;
        ++c.firstTick;
    }
    return true;
}

[[nodiscard]] inline bool startChronos(ChronosClip& c, const World& world, Entity actor, uint32_t tick) {
    if (!valid(c) || c.frames.empty() || c.actor.valid() || actor == c.source ||
        !world.alive(actor) || !world.alive(c.source) ||
        tick < uint64_t(c.firstTick) + c.frames.size() ||
        uint64_t(tick) + c.frames.size() > uint64_t(UINT32_MAX) + 1) return false;
    c.actor = actor;
    c.startTick = tick;
    return true;
}

enum class ChronosStep { Rejected, Idle, StaleTarget, Proposed };
struct ChronosResult {
    ChronosStep step = ChronosStep::Rejected;
    std::optional<Command> proposal;
};

[[nodiscard]] inline ChronosResult stepChronos(ChronosClip& c, const World& world, uint32_t tick) {
    if (!chronosShape(c) || !world.alive(c.actor) || c.cursor >= c.frames.size() ||
        uint64_t(c.startTick) + c.cursor != tick) return {};
    const auto& f = c.frames[(c.oldest + c.cursor) % c.frames.size()];
    if (!valid(f)) return {};
    ++c.cursor;
    if (!f.type) return {ChronosStep::Idle, {}};
    // A vanished target consumes its slot without delaying later actions.
    const auto target = f.target == c.source ? c.actor : f.target;
    if (target.valid() && !world.alive(target)) return {ChronosStep::StaleTarget, {}};
    Command command;
    command.tick = tick;
    command.player = c.player;
    command.type = f.type;
    command.flags = f.flags;
    command.units.push_back(c.actor);
    command.target = target;
    command.point = f.point;
    command.param = f.param;
    return {ChronosStep::Proposed, std::move(command)};
}

inline uint16_t stateKind(const ChronosClip&) { return 176; }
inline void io(Archive& a, ChronosClip& c) {
    auto mode = kNumericMode;
    a(mode, c.source, c.player, c.tickRate, c.firstTick, c.oldest, c.actor, c.startTick, c.cursor);
    const auto n = a.count(c.frames.size());
    if (!a.ok() || mode != kNumericMode || n > kChronosMaxRate * kChronosSeconds) {
        a.fail();
        return;
    }
    if (!a.writing()) c.frames.resize(n);
    for (auto& f : c.frames) {
        a(f.type, f.flags, f.target, f.point, f.param);
        if (!a.ok()) return;
    }
    if (!a.writing() && !valid(c)) a.fail();
}

} // namespace aiverse::lib::mechanics
