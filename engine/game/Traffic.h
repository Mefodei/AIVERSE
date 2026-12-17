// City traffic (rules "traffic", docs/traffic.md): computer-driven cars on lanes, signalised junctions with traffic
// light props, and pedestrians on the sidewalks who cross at the junctions on "walk". Any game with the top-down
// hero and rules "driving" can switch it on with data only.
//
// The road network is built at setup from the map's tile characters (tiles.rows): rules traffic.roads.tiles lists
// the road characters, traffic.pedestrians.walk the sidewalk ones (engine/mechanics/Traffic.h:
// pieces, junctions, lanes). Cars are ordinary "driving" vehicles: this file is their driver. Each tick it plans
// pedals and steering (pure pursuit along the lane / the turn through the junction, stop lines on yellow and red,
// following distance to whatever is ahead: cars, people, the hero, parked cars), and Driving.cpp feeds that input
// into the same vehicle controller the hero drives with; so traffic cars crash, push and get stolen like any other.
// Cars and people appear out of sight around the heroes (between spawnMin and spawnMax cells) and are removed beyond
// `despawn`, up to `maxCars` / `maxPeople`. Pedestrians walk the sidewalk graph (breadth-first paths), wait at the
// crossing strips next to a signalised junction until their walk window, and panic (run away from the threat, signals
// ignored) when shots, hits or deaths happen near them or a fast car comes at them.
//
// State lives in the TrafficStore world resource: hashed, saved after the vehicles, copied by rollback snapshots.
// Games without the block keep their checksums and save layout.
#pragma once
#include <memory>
#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include "../core/ECS.h"
#include <algorithm>
#include "../core/Fixed.h"
#include "../data/Json.h"
#include "engine/mechanics/Traffic.h"
#include "GameState.h"

namespace aiverse { class Simulation; class Hasher; class Archive; }

