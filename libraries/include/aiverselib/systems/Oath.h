#pragma once
#include "engine/core/Archive.h"
#include "engine/toolkit/Tags.h"
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace aiverse::lib::systems {

// The host resolves names to masks and validates ownership at the command barrier.
// Item tags and reward tags are separate domains. Zero group means no exclusion.
struct OathRule {
    uint32_t id=0, exclusiveGroup=0, durationTicks=0;
    TagQuery entry{};
    uint64_t forbiddenEquip=0, forbiddenUse=0, rewardTags=0;
    uint32_t breachEffect=0;
};

struct OathBinding {
    uint32_t id=0, exclusiveGroup=0, acceptedAt=0, expiresAt=0;
    uint64_t forbiddenEquip=0, forbiddenUse=0, rewardTags=0;
    uint32_t breachEffect=0;
};

// One optional ECS component per bearer. Freeze the accepted terms so a data
// refresh cannot silently change the meaning of an already accepted promise.
struct OathState {
    static constexpr size_t kCapacity=4;
    std::array<OathBinding,kCapacity> active{};
    uint8_t count=0;
    uint32_t lastTick=0;
    bool settled=false;
};

enum class OathAction : uint8_t { Equip, Use };
enum class OathOutcome : uint8_t { Attempt, Committed, Forced };
struct OathEvent {
    OathAction action;
    OathOutcome outcome;
    uint64_t itemTags;
};
enum class OathEnd : uint8_t { Expired, Broken, Cancelled };
struct OathTermination {
    uint32_t id=0;
    OathEnd reason=OathEnd::Expired;
    uint32_t consequence=0;
};
struct OathChanges {
    std::array<OathTermination,OathState::kCapacity> ended{};
    uint8_t count=0;
};

inline bool oathConflicts(const OathBinding& a,const OathBinding& b) {
    return a.id==b.id || (a.exclusiveGroup && a.exclusiveGroup==b.exclusiveGroup);
}

// GPU-TWIN: exempt — bounded per-command lifecycle and archive validation.
// SIMD: exempt — up to four ordered obligations per command, no bulk pass.
inline bool validOaths(const OathState& state) {
    if(state.count>state.active.size() || (!state.settled && state.lastTick))return false;
    for(size_t i=0;i<state.count;++i) {
        const auto& row=state.active[i];
        if(!row.id || !row.rewardTags || !(row.forbiddenEquip|row.forbiddenUse) ||
           row.expiresAt<=row.acceptedAt || (state.settled && row.expiresAt<=state.lastTick) ||
           (i && row.acceptedAt<state.active[i-1].acceptedAt))return false;
        for(size_t j=0;j<i;++j)if(oathConflicts(row,state.active[j]))return false;
    }
    return true;
}

inline void io(Archive& a,OathState& state) {
    uint8_t schema=1;
    auto next=a.writing()?state:OathState{};
    a(schema,next.settled,next.lastTick,next.count);
    if(!a.ok() || schema!=1 || next.count>next.active.size()){a.fail();return;}
    for(size_t i=0;i<next.count;++i) {
        auto& row=next.active[i];
        a(row.id,row.exclusiveGroup,row.acceptedAt,row.expiresAt,row.forbiddenEquip,
          row.forbiddenUse,row.rewardTags,row.breachEffect);
    }
    if(!a.ok() || !validOaths(next)){a.fail();return;}
    if(!a.writing())state=next;
}

// Accept in command order before the event barrier. An occupied exclusion
// group becomes available on the tick after its previous obligation ends.
[[nodiscard]] inline bool acceptOath(OathState& state,const OathRule& rule,uint32_t tick,
                                     uint64_t bearerTags,uint64_t equippedTags) {
    if(!validOaths(state) || state.count==state.active.size() ||
       (state.settled && tick<=state.lastTick) || !rule.durationTicks ||
       tick>std::numeric_limits<uint32_t>::max()-rule.durationTicks ||
       !matches(bearerTags,rule.entry) || (equippedTags&rule.forbiddenEquip))return false;
    auto next=state;
    next.active[next.count++]={rule.id,rule.exclusiveGroup,tick,tick+rule.durationTicks,
        rule.forbiddenEquip,rule.forbiddenUse,rule.rewardTags,rule.breachEffect};
    if(!validOaths(next))return false;
    state=next;
    return true;
}

// The authoritative inventory owner supplies one complete event batch per tick.
// The half-open lifetime takes precedence over breach, then voluntary cancellation.
// Only returned termination records can issue consequences at the next barrier.
[[nodiscard]] inline std::optional<OathChanges> settleOaths(
    OathState& state,uint32_t tick,std::span<const OathEvent> events,uint32_t cancelId=0) {
    if(!validOaths(state) || (state.settled && tick<=state.lastTick) ||
       (state.count && tick<state.active[state.count-1].acceptedAt) || events.size()>64)return {};
    uint64_t equipped=0,used=0;
    for(const auto& event:events) {
        if(event.action>OathAction::Use || event.outcome>OathOutcome::Forced)return {};
        if(event.outcome!=OathOutcome::Committed)continue;
        (event.action==OathAction::Equip?equipped:used)|=event.itemTags;
    }
    OathChanges changes;
    OathState next;
    next.lastTick=tick;
    next.settled=true;
    for(size_t i=0;i<state.count;++i) {
        const auto& row=state.active[i];
        if(tick>=row.expiresAt)
            changes.ended[changes.count++]={row.id,OathEnd::Expired,0};
        else if((row.forbiddenEquip&equipped) || (row.forbiddenUse&used))
            changes.ended[changes.count++]={row.id,OathEnd::Broken,row.breachEffect};
        else if(row.id==cancelId)
            changes.ended[changes.count++]={row.id,OathEnd::Cancelled,0};
        else next.active[next.count++]=row;
    }
    state=next;
    return changes;
}

// Derive the contribution after settlement. Never clear a shared flag on
// removal: other oaths and external effects may grant the same capability.
inline uint64_t oathRewardTags(const OathState& state) {
    if(!validOaths(state))return 0;
    uint64_t rewards=0;
    for(size_t i=0;i<state.count;++i)rewards|=state.active[i].rewardTags;
    return rewards;
}

} // namespace aiverse::lib::systems
