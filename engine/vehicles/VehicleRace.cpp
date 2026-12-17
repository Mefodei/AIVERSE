// The race adapter of every vehicle host (VehicleRace.h).
#include "VehicleRace.h"
#include "engine/core/Archive.h"
#include "engine/core/Hash.h"
#include "engine/mechanics/RaceSessionData.h"
#include "engine/mechanics/VehiclePersistence.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::vehicles {

std::shared_ptr<const VehicleRace> VehicleRace::read(World& w, const Json& rules, const Json& map, Real metresPerUnit,
                                                     uint32_t tickRate, const DriveRules& drive) {
    w.eraseResource<RaceState>();
    if (!map.has("race")) return nullptr;
    const lm::RaceRules r = lm::readRaceRules(rules["race"], "race", tickRate);
    lm::RaceTrack t = lm::readRaceTrack(map["race"], "map race", metresPerUnit);
    if (r.laps) t.course.laps = r.laps;
    auto d = std::make_shared<VehicleRace>();
    d->config = r.session;
    d->crashDamage = r.crashDamage;
    d->course = std::move(t.course);
    d->mapGrid = t.grid;
    if (!t.line.empty()) d->line = lib::bots::makeRaceLine(t.line);
    // the bots steer in units of the cars' steering lock
    if (!drive.vehicles.empty() && drive.vehicles.front().def.wheeled.maxSteer > Real{}) d->config.bot.maxSteer = drive.vehicles.front().def.wheeled.maxSteer;
    if (!lm::valid(d->config)) throw std::runtime_error("race: invalid race settings");
    for (auto& p : map["players"].items()) d->bots.push_back(p.getBool("bot", false));
    w.setResource<RaceState>();
    return d;
}

std::vector<Vec3> VehicleRace::possibleRespawnPositions(const World& w) const {
    const RaceState* state=VehicleRace::state(w);
    if(!state || !state->started || state->racers.empty())return {};
    lm::RaceCourse c=course;
    c.grid=state->grid;
    if(!lm::valid(c) || !lm::valid(state->session.race))return {};
    std::vector<Vec3> positions;
    const auto& race=state->session.race;
    positions.reserve(state->racers.size()*2);
    for(size_t i=0;i<state->racers.size();++i) {
        const int64_t id=int64_t(i+1);
        const auto progress=race.route.racers.find(id);
        if(progress==race.route.racers.end() || progress->second.finished)continue;
        // Current respawn target (last passed checkpoint, or grid). This is
        // what stepRaceSession will select if respawn is requested now.
        positions.push_back(lm::raceRespawnPoint(c,race,id).position);
        // This same tick might cross the next gate and then request a
        // respawn; include that checkpoint as a possible new last gate.
        if(progress->second.nextGate<c.checkpoints.size())
            positions.push_back(c.checkpoints[progress->second.nextGate].respawn);
    }
    std::sort(positions.begin(),positions.end(),[](Vec3 a,Vec3 b){
        if(a.x!=b.x)return a.x<b.x;
        if(a.y!=b.y)return a.y<b.y;
        return a.z<b.z;
    });
    positions.erase(std::unique(positions.begin(),positions.end()),positions.end());
    return positions;
}

// The old query remains available to other hosts. This narrower,
 // tick-scoped query may prune only the *next* checkpoint, never the
 // current/grid respawn target. A missing or inconsistent controller falls
 // back to the full conservative set rather than guessing at its movement.
std::vector<Vec3> VehicleRace::imminentRespawnPositions(const World& w,
                                                        Real maxTravel)const {
    if(maxTravel<=Real{})return possibleRespawnPositions(w);
    const auto* state=VehicleRace::state(w);
    if(!state || !state->started || state->racers.empty())return {};
    lm::RaceCourse c=course;
    c.grid=state->grid;
    if(!lm::valid(c) || !lm::valid(state->session.race))return {};
    const auto& race=state->session.race;
    std::vector<Vec3> positions;
    positions.reserve(state->racers.size()*2);
    for(size_t i=0;i<state->racers.size();++i) {
        const int64_t id=int64_t(i+1);
        const auto progress=race.route.racers.find(id);
        if(progress==race.route.racers.end() || progress->second.finished)continue;
        positions.push_back(lm::raceRespawnPoint(c,race,id).position);
        if(progress->second.nextGate>=c.checkpoints.size())continue;
        const auto& checkpoint=c.checkpoints[progress->second.nextGate];
        const auto* drive=driveOf(w,state->racers[i]);
        if(!drive || !lm::valid(drive->controller)) {
            positions.push_back(checkpoint.respawn);
            continue;
        }
        // A crossing inside the coming step must reach the next gate
        // plane. Its signed distance cannot be more than maxTravel away
        // unless the previous race sample is stale due to external pose
        // mutation, in which case retain this checkpoint conservatively.
        const auto last=race.racers.find(id);
        if(last==race.racers.end() || !last->second.seen ||
           last->second.last!=drive->controller.position) {
            positions.push_back(checkpoint.respawn);
            continue;
        }
        // Reaching the gate aperture requires entering its radius in 3D.
        // A plane-distance test alone would incorrectly pin checkpoints
        // thousands of metres away along that plane.
        const Vec3 delta=drive->controller.position-checkpoint.gate.center;
        const Real reachable=maxTravel+checkpoint.gate.radius;
        if(delta.lengthSq()<=reachable*reachable)
            positions.push_back(checkpoint.respawn);
    }
    std::sort(positions.begin(),positions.end(),[](Vec3 a,Vec3 b){
        if(a.x!=b.x)return a.x<b.x;
        if(a.y!=b.y)return a.y<b.y;
        return a.z<b.z;
    });
    positions.erase(std::unique(positions.begin(),positions.end()),positions.end());
    return positions;
}

int64_t VehicleRace::racerOf(const World& w, Entity car) const {
    const RaceState* rs = state(w);
    if (!rs) return 0;
    auto it = std::find(rs->racers.begin(), rs->racers.end(), car);
    return it == rs->racers.end() ? 0 : int64_t(it - rs->racers.begin()) + 1;
}

bool VehicleRace::holds(const World& w, Entity car) const {
    const RaceState* rs = state(w);
    if (!rs || !rs->started || rs->session.phase == lm::RacePhase::Finished) return false;
    return std::find(rs->racers.begin(), rs->racers.end(), car) != rs->racers.end();
}

lm::RaceView VehicleRace::view(const World& w, int64_t racer, uint32_t tick) const {
    const RaceState* rs = state(w);
    if (!rs || rs->racers.empty()) return {};
    lm::RaceCourse c = course;
    c.grid = rs->grid;
    const int64_t id = racer >= 1 && size_t(racer) <= rs->racers.size() ? racer : 0;
    return lm::raceView(c, rs->session, id, tick);
}

void VehicleRace::hash(const World& w, Hasher& h) const {
    const RaceState* rs = state(w);
    if (!rs) return;
    h.u32(uint32_t(rs->started)); h.i32(rs->winnerTeam);
    for (Entity e : rs->racers) h.u64(e.packed());
    h.u64(lm::vehicleHash(rs->grid)); h.u64(lm::vehicleHash(rs->session));
}

void VehicleRace::io(Archive& a, RaceState& rs) {
    a(rs.started, rs.winnerTeam, rs.racers, rs.grid);
    lm::io(a, rs.session);
    if (!a.writing() && (rs.racers.size() > lm::kRaceMaxRacers || !lm::valid(rs.session) ||
                         (rs.started && rs.racers.size() != rs.session.race.racers.size()))) a.fail();
}

} // namespace aiverse::vehicles
