// Universal ECS projectile impact -> damage pipeline.
// Compose it with EcsProjectileSystems.h for bullets, missiles, rockets,
// traps or spells without importing modules/rts or modules/fps.
//
// Projectile flight, collider-to-entity lookup and damage application are
// independent systems. All ordered effects occur after projectile traversal,
// in stable dense-order impact sequence, before structural destroy flush.
#pragma once
#include "engine/mechanics/Namespace.h"
#include "engine/mechanics/EcsProjectileSystems.h"
#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::lib::mechanics {

struct HitPointsComponent {
    int32_t current=100;
    int32_t maximum=100;
};

// Shared immediate integer HP commit for ECS damage resolution and legacy
// game adapters. Do NOT call before the host has resolved armor, factions,
// shields and knockdown. No integer subtraction overflow on large damage.
inline int32_t applyIntegerHitPointDamage(int32_t& current,int32_t incoming) {
    if(current<=0 || incoming<=0)return 0;
    const int32_t applied=std::min(current,incoming);
    current-=applied;
    return applied;
}

struct ProjectileDamageComponent {
    int32_t directDamage=0;
};

struct ColliderEntityIndex {
    // Maps collision-world identifiers to the ECS Entity that owns the hitbox.
    // Generation-safe: stale handles are ignored during damage resolution.
    std::map<uint32_t,Entity> byCollider;
};

struct DamageRequest {
    Entity target=kNullEntity;
    Entity source=kNullEntity;
    uint32_t shotId=0;
    int32_t amount=0;
};

struct DamageQueue {
    static constexpr uint32_t kMaxRequests=16384;
    std::vector<DamageRequest> pending;
};

// The generic ECS damage queue is authoritative whenever a host schedules
// flight and damage at separate barriers. Snapshot copies are automatic, but
// byte saves and checksums must explicitly include this resource.
inline void io(Archive& a,DamageRequest& request) {
    a(request.target,request.source,request.shotId,request.amount);
}
inline void io(Archive& a,DamageQueue& queue) {
    uint32_t schema=1;
    a(schema);
    if(!a.ok()||schema!=1){a.fail();return;}
    constexpr uint32_t kBytesPerRequest=24; // two 8-byte Entities, two int32
    const uint32_t n=a.count(queue.pending.size(),kBytesPerRequest);
    if(!a.ok()||n>DamageQueue::kMaxRequests){a.fail();return;}
    if(!a.writing())queue.pending.resize(n);
    for(auto& request:queue.pending) {
        a(request);
        if(!a.ok())return;
    }
}
// Format v1; bounded, transactional decode never overwrites a valid queue
// when bytes are truncated, invalid or include unexpected trailing content.
inline std::string saveDamageQueue(const DamageQueue& queue) {
    if(queue.pending.size()>DamageQueue::kMaxRequests)return {};
    DamageQueue copy=queue;
    std::string bytes;
    Archive archive(&bytes);
    archive(copy);
    return archive.ok()?bytes:std::string{};
}
inline bool loadDamageQueue(const std::string& bytes,DamageQueue& destination) {
    if(bytes.size()>1024*1024)return false;
    Archive archive(bytes);
    DamageQueue copy;
    archive(copy);
    if(!archive.ok()||archive.remaining()!=0)return false;
    destination=std::move(copy);
    return true;
}
inline void hashDamageQueue(Hasher& hash,const DamageQueue& queue) {
    hash.u32(uint32_t(queue.pending.size()));
    for(const auto& request:queue.pending) {
        hash.u64(request.target.packed());
        hash.u64(request.source.packed());
        hash.u32(request.shotId);
        hash.i32(request.amount);
    }
}

// NEXUS: one outgoing damage link on a target. Shares are in basis points.
// Attach both directions explicitly for a reciprocal link. The producer
// routes a single original hit and emits terminal requests to the HP owner.
struct NexusDamageLink {
    Entity peer=kNullEntity;
    uint16_t shareBps=0;
    static constexpr uint16_t kFullShare=10000;
};

inline bool validNexusDamageLink(const NexusDamageLink& link) {
    return link.shareBps<=NexusDamageLink::kFullShare &&
           (link.shareBps==0 || link.peer.valid());
}

inline void io(Archive& a,NexusDamageLink& link) {
    uint8_t schema=1;
    auto next=link;
    a(schema,next.peer,next.shareBps);
    if(!a.ok() || schema!=1 || !validNexusDamageLink(next)){a.fail();return;}
    if(!a.writing())link=next;
}

// Include this in the producer's SystemAccess. Resolve through the existing
// damage barrier so armor, immunity and HP clamping remain target-specific.
inline SystemAccess nexusDamageAccess() {
    return SystemAccess{}.read<NexusDamageLink,HitPointsComponent>()
        .writeResource<DamageQueue>().hasOrderedEffects();
}

// Ordered producers use a single monotonically increasing identity stream
// per World. Keep this cursor with the queue across rollback and byte saves.
struct NexusDamageCursor {
    uint64_t lastEventId=0;
};

inline void io(Archive& a,NexusDamageCursor& cursor) {
    uint8_t schema=1;
    auto next=cursor.lastEventId;
    a(schema,next);
    if(!a.ok() || schema!=1){a.fail();return;}
    if(!a.writing())cursor.lastEventId=next;
}

inline constexpr size_t kNexusMaxHops=8;
enum class NexusDelivery { Queued, DuplicateOrStale, Rejected };

inline SystemAccess nexusRouteAccess() {
    return nexusDamageAccess().writeResource<NexusDamageCursor>();
}

