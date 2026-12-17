// Internal functions of the traffic system shared by Traffic*.cpp (ECS-only E3: the former private methods).
#pragma once
#include "Traffic.h"

namespace aiverse::game {

TrafficData& trafficDataOf(const World& w);         // the game's traffic data (an empty one without traffic)
TrafficScratch& trafficScratchOf(const World& w);
void trafficScaleLimits(TrafficData& T, int percent);

void trAdoptPeople(Simulation& sim, TrafficStore& st);
bool trAdvanceVirtualTrip(const TrafficData& T, TrafficCitizen& citizen, uint32_t now, uint32_t rate);
void trArrive(TrafficCitizen& c);
bool trBusCitizen(Simulation& sim, GameCore& m, TrafficStore& st, int stop, TrafficPerson* p, const TrafficCar& bus);
int trBusDrivers(const TrafficData& T, TrafficStore& st);
void trBusGone(Simulation& sim, TrafficStore& st, Entity bus);
void trCars(Simulation& sim, GameCore& m, TrafficStore& st, const std::vector<Vec2>& foci);
Entity trCitizenPerson(Simulation& sim, GameCore& m, TrafficStore& st, int32_t id, Vec3 spot, int goalCell);
bool trCitizenStep(Simulation& sim, GameCore& m, TrafficStore& st, TrafficPerson& p, Vec2 pos);
void trCitizenUnseen(Simulation& sim, TrafficStore& st, TrafficPerson& p, Vec2 pos);
void trDepart(Simulation& sim, GameCore& m, TrafficStore& st, int32_t id, uint8_t state);
const TrafficBusLine::Step* trDepotStep(const TrafficData& T, int line);
int trDestOf(const TrafficCitizen& c);
bool trDispatch(Simulation& sim, GameCore& m, TrafficStore& st, TrafficIncident& inc, int si);
void trDropCall(Simulation& sim, TrafficStore& st, TrafficCar& c);
bool trExitBlocked(Simulation& sim, GameCore& m, const TrafficCar& c, size_t i, Real halfLen);
int trExitToward(const TrafficData& T, int J, int inSide, int32_t fromPiece, int32_t destPiece);
void trExtendRoute(Simulation& sim, GameCore& m, TrafficCar& c);
void trFindStops(Simulation& sim);
void trFinish(Simulation& sim, GameCore& m, TrafficStore& st, TrafficCar& c, bool done);
void trFocus(Simulation& sim, GameCore& m, std::vector<Vec2>& out);
void trGangEnd(Simulation& sim, GameCore& m, TrafficStore& st, uint8_t state, bool paid);
void trGangs(Simulation& sim, GameCore& m, TrafficStore& st, const std::vector<Vec2>& foci);
bool trHasLivePassengers(const World& world, Entity vehicle);
void trIncidents(Simulation& sim, GameCore& m, TrafficStore& st);
bool trIsCasualtyType(const TrafficData& T, uint16_t t);
bool trIsPersonType(const TrafficData& T, uint16_t t);
void trKeepCar(Simulation& sim, GameCore& m, TrafficStore& st, TrafficCitizen& c, const std::vector<Vec2>& foci, int& parked);
bool trKerbFree(Simulation& sim, GameCore& m, int32_t piece, int dir, Real a, Entity self);
bool trKerbSpot(Simulation& sim, GameCore& m, const TrafficPlace& pl, int dir, Real& along, Entity self, const Real* from, Real ahead);
Vec2 trLegTarget(const TrafficData& T, const TrafficCitizen& c);
bool trNewWalk(Simulation& sim, GameCore& m, TrafficPerson& p, const Vec2* threat, int goalCell = -1);
void trNextPoint(Simulation& sim, TrafficPerson& p);
bool trOnShift(const TrafficData& T, const TrafficCitizen& c, int minute, int lead);
void trPanic(Simulation& sim, GameCore& m, TrafficPerson& p, Vec2 threat);
void trPassengers(Simulation& sim, GameCore& m, TrafficStore& st, const TrafficBusStop& stop, const TrafficCar& bus);
void trPeople(Simulation& sim, GameCore& m, TrafficStore& st, const std::vector<Vec2>& foci);
uint16_t trPick(Simulation& sim, const std::vector<TrafficWeighted>& list);
void trPlaceLightsAt(Simulation& sim, GameCore& m, TrafficStore& st, int junction);
void trPlan(Simulation& sim, GameCore& m, TrafficStore& st, TrafficCar& c);
void trPopulate(Simulation& sim, TrafficStore& st);
void trPopulation(Simulation& sim, GameCore& m, TrafficStore& st, const std::vector<Vec2>& foci);
bool trReroute(Simulation& sim, TrafficCar& c, Vec2 pos, Vec2 fwd);
void trResolve(Simulation& sim, GameCore& m, TrafficStore& st, TrafficIncident& inc);
void trResponders(Simulation& sim, GameCore& m, TrafficStore& st);
bool trRoadSpot(const TrafficData& T, Vec2 p, int radius, int32_t& piece, Real& along);
void trSetupCity(Simulation& sim);
void trSetupCommute(TrafficData& T);
void trSetupLines(TrafficData& T);
void trSetupPopulation(Simulation& sim, const Json& map);
int trSidewalkNear(const TrafficData& T, Vec2 p, int radius, bool mainFirst = false);
bool trSpawnCar(Simulation& sim, GameCore& m, TrafficStore& /*st*/, const std::vector<Vec2>& foci, Real minDist, uint8_t kind, int service = -1, Entity* out = nullptr);
bool trSpawnPerson(Simulation& sim, GameCore& m, TrafficStore& /*st*/, const std::vector<Vec2>& foci, Real minDist);
bool trSpawnTrip(Simulation& sim, GameCore& m, TrafficStore& st, int32_t id, Vec2 at);
void trStartLeg(Simulation& sim, TrafficPerson& p);
bool trStartTrip(Simulation& sim, GameCore& m, TrafficStore& st, int32_t id, Entity car);
bool trStripAtEnd(const TrafficData& T, const lib::mechanics::TrafficPiece& p, int end);
void trSyncLights(Simulation& sim, GameCore& m, TrafficStore& st, const std::vector<Vec2>& foci);
void trTravel(Simulation& sim, TrafficCitizen& c, uint8_t leg, Vec2 from);
bool trTravelAt(const TrafficData& T, TrafficCitizen& c, uint8_t leg, Vec2 from, uint32_t start, uint32_t rate);
Entity trTripDriverOut(Simulation& sim, GameCore& m, TrafficStore& st, TrafficCar& c, Vec3 spot, bool passable);
void trTripGone(Simulation& sim, TrafficStore& st, TrafficCar& c);
Real trTripShift(Simulation& sim, GameCore& m, const TrafficCar& c, Vec2 pos, Vec2 fwd, Vec2 target);
uint32_t trTripTicks(const TrafficData& T, const TrafficCitizen& c, int from, int to, uint32_t rate);
void trTrips(Simulation& sim, GameCore& m, TrafficStore& st);
void trUpdateLights(Simulation& sim, TrafficStore& st);
bool trWalkTo(Simulation& sim, GameCore& m, TrafficPerson& p, int goalCell);

} // namespace aiverse::game
