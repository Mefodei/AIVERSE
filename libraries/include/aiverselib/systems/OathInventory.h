#pragma once
#include "Oath.h"
#include "aiverselib/mechanics/EcsInventorySystems.h"
#include <algorithm>

namespace aiverse::lib::systems {

// Last admitted equipment command on this bearer, including failed slot checks.
struct OathEquipCursor {
    uint64_t lastRequest=0;
};
inline void io(Archive& ar,OathEquipCursor& cursor){ar(cursor.lastRequest);}

// Same-tick receipts on the bearer. Inventory remains the only owner of
// item counts. Save at a completed barrier, when no receipt is pending.
struct OathUses {
    struct Receipt { uint64_t id=0,tags=0; bool forced=false; OathAction action=OathAction::Use; };
    std::array<Receipt,64> pending{};
    uint32_t tick=0;
    uint8_t count=0;
};

// GPU-TWIN: exempt — bounded command receipts and ordered effect dispatch.
// SIMD: exempt — serial barrier joining a maximum of 64 inventory receipts.
inline SystemAccess oathUseAccess() {
    return SystemAccess{}.read<OathState,mechanics::InventoryComponent>().write<OathUses>()
        .writeResource<mechanics::InventoryCommandQueue>().hasOrderedEffects();
}
inline SystemAccess oathSettlementAccess() {
    return SystemAccess{}.write<OathState,OathUses>()
        .readResource<mechanics::InventoryResultQueue>().hasOrderedEffects();
}

namespace oath_detail {
[[nodiscard]] inline uint64_t submit(World& w,Entity bearer,uint32_t tick,
        gameplay::ItemStack item,uint64_t tags,bool forced,OathAction action,uint32_t slot) {
    const auto* state=w.tryGetConst<OathState>(bearer);
    const auto* batch=w.tryGetConst<OathUses>(bearer);
    if(!state || !validOaths(*state) || !batch || batch->count>=batch->pending.size() ||
       (batch->count && tick!=batch->tick) || (state->settled && tick<=state->lastTick) ||
       (state->count && tick<state->active[state->count-1].acceptedAt) ||
       !w.tryGetConst<mechanics::InventoryComponent>(bearer) || item.type<=0 || item.count<=0)return 0;
    const auto op=action==OathAction::Use ? mechanics::InventoryOperation::Remove
                                          : mechanics::InventoryOperation::Equip;
    const auto id=mechanics::enqueueInventoryAction(w,{0,op,bearer,kNullEntity,item,slot});
    if(!id)return 0;
    auto& next=w.get<OathUses>(bearer);
    next.tick=tick;
    next.pending[next.count++]={id,tags,forced,action};
    return id;
}

} // namespace oath_detail

// Authorized consumables only. A transfer or discard is not item use.
[[nodiscard]] inline uint64_t queueOathUse(World& w,Entity bearer,uint32_t tick,
                                          gameplay::ItemStack item,uint64_t tags,bool forced) {
    return oath_detail::submit(w,bearer,tick,item,tags,forced,OathAction::Use,0);
}

inline SystemAccess oathEquipAccess() {
    return oathUseAccess().read<mechanics::InventoryEquipment>().write<OathEquipCursor>();
}

struct OathEquipTerms { uint64_t tags=0; bool forced=false; };

// Host-issued, ascending request ids per bearer. The host resolves identity,
// tags and coercion from authority data. A denied command has no receipt.
// A failed inventory decision still consumes its admitted request id.
template<class Authorize>
[[nodiscard]] uint64_t queueOathEquip(World& w,Entity bearer,uint32_t tick,uint64_t request,
                                     int64_t type,uint32_t slot,Authorize authorize) {
    const auto* cursor=w.tryGetConst<OathEquipCursor>(bearer);
    if(!cursor || request<=cursor->lastRequest || type<=0 || slot>=64 ||
       !w.tryGetConst<mechanics::InventoryEquipment>(bearer))return 0;
    const std::optional<OathEquipTerms> terms=authorize(bearer,type,slot);
    if(!terms)return 0;
    auto id=oath_detail::submit(w,bearer,tick,{type,1},terms->tags,terms->forced,OathAction::Equip,slot);
    if(id)w.get<OathEquipCursor>(bearer).lastRequest=request;
    return id;
}

// Call immediately after addInventoryTransactionSystem. An absent result
// indicates an incomplete barrier. Retain the receipts until it is complete.
template<class Dispatch>
[[nodiscard]] bool settleOathUses(World& w,Entity bearer,uint32_t tick,Dispatch dispatch,
                                  std::span<const OathEvent> other={},uint32_t cancel=0) {
    const auto* batch=w.tryGetConst<OathUses>(bearer);
    const auto* results=w.resourceConst<mechanics::InventoryResultQueue>();
    if(!batch || !results || !w.tryGetConst<OathState>(bearer) ||
       (batch->count && tick!=batch->tick) || batch->count>batch->pending.size() ||
       other.size()>batch->pending.size()-batch->count)return false;
    std::array<OathEvent,64> events{};
    std::copy(other.begin(),other.end(),events.begin());
    size_t count=other.size();
    for(size_t i=0;i<batch->count;++i) {
        const auto& receipt=batch->pending[i];
        const auto& rows=results->events;
        const auto it=std::lower_bound(rows.begin(),rows.end(),receipt.id,
            [](const auto& event,uint64_t id){return event.id<id;});
        if(it==rows.end() || it->id!=receipt.id || it->source!=bearer ||
           it->operation!=(receipt.action==OathAction::Use ? mechanics::InventoryOperation::Remove
                                                          : mechanics::InventoryOperation::Equip))return false;
        if(it->decision && !receipt.forced)
            events[count++]={receipt.action,OathOutcome::Committed,receipt.tags};
    }
    const auto changes=settleOaths(w.get<OathState>(bearer),tick,{events.data(),count},cancel);
    if(!changes)return false;
    w.get<OathUses>(bearer)={};
    for(size_t i=0;i<changes->count;++i)
        if(changes->ended[i].consequence)dispatch(bearer,changes->ended[i]);
    return true;
}

} // namespace aiverse::lib::systems