namespace nexus_detail {

// GPU-TWIN: exempt — bounded ordered event dispatch, each hop depends on the previous receiver.
// SIMD: exempt — serial generation checks and a walk of at most eight outgoing edges.
inline bool stageDamage(World& world,DamageRequest hit,size_t maxHops) {
    const auto canReceive=[&world](Entity entity) {
        const auto* hp=world.tryGetConst<HitPointsComponent>(entity);
        return hp && hp->current>0 && hp->maximum>0;
    };
    if(maxHops>kNexusMaxHops || hit.amount<=0 || !canReceive(hit.target))return false;

    DamageRequest parts[kNexusMaxHops+1];
    Entity visited[kNexusMaxHops+1];
    size_t count=0;
    for(size_t hop=0;hop<maxHops;++hop) {
        visited[hop]=hit.target;
        const auto* link=world.tryGetConst<NexusDamageLink>(hit.target);
        if(!link || !link->shareBps)break;
        if(!validNexusDamageLink(*link))return false;
        // The current receiver keeps the remainder at a stale edge or cycle.
        // Track even zero-retention hops so a 100% transfer cannot recirculate.
        auto* end=visited+hop+1;
        if(!canReceive(link->peer) || std::find(visited,end,link->peer)!=end)break;
        const int32_t share=int32_t(int64_t(hit.amount)*link->shareBps/NexusDamageLink::kFullShare);
        if(!share)break;
        if(hit.amount>share)parts[count++]={hit.target,hit.source,hit.shotId,hit.amount-share};
        hit.target=link->peer;
        hit.amount=share;
    }
    parts[count++]=hit;
    const auto* queue=world.resourceConst<DamageQueue>();
    if(!queue || queue->pending.size()>DamageQueue::kMaxRequests-count)return false;
    auto& pending=world.resource<DamageQueue>()->pending;
    pending.insert(pending.end(),parts,parts+count);
    return true;
}

} // namespace nexus_detail

// Legacy one-hop producers own their own delivery ordering.
[[nodiscard]] inline bool enqueueNexusDamage(World& world,DamageRequest hit) {
    return nexus_detail::stageDamage(world,hit,1);
}

// Call in canonical event order. A rejected event can be retried before
// advancing the stream. Never use a per-shooter shotId as the world event ID.
[[nodiscard]] inline NexusDelivery routeNexusDamage(World& world,DamageRequest hit,
                                                    uint64_t eventId,size_t maxHops) {
    const auto* cursor=world.resourceConst<NexusDamageCursor>();
    if(!cursor || !eventId)return NexusDelivery::Rejected;
    if(eventId<=cursor->lastEventId)return NexusDelivery::DuplicateOrStale;
    if(!nexus_detail::stageDamage(world,hit,maxHops))return NexusDelivery::Rejected;
    world.resource<NexusDamageCursor>()->lastEventId=eventId;
    return NexusDelivery::Queued;
}

struct DamageApplied {
    Entity target=kNullEntity;
    Entity source=kNullEntity;
    uint32_t shotId=0;
    int32_t applied=0;
    int32_t remaining=0;
};

// Bind this callback as addProjectileFlightSystem's impact sink.
// It stages events only; authoritative HitPoints updates are made by a
// separate damage system at a deterministic, explicitly ordered barrier.
inline void enqueueProjectileDamage(Simulation& sim,
                                     const ProjectileImpactEvent& impact) {
    World& world=sim.world();
    const World& read=world;
    const auto* owners=read.resourceConst<ColliderEntityIndex>();
    if(!owners)return;
    const auto match=owners->byCollider.find(impact.contact.collider);
    if(match==owners->byCollider.end() || !world.alive(match->second))return;
    const auto* projectile=read.tryGetConst<ProjectileDamageComponent>(impact.projectile);
    if(!projectile || projectile->directDamage<=0)return;
    auto* queue=world.resource<DamageQueue>();
    if(!queue)return;
    queue->pending.push_back({match->second,impact.owner,impact.shotId,
                              projectile->directDamage});
}

// Default policy applies raw direct damage; custom policies can implement
// armor, resistance, friendly fire or factions without changing this system.
// Policy signature: int32_t(Simulation&, const DamageRequest&, const HitPointsComponent&).
struct DirectHitDamagePolicy {
    int32_t operator()(Simulation&,const DamageRequest& event,
                       const HitPointsComponent&)const {
        return event.amount;
    }
};

// ApplySink signature: void(Simulation&, const DamageApplied&).
// Queue is swapped before iteration: damage staged from callbacks belongs to
// the NEXT resolution barrier. No implicit event sort or RNG consumption.
template<class ApplySink,class DamagePolicy=DirectHitDamagePolicy>
void addDamageResolutionSystem(Simulation& sim,std::string systemName,
                               ApplySink onApplied,DamagePolicy policy={}, SystemAccess callbackAccess = {}) {
    sim.addSystem(SystemAccess::named(std::move(systemName))
        .write<HitPointsComponent>().writeResource<DamageQueue>().hasOrderedEffects()
        .include(callbackAccess),
        [onApplied=std::move(onApplied),policy=std::move(policy)](Simulation& current) mutable {
            World& world=current.world();
            auto* queue=world.resource<DamageQueue>();
            if(!queue || queue->pending.empty())return;
            std::vector<DamageRequest> batch;
            batch.swap(queue->pending);
            for(const auto& request:batch) {
                if(request.amount<=0 || !world.alive(request.target))continue;
                auto* health=world.tryGet<HitPointsComponent>(request.target);
                if(!health || health->maximum<=0 || health->current<=0)continue;
                const int32_t candidate=policy(current,request,*health);
                if(candidate<=0)continue;
                const int32_t applied=applyIntegerHitPointDamage(
                    health->current,candidate);
                onApplied(current,DamageApplied{request.target,request.source,
                                                request.shotId,applied,health->current});
            }
        });
}

} // namespace aiverse::lib::mechanics
