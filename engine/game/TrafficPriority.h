#pragma once
// Emergency priority: a vehicle answering a call (or one a script turned on with VehicleSignals) has its beacon on.
#include "Systems.h"
#include "engine/game/Traffic.h"
#include "engine/game/Driving.h"
#include "engine/game/ServiceState.h"
namespace aiverse::game {
inline bool activeResponse(aiverse::game::GameCore&,aiverse::Simulation& sim,aiverse::Entity e){
 if(drivingData(sim.world()))if(auto*car=drivingCar(sim, e))if(car->player)return false;
 if(!trafficData(sim.world())||!trafficStore(sim))return false;
 const auto* carry=sim.world().tryGet<aiverse::game::CarryCar>(e);
 const bool transporting=carry&&carry->owned;
 if(const auto*tc=sim.world().tryGetConst<aiverse::game::TrafficCar>(e)){const auto&c=*tc;return c.kind==aiverse::game::kTrafficEmergency && (c.task==aiverse::game::kTaskNone||c.task==aiverse::game::kTaskGoing||(c.task==aiverse::game::kTaskHome&&transporting));}
 return false;
}
inline bool beaconEnabled(aiverse::game::GameCore& m,aiverse::Simulation& sim,aiverse::Entity e){
 if(!sim.world().alive(e)||sim.world().get<aiverse::game::Unit>(e).hp <= Real{})return false;
 if(const auto*sig=sim.world().tryGet<aiverse::game::VehicleSignals>(e);sig&&sig->beacon)return sig->beacon>0;
 return activeResponse(m,sim,e);
}
template<class Host> void syncTrafficSignals(aiverse::Simulation& sim,Host& host){
 auto&m=hostOf(sim);auto*d=drivingData(sim.world());if(!d||!d->rules.enabled)return;
 for(const aiverse::Entity e:aiverse::vehicles::vehicleEntities(sim.world())){bool beacon=beaconEnabled(m,sim,e);const auto*sig=sim.world().tryGet<aiverse::game::VehicleSignals>(e);
  bool siren=beacon&&(sig&&sig->siren?sig->siren>0:activeResponse(m,sim,e));
  host.trafficSignals(e.packed(),beacon,siren);
 }
}
}
