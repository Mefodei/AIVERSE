// The one race adapter (rules "race" + map "race", the shared format of every project: mechanics/RaceSessionData.h,
// docs/races.md) over the vehicle-controllers race session (mechanics/RaceSession.h), for every vehicle host.
// Racer i + 1 is the i-th car the host lists at the start (ascending entity index on a grid map, ascending vehicle id
// on a metre map) and belongs to player i + 1: the host seats that player (or a bot) at the wheel, the doors stay shut
// until the race is over; bots race with the race bot along the racing line. Per tick the host calls
//   pedals()  before stepVehicles (countdown brakes, race bots, the players' own pedals -> VehicleFrames),
//   after()   after it (checkpoints, laps, standings, respawns, the result).
// State: the RaceState world resource (hashed, saved, copied by rollback snapshots); the rules and course are
// immutable (VehicleRace, owned by the host).
#pragma once
#include "Vehicles.h"
#include "engine/mechanics/RaceSession.h"
#include <memory>
#include <optional>
#include <vector>

namespace aiverse::vehicles {

struct RaceState {
    bool started = false;
    std::vector<Entity> racers;                    // racer id i + 1
    std::vector<lm::RaceGridSlot> grid;            // the cars' poses at the start (respawn before checkpoint 1)
    lm::RaceSessionState session;
    int32_t winnerTeam = -1;                       // set once when the race is over
};

class VehicleRace {
public:
    lm::RaceSessionConfig config;
    lm::RaceCourse course;                         // grid only when the map has one (mapGrid)
    std::optional<lib::bots::RaceLine> line;
    bool mapGrid = false, crashDamage = false;
    std::vector<bool> bots;                        // map players[i].bot (racer i + 1)

    // Rules + map; null when the map has no race. metresPerUnit: map units -> metres. Throws readable errors.
    // Sets the RaceState resource.
    static std::shared_ptr<const VehicleRace> read(World& w, const Json& rules, const Json& map, Real metresPerUnit,
                                                   uint32_t tickRate, const DriveRules& drive);
    static RaceState* state(World& w) { return w.resource<RaceState>(); }
    static const RaceState* state(const World& w) { return w.resourceConst<RaceState>(); }
    bool started(const World& w) const { const RaceState* s = state(w); return s && s->started; }
    // Seats the racers in `cars` (at most one per grid slot and kRaceMaxRacers) and starts the session.
    // false: no race (no cars, bots without a racing line, ...).
    template<class Systems> bool start(typename Systems::Tick ctx, const DriveRules& drive, std::span<const Entity> cars, uint32_t tick) const;
    template<class Systems> VehicleFrames pedals(typename Systems::Tick ctx, uint32_t tick) const;
    // Host-only broad-phase admission: candidate teleport destinations for
    // the next race step, before collision publication and command mutation.
    // Includes previous checkpoint/grid and the next checkpoint if crossed
    // on the coming tick; sorted and unique for deterministic pinning.
    std::vector<Vec3> possibleRespawnPositions(const World& w) const;
    // Conservative next-tick subset. maxTravel is an upper bound on the
    // distance that ANY accepted controller step can move in this tick.
    // 0 disables pruning; old API keeps exact W1.11 behavior.
    std::vector<Vec3> imminentRespawnPositions(const World& w,Real maxTravel)const;
    template<class Systems> void after(typename Systems::Tick ctx, const DriveRules& drive, uint32_t tick) const;
    int64_t racerOf(const World& w, Entity car) const;                // racer id, 0: not racing
    bool holds(const World& w, Entity car) const;                     // a racer during the race: nobody gets out
    bool crashHurts(const World& w, Entity car) const { return crashDamage || !holds(w, car); }
    lm::RaceView view(const World& w, int64_t racer, uint32_t tick) const;
    void hash(const World& w, Hasher& h) const;
    static void io(Archive& a, RaceState& s);      // fails on an invalid record
};

} // namespace aiverse::vehicles
