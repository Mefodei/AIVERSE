#pragma once
#include "VehicleRace.h"
#include <algorithm>

namespace aiverse::vehicles {

// A binding consists only of static systems and references borrowed for this
// tick. No callbacks are stored on a vehicle or in the simulation. Earlier
// sweeps must publish damage and displacement before later cars are sampled.
// SIMD: exempt — ordered input selection and collision event dispatch.
// GPU-TWIN: exempt — host dispatch only, the controller solver is unchanged.
template<class Systems>
lm::VehicleInput ownPedals(typename Systems::Tick ctx, Entity e, const VehicleDrive& d) {
    lm::VehicleInput in;
    if (!d.driver.valid()) {   // nobody at the wheel: a host bot (traffic), the autopilot, else parked
        if (Systems::botPedals(ctx, e, d, in)) return in;
        if (d.autopilot) return d.pilot;
        return Systems::parked(ctx, e, d);
    }
    if (Systems::driverPedals(ctx, e, d, in)) return in;
    return Systems::parked(ctx, e, d);
}

template<class Systems>
void stepVehicles(typename Systems::Tick ctx, const DriveRules& rules, uint32_t tick, Real dt,
                  VehicleFrames& frames, const VehicleRace* raceAdapter) {
    World& w = ctx.world;
    for (Entity e : vehicleEntities(w)) {
        VehicleDrive* d = driveOf(w, e);
        if (!d || !Systems::active(ctx, e, *d)) continue;
        const VehicleType* vt = rules.type(d->type);
        if (!vt) continue;
        // An empty parked vehicle at rest sleeps: no controller step, no sweep (a city has hundreds of them). Whatever
        // hits it gives it a velocity and that wakes it; getting in, the autopilot or a host bot wake it too.
        if (!d->driver.valid() && !d->autopilot && d->seats.occupants.empty() && d->controller.initialized &&
            d->controller.velocity == Vec3{} && d->controller.yawRate == Real{} && detail::bodySettled(*vt, d->controller)) {
            lm::VehicleInput none;
            if (!Systems::botPedals(ctx, e, *d, none)) continue;
            d = driveOf(w, e);
            if (!d) continue;
        }
        // A previous car may have removed or displaced this one. Sample in
        // entity order, and never deliver a race input to a reused slot.
        const bool racing = frames.hasEntity(e);
        if (!racing && frames.has(e.index)) frames.remove(e.index);
        VehicleFrame& frame = racing ? frames.get(e.index) : frames.emplace(e);
        if (!racing || !Systems::controllable(ctx, e, *d))
            frame.input = ownPedals<Systems>(ctx, e, *d);
        d = driveOf(w, e);
        if (!d) continue;
        frame.contacts = Systems::ground(ctx, e, *d);
        auto res = detail::advance(*vt, *d, tick, dt, frame);
        if (res) {
            auto apply = [&](const VehicleSweep& sweep) {
                for (const auto& damage : detail::collisionDamage(w, rules, raceAdapter, e, sweep))
                    if (damage.amount > Real{})
                        Systems::damage(ctx, damage.victim, damage.amount, damage.by, damage.owner);
            };
            Systems::sweep(ctx, e, *d, *res, apply);
            d = driveOf(w, e);
            if (!d) continue;
            Systems::stepped(ctx, e, *d, *res);   // telemetry (brakes, skids, suspension) for the host's view / tools
        }
        Systems::placed(ctx, e, *d);
        d = driveOf(w, e);
        if (d && d->driver.valid()) if (auto* o = w.tryGet<VehicleOccupant>(d->driver)) detail::pose(*o, e, *d);
    }
}

template<class Systems>
bool VehicleRace::start(typename Systems::Tick ctx, const DriveRules& drive, std::span<const Entity> cars, uint32_t tick) const {
    World& w = ctx.world;
    RaceState* rs = state(w);
    if (!rs) return false;
    rs->started = true;
    size_t n = std::min(cars.size(), lm::kRaceMaxRacers);
    if (mapGrid) n = std::min(n, course.grid.size());
    std::vector<lm::RaceSessionRacer> racers;
    for (size_t i = 0; i < n; ++i) {
        VehicleDrive* d = driveOf(w, cars[i]);
        if (!d || !drive.type(d->type)) continue;
        if (mapGrid) { Systems::placeOnGrid(ctx, i, cars[i], *d, course.grid[i]); d = driveOf(w, cars[i]); }
        rs->grid.push_back({d->controller.position, d->controller.yaw});
        const bool bot = Systems::seat(ctx, i, cars[i], *d);
        d = driveOf(w, cars[i]);
        rs = state(w);
        d->locked = true;
        rs->racers.push_back(cars[i]);
        racers.push_back({int64_t(rs->racers.size()), bot});
    }
    lm::RaceCourse c = course;
    c.grid = rs->grid;
    auto session = lm::makeRaceSession(c, config, racers, line ? &*line : nullptr, tick);
    if (!session) { rs->racers.clear(); rs->grid.clear(); return false; }
    rs->session = std::move(*session);
    return true;
}

template<class Systems>
VehicleFrames VehicleRace::pedals(typename Systems::Tick ctx, uint32_t tick) const {
    VehicleFrames out;
    World& w = ctx.world;
    RaceState* rs = state(w);
    if (!rs || rs->racers.empty()) return out;
    std::vector<lm::RaceDriver> drivers;
    for (size_t i = 0; i < rs->racers.size(); ++i)
        if (const VehicleDrive* d = driveOf(w, rs->racers[i]))
            drivers.push_back({int64_t(i + 1), d->controller.position, d->controller.velocity, d->controller.yaw, Systems::pedals(ctx, i, rs->racers[i], *d)});
    rs = state(w);
    if (auto in = lm::raceSessionInputs(config, line ? &*line : nullptr, rs->session, tick, drivers))
        for (const auto& x : *in) out.emplace(rs->racers[size_t(x.racer - 1)], x.input);
    return out;
}

template<class Systems>
void VehicleRace::after(typename Systems::Tick ctx, const DriveRules& drive, uint32_t tick) const {
    World& w = ctx.world;
    RaceState* rs = state(w);
    if (!rs || rs->racers.empty()) return;
    std::vector<lm::RaceSample> samples;
    std::vector<int64_t> requests;
    for (size_t i = 0; i < rs->racers.size(); ++i)
        if (const VehicleDrive* d = driveOf(w, rs->racers[i])) {
            samples.push_back({int64_t(i + 1), d->controller.position, d->controller.velocity});
            if (Systems::wantsRespawn(ctx, i, rs->racers[i], *d)) requests.push_back(int64_t(i + 1));
        }
    rs = state(w);
    lm::RaceCourse c = course;
    c.grid = rs->grid;
    auto report = lm::stepRaceSession(c, config, rs->session, tick, samples, requests);
    if (!report) return;
    for (const auto& spot : report->race.respawns) {   // back on the track at the last checkpoint
        const size_t i = size_t(spot.racer - 1);
        const Entity car = state(w)->racers[i];
        VehicleDrive* d = driveOf(w, car);
        const VehicleType* vt = d ? drive.type(d->type) : nullptr;
        if (!vt) continue;
        lm::respawnVehicle(vt->def, d->controller, spot.position, spot.yaw);
        d->deck = -1;
        Systems::respawned(ctx, i, car, *d);
    }
    rs = state(w);
    if (rs->session.phase == lm::RacePhase::Finished && rs->winnerTeam < 0) {   // the race decides the match
        const int32_t team = Systems::raceOver(ctx, lm::raceSessionWinner(rs->session));
        state(w)->winnerTeam = team;
    }
}

} // namespace aiverse::vehicles
