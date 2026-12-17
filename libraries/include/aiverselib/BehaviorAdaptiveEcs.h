#pragma once
#include <aiverselib/BehaviorAdaptive.h>
#include <aiverselib/BehaviorLearningEcs.h>
#include <aiverselib/BehaviorBudgetEcs.h>
#include "engine/sim/Simulation.h"
#include <string>
#include <utility>

namespace aiverse::lib {

struct AiDirectorComponent {AiDirectorConfig config;AiDirectorState state;};
struct AiDirectorInputComponent {std::uint32_t tick{};AiDirectorSample sample;bool ready{};};
struct AiDirectorIntentComponent {std::uint32_t tick{};AiDirectorDecision decision;bool accepted{};};
inline void io(Archive& a,AiDirectorComponent& c) {
    auto& p=c.config;auto& s=c.state;
    a(p.minimum,p.maximum,p.target,p.deadband,p.slew,p.restAt,p.challengeAt,p.interval,p.cooldown,
      s.lastTick,s.lastCueTick,s.difficulty,s.initialized,s.issuedCue);
    if (!validDirectorConfig(p) || !validDirectorState(s) ||
        s.difficulty<p.minimum || s.difficulty>p.maximum) a.fail();
}
inline void io(Archive& a,AiDirectorInputComponent& c) {
    a(c.tick,c.sample.performance,c.sample.pressure,c.ready);
    if (c.sample.performance<0 || c.sample.performance>1000 ||
        c.sample.pressure<0 || c.sample.pressure>1000) a.fail();
}
inline void io(Archive& a,AiDirectorIntentComponent& c) {
    a(c.tick,c.decision.difficulty,c.decision.cue,c.accepted);
    if (c.decision.difficulty<0 || c.decision.difficulty>1000 ||
        static_cast<std::uint8_t>(c.decision.cue)>2 ||
        (!c.accepted && c.decision.cue!=AiDirectorCue::None)) a.fail();
}
// A single frozen model entity may serve many agents. The registered schema
// includes exact weights in the save/checksum; do not train or edit mid-match.
struct AiFrozenPolicyComponent {AiFrozenPolicy policy;};
struct AiLearnedInputComponent {
    Entity model{kNullEntity};AiFeatures features{};
    std::uint32_t tick{}, eligibleMask{};bool ready{};
};
struct AiLearnedIntentComponent {std::uint32_t tick{}, action{};bool accepted{};};
inline void io(Archive& a,AiFrozenPolicyComponent& c) {
    auto& p=c.policy;
    if (a.writing() && !validFrozenPolicy(p)) {a.fail();return;}
    a(p.version);
    std::uint32_t count=static_cast<std::uint32_t>(p.actions.size());
    a(count);
    if (!a.ok() || count==0 || count>32) {a.fail();return;}
    if (!a.writing()) p.actions.assign(count,{});
    for (auto& action:p.actions) {
        a(action.id);
        for (auto& weight:action.weights) a(weight);
    }
    if (!validFrozenPolicy(p)) a.fail();
}
inline void io(Archive& a,AiLearnedInputComponent& c) {
    a(c.model,c.tick,c.eligibleMask,c.ready);
    for (auto& feature:c.features) a(feature);
    if (!validFeatures(c.features) || (c.ready && !c.model.valid())) a.fail();
}
inline void io(Archive& a,AiLearnedIntentComponent& c) {
    a(c.tick,c.action,c.accepted);
    if (!c.accepted && c.action) a.fail();
}
inline void registerAiAdaptiveComponents(Simulation& sim) {
    sim.registerPersistentComponent<AiDirectorComponent>("ai.director.state",1);
    sim.registerPersistentComponent<AiDirectorInputComponent>("ai.director.input",1);
    sim.registerPersistentComponent<AiDirectorIntentComponent>("ai.director.intent",1);
    sim.registerPersistentComponent<AiFrozenPolicyComponent>("ai.learned.model",1);
    sim.registerPersistentComponent<AiLearnedInputComponent>("ai.learned.input",1);
    sim.registerPersistentComponent<AiLearnedIntentComponent>("ai.learned.intent",1);
}
// Observation -> director -> validated cue consumer. A missing/stale sample
// never repeats a prior cue. Cooldown throttles proposals, not spawns.
inline void addAiDirectorSystem(Simulation& sim,std::string name) {
    sim.addSystem(SystemAccess::named(std::move(name))
        .read<AiDirectorInputComponent, AiBudgetParticipant>()
        .write<AiDirectorComponent, AiDirectorIntentComponent>()
        .writeResource<AiSharedBudget>().stage("ai.decision"), [](Simulation& current) {
        auto& world=current.world();
        auto* states=world.prepareExistingWrite<AiDirectorComponent>();
        auto* outputs=world.prepareExistingWrite<AiDirectorIntentComponent>();
        if (!outputs) return;
        const World& read=world;
        for (std::size_t i=0;i<outputs->size();++i) {
            const auto e=outputs->entityAt(i);
            if (!read.alive(e)) continue;
            if (evaluatedAiChannel(read,e,current.tick(),AiChannel::Director)) continue;
            AiDirectorIntentComponent out{current.tick(),{},false};
            const auto* in=read.tryGetConst<AiDirectorInputComponent>(e);
            auto* state=states?states->tryGet(e.index):nullptr;
            if (state && in && in->ready && in->tick==current.tick() &&
                consumeAiChannel(world,e,current.tick(),AiChannel::Director,1)) {
                const auto decision=stepAiDirector(state->config,state->state,in->sample,current.tick());
                if (decision) {out.decision=*decision;out.accepted=true;}
            }
            outputs->dataAt(i)=out;
        }
    });
}
// Mask bit i admits the i-th sorted action in the exact referenced model.
// The command owner must still revalidate all action permissions on dispatch.
inline void addAiLearnedSystem(Simulation& sim,std::string name) {
    sim.addSystem(SystemAccess::named(std::move(name))
        .read<AiLearnedInputComponent, AiOnlineLearningComponent, AiFrozenPolicyComponent, AiBudgetParticipant>()
        .write<AiLearnedIntentComponent>()
        .writeResource<AiSharedBudget>().stage("ai.decision"), [](Simulation& current) {
        auto& world=current.world();
        auto* outputs=world.prepareExistingWrite<AiLearnedIntentComponent>();
        if (!outputs) return;
        const World& read=world;
        for (std::size_t i=0;i<outputs->size();++i) {
            const auto e=outputs->entityAt(i);
            if (!read.alive(e)) continue;
            if (evaluatedAiChannel(read,e,current.tick(),AiChannel::Learned)) continue;
            AiLearnedIntentComponent out{current.tick(),0,false};
            const auto* in=read.tryGetConst<AiLearnedInputComponent>(e);
            const auto* online=read.tryGetConst<AiOnlineLearningComponent>(e);
            const auto credits=online?aiOnlineInferenceCredits:32u;
            if (in && in->ready && in->tick==current.tick() && validFeatures(in->features) &&
                (!online||(online->model==in->model&&validAiOnlineLearning(online->learning)&&!online->learning.pending.active)) &&
                consumeAiChannel(world,e,current.tick(),AiChannel::Learned,credits)) {
                const auto* model=read.tryGetConst<AiFrozenPolicyComponent>(in->model);
                if (model && validFrozenPolicy(model->policy)) {
                    const auto n=model->policy.actions.size();
                    if (n==32 || (in->eligibleMask>>n)==0) {
                        const auto eligible=[&](auto id){
                            const auto& actions=model->policy.actions;
                            const auto it=std::lower_bound(actions.begin(),actions.end(),id,
                                [](const auto& a,auto key){return a.id<key;});
                            return it!=actions.end()&&it->id==id&&
                                (in->eligibleMask&(std::uint32_t{1}<<static_cast<unsigned>(it-actions.begin())))!=0;
                        };
                        const auto chosen=online?chooseOnlineLearnedAction(model->policy,online->learning,in->features,eligible):
                            chooseLearnedAction(model->policy,in->features,eligible);
                        out.action=chosen.value_or(0);out.accepted=true;
                    }
                }
            }
            outputs->dataAt(i)=out;
        }
    });
}

} // namespace aiverse::lib
