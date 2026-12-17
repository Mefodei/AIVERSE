#pragma once
#include <aiverselib/BehaviorLlmBridge.h>
#include <aiverselib/BehaviorBudgetEcs.h>
#include "engine/sim/Command.h"
#include <stdexcept>
#include <utility>

namespace aiverse::lib {
struct AiLlmBridgeComponent {AiLlmBridge bridge;};
inline void io(Archive& a,AiLlmBridgeComponent& c){
    auto& s=c.bridge;auto& r=s.request;
    if(a.writing()&&!validAiLlmBridge(s)){a.fail();return;}
    a(s.lastRequest,s.lastTick,s.nextRequestTick,s.phase,s.replyChoice,s.replyTick,
        r.id,r.revision,r.scope,r.catalog,r.issuedTick,r.expiresTick,r.purpose);
    std::uint32_t n=static_cast<std::uint32_t>(r.facts.size());a(n);
    if(!a.ok()||n>aiLlmContextLimit){a.fail();return;}
    if(!a.writing())r.facts.resize(n);
    for(auto& f:r.facts)a(f.key,f.value);
    n=static_cast<std::uint32_t>(r.options.size());a(n);
    if(!a.ok()||n>aiLlmOptionLimit){a.fail();return;}
    if(!a.writing())r.options.resize(n);
    for(auto& id:r.options)a(id);
    if(!a.ok()||!validAiLlmBridge(s))a.fail();
}
inline void registerAiLlmBridgeComponent(Simulation& sim){
    sim.registerPersistentComponent<AiLlmBridgeComponent>("ai.llm.bridge",1);
}
inline constexpr std::uint32_t aiLlmBridgeCredits=128;
// Call after fresh owner observation and shared admission. The predicate
// authorizes every fact and option for this purpose AND external disclosure.
template<class Authorize>
bool requestAiLlmAdvice(Simulation& sim,Entity actor,AiLlmRequest request,
    std::uint32_t cooldown,Authorize authorize){
    auto& w=sim.world();const World& read=w;const auto tick=sim.tick();
    const auto* c=read.tryGetConst<AiLlmBridgeComponent>(actor);
    const auto* p=read.tryGetConst<AiBudgetParticipant>(actor);
    if(!c||!p||!validAiLlmBridge(c->bridge)||!validAiLlmRequest(request)||
        p->sampleTick!=tick||request.revision!=p->revision||request.issuedTick!=tick||
        !read.resourceConst<AiSharedBudget>()||
        !consumeAiChannel(w,actor,tick,AiChannel::LlmBridge,aiLlmBridgeCredits)||
        !authorize(read,actor,request))return false;
    auto staged=c->bridge;
    if(!beginAiLlmRequest(staged,std::move(request),tick,cooldown))return false;
    auto* out=w.tryGet<AiLlmBridgeComponent>(actor);
    if(!out)return false;
    out->bridge=std::move(staged);return true;
}
// Detached request for a trusted host at a completed simulation barrier.
// Host routing must keep actor/session identity separate from provider data.
// Recheck egress permissions even if they changed after request creation.
template<class Authorize>
std::optional<AiLlmRequest> exportAiLlmRequest(const Simulation& sim,Entity actor,Authorize authorize){
    const auto& w=sim.world();const auto* c=w.tryGetConst<AiLlmBridgeComponent>(actor);
    if(!c||!validAiLlmBridge(c->bridge)||c->bridge.phase!=AiLlmPhase::Waiting||
        sim.tick()>=c->bridge.request.expiresTick||!authorize(w,actor,c->bridge.request))return {};
    return c->bridge.request;
}
// Explicit owner-chosen shared command ID. The host must reserve it against
// module commands and authenticate player-zero system inputs at ingress.
// uint64 fingerprint is encoded as two bounded uint32 words.
inline std::optional<Command> makeAiLlmReplyCommand(std::uint16_t type,Entity actor,
    const AiLlmReply& reply,std::uint32_t executionTick){
    if(!type||type==kSetSeatController||!actor.valid()||!reply.request||reply.request>INT64_MAX)return {};
    Command cmd;cmd.type=type;cmd.tick=executionTick;cmd.player=0;cmd.units={actor};
    cmd.param=static_cast<std::int64_t>(reply.request);
    cmd.args={static_cast<std::int64_t>(reply.fingerprint&UINT32_MAX),
        static_cast<std::int64_t>(reply.fingerprint>>32),static_cast<std::int64_t>(reply.choice)};
    return cmd;
}
inline bool applyAiLlmReplyCommand(Simulation& sim,const Command& cmd,std::uint16_t type){
    if(!type||type==kSetSeatController||cmd.type!=type||cmd.player!=0||cmd.tick!=sim.tick()||
        (cmd.flags&~kCmdHasArgs)||cmd.units.size()!=1||cmd.target.valid()||cmd.point!=Vec3{}||
        cmd.param<=0||cmd.args.size()!=3)return false;
    for(auto v:cmd.args)if(v<0||v>UINT32_MAX)return false;
    const auto actor=cmd.units.front();
    auto& w=sim.world();const World& read=w;
    const auto* c=read.tryGetConst<AiLlmBridgeComponent>(actor);
    if(!c)return false;
    const AiLlmReply r{static_cast<std::uint64_t>(cmd.param),
        static_cast<std::uint64_t>(cmd.args[0])|(static_cast<std::uint64_t>(cmd.args[1])<<32),
        static_cast<std::uint32_t>(cmd.args[2])};
    auto staged=c->bridge;
    if(!acceptAiLlmReply(staged,r,sim.tick()))return false;
    auto* out=w.tryGet<AiLlmBridgeComponent>(actor);
    if(!out)return false;
    out->bridge=std::move(staged);return true;
}
// Registers only the replayable ingress decoder. It never submits commands
// or starts external I/O. Live and replay hosts must use the same setup.
inline void installAiLlmReplyCommand(Simulation& sim,std::uint16_t type){
    if(!type||type==kSetSeatController||!sim.registerSharedCommandHandler(type,[type](Simulation& current,const Command& cmd){
        (void)applyAiLlmReplyCommand(current,cmd,type);
    }))throw std::invalid_argument("invalid or duplicate AI LLM reply command");
}
// After fresh observation, current scope and catalog are verified again.
// Stale context is cancelled; absent/late reply must use existing local AI.
// No direct dispatch; even a valid choice is advisory to the existing owner.
template<class Authorize>
std::optional<std::uint32_t> consumeAiLlmAdvice(Simulation& sim,Entity actor,
    std::uint64_t scope,std::uint64_t catalog,Authorize authorize){
    auto& w=sim.world();const World& read=w;const auto tick=sim.tick();
    const auto* c=read.tryGetConst<AiLlmBridgeComponent>(actor);
    const auto* p=read.tryGetConst<AiBudgetParticipant>(actor);
    if(!c||!p||p->sampleTick!=tick||!validAiLlmBridge(c->bridge)||
        c->bridge.phase!=AiLlmPhase::Ready)return {};
    if(tick>=c->bridge.request.expiresTick)return {};
    if(!read.resourceConst<AiSharedBudget>()||
        !consumeAiChannel(w,actor,tick,AiChannel::LlmBridge,aiLlmBridgeCredits))return {};
    auto staged=c->bridge;
    const bool admitted=p->revision==staged.request.revision&&scope==staged.request.scope&&
        catalog==staged.request.catalog&&authorize(read,actor,staged.request,staged.replyChoice);
    std::optional<std::uint32_t> result;
    if(admitted)result=consumeAiLlmReply(staged,p->revision,scope,catalog,tick);
    else (void)cancelAiLlmRequest(staged,staged.lastRequest,tick);
    auto* out=w.tryGet<AiLlmBridgeComponent>(actor);
    if(!out)return {};
    out->bridge=std::move(staged);return result;
}
// Lifecycle stage independent of decision LOD. Missing responses expire
// deterministically in sim ticks, not external wall-clock time.
inline void addAiLlmExpirySystem(Simulation& sim,std::string name){
    sim.addSystem(SystemAccess::named(std::move(name))
        .write<AiLlmBridgeComponent>().stage("ai.expiry"), [](Simulation& current){
        auto* pool=current.world().prepareExistingWrite<AiLlmBridgeComponent>();
        if(!pool)return;
        for(std::size_t i=0;i<pool->size();++i)
            if(current.world().alive(pool->entityAt(i)))
                (void)expireAiLlmRequest(pool->dataAt(i).bridge,current.tick());
    });
}
} // namespace aiverse::lib
