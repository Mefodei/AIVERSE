#pragma once
#include <aiverselib/BehaviorContext.h>
#include "engine/toolkit/Reservations.h"

namespace aiverse::lib {

// Slot IDs are positive, stable IDs allocated by the existing capacity owner.
// object is the owner's stable semantic identity; the ECS adapter must resolve
// it to a live, generation-safe Entity before query/commit.
struct AiSmartSlot {
    std::int64_t slot{};
    std::uint64_t object{}, action{};
    AiQueryCandidate sample{};
};
inline bool validSmartSlot(const AiSmartSlot& s) {
    return s.slot>0 && s.object && s.action && s.sample.id==std::uint64_t(s.slot);
}
// Availability, reachability and permission are owner-supplied snapshot facts.
// No occupancy state is stored in this descriptor or the ranking result.
inline AiQueryResult querySmartObjects(std::span<const AiSmartSlot> slots,
                                      const AiQueryConfig& config,
                                      std::size_t budget,std::size_t top) {
    if (!budget || budget>65536) return {};
    if (slots.size()>budget) return {AiQueryStatus::BudgetExceeded,{}};
    std::vector<AiQueryCandidate> candidates;
    candidates.reserve(slots.size());
    for (const auto& s:slots) {
        if (!validSmartSlot(s)) return {};
        candidates.push_back(s.sample);
    }
    return rankEnvironment(candidates,config,budget,top);
}
// Owner snapshot: filter unavailable slots using the exact same admission
// check as reserve. Validate all descriptors before filtering; an unavailable
// slot cannot conceal duplicate or malformed data. Bounded by candidate count
// and ticket inspections; the reservation owner still revalidates on commit.
inline AiQueryResult queryAvailableSmartObjects(std::span<const AiSmartSlot> slots,
    const systems::ReservationBook& book,const systems::Quantities& capacity,
    const AiQueryConfig& config,std::size_t budget,std::size_t top,std::size_t ticketBudget) {
    if (!ticketBudget || ticketBudget>1048576) return {};
    if (!budget || budget>65536 || !top || top>1024) return {};
    if (slots.size()>budget || (!slots.empty() &&
        book.tickets.size()>ticketBudget/slots.size()))
        return {AiQueryStatus::BudgetExceeded,{}};
    // rankEnvironment validates every row, including those marked unreachable.
    std::vector<AiSmartSlot> filtered(slots.begin(),slots.end());
    for (auto& s:filtered) {
        if (!validSmartSlot(s)) return {};
        s.sample.reachable=s.sample.reachable &&
            systems::canReserve(book,capacity,{{s.slot,1}});
    }
    return querySmartObjects(filtered,config,budget,top);
}
// Call only at the canonical command barrier. Current descriptor and capacity
// are resolved by the host; authorization must validate the actor, object,
// requested action, spatial admission and permission. A proposal is not a lease.
template<class Authorize>
systems::ReserveResult claimSmartObject(systems::ReservationBook& book,
                                       const systems::Quantities& capacity,
                                       const AiSmartSlot& current,
                                       std::int64_t ticket,std::int64_t owner,
                                       Authorize authorize) {
    if (!validSmartSlot(current) || ticket<=0 || owner<=0 ||
        !authorize(owner,current.object,current.action))
        return systems::ReserveResult::Invalid;
    return systems::reserve(book,capacity,ticket,owner,{{current.slot,1}});
}
// Use existing systems::release on completion, cancellation or actor/object
// destruction. Do NOT commit/consume a reusable seat's capacity.

} // namespace aiverse::lib
