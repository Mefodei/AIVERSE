#pragma once
#include <aiverselib/BehaviorSmartObjects.h>
#include <aiverselib/BehaviorBudgetEcs.h>
#include "engine/sim/Simulation.h"
#include <stdexcept>
#include <string>
#include <utility>

namespace aiverse::lib {

// Query definitions are immutable project data. The owner returns a complete,
// visibility-authorized candidate sample or nullopt if unavailable. A missing
// sample clears the output; an older result cannot survive a failed query.
struct AiEnvironmentQueryComponent {
    std::uint32_t definition{};
    AiQueryConfig config{};
    std::uint32_t budget{256};
};
struct AiEnvironmentResultComponent {
    std::uint32_t tick{};
    AiQueryStatus status{AiQueryStatus::Invalid};
    std::uint64_t best{};
    std::int64_t score{};
};
inline void io(Archive& a,AiEnvironmentQueryComponent& c) {
    auto& q=c.config;
    a(c.definition,q.requiredTags,q.excludedTags,q.maxPathCost,q.maxExposure,
      q.pathWeight,q.exposureWeight,q.utilityWeight,c.budget);
    if (!c.definition || rankEnvironment({},q,c.budget,1).status!=AiQueryStatus::Complete)
        a.fail();
}
inline void io(Archive& a,AiEnvironmentResultComponent& c) {
    a(c.tick,c.status,c.best,c.score);
    if (static_cast<std::uint8_t>(c.status)>static_cast<std::uint8_t>(AiQueryStatus::BudgetExceeded) ||
        (c.status!=AiQueryStatus::Complete && c.best) || (!c.best && c.score))
        a.fail();
}
struct AiInfluenceQueryComponent {
    std::uint32_t definition{};
    std::uint32_t budget{256};
    std::uint64_t cell{};
};
struct AiInfluenceResultComponent {
    std::uint32_t tick{};
    AiQueryStatus status{AiQueryStatus::Invalid};
    std::int64_t value{};
};
struct AiInfluenceSample {
    std::vector<AiInfluenceSource> sources;
    std::vector<AiInfluenceLink> links;
};
inline void io(Archive& a,AiInfluenceQueryComponent& c) {
    a(c.definition,c.budget,c.cell);
    if (!c.definition || !c.cell || !c.budget || c.budget>65536) a.fail();
}
inline void io(Archive& a,AiInfluenceResultComponent& c) {
    a(c.tick,c.status,c.value);
    if (static_cast<std::uint8_t>(c.status)>static_cast<std::uint8_t>(AiQueryStatus::BudgetExceeded) ||
        (c.status!=AiQueryStatus::Complete && c.value)) a.fail();
}
inline void registerAiEnvironmentComponents(Simulation& sim) {
    sim.registerPersistentComponent<AiEnvironmentQueryComponent>("ai.environment.query",1);
    sim.registerPersistentComponent<AiEnvironmentResultComponent>("ai.environment.result",1);
    sim.registerPersistentComponent<AiInfluenceQueryComponent>("ai.influence.query",1);
    sim.registerPersistentComponent<AiInfluenceResultComponent>("ai.influence.result",1);
}
// Provider: (const World&, Entity, const AiEnvironmentQueryComponent&, tick)
// -> optional<vector<AiQueryCandidate>>. Read-only and deterministic. It must
// honor the candidate budget before performing spatial/path/LOS work.
template<class Provider>
void addAiEnvironmentSystem(Simulation& sim,SystemAccess providerAccess,Provider provider) {
    sim.addSystem(SystemAccess::named(providerAccess.name)
        .read<AiEnvironmentQueryComponent, AiBudgetParticipant>()
        .write<AiEnvironmentResultComponent>()
        .writeResource<AiSharedBudget>()
        .include(providerAccess).stage("ai.decision"), [provider=std::move(provider)](Simulation& current) {
        auto& world=current.world();
        auto* outputs=world.prepareExistingWrite<AiEnvironmentResultComponent>();
        if (!outputs) return;
        const World& read=world;
        for (std::size_t i=0;i<outputs->size();++i) {
            const auto e=outputs->entityAt(i);
            if (!read.alive(e)) continue;
            if (evaluatedAiChannel(read,e,current.tick(),AiChannel::Environment)) continue;
            AiEnvironmentResultComponent out{current.tick()};
            const auto* in=read.tryGetConst<AiEnvironmentQueryComponent>(e);
            if (in && in->definition &&
                consumeAiChannel(world,e,current.tick(),AiChannel::Environment,in->budget) &&
                rankEnvironment({},in->config,in->budget,1).status==AiQueryStatus::Complete) {
                if (const auto sample=provider(read,e,*in,current.tick())) {
                    const auto ranked=rankEnvironment(*sample,in->config,in->budget,1);
                    out.status=ranked.status;
                    if (!ranked.ranked.empty()) {
                        out.best=ranked.ranked.front().id;
                        out.score=ranked.ranked.front().score;
                    }
                }
            }
            outputs->dataAt(i)=out;
        }
    });
}
// Provider: (const World&, Entity, const AiInfluenceQueryComponent&, tick)
// -> optional<AiInfluenceSample>. Reuse the owner's per-scope field cache for
// many observers; no second mutable navigation or faction ownership here.
template<class Provider>
void addAiInfluenceSystem(Simulation& sim,SystemAccess providerAccess,Provider provider) {
    sim.addSystem(SystemAccess::named(providerAccess.name)
        .read<AiInfluenceQueryComponent, AiBudgetParticipant>()
        .write<AiInfluenceResultComponent>()
        .writeResource<AiSharedBudget>()
        .include(providerAccess).stage("ai.decision"), [provider=std::move(provider)](Simulation& current) {
        auto& world=current.world();
        auto* outputs=world.prepareExistingWrite<AiInfluenceResultComponent>();
        if (!outputs) return;
        const World& read=world;
        for (std::size_t i=0;i<outputs->size();++i) {
            const auto e=outputs->entityAt(i);
            if (!read.alive(e)) continue;
            if (evaluatedAiChannel(read,e,current.tick(),AiChannel::Influence)) continue;
            AiInfluenceResultComponent out{current.tick()};
            const auto* in=read.tryGetConst<AiInfluenceQueryComponent>(e);
            if (in && in->definition && in->cell && in->budget && in->budget<=65536 &&
                consumeAiChannel(world,e,current.tick(),AiChannel::Influence,in->budget+4096)) {
                if (const auto sample=provider(read,e,*in,current.tick())) {
                    const auto field=buildInfluence(sample->sources,sample->links,in->budget);
                    out.status=field.status;
                    const auto found=field.values.find(in->cell);
                    if (found!=field.values.end()) out.value=found->second;
                    else if (out.status==AiQueryStatus::Complete) out.status=AiQueryStatus::Invalid;
                }
            }
            outputs->dataAt(i)=out;
        }
    });
}

// One slot is an ECS Entity with a generation-safe object link. The existing
// reservation owner allocates stable capacity keys and handles cancellation.
struct AiSmartSlotComponent {
    Entity object{kNullEntity};
    std::int64_t capacityKey{};
    std::uint64_t action{}, tags{};
};
inline void io(Archive& a,AiSmartSlotComponent& c) {
    a(c.object,c.capacityKey,c.action,c.tags);
    if (!c.object.valid() || c.capacityKey<=0 || !c.action) a.fail();
}
inline void registerAiSmartSlotComponent(Simulation& sim) {
    sim.registerPersistentComponent<AiSmartSlotComponent>("ai.smart-slot",1);
}
// Read-only discovery of explicitly supplied, generation-safe slot entities.
// The interaction/visibility owner admits each live object before requesting
// path and utility measurements. The capacity owner supplies its existing
// reservation book; discovery creates neither tickets nor ECS components.
template<class Authorize,class Measure>
AiQueryResult queryEcsSmartSlots(const World& world,Entity actor,
    std::span<const Entity> candidates,const systems::ReservationBook& book,
    const systems::Quantities& capacity,const AiQueryConfig& config,
    std::size_t budget,std::size_t top,std::size_t ticketBudget,
    Authorize authorize,Measure measure) {
    if (!world.alive(actor) || !budget || budget>65536 || !top || top>1024 ||
        !ticketBudget || ticketBudget>1048576 ||
        rankEnvironment({},config,budget,top).status!=AiQueryStatus::Complete) return {};
    if (candidates.size()>budget || (!candidates.empty() &&
        book.tickets.size()>ticketBudget/candidates.size()))
        return {AiQueryStatus::BudgetExceeded,{}};
    std::vector<Entity> ordered(candidates.begin(),candidates.end());
    std::sort(ordered.begin(),ordered.end(),[](auto a,auto b){return a.packed()<b.packed();});
    if (std::adjacent_find(ordered.begin(),ordered.end())!=ordered.end()) return {};
    std::vector<AiSmartSlot> slots;
    slots.reserve(ordered.size());
    for (auto slot:ordered) {
        const auto* c=world.tryGetConst<AiSmartSlotComponent>(slot);
        if (!c || !world.alive(c->object)) continue;
        if (!authorize(actor,slot,c->object,c->action)) continue;
        if (c->capacityKey<=0 || !c->action) return {};
        const auto sample=measure(actor,slot,c->object);
        if (!sample || sample->id!=static_cast<std::uint64_t>(c->capacityKey) ||
            sample->tags!=c->tags) return {};
        slots.push_back({c->capacityKey,c->object.packed()+1,c->action,*sample});
    }
    return queryAvailableSmartObjects(slots,book,capacity,config,budget,top,ticketBudget);
}
// Caller resolves actor identity, supplies a canonical ticket, and passes the
// existing reservation book/capacities. No persistent duplicate of bookings.
template<class Authorize>
systems::ReserveResult claimEcsSmartSlot(const World& world,Entity actor,Entity slot,
    systems::ReservationBook& book,const systems::Quantities& capacity,
    std::int64_t ticket,std::int64_t owner,Authorize authorize) {
    const auto* c=world.tryGetConst<AiSmartSlotComponent>(slot);
    if (!world.alive(actor) || !c || !world.alive(c->object) || c->capacityKey<=0)
        return systems::ReserveResult::Invalid;
    // packed zero is a valid Entity (index 0, generation 0). The policy
    // uses positive object IDs, so encode the handle plus one.
    const AiSmartSlot descriptor{c->capacityKey,c->object.packed()+1,c->action,
        {static_cast<std::uint64_t>(c->capacityKey),c->tags,0,0,0,true}};
    return claimSmartObject(book,capacity,descriptor,ticket,owner,
        [&](std::int64_t actorId,std::uint64_t,std::uint64_t action) {
            return authorize(actor,slot,c->object,actorId,action);
        });
}

struct AiSmartLeaseRef {
    std::int64_t ticket{},owner{},capacityKey{};
    Entity actor{kNullEntity},slot{kNullEntity};
};
struct AiSmartCleanupResult {bool valid{};std::uint32_t released{};};
// The existing capacity owner supplies its smart-slot lease references;
// no second ReservationBook or persistent lease index is introduced here.
// Only matching one-unit reservations in this explicit scope may be released.
// Missing tickets are idempotent. Validate all records before releasing any.
template<class Keep>
AiSmartCleanupResult cleanupAiSmartReservations(const World& world,
    systems::ReservationBook& book,std::span<const AiSmartLeaseRef> leases,
    std::size_t budget,Keep keep) {
    if (!budget || budget>4096 || leases.size()>budget) return {};
    std::vector<AiSmartLeaseRef> sorted(leases.begin(),leases.end());
    std::sort(sorted.begin(),sorted.end(),[](const auto& a,const auto& b){return a.ticket<b.ticket;});
    std::vector<std::pair<std::int64_t,std::int64_t>> releases;
    std::int64_t previous=0;
    for (const auto& lease:sorted) {
        if (lease.ticket<=previous || lease.owner<=0 || lease.capacityKey<=0 ||
            !lease.actor.valid() || !lease.slot.valid()) return {};
        previous=lease.ticket;
        const auto it=book.tickets.find(lease.ticket);
        if (it==book.tickets.end()) continue;
        const auto& reservation=it->second;
        if (reservation.owner!=lease.owner || reservation.amounts.size()!=1 ||
            !reservation.amounts.contains(lease.capacityKey) ||
            reservation.amounts.at(lease.capacityKey)!=1) return {};
        const auto* slot=world.tryGetConst<AiSmartSlotComponent>(lease.slot);
        if (!world.alive(lease.actor) || !slot || slot->capacityKey!=lease.capacityKey ||
            !world.alive(slot->object) || !keep(lease,slot->object,slot->action))
            releases.push_back({lease.ticket,lease.owner});
    }
    // Exclusive owner command barrier; keep must have been read-only.
    for (auto [ticket,owner]:releases)
        (void)systems::release(book,ticket,owner);
    return {true,static_cast<std::uint32_t>(releases.size())};
}

} // namespace aiverse::lib
