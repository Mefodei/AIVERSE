#pragma once
#include "engine/fx/SpectraFxSimulationBridge.h"
#include "engine/game/Components.h"
#include <deque>
#include <memory>
#include <unordered_set>

namespace aiverse::client {
struct GpuEventInbox {
    uint8_t viewer=0;
    bool active=false;
    std::unordered_set<uint16_t> permitted;
    std::deque<fx::SpectraFxCue> pending;
    uint64_t dropped=0;
};
struct EntityEventInbox {
    bool active=false;
    struct Event { uint16_t type; uint64_t a, b; int64_t value; int32_t unitType; };
    std::deque<Event> pending;
};

inline void collectEntityFxEvents(Simulation& sim,std::weak_ptr<EntityEventInbox> weak){
    sim.addSystem(SystemAccess::named("spectrafx_entities.collect").read<game::Unit>().hasOrderedEffects().stage("presentation.collect"),[weak](Simulation& observed) {
        const auto inbox=weak.lock();
        if(!inbox || !inbox->active) return;
        for(const auto& event:observed.events()) {
            const auto cue = game::weaponCueEventType(event.type, event.flags);
            if(cue!=game::kEvDied && cue!=game::kEvHit &&
               cue!=game::kEvAttack && cue!=game::kEvAbility) continue;
            if(inbox->pending.size()>=4096) inbox->pending.pop_front();
            const World& w=observed.world();
            const auto* unit=w.alive(event.a)?w.tryGetConst<game::Unit>(event.a):nullptr;
            inbox->pending.push_back({cue,event.a.packed(),event.b.packed(),
                                      event.value,unit?int32_t(unit->type):-1});
        }
    });
}

inline void collectGpuFxEvents(Simulation& sim,std::weak_ptr<GpuEventInbox> weak){
    sim.addSystem(SystemAccess::named("spectrafx_gpu.collect").hasOrderedEffects().stage("presentation.collect"),[weak](Simulation& observed) {
        const auto inbox=weak.lock();
        if(!inbox || !inbox->active || inbox->viewer==0) return;
        for(const auto& event:observed.events()) {
            if(event.player!=inbox->viewer ||
               inbox->permitted.find(event.type)==inbox->permitted.end())
                continue;
            if(inbox->pending.size()>=1024) {
                ++inbox->dropped;
                continue;
            }
            fx::SpectraFxCue cue;
            cue.id=event.type;
            cue.action=fx::SpectraFxCue::Action::Play;
            cue.position=fx::spectraFxPosition(event.pos);
            inbox->pending.push_back(cue);
        }
    });
}
} // namespace aiverse::client
