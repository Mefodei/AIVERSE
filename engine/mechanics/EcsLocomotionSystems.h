// ECS adapter for the existing deterministic character-locomotion policy.
// Provides velocity/state only. The collision/character owner integrates
// position and supplies grounded/ceiling feedback in a separate system.
#pragma once
#include "engine/mechanics/Namespace.h"
#include "engine/mechanics/EcsMechanicSystems.h"
#include "engine/mechanics/Locomotion.h"
#include <string>
#include <utility>

namespace aiverse::lib::mechanics {

struct LocomotionParametersComponent { MotionConfig value{}; };
struct LocomotionStateComponent { MotionState value{}; };
struct LocomotionInputComponent { MotionInput value{}; };
struct LocomotionOutputComponent {
    MotionResult value{};
    uint32_t tick=0;
    bool accepted=false;
};

// NEXUS copies only a validated movement wish, in the same local input frame.
// A recipient keeps its jump and contact state. Remove the link to unlink.
struct NexusMotionLink { Entity leader=kNullEntity; };

inline void io(Archive& a,NexusMotionLink& link) {
    uint8_t schema=1;
    auto leader=link.leader;
    a(schema,leader);
    if(!a.ok() || schema!=1 || !leader.valid()){a.fail();return;}
    if(!a.writing())link.leader=leader;
}

// GPU-TWIN: exempt — optional command selection through a single generation-safe handle.
// SIMD: exempt — per-command dispatch only. The existing motor does all motion math.
inline MotionInput nexusMotionInput(const World& world,MotionInput local,const NexusMotionLink& link) {
    if(const auto* peer=world.tryGetConst<LocomotionInputComponent>(link.leader)) {
        const auto wish=peer->value.wish;
        if(wish.x>=-1_fx && wish.x<=1_fx && wish.y>=-1_fx && wish.y<=1_fx)
            local.wish=wish;
    }
    return local;
}

// Register after validated command/AI input and collision environment sampling,
// before collision integration. Physics and transforms are NOT duplicated here.
// The same stepMotion() algorithm serves arbitrary game-hosted entities.
inline void addLocomotionPolicySystem(Simulation& sim,std::string systemName) {
    sim.addSystem(SystemAccess::named(std::move(systemName))
        .read<LocomotionParametersComponent, NexusMotionLink>()
        .write<LocomotionStateComponent, LocomotionInputComponent, LocomotionOutputComponent>(),[](Simulation& current) {
        World& world=current.world();
        auto* states=world.prepareExistingWrite<LocomotionStateComponent>();
        auto* inputs=world.prepareExistingWrite<LocomotionInputComponent>();
        auto* outputs=world.prepareExistingWrite<LocomotionOutputComponent>();
        if(!states||!inputs)return;
        const World& read=world;
        const auto* links=read.readPool<NexusMotionLink>();
        for(size_t i=0;i<states->size();++i) {
            const Entity entity=states->entityAt(i);
            if(!world.alive(entity))continue;
            const auto* config=read.tryGetConst<LocomotionParametersComponent>(entity);
            auto* input=inputs->tryGet(entity.index);
            if(!config || !input)continue;
            auto& state=states->dataAt(i).value;
            MotionState next=state;
            // Never replace a held wish. Reciprocal links see the original commands
            // in either dense order, and unlink immediately resumes local control.
            const auto* link=links?links->tryGet(entity.index):nullptr;
            const auto effective=link?nexusMotionInput(read,input->value,*link):input->value;
            const auto result=stepMotion(config->value,next,effective,
                                         current.tick(),current.dt());
            // A held movement wish persists; jumping is a single-tick edge.
            input->value.jumpPressed=false;
            if(auto* output=outputs?outputs->tryGet(entity.index):nullptr) {
                output->accepted=result.has_value();
                output->tick=current.tick();
                if(result)output->value=*result;
            }
            if(result)state=std::move(next);
        }
    });
}

} // namespace aiverse::lib::mechanics
