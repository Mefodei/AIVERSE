#pragma once
// Explicit adapter to the existing shared GameCore order capability.
// Projects with another command owner use dispatchAiIntent directly. No
// navigation solver, transform write, game switch or external input injection.
#include <aiverselib/BehaviorDecisionEcs.h>
#include "engine/game/GameCore.h"

namespace aiverse::lib {

inline bool aiGameOrderActor(game::GameCore& owner,Simulation& sim,Entity actor,std::uint8_t player) {
    if (sim.module().getIf<game::GameCore>()!=&owner||owner.systems()||!owner.rules().scriptedAI||!player)return false;
    const World& w=sim.world();
    const auto* seat=w.tryGetConst<PlayerInfo>(sim.playerEntity(player));
    if(!w.alive(actor)||!seat||!seat->alive||seat->controller!=SeatController::Computer)return false;
    const auto* u=w.tryGetConst<game::Unit>(actor);
    const auto* o=w.tryGetConst<Owner>(actor);
    const auto* needs=w.tryGetConst<game::Needs>(actor);
    return u&&o&&o->player==player&&u->hp > Real{}&&u->type<owner.rules().types.size()&&
        !(u->flags&(game::kUnitOffMap|game::kUnitPossessed|game::kUnitFollower|game::kUnitUnderConstruction))&&
        (!needs||!needs->leaving)&&w.tryGetConst<game::Orders>(actor)&&
        w.tryGetConst<game::Mobile>(actor)&&w.tryGetConst<Transform>(actor);
}
inline bool aiGameOrderIdle(const World& world,Entity actor) {
    const auto* orders=world.tryGetConst<game::Orders>(actor);
    const auto* mobile=world.tryGetConst<game::Mobile>(actor);
    return orders&&mobile&&orders->queue.empty()&&!mobile->moving;
}
// Current canonical resource admission, shared by observation and delivery.
// Never use remembered visibility as permission to interact.
inline bool aiGameGatherTarget(game::GameCore& owner,Simulation& sim,Entity actor,
    std::uint8_t player,Entity target) {
    if(!aiGameOrderActor(owner,sim,actor,player)||target==actor)return false;
    const World& w=sim.world();
    if(!w.alive(target))return false;
    const auto* u=w.tryGetConst<game::Unit>(actor);
    const auto* node=w.tryGetConst<game::Unit>(target);
    const auto* stock=w.tryGetConst<game::ResourceStock>(target);
    const auto* transform=w.tryGetConst<Transform>(target);
    const auto* targetOwner=w.tryGetConst<Owner>(target);
    const auto* state=w.resourceConst<game::GameState>();
    if(!u||!node||!stock||!transform||!targetOwner||!state||state->grid.surf||
       node->hp <= Real{}||node->type>=owner.rules().types.size()||
       (node->flags&game::kUnitOffMap)||w.tryGetConst<game::Construction>(target)||
       stock->res<0||std::size_t(stock->res)>=owner.rules().resources.size()||
       (!stock->infinite&&stock->amount <= Real{}))return false;
    if(owner.rules().types[node->type].ownerOnly&&targetOwner->player!=player)return false;
    const auto& gather=owner.rules().types[u->type].gathers;
    if(std::none_of(gather.begin(),gather.end(),[&](const auto& g){return g.res==stock->res;}))return false;
    return owner.isVisible(sim,player,transform->pos);
}
enum class AiGameOrderKind : std::uint8_t {Move,Gather};
struct AiGameOrder {
    AiGameOrderKind kind{AiGameOrderKind::Move};
    Vec3 point{};
    Entity target=kNullEntity;
};
struct AiGameOrderReceipt {
    Entity actor{};
    std::uint32_t tick{},action{};
    std::uint64_t revision{};
    AiGameOrderKind kind{};
    Entity target=kNullEntity;
    Vec3 point{};
};
struct AiGameOrderDelivery {
    AiDispatchStatus status{AiDispatchStatus::Stale};
    std::optional<AiGameOrderReceipt> receipt;
};

// Resolve is a project-owned action vocabulary, invoked only for a current
// admitted proposal. Authorize revalidates the live action and target before
// any command. Both callbacks run on the sim owner and must not throw.
// Only initially idle actors are admitted: observing a preexisting order
// cannot be mistaken for acceptance of this command. A receipt proves exact
// newly queued order, not successful movement, harvesting or arrival.
template<class Resolve,class Authorize>
AiGameOrderDelivery dispatchAiGameOrder(game::GameCore& owner,Simulation& sim,Entity actor,
    std::uint8_t player,Resolve resolve,Authorize authorize,AiChannel channel=AiChannel::Planning) {
    AiGameOrderDelivery out;
    if(channel!=AiChannel::Planning&&channel!=AiChannel::Learned)return out;
    if(!aiGameOrderActor(owner,sim,actor,player)||!aiGameOrderIdle(sim.world(),actor))return out;
    const World& read=sim.world();
    std::uint64_t revision=0;
    if(channel==AiChannel::Planning){
        const auto* input=read.tryGetConst<AiPlanningInputComponent>(actor);
        if(!input)return out;
        revision=input->revision;
    }else{
        const auto* participant=read.tryGetConst<AiBudgetParticipant>(actor);
        if(!participant)return out;
        revision=participant->revision;
    }
    const auto tick=sim.tick();
    out.status=dispatchAiDecision(sim,actor,channel,[&](Entity e,AiChannel admitted,std::uint64_t id){
        if(admitted!=channel||!id||id>UINT32_MAX||e!=actor||
           !aiGameOrderActor(owner,sim,e,player)||!aiGameOrderIdle(read,e))return false;
        const auto action=static_cast<std::uint32_t>(id);
        const auto proposed=resolve(read,e,action);
        if(!proposed||!authorize(read,e,action,*proposed))return false;
        const auto* unit=read.tryGetConst<game::Unit>(e);
        const auto* state=read.resourceConst<game::GameState>();
        if(!unit||!state||state->grid.surf)return false; // planar order bridge; other surfaces use their owner adapter
        const auto& type=owner.rules().types[unit->type];
        auto point=proposed->point;point.y=Real{};
        game::OrderType expected=game::OrderType::Move;
        Command cmd;cmd.tick=tick;cmd.player=player;cmd.units={e};
        switch(proposed->kind){
        case AiGameOrderKind::Move:
            if(proposed->target.valid()||!state->grid.passableAt(point,type.pathLayer))return false;
            cmd.type=game::kCmdMove;cmd.point=point;break;
        case AiGameOrderKind::Gather:{
            if(!aiGameGatherTarget(owner,sim,e,player,proposed->target))return false;
            const auto* transform=read.tryGetConst<Transform>(proposed->target);
            if(!transform)return false;
            point=transform->pos;point.y=Real{};
            expected=game::OrderType::Gather;cmd.type=game::kCmdGather;cmd.target=proposed->target;cmd.point=point;
            cmd.param=game::kGatherOnceParam;break;
        }
        default:return false;
        }
        // Existing native filters, script permissions, and command owner run
        // normally. Internal deterministic command, not the network input sink.
        owner.applyCommand(sim,cmd);
        const auto* orders=read.tryGetConst<game::Orders>(e);
        const auto target=proposed->kind==AiGameOrderKind::Gather?proposed->target:kNullEntity;
        if(!read.alive(e)||!orders||orders->queue.size()!=1)return false;
        const auto& order=orders->queue.front();
        if(order.type!=expected||order.target!=target||order.point!=point||
           (expected==game::OrderType::Gather&&order.param!=game::kGatherOnceParam))return false;
        out.receipt=AiGameOrderReceipt{e,tick,action,revision,proposed->kind,target,point};
        return true;
    });
    if(out.status!=AiDispatchStatus::Accepted)out.receipt.reset();
    return out;
}
inline bool verifyAiGameOrderReceipt(const World& world,Entity actor,std::uint32_t tick,
    const AiGameOrderReceipt& receipt) {
    const auto* gate=world.tryGetConst<AiDispatchComponent>(actor);
    const auto* orders=world.tryGetConst<game::Orders>(actor);
    if(actor!=receipt.actor||tick!=receipt.tick||!world.alive(actor)||!gate||
       !gate->stamp.consumed||gate->stamp.tick!=tick||gate->stamp.revision!=receipt.revision||
       !orders||orders->queue.size()!=1)return false;
    const auto& order=orders->queue.front();
    const auto type=receipt.kind==AiGameOrderKind::Move?game::OrderType::Move:game::OrderType::Gather;
    return order.type==type&&order.target==receipt.target&&order.point==receipt.point&&
        (type!=game::OrderType::Gather||order.param==game::kGatherOnceParam);
}
} // namespace aiverse::lib
