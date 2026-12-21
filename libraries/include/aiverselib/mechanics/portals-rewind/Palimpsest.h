#pragma once
#include <engine/nav/OffMeshLinks.h>
#include <aiverselib/mechanics/PortalsRewind.h>
#include "engine/core/ECS.h"
#include "engine/mechanics/StructureDestruction.h"
#include <type_traits>
#include <utility>

namespace aiverse::lib::mechanics {

// An absent piece has no reversible fields. Geometry, inventory, debris,
// template settings and counters remain with their current owners.
struct PalimpsestSample {
    bool present = false;
    int64_t health = 0, armor = 0;
    bool anchored = false;
    bool operator==(const PalimpsestSample&) const = default;
};

namespace palimpsest {
inline constexpr uint32_t maxTicks = 3600;
inline constexpr size_t sampleBytes = 18;

inline std::string encode(PalimpsestSample s) {
    std::string bytes;
    Archive out(&bytes);
    out(s.present, s.health, s.armor, s.anchored);
    return bytes;
}

inline std::optional<PalimpsestSample> decode(const std::string& bytes) {
    if (bytes.size() != sampleBytes) return std::nullopt;
    PalimpsestSample s;
    Archive in(bytes);
    in(s.present, s.health, s.armor, s.anchored);
    if (!in.ok() || in.remaining() || encode(s) != bytes) return std::nullopt;
    if (s.present ? s.health < 1 || s.health > 1000000000 || s.armor < 0
                  : s != PalimpsestSample{}) return std::nullopt;
    return s;
}
} // namespace palimpsest

// GPU-TWIN: exempt — single-piece snapshot admission and archive I/O.
// SIMD: exempt — one keyed lookup followed by a fixed size record.
class PalimpsestHistory {
    Entity owner_{};
    int64_t piece_ = 0;
    uint32_t window_ = 0;
    RewindHistory data_;

public:
    PalimpsestHistory() = default;
    PalimpsestHistory(Entity owner, int64_t piece, uint32_t window)
        : owner_(owner), piece_(piece), window_(window) {}

    bool record(const World& world, Entity owner, uint32_t tick) {
        if (owner != owner_ || !world.alive(owner) || piece_ <= 0 ||
            !window_ || window_ > palimpsest::maxTicks) return false;
        const auto* structure = world.tryGetConst<StructureState>(owner);
        if (!structure) return false;
        const auto it = structure->pieces.find(piece_);
        PalimpsestSample sample;
        if (it != structure->pieces.end()) {
            const auto& p = it->second;
            if (p.id != piece_ || p.health < 1 || p.health > 1000000000 || p.armor < 0) return false;
            sample = {true, p.health, p.armor, p.anchored};
        } else if (!data_.initialized) {
            return false;
        }
        // No rewindTo here. Reading a past object never spends energy or branches time.
        const RewindConfig config{window_, 0, 0, window_ * palimpsest::sampleBytes};
        return recordRewind(config, data_, tick, palimpsest::encode(sample));
    }

    [[nodiscard]] std::optional<PalimpsestSample> at(
            const World& world, Entity owner, int64_t piece, uint32_t tick) const {
        if (owner != owner_ || piece != piece_ || !world.alive(owner) ||
            !world.has<StructureState>(owner)) return std::nullopt;
        const auto it = data_.snapshots.find(tick);
        return it == data_.snapshots.end() ? std::nullopt : palimpsest::decode(it->second);
    }

    // Sparse recording evicts old samples only on a write. Recheck the live
    // window on admission even when a broken piece has had no later events.
    [[nodiscard]] bool inWindow(uint32_t sample, uint32_t now) const {
        return sample <= now && now - sample < window_;
    }

    bool consistent() const {
        if (!owner_.valid() || piece_ <= 0 || !window_ || window_ > palimpsest::maxTicks ||
            !data_.initialized || data_.energy || data_.snapshots.empty() ||
            data_.snapshots.size() > window_ || data_.snapshots.rbegin()->first != data_.lastTick ||
            data_.lastTick - data_.snapshots.begin()->first >= window_ || !valid(data_)) return false;
        for (const auto& entry : data_.snapshots)
            if (!palimpsest::decode(entry.second)) return false;
        return true;
    }

