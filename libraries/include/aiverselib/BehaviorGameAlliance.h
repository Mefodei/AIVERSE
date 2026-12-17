#pragma once
#include <aiverselib/BehaviorDecisionEcs.h>
#include "engine/game/GameCore.h"

namespace aiverse::lib {

// Only GameCore's existing bilateral alliance request capability. This is
// not the richer DiplomacyState treaty owner (BehaviorTreaty.h). No shadow
// relationship state, forced consent, war declaration or team assignment.
inline bool aiGameAllianceEligible(game::GameCore& owner,Simulation& sim,
    Entity actor,std::uint8_t from,std::uint8_t to){
    if(sim.module().getIf<game::GameCore>()!=&owner||owner.systems()||!owner.rules().scriptedAI||
       !owner.rules().mech.diplomacy||!from||!to||from==to)return false;
    const auto* a=sim.player(from);const auto* b=sim.player(to);
    const World& w=sim.world();
    const auto* own=w.tryGetConst<Owner>(actor);
    const auto* unit=w.tryGetConst<game::Unit>(actor);
    const auto* state=w.resourceConst<game::GameState>();
    if(!a||!b||!a->alive||!b->alive||a->controller!=SeatController::Computer||
       b->controller!=SeatController::Computer||!w.alive(actor)||!own||
       own->player!=from||!unit||unit->hp <= Real{}||
       (unit->flags&(game::kUnitOffMap|game::kUnitPossessed|game::kUnitUnderConstruction))||
       !state||sim.allied(from,to))return false;
    const std::size_t sides=game::sideCount<game::SideAllyRequests>(w);
    return from<sides&&to<sides&&to<game::sideOf<game::SideAllyRequests>(w,from).to.size()&&
        from<game::sideOf<game::SideAllyRequests>(w,to).to.size()&&!game::sideOf<game::SideAllyRequests>(w,from).to[to];
}
enum class AiAllianceReceiptKind : std::uint8_t {None,Requested,Allied};
struct AiAllianceDelivery {
    AiDispatchStatus status{AiDispatchStatus::Stale};
    AiAllianceReceiptKind receipt{};
};
// Each independently admitted AI faction sends its own request. A pending
// first request is NOT a signed alliance. Never synthesize the other side's
// command and never undo a rejected request by editing the owner state.
template<class Authorize>
AiAllianceDelivery dispatchAiGameAlliance(game::GameCore& owner,Simulation& sim,
    Entity actor,std::uint8_t from,std::uint8_t to,std::uint64_t expectedOffer,Authorize authorize){
    AiAllianceDelivery out;
    if(!expectedOffer)return out;
    out.status=dispatchAiDecision(sim,actor,AiChannel::Negotiation,
        [&](Entity e,AiChannel channel,std::uint64_t id){
            if(e!=actor||channel!=AiChannel::Negotiation||id!=expectedOffer||
               !aiGameAllianceEligible(owner,sim,e,from,to)||
               !authorize(static_cast<const World&>(sim.world()),e,from,to,id))return false;
            const auto prior=sim.events().size();
            Command cmd;cmd.tick=sim.tick();cmd.player=from;cmd.type=game::kCmdDiplomacy;
            cmd.param=std::int64_t(to)|256;
            owner.applyCommand(sim,cmd);
            const auto* state=static_cast<const World&>(sim.world()).resourceConst<game::GameState>();
            if(!state)return false;
            const World& cw=sim.world();
            if(sim.allied(from,to)){
                const auto& events=sim.events();
                if(prior>events.size())return false;
                for(std::size_t i=prior;i<events.size();++i)
                    if(events[i].type==game::kEvDiplomacy&&events[i].player==from&&
                       events[i].value==(std::int64_t(to)|256)){
                        out.receipt=AiAllianceReceiptKind::Allied;return true;
                    }
                return false;
            }
            if(from<game::sideCount<game::SideAllyRequests>(cw)&&to<game::sideOf<game::SideAllyRequests>(cw,from).to.size()&&
               game::sideOf<game::SideAllyRequests>(cw,from).to[to]){
                out.receipt=AiAllianceReceiptKind::Requested;return true;
            }
            return false;
        });
    if(out.status!=AiDispatchStatus::Accepted)out.receipt=AiAllianceReceiptKind::None;
    return out;
}
} // namespace aiverse::lib
