// Driving on a grid map (rules "driving", docs/driving.md): the grid-map host of the one vehicle system
// (engine/vehicles/Vehicles.h). Vehicles are ordinary units of the types listed in driving.vehicles with the shared
// VehicleDrive component; whoever drives carries VehicleOccupant. This file is only what the grid map knows:
// unit types <-> vehicle types, cells <-> metres, the sweep of the body (three circles along the car) over the map
// grid, the units and the static colliders, decks (bridges / tunnels: map "decks" and spline-road spans), the hero's
// sticky top-down input as the driver's controls, kCmdDirectControlEnter wiring, damage through the unit combat code, and the
// race seats (engine/vehicles/VehicleRace.h runs the race).
//
// kCmdDirectControlEnter toggles: on foot the hero gets into the nearest free vehicle in range, in a car it gets out (slow
// enough, next to a door, on a passable spot). While driving the hero is off the map (kUnitInCargo) and follows the
// car; the hero's kCmdDirectControl input steers it ("tank" / "stick", mechanics/VehicleDrive.h), the fire bit is the handbrake.
//
// State: VehicleDrive / VehicleOccupant components (saved with the unit pools), the DrivingDecks and RaceState world
// resources. Games without the block keep their checksums and save layout.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "../core/ECS.h"
#include "../core/Fixed.h"
#include "../data/Json.h"
#include "../vehicles/Vehicles.h"
#include "../vehicles/VehicleRace.h"

namespace aiverse { class Simulation; class Hasher; class Archive; struct Command; }

namespace aiverse::game {

// A walker waiting at the kerb for vehicles (PedestrianVehicles.inc; kept only in games with traffic, which
// registers it).
// reason: 0 walking, 1 a vehicle is coming, 2 peeking past a parked one.
struct CrossingWait {
    uint8_t reason = 0;
    bool peeked = false;
    uint32_t clearUntil = 0, peekUntil = 0;
    friend void io(Archive& a, CrossingWait& c) { using aiverse::io; io(a, c.reason); io(a, c.peeked); io(a, c.clearUntil); io(a, c.peekUntil); }
};

class GameCore;

// A deck is a second level of the map: a bridge over a road, a tunnel under houses (map "decks", docs/driving.md).
// A car gets on at either end and stays between the walls until it leaves through an end; while it is on the
// deck the map grid under it does not stop it and it does not touch what is on the ground or on another deck.
struct DrivingDeck {
    std::string id;
    Real width = Real::fromInt(2);               // cells, wall to wall
    std::vector<Vec3> pts;                         // centre line: x, z in cells; y is the roadway height in metres
    std::vector<Real> at;                         // distance along the centre line at each point, cells
    Real length() const { return at.empty() ? Real{} : at.back(); }
};
struct DrivingDecks { std::vector<DrivingDeck> decks; };   // world resource, map order (VehicleDrive::deck indexes it)

// Driving rules (rules "driving") and what setup derives from them and the map. Set only when driving is on;
// read-only after setup (shared, so world snapshots copy a pointer). State: VehicleDrive components, DrivingDecks
// and the race state resources.
struct DrivingData {
    vehicles::DriveRules rules;
    std::vector<lib::mechanics::VehicleSurfaceZone> surfaceZones;   // map "surfaces" (cells; derived, immutable)
    std::vector<Real> reach;                      // per unit type: the farthest its body gets from its centre (derived)
    std::shared_ptr<const vehicles::VehicleRace> race;   // rules + map course (derived); state: RaceState resource
};
struct DrivingConfig { std::shared_ptr<DrivingData> data; };

const DrivingData* drivingData(const World& w);   // null: the game has no driving
const std::vector<DrivingDeck>* drivingDecks(Simulation& sim);   // null without the block
void setupDriving(Simulation& sim, GameCore& m, const Json& rulesJson);
const vehicles::VehicleDrive* drivingCarOf(Simulation& sim, Entity driver);   // the car this unit drives, or null
Entity drivingVehicleOf(Simulation& sim, Entity driver);   // its entity, or kNullEntity
const vehicles::VehicleDrive* drivingCar(Simulation& sim, Entity vehicle);   // the state of a vehicle unit, or null
bool drivingSetAutopilot(Simulation& sim, Entity vehicle, const lib::mechanics::VehicleInput& input);
bool drivingClearAutopilot(Simulation& sim, Entity vehicle);
bool drivingSetLocked(Simulation& sim, Entity vehicle, bool locked);
bool drivingLocked(Simulation& sim, Entity vehicle);
Real drivingSpeed(Simulation& sim, Entity vehicle);   // forward speed, m/s (0: not a vehicle)
void hashDriving(Simulation& sim, Hasher& h);
void ioDriving(Simulation& sim, Archive& a);
void drivingLoadMap(Simulation& sim, const Json& map, const Json& roadTypes = Json());
// Levels. deckOf: index of the deck the vehicle is on, -1 on the ground. deckIndex: by map id, -1 unknown.
// height: metres above the ground at the vehicle (0 on the ground), for the view. setDeck puts a vehicle on a
// deck it already stands inside (traffic spawning a car in a tunnel) or back on the ground (-1); simulation code only.
int drivingDeckOf(Simulation& sim, Entity vehicle);
int drivingDeckIndex(Simulation& sim, const std::string& id);
Real drivingHeight(Simulation& sim, Entity vehicle);
bool drivingSetDeck(Simulation& sim, Entity vehicle, int deck);
// takes a just spawned vehicle unit now (instead of at its next tick), rolling forward at `speed` m/s (traffic)
bool drivingAdopt(Simulation& sim, GameCore& m, Entity e, Real speed);
// The vehicle the enter key of this hero would take now (the nearest free one in reach, locked or not), or null.
Entity drivingEnterTarget(Simulation& sim, GameCore& m, Entity hero);
bool drivingPoliceExit(Simulation& sim, GameCore& m, Entity hero);   // the police pull the hero out of a slow car (false: too fast)
bool drivingCommand(Simulation& sim, GameCore& m, const Command& cmd);   // true: kCmdDirectControlEnter handled
void tickDriving(Simulation& sim, GameCore& m);   // after the directly controlled heroes moved
void drivingLoadRace(Simulation& sim, const Json& rules, const Json& map);   // after loadMap; throws readable errors
// Races (rules "race" + map "race", docs/races.md): racer i + 1 is the i-th car of the map (entity order) and
// belongs to player i + 1 (bots and players without a hero race with the race bot). drivingRacing: this map has a race.
bool drivingRacing(Simulation& sim);
lib::mechanics::RaceView drivingRaceView(Simulation& sim, uint8_t player);
bool drivingIsDriving(Simulation& sim, Entity hero);

} // namespace aiverse::game
