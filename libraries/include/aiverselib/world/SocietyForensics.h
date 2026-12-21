#pragma once
#include "aiverselib/world/ImprintEcs.h"
#include "aiverselib/world/SocietyEcs.h"
#include "aiverselib/mechanics/EcsInventorySystems.h"
#include <array>
#include <bit>
#include <optional>

namespace aiverse::society {

// Private history on the item. These records describe past transfers. The
// inventory owner alone authorizes actions and decides the current holder.
enum class TransferKind : uint8_t { Handoff, Theft, Plant };
struct CustodyEvent {
    uint64_t id=0;
    uint32_t tick=0;
    Entity from{},to{},actor{},cell{};
    TransferKind kind=TransferKind::Handoff;
};
struct CustodyRecord {
    CustodyEvent event;
    int64_t footprint=0,scent=0,residue=0;
};

// One globally reserved SOCIETY topic per independent account. Retelling
// passes the existing topic. Claims need not agree with the private facts.
enum class ClaimKind : uint8_t { Accusation, NoAccess, Alibi };
struct WitnessClaim {
    Mask topic=0;
    uint64_t incident=0;
    Entity origin{},suspect{};
    ClaimKind kind=ClaimKind::Accusation;
    // Known time window and lower travel bound supplied by the navigation owner.
    uint32_t availableTicks=0,minimumTravelTicks=0;
};

struct ForensicFile {
    static constexpr size_t kMaxClaims=16;
    std::array<CustodyRecord,16> transfers{};
    std::array<WitnessClaim,kMaxClaims> claims{};
    uint8_t transferCount=0,claimCount=0;
};

// GPU-TWIN: exempt — bounded single-item evidence admission and disclosure checks.
// SIMD: exempt — ordered identity and permission checks on at most sixteen records.
inline bool validCustody(const ForensicFile& file,const CustodyRecord& record) {
    const auto& e=record.event;
    if(file.transferCount>=file.transfers.size() || !e.id || e.tick==UINT32_MAX ||
       !e.from.valid() || !e.to.valid() || e.from==e.to || !e.actor.valid() ||
       !e.cell.valid() || e.kind>TransferKind::Plant || !imprint::inLevel(record.footprint) ||
       !imprint::inLevel(record.scent) || !imprint::inLevel(record.residue))return false;
    if(!file.transferCount)return true;
    const auto& previous=file.transfers[file.transferCount-1].event;
    return e.id>previous.id && e.tick>=previous.tick && e.from==previous.to;
}

inline bool validClaim(const ForensicFile& file,const WitnessClaim& claim) {
    if(file.transferCount>file.transfers.size() || file.claimCount>=file.claims.size() ||
       !std::has_single_bit(claim.topic) || !claim.origin.valid() || !claim.suspect.valid() ||
       claim.kind>ClaimKind::Alibi)return false;
    bool found=false;
    for(size_t i=0;i<file.transferCount;++i)
        if(file.transfers[i].event.id==claim.incident)found=true;
    if(!found)return false;
    for(size_t i=0;i<file.claimCount;++i) {
        const auto& prior=file.claims[i];
        if(prior.topic==claim.topic || (prior.incident==claim.incident &&
           prior.suspect==claim.suspect && prior.origin==claim.origin))return false;
    }
    return true;
}

inline SystemAccess custodyAccess() {
    return SystemAccess{}.read<imprint::Cell>().write<ForensicFile>().hasOrderedEffects();
}

[[nodiscard]] inline bool recordCustody(World& world,Entity item,const CustodyEvent& event) {
    const auto* file=world.tryGetConst<ForensicFile>(item);
    const auto* cell=world.tryGetConst<imprint::Cell>(event.cell);
    if(!file || !cell || !imprint::valid(*cell) || !cell->enabled || cell->sampledTick!=event.tick ||
       !world.alive(event.from) || !world.alive(event.to) || !world.alive(event.actor))return false;
    const CustodyRecord record{event,cell->footprint,cell->scent,cell->residue};
    if(!validCustody(*file,record))return false;
    auto& out=world.get<ForensicFile>(item);
    out.transfers[out.transferCount++]=record;
    return true;
}

inline SystemAccess evidenceTransferAccess() {
    return custodyAccess().write<lib::mechanics::InventoryComponent>()
        .readResource<lib::mechanics::InventoryCatalog>();
}

// Synchronous, ordered host barrier. Bind a unique item Entity to its
// server-owned inventory type. Do not also enqueue a transfer for this item.
// The caller authenticates the actor, kind, cell and both endpoints and
// returns the bound type, or zero to deny. Never use a client-supplied type.
template<class Authorize>
[[nodiscard]] bool transferEvidence(Simulation& sim,Entity item,const CustodyEvent& event,
                                    Authorize authorize) {
    using namespace lib;
    auto& w=sim.world();
    if(event.tick!=sim.tick() || !w.alive(item) || !w.alive(event.actor) ||
       event.from==event.to || !event.id)return false;
    const auto* from=w.tryGetConst<mechanics::InventoryComponent>(event.from);
    const auto* to=w.tryGetConst<mechanics::InventoryComponent>(event.to);
    const auto* catalog=w.resourceConst<mechanics::InventoryCatalog>();
    if(!from || !to || !catalog)return false;
    const int64_t type=authorize(item,event);
    auto lookup=[&](int64_t id)->std::optional<gameplay::ItemType> {
        auto it=catalog->byType.find(id);
        if(it==catalog->byType.end())return {};
        return it->second;
    };
    const auto definition=lookup(type);
    if(type<=0 || !definition || definition->id!=type || definition->maxStack!=1)return false;
    auto matches=[type](const auto& stack){return stack.type==type;};
    if(std::count_if(from->items.begin(),from->items.end(),matches)!=1 ||
       std::any_of(to->items.begin(),to->items.end(),matches) ||
       !gameplay::checkInventory(from->items,from->config,lookup))return false;
    // Stage both bags through the canonical inventory operation. The private
    // file append validates the live IMPRINT sample and ascending incident id.
    // No dispatch or caller callbacks occur between the three commits.
    auto source=from->items,destination=to->items;
    if(!gameplay::transferItem(source,destination,to->config,{type,1},lookup) ||
       !recordCustody(w,item,event))return false;
    w.get<mechanics::InventoryComponent>(event.from).items.swap(source);
    w.get<mechanics::InventoryComponent>(event.to).items.swap(destination);
    return true;
}

[[nodiscard]] inline bool recordClaim(World& world,Entity item,WitnessClaim claim) {
    const auto* file=world.tryGetConst<ForensicFile>(item);
    const auto* witness=world.tryGetConst<Person>(claim.origin);
    if(!file || !witness || !valid(*witness) || !witness->enabled ||
       !world.alive(claim.suspect) || !validClaim(*file,claim))return false;
    auto& out=world.get<ForensicFile>(item);
    out.claims[out.claimCount++]=claim;
    return true;
}

// The only public projection. No private actor, custody, cell or timeline
// fields. Missing claims and unknown events have the same empty result.
struct Investigation {
    uint8_t accusations=0,contradictions=0;
    bool disputed()const{return contradictions!=0;}
    // An evidence score, not a probability. One uncommitted vote prevents
    // a lone accusation from producing maximum confidence.
    uint16_t supportPermille()const {
        return uint16_t(1000u*accusations/(1u+accusations+contradictions));
    }
};

inline std::optional<Investigation> investigate(const World& world,Entity item,Entity viewer,
                                               Entity suspect,uint64_t incident) {
    const auto* person=world.tryGetConst<Person>(viewer);
    const auto* file=world.tryGetConst<ForensicFile>(item);
    if(!person || !person->enabled || !valid(*person) || !file ||
       file->claimCount>file->claims.size() || !world.alive(suspect))return {};
    Investigation result;
    for(size_t i=0;i<file->claimCount;++i) {
        const auto& claim=file->claims[i];
        if(claim.incident!=incident || claim.suspect!=suspect || !(person->knowledge&claim.topic))continue;
        if(claim.kind==ClaimKind::Accusation)++result.accusations;
        if(claim.kind==ClaimKind::NoAccess || (claim.kind==ClaimKind::Alibi &&
           claim.minimumTravelTicks>claim.availableTicks))++result.contradictions;
    }
    if(!result.accusations && !result.contradictions)return {};
    return result;
}

// One host-owned, authenticated subscription per known case and recipient.
// Sequence numbers count public refreshes, never private custody mutations.
// Emit on a fixed cadence, including empty updates after access is revoked.
// GPU-TWIN: exempt — bounded per-viewer authorization and archive I/O.
template<class CanView>
[[nodiscard]] std::string investigationUpdate(const World& world,Entity viewer,Entity item,
                                               Entity suspect,uint64_t incident,uint64_t sequence,
                                               CanView canView) {
    if(!sequence)return {};
    Investigation publicCounts;
    if(world.alive(viewer) && canView(viewer,item,suspect,incident))
        publicCounts=investigate(world,item,viewer,suspect,incident).value_or(Investigation{});
    std::string bytes;
    Archive write(&bytes);
    uint8_t schema=1;
    write(schema,sequence,publicCounts.accusations,publicCounts.contradictions);
    return bytes;
}

// Presentation only. Recreate with an empty state for a new authenticated
// stream. The enclosing transport owns identity, ordering across sessions
// and integrity. No hidden file or actor identifier crosses this boundary.
struct InvestigationView {
    uint64_t sequence=0;
    Investigation counts{};
    bool visible()const{return counts.accusations || counts.contradictions;}
};

[[nodiscard]] inline bool applyInvestigationUpdate(InvestigationView& view,const std::string& bytes) {
    if(bytes.size()!=11)return false;
    Archive read(bytes);
    InvestigationView next;
    uint8_t schema=0;
    read(schema,next.sequence,next.counts.accusations,next.counts.contradictions);
    if(!read.ok() || read.remaining() || schema!=1 || next.sequence<=view.sequence ||
       size_t(next.counts.accusations)+next.counts.contradictions>ForensicFile::kMaxClaims)return false;
    view=next;
    return true;
}

// Decode into a clean file. Historical handles remain generation-stamped
// even when a participant has since left the world.
inline void io(Archive& a,ForensicFile& file) {
    uint8_t schema=1,n=file.transferCount,m=file.claimCount;
    a(schema,n,m);
    ForensicFile next;
    if(!a.ok() || schema!=1 || n>next.transfers.size() || m>next.claims.size()){a.fail();return;}
    for(uint8_t i=0;i<n;++i) {
        auto row=a.writing()?file.transfers[i]:CustodyRecord{};
        auto& e=row.event;
        a(e.id,e.tick,e.from,e.to,e.actor,e.cell,e.kind,row.footprint,row.scent,row.residue);
        if(!a.ok() || !validCustody(next,row)){a.fail();return;}
        next.transfers[next.transferCount++]=row;
    }
    for(uint8_t i=0;i<m;++i) {
        auto row=a.writing()?file.claims[i]:WitnessClaim{};
        a(row.topic,row.incident,row.origin,row.suspect,row.kind,row.availableTicks,row.minimumTravelTicks);
        if(!a.ok() || !validClaim(next,row)){a.fail();return;}
        next.claims[next.claimCount++]=row;
    }
    if(!a.writing())file=next;
}

} // namespace aiverse::society
