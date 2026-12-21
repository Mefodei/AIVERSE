#pragma once
#include "UtilityNetworks.h"
#include "engine/sim/Simulation.h"

namespace aiverse::lib::mechanics {

// An optional binding to a reserved, zero-power pulse device. The owner
// supplies the event id, the network for this tick and an authorization
// predicate. HeatState is still the sole temperature and tick authority.
struct NexusHeatEmitter {
    int64_t device=0;
    Entity peer=kNullEntity;
    uint16_t shareBps=0;
    uint64_t lastEvent=0;
};

inline void io(Archive& ar,NexusHeatEmitter& emitter) {
    uint8_t schema=1;
    auto next=ar.writing()?emitter:NexusHeatEmitter{};
    ar(schema,next.device,next.peer,next.shareBps,next.lastEvent);
    if(!ar.ok() || schema!=1 || next.device<=0 || next.shareBps>10000 ||
       (next.shareBps && !next.peer.valid())){ar.fail();return;}
    if(!ar.writing())emitter=next;
}

inline SystemAccess nexusHeatAccess() {
    return SystemAccess{}.write<NexusHeatEmitter>().writeResource<HeatState>().hasOrderedEffects();
}

// GPU-TWIN: exempt — dispatch one authorized pulse into the existing stepHeat owner.
// SIMD: exempt — two endpoint checks and one ordered state commit.
// This is the single heat step for the network on this tick. Pass a temporary
// frame or a copy of the authored network. Do not step it again after success.
template<class Authorize>
[[nodiscard]] std::optional<HeatReport> stepNexusHeat(World& w,HeatNetwork frame,uint32_t tick,
        int64_t outdoorMilli,Entity source,uint64_t event,int32_t power,Authorize authorize) {
    const auto* origin=w.tryGetConst<NexusHeatEmitter>(source);
    const auto* state=w.resourceConst<HeatState>();
    if(!state || !origin || event<=origin->lastEvent || !power || origin->shareBps>10000 ||
       (origin->shareBps && !origin->peer.valid()) ||
       !policyTickOk(state->initialized,state->lastTick,tick) || !authorize(source))return {};
    auto slot=[&](int64_t id)->HeatDevice* {
        auto it=frame.devices.find(id);
        if(it==frame.devices.end() || it->second.power || it->second.target!=INT64_MIN ||
           (state->deviceOn.contains(id) && !state->deviceOn.at(id)))return nullptr;
        return &it->second;
    };
    auto* a=slot(origin->device);
    if(!a)return {};
    int64_t share=0;
    if(origin->shareBps && origin->peer!=source) {
        const auto* peer=w.tryGetConst<NexusHeatEmitter>(origin->peer);
        if(peer && peer->device!=origin->device && authorize(origin->peer)) {
            if(auto* b=slot(peer->device);b && b->room!=a->room) {
                share=int64_t(power)*origin->shareBps/10000;
                b->power=share;
            }
        }
    }
    a->power=int64_t(power)-share;
    auto report=stepHeat(frame,*w.resource<HeatState>(),tick,outdoorMilli);
    if(report)w.get<NexusHeatEmitter>(source).lastEvent=event;
    return report;
}

} // namespace aiverse::lib::mechanics