namespace aiverse::game {

class GameCore;

struct TrafficWeighted { uint16_t type = UINT16_MAX; int weight = 1; };

// The living city (TrafficCity.cpp): things that happen and the services that answer them.
enum TrafficIncidentKind : uint8_t { kIncidentInjured = 0, kIncidentCrime, kIncidentFire, kIncidentWreck, kIncidentKinds };

struct TrafficService {
    std::string id;
    uint8_t answers = kIncidentInjured;      // TrafficIncidentKind
    std::vector<TrafficWeighted> types;      // vehicles (driving vehicles)
    std::vector<uint16_t> stations;          // map object types it drives out of (sorted); none in range: from out of sight
    Real range = Real::fromInt(90);        // cells: how far a station may be from the incident
    uint16_t crew = UINT16_MAX;              // people who get out at the scene (medics, officers, firemen); none: the vehicle works
    int crewCount = 2;
    bool custody = false;                // police: officers detain an unarmed offender and take him to the station instead of fighting
    std::vector<uint16_t> officers;          // custody: more types that count as officers besides the crew
    std::vector<uint16_t> wards;             // carry: map object types next to a station that make it a ward (sorted)
    bool carry = false;                  // ambulance: the crew carries the patient to the vehicle and delivers him to a hospital
    uint32_t workTicks = 100, maxWorkTicks = 1200;
    int max = 1;                             // vehicles on call at a time
    Real speedMin = Real::fromInt(12), speedMax = Real::fromInt(15);
    bool siren = true;                       // drives as an emergency vehicle
    uint8_t owner = 0;
};

struct TrafficIncidentRules {
    uint16_t body = UINT16_MAX, wreck = UINT16_MAX, fire = UINT16_MAX;   // prop types left by a death / an explosion
    uint32_t bodyTicks = 1800, wreckTicks = 6000, burnTicks = 900, crimeTicks = 1200, timeoutTicks = 3000;
    Real fireDamage = Real::fromInt(6), fireRadius = Real::fromRatio(6, 5);   // per second, cells
    Real lethal = Real::fromInt(2);        // a single blow of this many times the max hp is final
    uint32_t treatTicks = 1200;              // in hospital this long, then the person walks out of it
    uint32_t abandonTicks = 0;               // a car a hero left on a driving lane this long is towed (0: never)
    Real witness = Real::fromInt(7);       // a crime is reported when somebody is this close to it
    std::vector<std::pair<uint16_t, uint16_t>> bodies;   // incidents.bodies: {type: body type} a casualty of that type leaves (sorted)
    uint16_t bodyFor(uint16_t type) const {
        auto it = std::lower_bound(bodies.begin(), bodies.end(), std::pair<uint16_t, uint16_t>{type, 0});
        return it != bodies.end() && it->first == type ? it->second : UINT16_MAX;
    }
    bool isBody(uint16_t type) const { for (auto& b : bodies) if (b.second == type) return true; return false; }
    uint16_t patient = UINT16_MAX;           // custody/carry: stand-in body a fallen hero leaves (none: his own type)
    std::vector<std::string> unarmed;        // weapon ids that do not make an offender armed (custody)
    std::vector<uint16_t> lots;              // map object types: towed cars are put next to the nearest one
};

// Population (TrafficPopulation.cpp): everybody has a home and most have a job with a shift.
struct TrafficPlaceKind {
    std::string id;
    int lives = 0;                           // residents per place
    int jobs = 0;                            // workers per shift
    int children = 0;                        // a school / kindergarten: children it takes
    int liveWithin = 0;                      // > 0: its workers (always hired first) live within this many cells and walk
    std::vector<std::pair<int, int>> shifts; // minutes of the day [from, to); to < from: over midnight
};
struct TrafficPopulationRules {
    int count = 0;                           // citizens (0: no population)
    uint32_t dayTicks = 24000;               // ticks of a game day
    int startMinute = 8 * 60;                // minute of the day at tick 0
    std::vector<TrafficPlaceKind> kinds;
    std::vector<std::pair<uint16_t, uint16_t>> objects;   // (object type, kind): map objects that are places, sorted
    std::vector<TrafficWeighted> types;      // who they are (default: pedestrians.types)
    Real walk = Real::fromRatio(2, 5);     // cells / s of those nobody watches
    uint32_t updatePeriodTicks = 0;         // zero: two seconds at simulation tick rate
    uint32_t maxUpdatesPerTick = 0;        // zero: no explicit cap on scheduled decisions
    int live = 60;                           // citizens on the street as real people at a time, on top of pedestrians.max
    // how they get to work (TrafficCommute.cpp): by their own car, by bus, the rest on foot
    int carShare = 0, busShare = 0;          // percent of the citizens
    int parents = 0;                         // percent of the working citizens who take a child to school on the way
    std::vector<TrafficWeighted> carTypes;   // their cars (default: cars.types)
    Real drive = Real::fromRatio(5, 2), ride = Real::fromRatio(3, 2);   // cells / s unseen: driving, on the bus
    int parked = 16;                         // their cars standing at the kerb as real cars at a time (near the heroes)
    Real stopRange = Real::fromInt(30);    // cells: how far from the door a bus stop may be
};
enum TrafficCommute : uint8_t { kCommuteWalk = 0, kCommuteCar, kCommuteBus };
// The stretch of the way a travelling citizen is on: on foot to the door, to the bus stop, waiting at it (only as a
// real person), on the bus, in his car.
enum TrafficLeg : uint8_t { kLegWalk = 0, kLegToStop, kLegAtStop, kLegRide, kLegDrive };
enum TrafficCitizenState : uint8_t { kCitizenHome = 0, kCitizenToWork, kCitizenWork, kCitizenToHome, kCitizenHospital, kCitizenDead,
                                     kCitizenGang, kCitizenJail };   // out with a gang; locked up until `eta`
// Gangs (TrafficGangs.cpp): citizens without work rob places that have loot.
struct TrafficGangRules {
    bool on = false;
    uint32_t everyMin = 0, everyMax = 0;     // ticks between attempts to get a gang together
    int sizeMin = 2, sizeMax = 4;
    std::vector<std::pair<uint16_t, int32_t>> targets;   // place kind -> loot
    uint32_t robTicks = 0, jailTicks = 0;
    int catchChance = 40;                    // percent: caught when nobody is around to see how it goes
    uint16_t crew = UINT16_MAX;              // the robbers' unit type (default: the citizens' own)
    uint8_t owner = 0;
};
enum TrafficGangState : uint8_t { kGangNone = 0, kGangUnseen, kGangDrive, kGangOut, kGangRob, kGangBack, kGangFlee };
struct TrafficGang {
    uint8_t state = kGangNone;
    int32_t leader = -1, target = -1, loot = 0;
    std::vector<int32_t> members;            // citizens, the ringleader first
    Entity car = kNullEntity;
    std::vector<Entity> crew;                // out of the car at the target
    uint32_t until = 0, call = 0;            // call: the crime report they caused
    uint8_t held = 0;                        // robbers somebody took hold of (disabled / loaded as cargo): left to them
};
struct TrafficCitizen {
    uint16_t type = UINT16_MAX;
    int32_t home = -1, work = -1;            // places
    uint8_t shift = 0;
    uint8_t state = kCitizenHome;
    Entity e = kNullEntity;                  // on the street as a real person, or the car he drives (near a hero)
    Vec2 from{};                             // travelling unseen: from here since `left`, at the end of the leg at `eta`
    uint32_t left = 0, eta = 0;              // kLegAtStop: eta is when he gives up waiting and walks
    uint8_t commute = kCommuteWalk;          // TrafficCommute
    uint8_t leg = kLegWalk;                  // TrafficLeg
    uint16_t carType = UINT16_MAX;
    Entity car = kNullEntity;                // his car at the kerb where he is, as a real car (near a hero)
    int32_t stopA = -1, stopB = -1;          // this trip's bus stops: gets on / gets off
    int16_t line = -1;                       // the bus line he takes (-1: any bus)
    int32_t school = -1;                     // the place his child goes to (-1: no child)
    uint8_t via = 0;                         // this trip goes by the school first, and it is still ahead
    // set by scripts / native modules (Lua traffic.citizen / set_citizen):
    bool held = false;                       // somebody else runs him now (a job, a visit): the schedule leaves him alone
    bool off = false;                        // a day off: he does not go to work
    uint8_t journey = 0;                     // a trip asked for: 1 to work, 2 home (via the school); done: back to 0
};

struct TrafficRules {
    bool enabled = false;
    std::string roadTiles;                   // map tile characters that are road
    bool roadNetwork = false;                // roads.network: the map's spline roads ("roadNetwork") are the roads
    lib::mechanics::TrafficNetConfig net;
    // cars
    std::vector<TrafficWeighted> cars;       // vehicle types (must be "driving" vehicles), by weight
    int maxCars = 16;
    uint8_t carOwner = 0;
    Real spawnMin = Real::fromInt(14), spawnMax = Real::fromInt(26), despawn = Real::fromInt(34);   // cells from a hero
    Real speedMin = Real::fromInt(8), speedMax = Real::fromInt(12);   // m/s cruise
    Real turnSpeed = Real::fromInt(5);                                 // m/s through turns
    Real decel = Real::fromInt(5);                                     // m/s^2 planned braking
    Real gap = Real::fromRatio(1, 2);                                  // cells kept to the obstacle ahead
    int straight = 3, turn = 2;                                          // junction choice weights
    lib::mechanics::TrafficDriverParams driver;
    // buses: drive the outer lane and call at the stops (map objects of the stop types next to a road)
    std::vector<TrafficWeighted> buses;
    int maxBuses = 0;
    std::vector<uint16_t> stopTypes;         // sorted
    int autoStops = 0;                       // N > 0: a stop on both sides in the middle of every Nth long road piece
    Real busMin = Real::fromInt(6), busMax = Real::fromInt(8);        // m/s
    Real dwellMin = Real::fromInt(3), dwellMax = Real::fromInt(6);    // seconds at a stop
    int passengers = 2;                      // at most this many people get on / off at a stop
    // lines: a bus keeps to its line (a loop through the `via` points by the shortest roads) and calls at its stops
    struct LineDef { std::string id; std::vector<Vec2> via; };
    std::vector<LineDef> lineDefs;           // "lines": [{"id", "via": [[x, z], ...]}]
    int autoLines = 4;                       // "lines": N: that many lines laid out over the road network (0: buses roam)
    // a bus depot ("depot": [x, z]): buses run citywide all the time (not only near the heroes), come out on their
    // line where it passes nearest the depot and go back in there; "crew": the population kind of the depot, whose
    // workers on shift are the drivers: as many buses as drivers at work (up to "max")
    bool busDepot = false;
    std::vector<Vec2> busDepots;             // "depot": [x, z] or "depots": [[x, z], ...]: each line uses its nearest
    std::string busCrew;
    // emergency vehicles: fast, through red lights, the other traffic pulls over
    std::vector<TrafficWeighted> emergency;
    std::vector<uint16_t> wideRoadTypes;     // traffic.wideRoads: responders of these types keep to wide streets and detour round jams
    bool wideRoads(uint16_t type) const { for (uint16_t t : wideRoadTypes) if (t == type) return true; return false; }
    int maxEmergency = 0;
    Real emMin = Real::fromInt(13), emMax = Real::fromInt(16);        // m/s
    Real emIntervalMin = Real::fromInt(20), emIntervalMax = Real::fromInt(60);   // seconds between call-outs
    Real yieldRadius = Real::fromInt(7);   // cells: traffic this close ahead of / beside it pulls over
    // signals
    bool signals = true;
    lib::mechanics::TrafficSignalTiming timing;  // ticks (rules in seconds)
    Real greenS = Real::fromInt(9), yellowS = Real::fromInt(3), allRedS = Real::fromInt(1), walkS = Real::fromInt(6);
    int offsetMode = 0;                      // 0 random (per junction), 1 wave (green wave along x + z), 2 none
    uint16_t light[3] = {UINT16_MAX, UINT16_MAX, UINT16_MAX};   // prop types shown for green / yellow / red
    bool placeLights = true;
    Real lightRadius{};                     // cells from a hero within which light props exist (0: despawn + 4)
    // pedestrians
    std::string walkTiles;                   // sidewalk tile characters
    std::vector<TrafficWeighted> people;     // pedestrian types
    int maxPeople = 24;
    uint8_t peopleOwner = 0;
    Real peopleMin = Real::fromInt(12), peopleMax = Real::fromInt(22), peopleDespawn = Real::fromInt(30);
    uint32_t peopleGrace = 0;                // pedestrians.grace (ticks): before a stuck walker goes on unseen
    int routeMin = 6, routeMax = 30;         // cells of a walk
    Real pauseMin = Real::fromInt(1), pauseMax = Real::fromInt(6);    // seconds between walks
    Real side = Real::fromRatio(3, 10);    // cells off the sidewalk centre line (each person keeps one)
    Real panicRadius = Real::fromInt(6), panicSeconds = Real::fromInt(8), panicSpeed = Real::fromRatio(9, 5);
    TrafficPopulationRules population;
    TrafficGangRules gangs;
    std::vector<TrafficService> services;
    TrafficIncidentRules incidents;
    uint16_t driverPerson = UINT16_MAX;      // pedestrian thrown out of a car the hero takes (none: nobody)
};

struct TrafficWaypoint {
    Vec2 p{};
    int32_t junction = -1;                   // stop line of this junction (the car enters it here)
    uint8_t axis = 0;                        // TrafficAxis of the approach
    uint8_t turn = 0;                        // a point of a turn through a junction
};

enum TrafficKind : uint8_t { kTrafficCar = 0, kTrafficBus = 1, kTrafficEmergency = 2 };

// A traffic car, a component on its vehicle (ECS-only E2.5). `e` is that vehicle: the record is passed around alone.
struct TrafficCar {
    Entity e = kNullEntity;
    uint8_t kind = kTrafficCar;
    int32_t lastStop = -1;                   // bus: the stop it called at last
    uint32_t dwellUntil = 0;                 // bus: standing at a stop until this tick
    int16_t line = -1;                       // bus: its line (-1: roams)
    uint16_t lineLeg = 0;                    // bus: the `via` point of the line it is heading for
    // on call (TrafficCity.cpp)
    int8_t service = -1;                     // index into rules.services
    uint8_t task = 0;                        // TrafficTask
    uint32_t call = 0;                       // incident id
    uint32_t taskUntil = 0;
    int32_t destPiece = -1, homePiece = -1;  // where it is going / the station it came out of
    Real destAlong{}, homeAlong{};
    int32_t citizen = -1;                    // kTaskTrip: the citizen who drives it to his address
    std::vector<Entity> crew;                // out of the vehicle at the scene
    std::vector<TrafficWaypoint> route;      // route[wp] is the next point; route[wp - 1] the last one passed
    uint16_t wp = 0;
    int32_t tailPiece = -1;                  // lane of the route's last point (where the route continues)
    int8_t tailDir = 1;
    uint8_t tailLane = 0;
    Real cruise{};                          // m/s
    uint32_t stopped = 0;                    // ticks at a standstill while not held by a signal
    Entity blocker = kNullEntity;            // what it is waiting behind
    Entity ignore = kNullEntity;             // obstacle it drives past (deadlock break / detour) until ignoreUntil;
                                             // its own entity: everything (an emergency vehicle pushing through)
    uint32_t reverseUntil = 0;               // backing off something it is wedged against
    uint32_t ignoreUntil = 0;
    uint32_t lostSince = 0;                  // off every road since this tick (0: on the road)
    Vec2 anchor{};                           // where it last made headway (more than a cell and a half)
    uint32_t anchorTick = 0;                 // ... and when: no headway for long is a wedge that backing off does not clear
    lib::mechanics::VehicleInput input;          // planned this tick (derived: recomputed before the vehicle steps)
};

enum TrafficTask : uint8_t { kTaskNone = 0, kTaskGoing, kTaskCrewOut, kTaskWorking, kTaskCrewBack, kTaskHome,
                             kTaskTrip,     // a citizen's drive to work / home (TrafficCommute.cpp)
                             kTaskGang };   // a gang's car: to the target, then away (TrafficGangs.cpp)

struct TrafficIncident {
    uint32_t id = 0;
    uint8_t kind = kIncidentInjured;
    uint8_t state = 0;                       // 0 open, 1 a vehicle is on its way, 2 being worked on
    Vec2 pos{};
    Entity subject = kNullEntity;            // the body / fire / wreck or abandoned car
    Entity offender = kNullEntity;           // crime: who did it
    uint32_t born = 0, assigned = 0;
    Entity responder = kNullEntity;
    uint16_t victim = UINT16_MAX;            // injured: the type of the person (he comes back from the hospital)
    int32_t citizen = -1;                    // injured: who it is
    bool fatal = false;                      // injured: the blow was too much (taken to the hospital, never comes back)
};

struct TrafficPatient { uint16_t type = UINT16_MAX; Vec2 at{}; uint32_t release = 0; int32_t citizen = -1; };   // in hospital until `release`

// What the traffic remembers of a tick (kEvAttack / kEvHit / kEvDied) until it runs again: the simulation forgets
// its events at the start of the next step, before the movement system.
struct TrafficEvent { uint16_t type = 0; uint16_t unitType = 0; Vec3 pos{}; Entity a = kNullEntity, b = kNullEntity; Real blow{}; };   // blow: the hardest hit the dead unit took in its last ticks
struct TrafficBlow { Entity e = kNullEntity; Real damage{}; uint32_t tick = 0; };

struct TrafficUsedCar { uint32_t since = 0; };   // component on a car a hero drove (ECS-only E2.5); left alone since (0: in use)

enum class PedState : uint8_t { Pause, Walk, Wait };

// A pedestrian, a component on its unit (ECS-only E2.5). `e` is that unit: the record is passed around alone.
struct TrafficPerson {
    Entity e = kNullEntity;
    PedState state = PedState::Pause;
    std::vector<int32_t> path;               // cells, the walk
    uint16_t idx = 0, legEnd = 0;            // path[idx..legEnd) is the leg being walked
    std::vector<Vec3> leg;                   // its points, handed to the movement system one at a time
    uint16_t legPt = 0;
    uint32_t until = 0;                      // end of a pause / of the panic
    uint32_t moved = 0;                      // last tick it got closer to its leg end
    Real side{};
    Real hp{};
    Vec3 lastPos{};
    bool panic = false;
    int32_t citizen = -1;                    // a citizen on his way (TrafficPopulation.cpp), -1: just a passer-by
    int32_t goal = -1;                       // the cell he is going to
};

struct TrafficLightProp { Entity e = kNullEntity; int32_t junction = -1; uint8_t axis = 0; uint8_t shown = 255; };

struct TrafficStore {
    // cars and people are TrafficCar / TrafficPerson components (ECS-only E2.5); byIndex<T>(w) walks them
    std::vector<TrafficCar> gone;            // cars destroyed since the last traffic tick (unitDied): their calls are dropped there
    std::vector<TrafficLightProp> lights;
    std::vector<TrafficCitizen> citizens;    // the population; the index is the citizen's id
    TrafficGang gang;                        // the one that is out now
    std::vector<Entity> exempt;              // people of pedestrian types the crowd must leave alone (robbers), by index
    uint32_t nextGang = 0;
    int64_t gangLoot = 0;                    // taken home so far
    uint32_t gangRobberies = 0, gangCaught = 0;
    uint32_t citizenCursor = 0;              // the next one to look at (a slice per tick)
    int32_t busDrivers = -1, buses = 0;      // bus depot: drivers on shift (-1: no depot rule), buses out (derived)
    std::vector<TrafficIncident> incidents;  // in the order they happened
    uint32_t nextIncident = 1;
    std::vector<TrafficEvent> happened;      // last tick's events (collect), consumed by tick
    std::vector<TrafficBlow> blows;          // recent hits on people (was the last one fatal?), kept three ticks
    std::vector<TrafficPatient> patients;    // in the order they were brought in
    uint32_t towed = 0;                      // cars put on the lots so far (picks the next spot)
    std::vector<int32_t> lit;                // junctions whose light props exist (near the heroes), ascending
    bool placed = false;                     // the first fill done
    uint32_t nextAdopt = 0;
    uint32_t nextEmergency = 0;              // tick of the next emergency call-out (0: not drawn yet)
};

struct TrafficPlace {
    uint16_t kind = 0; Vec2 pos{}; int32_t cell = -1; Entity object = kNullEntity;
    int32_t stop = -1;                   // the nearest bus stop (within population.stopRange)
    int32_t piece = -1; int8_t dir = 1; Real along{};   // the kerb his car stands at: road piece, side, where
};
struct TrafficStrip { int32_t piece = -1, junction = -1; uint8_t axis = 0; };
struct TrafficBusStop { int32_t piece = -1; int8_t dir = 1; Real along{}; Vec2 kerb{}; };
struct TrafficSiren { Vec2 pos{}, fwd{}; };
struct TrafficStation { int32_t piece = -1; int8_t dir = 1; Real along{}; Vec2 pos{}; };
struct TrafficRing { bool on = false; Real x0{}, z0{}, x1{}, z1{}; };   // lane round the island of a junction
struct TrafficBusLine {
    std::string id;
    std::vector<int32_t> via;            // road pieces the loop goes through, in order
    struct Step { int32_t piece; int8_t dir; uint16_t leg; };
    std::vector<Step> path;              // the loop: lane by lane, with the via point headed for
    std::vector<int32_t> stops;          // its stops, in the order of the loop
};
struct TrafficOccupied { int32_t junction; uint16_t count; bool longOne; };

// The traffic world: setup-time data (read-only after setup, except scaleLimits from the host) and the derived
// per-tick scratch. GameCore-free; set only in games with traffic. The config resource holds both behind shared
// pointers, so world snapshots copy two pointers. Mutable state: the TrafficStore resource and the TrafficCar /
// TrafficPerson components.
struct TrafficData {
    TrafficRules rules;
    bool coldTripCatchUp = false; // authored root simulationLod opt-in; never serialized runtime state
    bool base = false; int baseLimits[4] = {0, 0, 0, 0};   // scaleLimits: the rules' own limits
    lib::mechanics::TrafficNet net;
    std::vector<std::array<Real, 4>> noParking;   // map traffic.noParking: [x0, z0, x1, z1] cell rectangles where nobody parks
    std::vector<uint32_t> offset;           // per junction: signal phase offset (ticks)
    std::vector<uint8_t> walk;              // per cell: sidewalk or crossing (pedestrian graph)
    std::vector<int32_t> stripAt;           // per cell: crossing strip or -1
    std::vector<TrafficStrip> strips;
    std::vector<uint8_t> side;              // per cell: sidewalk
    std::vector<TrafficBusStop> stops;             // sorted by (piece, along)
    std::vector<std::vector<int32_t>> jbucket;   // signalised junctions by 16-cell bucket (lights near the heroes)
    int bw = 0, bh = 0;
    std::vector<TrafficPlace> places;              // homes and workplaces (map objects and the map's "places")
    std::vector<std::vector<TrafficStation>> stations;   // per service
    std::vector<Vec2> lots;
    std::vector<TrafficRing> ring;                 // per junction: the way round its island (roundabouts, monuments)
    std::vector<uint8_t> deadEnd;           // per piece * 2 + end: driving toward that end leads only into dead ends
    Real mpc = Real::fromInt(4);          // metres per cell (rules driving)
    int32_t mainIsland = -1;                // the biggest one: doors and bus stops open onto it when they can
    std::vector<int32_t> island;            // per cell: which connected part of the pedestrian graph it is in (-1: none)
    std::vector<TrafficBusLine> lines;
    std::vector<std::pair<int32_t, int32_t>> gangTargets;   // place, loot
    std::vector<int32_t> stopCell;          // per bus stop: the sidewalk cell people wait on (-1: none)
};
struct TrafficScratch {
    std::vector<TrafficOccupied> occupied;         // island junctions with traffic inside this tick, ascending (derived)
    std::vector<TrafficSiren> sirens;              // emergency vehicles this tick (derived)
    lib::mechanics::TrafficWalkSearch search;   // work arrays of the long walks (derived)
};
struct TrafficConfig { std::shared_ptr<TrafficData> data; std::shared_ptr<TrafficScratch> scratch; };
const TrafficData* trafficData(const World& w);   // null: the game has no traffic

void hashTraffic(Simulation& sim, Hasher& h);
void ioTraffic(Simulation& sim, Archive& a);
TrafficRules parseTraffic(const Json& j, const std::vector<std::string>& ids, uint32_t tickRate);
void parseTrafficCity(const Json& j, TrafficRules& r, const std::vector<std::string>& ids, uint32_t rate);
void parseTrafficGangs(const Json& j, TrafficRules& r, const std::vector<std::string>& ids, uint32_t rate);
void parseTrafficPopulation(const Json& j, TrafficRules& r, const std::vector<std::string>& ids, uint32_t rate);
void setupTraffic(Simulation& sim, GameCore& m, const Json& rulesJson, const Json& map);
void tickTraffic(Simulation& sim, GameCore& m);
void tickTrafficCollect(Simulation& sim);
bool trafficActive(const TrafficData& T);
bool trafficAiInput(Simulation& sim, Entity vehicle, lib::mechanics::VehicleInput& out);
const TrafficCitizen* trafficCitizenOf(Simulation& sim, Entity e);
int trafficJunctionAt(const TrafficData& T, Real x, Real z);
int trafficKindOf(Simulation& sim, Entity vehicle);
lib::mechanics::TrafficLight trafficLight(Simulation& sim, int j, lib::mechanics::TrafficAxis axis);
size_t trafficLineCount(const TrafficData& T);
const std::string& trafficLineId(const TrafficData& T, int line);
const std::vector<int32_t>& trafficLineStops(const TrafficData& T, int line);
int trafficMinuteOfDay(Simulation& sim);
const lib::mechanics::TrafficNet& trafficNet(const TrafficData& T);
uint32_t trafficOffset(const TrafficData& T, int junction);
bool trafficOnRoad(const TrafficData& T, Vec2 p);
const std::vector<TrafficPlace>& trafficPlaces(const TrafficData& T);
int trafficPresent(Simulation& sim, int place);
void trafficProjectHome(Simulation& sim, GameCore& m, TrafficStore& st, int id);
bool trafficProjectOnShift(const TrafficData& T, const TrafficCitizen& c, int minute);
bool trafficProjectReturnCar(Simulation& sim, GameCore& m, TrafficStore& st, int id, Entity car);
bool trafficProjectRoute(Simulation& sim, TrafficCar& c, Vec2 goal, Vec2 pos, Vec2 fwd);
bool trafficProjectSidewalk(const TrafficData& T, Vec2 p);
uint32_t trafficReport(Simulation& sim, uint8_t kind, Vec2 pos, Entity subject = kNullEntity, Entity offender = kNullEntity, bool witnessed = false);
const TrafficRules& trafficRules(const TrafficData& T);
// A city with many heroes (a server): the limits of cars and people on the streets are the rules' ones times
// percent / 100 (100: as in the rules). Not part of the saved state: the host sets it again after a load.
void trafficScaleLimits(World& w, int percent);
TrafficStore* trafficStore(Simulation& sim);
int trafficStripAt(const TrafficData& T, int cell);
void trafficUnitDied(Simulation& sim, Entity e);
bool trafficWalkAllowed(Simulation& sim, int strip);

} // namespace aiverse::game
