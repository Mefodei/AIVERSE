#pragma once
#include "engine/physics/StaticBoxPersistence.h"
#include "engine/physics/StaticBoxEcs.h"
#include "engine/physics/StaticBoxRestoreBarrier.h"
#include "engine/sim/Simulation.h"
#include <memory>
#include <stdexcept>
#include <utility>

namespace aiverse::physics {
// Opt-in during module setup. The persistent component is the only saved state.
inline void registerStaticBoxAssetRefs(aiverse::Simulation& sim) {
    sim.registerPersistentComponent<StaticBoxAssetRef>(kStaticBoxAssetSchema,1);
}

// The existing host owns the Scene, simulation, asset catalog and callbacks.
// It must retain this adapter until after the last callback, and release it
// before destroying the Scene. No independent step or alternate world.
template<class Backend>
class StaticBoxSimulationBindings {
public:
    StaticBoxSimulationBindings(aiverse::Simulation& sim,Backend backend)
        :sim_(sim),bindings_(sim.world(),backend) {}
    template<class Token,class Asset>
    bool syncBeforePhysics(aiverse::Simulation& sim,Token&& token,Asset&& asset) {
        if(&sim!=&sim_)return false;
        // Never feed this float backend into a Fixed lockstep/network peer.
        if(!sim.config().singleAuthorityPhysics||sim.hasCommandSink()){
            invalidate();return false;
        }
        return barrier_.sync(sim.stateRestoreSerial(),bindings_,std::forward<Token>(token),std::forward<Asset>(asset));
    }
    void invalidate(){barrier_.invalidate(bindings_);}
    aiverse::Entity owner(std::uint32_t h)const{return bindings_.owner(h);}
    bool belongsTo(const aiverse::Simulation& sim)const{return &sim==&sim_;}
private:
    aiverse::Simulation& sim_;
    StaticBoxEcsBindings<Backend> bindings_;
    StaticBoxRestoreBarrier barrier_;
};

// Insert at the existing physics owner slot, after all relevant structural
// writes have flushed. Replace that host's original physics callback, do not
// install a second copy. No later system may use physics after onFailure.
// onFailure is required and owns host stop/error policy; the void scheduler
// itself does not roll back or automatically abort an already running tick.
template<class Backend,class Token,class Asset,class Step,class Failure>
void insertStaticBoxPhysicsSystem(aiverse::Simulation& sim,std::size_t at,
        const std::shared_ptr<StaticBoxSimulationBindings<Backend>>& binding,
        Token token,Asset asset,Step step,Failure onFailure,
        aiverse::SystemAccess callbackAccess = {}) {
    if(sim.setupComplete()||!binding||!binding->belongsTo(sim)||at>sim.systemCount()||
       !sim.config().singleAuthorityPhysics||sim.hasCommandSink())
        throw std::invalid_argument("static box system requires setup of its single-authority physics host");
    for(std::size_t i=0;i<sim.systemCount();++i)
        if(sim.systemName(i)=="physics.static-box-host")
            throw std::invalid_argument("static box physics system already installed");
    std::weak_ptr<StaticBoxSimulationBindings<Backend>> weak=binding;
    sim.addStateRestoredHook([weak](aiverse::Simulation&){
        if(auto b=weak.lock())b->invalidate();
    });
    sim.insertSystem(at, aiverse::SystemAccess::named("physics.static-box-host")
        .read<StaticBoxAssetRef>().hasOrderedEffects().include(callbackAccess),
        [weak,token=std::move(token),asset=std::move(asset),step=std::move(step),onFailure=std::move(onFailure)](aiverse::Simulation& s) mutable {
            auto b=weak.lock();
            if(!b||!b->syncBeforePhysics(s,token,asset)){onFailure(s);return;}
            step(s);
        });
}
} // namespace aiverse::physics
