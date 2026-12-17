#pragma once
#include <aiverselib/BehaviorBudgetEcs.h>
#include <aiverselib/BehaviorTraceEcs.h>
#include <aiverselib/BehaviorIdentity.h>
#include "engine/sim/Simulation.h"
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::lib {

// One planning input/intent owner for GOAP, HTN and BT. Observations must be
// refreshed for the current tick; revision advances on semantic changes or
// explicit retries, never merely because a tick elapsed.
struct AiPlanningInputComponent {
    std::uint32_t definition{};
    AiFacts facts{};
    AiCondition goal{};
    std::uint32_t sampleTick{UINT32_MAX};
    std::uint64_t revision{};
    std::vector<AiFeedback> feedback{};
};
struct AiPlanningIntentComponent {
    std::uint32_t tick{}, definition{}, action{};
    AiPlanStatus status{AiPlanStatus::Invalid};
    std::uint64_t cost{},revision{};
    bool waiting{};
};
struct AiDispatchComponent {AiDispatchStamp stamp;};
struct AiPlanningSchedule {
    AiVisitCursor cursor;
    std::uint32_t tickCredits{65536}, creditsPerVisit{}, desiredPeriod{1};
    std::uint64_t definitionHash{};
    std::uint32_t lastTick{}, reservedCredits{};
    bool initialized{};
};
inline void io(Archive& a,AiFeedback& f) {a(f.action,f.status);}
inline void io(Archive& a, AiPlanningInputComponent& c) {
    a(c.definition,c.facts,c.goal.yes,c.goal.no,c.sampleTick,c.revision);
    if (a.writing() && !validAiFeedback(c.feedback)) {a.fail();return;}
    std::uint32_t n=static_cast<std::uint32_t>(c.feedback.size());
    a(n);
    if (!a.ok() || n>1024) {a.fail();return;}
    if (!a.writing()) c.feedback.assign(n,{});
    for (auto& f:c.feedback) a(f);
    if (!c.definition || !c.goal.valid() || !validAiFeedback(c.feedback)) a.fail();
}
inline void io(Archive& a, AiPlanningIntentComponent& c) {
    a(c.tick,c.definition,c.action,c.status,c.cost,c.revision,c.waiting);
    if (static_cast<std::uint8_t>(c.status)>static_cast<std::uint8_t>(AiPlanStatus::Invalid) ||
        (c.status!=AiPlanStatus::Found && (c.action || c.cost || c.waiting)) ||
        (c.status==AiPlanStatus::Found && (!c.definition || ((c.action==0)!=(c.cost==0)))) ||
        (c.waiting && c.action)) a.fail();
}
inline void io(Archive& a,AiDispatchComponent& c) {
    a(c.stamp.tick,c.stamp.revision,c.stamp.consumed);
    if (!c.stamp.consumed && (c.stamp.tick || c.stamp.revision)) a.fail();
}
inline void io(Archive& a,AiPlanningSchedule& s) {
    a(s.cursor.last,s.cursor.initialized,s.tickCredits,s.creditsPerVisit,s.desiredPeriod,
      s.definitionHash,s.lastTick,s.reservedCredits,s.initialized);
    if (!s.tickCredits || !s.creditsPerVisit || s.creditsPerVisit>s.tickCredits ||
        !s.desiredPeriod || s.reservedCredits>s.tickCredits ||
        (!s.initialized && (s.lastTick || s.reservedCredits || s.cursor.initialized)) ||
        (!s.cursor.initialized && s.cursor.last)) a.fail();
}
inline void registerAiDispatchComponent(Simulation& sim) {
    sim.registerPersistentComponent<AiDispatchComponent>("ai.planning.dispatch",1);
}
inline void registerAiPlanningComponents(Simulation& sim) {
    // v2 draft schema: no public release contained v1.
    sim.registerPersistentComponent<AiPlanningInputComponent>("ai.planning.input",2);
    sim.registerPersistentComponent<AiPlanningIntentComponent>("ai.planning.intent",2);
    registerAiDispatchComponent(sim);
    sim.registerPersistentResource<AiPlanningSchedule>("ai.planning.schedule",1);
}

// Register once after observation refresh and before command validation.
// Definitions are immutable; the persisted schedule identity rejects a save
// from a different authored graph or budget. The maximum definition work
// allowance is reserved for each visit, so all definitions receive fair turns.
inline void addAiPlanningSystem(Simulation& sim,std::string name,
    std::vector<AiPlanningDefinition> definitions,std::uint32_t tickCredits=65536,
    std::uint32_t desiredPeriod=1) {
    if (definitions.empty() || definitions.size()>1024 ||
        !tickCredits || !desiredPeriod || sim.world().resourceConst<AiPlanningSchedule>())
        throw std::invalid_argument("invalid or duplicate AI planning system");
    std::sort(definitions.begin(),definitions.end(),[](const auto& a,const auto& b){return a.id<b.id;});
    std::uint32_t credits=0;
    for (std::size_t i=0;i<definitions.size();++i) {
        const auto& d=definitions[i];
        if ((i && definitions[i-1].id==d.id) || !validAiDefinition(d))
            throw std::invalid_argument("invalid AI planning definition");
        credits=std::max(credits,static_cast<std::uint32_t>(d.workBudget));
    }
    const auto* shared=sim.world().resourceConst<AiSharedBudget>();
    if (credits>tickCredits || (shared && credits>shared->config.caps[static_cast<std::size_t>(AiChannel::Planning)]))
        throw std::invalid_argument("AI visit exceeds tick budget");
    const auto identity=aiDefinitionHash(definitions);
    sim.world().setResource<AiPlanningSchedule>(AiPlanningSchedule{{},tickCredits,credits,desiredPeriod,identity});
    sim.addPersistentLoadValidator("ai.planning.identity",
        [identity,tickCredits,credits,desiredPeriod](const World& world,std::string& reason) {
            const auto* s=world.resourceConst<AiPlanningSchedule>();
            if (!s || s->definitionHash!=identity || s->tickCredits!=tickCredits ||
                s->creditsPerVisit!=credits || s->desiredPeriod!=desiredPeriod) {
                reason="AI definitions or schedule differ";return false;
            }
            return true;
        });
    auto traceSlot=registerAiPlanningTrace(sim);
    sim.addSystem(SystemAccess::named(std::move(name))
        .read<AiBudgetParticipant, AiPlanningInputComponent>()
        .write<AiPlanningIntentComponent>()
        .writeResource<AiPlanningSchedule, AiSharedBudget>()
        .hasOrderedEffects().stage("ai.planning"),
        [definitions=std::move(definitions),identity,traceSlot,
        tickCredits,credits,desiredPeriod,expectShared=shared!=nullptr](Simulation& current) {
        auto& world=current.world();
        auto* schedule=world.resource<AiPlanningSchedule>();
        if (!schedule || schedule->definitionHash!=identity ||
            schedule->tickCredits!=tickCredits || schedule->creditsPerVisit!=credits ||
            schedule->desiredPeriod!=desiredPeriod ||
            (schedule->initialized && current.tick()<=schedule->lastTick)) return;
        const World& read=world;
        auto trace=traceSlot?traceSlot->active.lock():nullptr;
        if(trace)trace->beginTick(current);
        std::vector<std::uint64_t> ids;
        const auto* sharedBudget=read.resourceConst<AiSharedBudget>();
        const bool sharedMode=sharedBudget!=nullptr;
        if (expectShared && !sharedMode) return;
        schedule->reservedCredits=0;
        if (sharedMode) {
            if (sharedBudget->initialized && sharedBudget->tick==current.tick()) {
                for (const auto& g:sharedBudget->grants)
                    if (g.value.allowed&aiChannelBit(AiChannel::Planning)) ids.push_back(g.value.entity);
            }
        } else {
            if (read.countExisting<AiPlanningIntentComponent>()>1000000) return;
            read.eachExistingConst<AiPlanningIntentComponent>([&](Entity e,const auto&) {
                if (read.tryGetConst<AiPlanningInputComponent>(e)) ids.push_back(e.packed());
            });
            std::sort(ids.begin(),ids.end());
            auto visits=scheduleAiVisits(ids,schedule->cursor,tickCredits,credits,desiredPeriod);
            if (!visits.valid) return;
            ids=std::move(visits.ids);
            schedule->reservedCredits=visits.reservedCredits;
        }
        schedule->lastTick=current.tick();schedule->initialized=true;
        auto* outputs=world.prepareExistingWrite<AiPlanningIntentComponent>();
        if (!outputs) return;
        for (auto id:ids) {
            const auto entity=Entity::fromPacked(id);
            const auto* input=read.tryGetConst<AiPlanningInputComponent>(entity);
            if (!input || !outputs->tryGet(entity.index)) continue;
            const auto* participant=read.tryGetConst<AiBudgetParticipant>(entity);
            if (!sharedMode && participant) continue;
            if (sharedMode) {
                if (!participant || participant->revision!=input->revision ||
                    !consumeAiChannel(world,entity,current.tick(),AiChannel::Planning,credits)) continue;
                // Shared resource owns credit telemetry; no second local budget.
            }
            AiPlanningIntentComponent result{};
            result.tick=current.tick();result.definition=input->definition;result.revision=input->revision;
            if (input->sampleTick==current.tick()) {
                const auto it=std::lower_bound(definitions.begin(),definitions.end(),input->definition,
                    [](const auto& d,std::uint32_t key){return d.id<key;});
                if (it!=definitions.end() && it->id==input->definition) {
                    const auto decision=trace&&trace->wants(id)?
                        trace->evaluate(*it,input->facts,input->goal,input->feedback,current.tick(),
                            input->revision,identity,aiDefinitionHash(std::span<const AiPlanningDefinition>(&*it,1)),current):
                        evaluateAiDefinition(*it,input->facts,input->goal,input->feedback);
                    result.status=decision.status;result.cost=decision.cost;
                    result.action=decision.action;result.waiting=decision.waiting;
                }
            }
            if (auto* out=outputs->tryGet(entity.index)) *out=result;
        }
    });
}

// The existing command owner provides an atomic authorize-and-commit callback
// and verifies permissions, targets and live world state. It must not throw.
// Unscheduled intents are old by construction, and cannot be dispatched.
template<class Commit>
AiDispatchStatus dispatchAiIntent(Simulation& sim,Entity actor,Commit commit) {
    auto& world=sim.world();
    const auto tick=sim.tick();
    const World& read=world;
    const auto* input=read.tryGetConst<AiPlanningInputComponent>(actor);
    const auto* intent=read.tryGetConst<AiPlanningIntentComponent>(actor);
    const auto* shared=read.resourceConst<AiSharedBudget>();
    const auto* participant=read.tryGetConst<AiBudgetParticipant>(actor);
    if ((shared || participant) && (!participant || !input || participant->revision!=input->revision ||
        !evaluatedAiChannel(read,actor,tick,AiChannel::Planning))) return AiDispatchStatus::Stale;
    if (!input || !intent || input->sampleTick!=tick ||
        intent->status!=AiPlanStatus::Found || intent->waiting ||
        !validAiFeedback(input->feedback) ||
        aiFeedback(input->feedback,intent->action)==AiActionFeedback::Active ||
        aiFeedback(input->feedback,intent->action)==AiActionFeedback::Failure)
        return AiDispatchStatus::Stale;
    const AiIntentToken token{intent->tick,intent->definition,intent->action,intent->revision};
    const auto definition=input->definition;const auto revision=input->revision;
    auto* gate=world.tryGet<AiDispatchComponent>(actor);
    if (!gate) return AiDispatchStatus::Stale;
    return dispatchAiToken(gate->stamp,token,tick,definition,revision,
        [&](auto action){return commit(actor,action);});
}

} // namespace aiverse::lib