    friend void io(Archive& ar, PalimpsestHistory& h) {
        ar(h.owner_.index, h.owner_.gen, h.piece_, h.window_, h.data_);
        if (!ar.ok() || !h.consistent()) ar.fail();
    }
};

inline bool valid(const PalimpsestHistory& history) { return history.consistent(); }
inline uint16_t stateKind(const PalimpsestHistory&) { return 177; }

enum class PalimpsestRefusal {
    None, MissingHistory, AlreadyPresent, InvalidTemplate, MissingDebris,
    AmbiguousDebris, OwnershipDenied, Occupied, Unsupported, Capacity, StaleRequest, PublishFailed
};
struct PalimpsestCheck {
    PalimpsestRefusal reason = PalimpsestRefusal::MissingHistory;
    int64_t debris = 0;
    [[nodiscard]] bool allowed() const { return reason == PalimpsestRefusal::None; }
};

// A proposal for a previously intact piece, never a commit token. The host
// supplies the trusted original template and checks both the originating
// debris and its inventory claim in authorize. Recheck before any mutation.
// GPU-TWIN: exempt — one restoration request using existing collision and support owners.
// SIMD: exempt — authority checks and sparse ID lookups.
template<class Collision, class Authorize>
[[nodiscard]] PalimpsestCheck checkPalimpsestRestore(
        const World& world, Entity owner, uint32_t tick, StructurePiece original,
        const StructureConfig& config, const Collision& collision, Authorize authorize) {
    using R = PalimpsestRefusal;
    if (!world.alive(owner)) return {R::MissingHistory};
    const auto* history = world.tryGetConst<PalimpsestHistory>(owner);
    const auto* state = world.tryGetConst<StructureState>(owner);
    if (!history || !state) return {R::MissingHistory};
    const auto sample = history->at(world, owner, original.id, tick);
    if (!sample || !sample->present) return {R::MissingHistory};
    if (state->pieces.contains(original.id)) return {R::AlreadyPresent};
    if (state->pieces.size() >= config.maxPieces) return {R::Capacity};
    original.health = sample->health;
    original.armor = sample->armor;
    original.anchored = sample->anchored;
    if (original.id >= state->nextId || !valid(config) || config.contactTolerance > kPolicyCoordLimit ||
        original.fractureX > 64 || original.fractureY > 64 || original.fractureZ > 64 ||
        !valid(original)) return {R::InvalidTemplate};
    const DebrisBody* debris = nullptr;
    for (const auto& [id, body] : state->debris) {
        if (body.piece != original.id) continue;
        if (debris) return {R::AmbiguousDebris};
        if (id <= 0 || id >= state->nextDebris || body.id != id || body.spawnTick <= tick ||
            body.spawnTick > state->lastTick) return {R::MissingDebris};
        debris = &body;
    }
    if (!debris) return {R::MissingDebris};
    if (!authorize(world, owner, *debris)) return {R::OwnershipDenied};
    if (!collision.overlapping(original.box, std::span<const uint32_t>{}).empty()) return {R::Occupied};
    if (!original.anchored && config.collapseUnsupported) {
        StructureState candidate;
        candidate.pieces = state->pieces;
        candidate.pieces.emplace(original.id, original);
        if (!supportedPieces(candidate, config.contactTolerance).contains(original.id))
            return {R::Unsupported};
    }
    return {R::None, debris->id};
}


// Host-only ticket. Rebuild after loading, never serialize a SpatialWorld version.
struct PalimpsestRequest {
    Entity owner;
    uint32_t sampleTick;
    int64_t piece, debris;
    uint64_t spatialVersion;
};

// Run under exclusive access. The host resolves the original template, reserved
// box ID and disabled bridge link from the current owner, never from a client.
// Collision must be the project's read-only adapter for this same SpatialWorld.
// GPU-TWIN: exempt — commit one validated restoration to existing owners.
// SIMD: exempt — one ordered transaction with a single box update.
template<class Collision, class Authorize>
[[nodiscard]] PalimpsestCheck confirmPalimpsestRestore(
        World& ecs, world::SpatialWorld& spatial, const PalimpsestRequest& request,
        StructurePiece original, const StructureConfig& config, uint32_t collider,
        nav::NavLink& link, Authorize authorize) {
    using R = PalimpsestRefusal;
    if (request.piece != original.id || request.spatialVersion != spatial.mutationVersion() ||
        link.enabled || !nav::valid(link)) return {R::StaleRequest};
    const auto check = checkPalimpsestRestore(ecs, request.owner, request.sampleTick,
                                             original, config, Collision(spatial), authorize);
    if (!check.allowed()) return check;
    if (check.debris != request.debris) return {R::StaleRequest};
    const auto* history = ecs.tryGetConst<PalimpsestHistory>(request.owner);
    const auto sample = history->at(ecs, request.owner, original.id, request.sampleTick);
    if (!sample || !sample->present) return {R::MissingHistory};
    original.health = sample->health;
    original.armor = sample->armor;
    original.anchored = sample->anchored;
    auto& state = ecs.get<StructureState>(request.owner);
    StructureState staged = state;
    if (!staged.debris.erase(check.debris) || !addPiece(staged, original))
        return {R::StaleRequest};
    if (!spatial.applyBoxBatch({{collider, 0, original.box}})) return {R::PublishFailed};
    // After publishing the collider, the remaining commit must not throw.
    // MSVC map move construction can allocate a sentinel. Assignment reuses it.
    static_assert(std::is_nothrow_move_assignable_v<StructureState>);
    state = std::move(staged);
    link.enabled = true;
    return check;
}

} // namespace aiverse::lib::mechanics
