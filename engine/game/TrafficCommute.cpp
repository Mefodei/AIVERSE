// How the citizens get to work and back (rules traffic.population: car / bus shares, Traffic.h). A trip is a
// chain of legs: on foot to the door; or to the bus stop, on the bus, from its stop to the door; or the drive in his
// own car. Unseen, a leg is a straight line with a speed and an arrival time. Near a hero it is the real thing:
//  - on foot he walks the shortest sidewalk route of the whole map (A*: round a river to its bridge);
//  - a driver's car stands at the kerb next to the house / the workplace; he pulls out of the parking lane, drives
//    the junction graph to his address (exitToward), pulls up at the kerb there, gets out and walks to the door;
//  - a bus rider walks to the stop near his door and waits; a bus that calls there takes him, and one that calls at
//    the stop near his destination lets him off (the buses have no lines: any of them will do).
// Fixed maths only, entity-index order, randomness from sim.rng().
#include "Traffic.h"
#include "TrafficInternal.h"
#include "Systems.h"
#include "Mech.h"
#include "../core/FixedMath.h"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace aiverse::game {
using namespace detail;
namespace tl = lib::mechanics;

namespace {
Vec3 v3(Vec2 p) { return {p.x, Real{}, p.y}; }
Vec2 v2(Vec3 p) { return {p.x, p.z}; }
uint32_t ticksOf(Real seconds, uint32_t rate) { return uint32_t(std::max<int64_t>(0, (seconds * int64_t(rate)).toInt())); }
bool living(World& w, Entity e) { return e.valid() && w.alive(e) && w.get<Unit>(e).hp > Real{}; }
void silentRemove(Simulation& sim, Entity e) {
    World& w = sim.world();
    if (!e.valid() || !w.alive(e)) return;
    Unit& u = w.get<Unit>(e);
    u.flags |= kUnitSilent;
    u.hp = Real{};
}
// traffic records are components on their own entity (ECS-only E2.5)
template <class T> void insertSorted(World& w, T x) { const Entity e = x.e; w.add<T>(e, std::move(x)); }
Real nearestSq(const std::vector<Vec2>& foci, Vec2 p) {
    Real best = Real::fromInt(1 << 20);
    for (auto& f : foci) best = fxMin(best, (f - p).lengthSq());
    return best;
}
} // namespace

// The nearest sidewalk cell; with `mainFirst` one of the city's connected sidewalks when there is one in range (a
// door onto a park path or a fenced yard nobody could walk to).
int trSidewalkNear(const TrafficData& T, Vec2 p, int radius, bool mainFirst) {
    const int cx = int(p.x.floorInt()), cz = int(p.y.floorInt());
    for (int pass = mainFirst ? 0 : 1; pass < 2; ++pass)
    for (int r = 0; r <= radius; ++r)
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(dx < 0 ? -dx : dx, dz < 0 ? -dz : dz) != r) continue;   // the ring only
                const int x = cx + dx, z = cz + dz;
                if (x < 0 || z < 0 || x >= T.net.w || z >= T.net.h || !T.side[size_t(z * T.net.w + x)]) continue;
                if (pass == 0 && T.island[size_t(z * T.net.w + x)] != T.mainIsland) continue;
                return z * T.net.w + x;
            }
    return -1;
}

// Per stop the sidewalk cell people wait on; per place its bus stop and the kerb its cars stand at.
void trSetupCommute(TrafficData& T) {
    T.stopCell.assign(T.stops.size(), -1);
    for (size_t i = 0; i < T.stops.size(); ++i) T.stopCell[i] = trSidewalkNear(T, T.stops[i].kerb, 3, true);
    const TrafficPopulationRules& pr = T.rules.population;
    for (auto& pl : T.places) {
        Real best = pr.stopRange * pr.stopRange;
        for (size_t i = 0; i < T.stops.size(); ++i) {
            if (T.stopCell[i] < 0) continue;
            const Real d = (T.stops[i].kerb - pl.pos).lengthSq();
            if (d < best) { best = d; pl.stop = int32_t(i); }
        }
        if (!trRoadSpot(T, pl.pos, 8, pl.piece, pl.along)) { pl.piece = -1; continue; }
        const auto& P = T.net.pieces[size_t(pl.piece)];
        const bool high = tl::trafficAcrossOf(P, pl.pos) >= P.centre();   // the place's side of the road
        pl.dir = int8_t((tl::trafficLaneAcross(T.net, P, 1, 0) >= P.centre()) == high ? 1 : -1);
    }
}

Vec2 trLegTarget(const TrafficData& T, const TrafficCitizen& c) {
    if ((c.leg == kLegToStop || c.leg == kLegAtStop) && c.stopA >= 0) return T.stops[size_t(c.stopA)].kerb;
    if (c.leg == kLegRide && c.stopB >= 0) return T.stops[size_t(c.stopB)].kerb;
    const int to = trDestOf(c);
    return to >= 0 ? T.places[size_t(to)].pos : c.from;
}

// The same duration/arrival formula for live transitions and virtual
// deadline catch-up. Explicit start tick prevents accumulated slice delay.
// Reject an unrepresentable interval rather than wrap the persisted clock.
bool trTravelAt(const TrafficData& T, TrafficCitizen& c, uint8_t leg, Vec2 from, uint32_t start, uint32_t rate) {
    const TrafficPopulationRules& pr = T.rules.population;
    const Real speed = leg == kLegDrive ? pr.drive : leg == kLegRide ? pr.ride : pr.walk;
    if (!rate || speed <= Real{} || start == UINT32_MAX) return false;
    TrafficCitizen next = c;
    next.leg = leg; next.from = from; next.left = start;
    const Real distance = (trLegTarget(T, next) - from).length();
    if (distance < Real{}) return false;
    // Fixed division uses q*65536 + (r*65536)/speed.raw.
    // Bound both intermediate products before using the canonical arithmetic.
    const int64_t q = q16(distance) / q16(speed), r = q16(distance) % q16(speed);
    if (uint64_t(q) > UINT32_MAX ||
        r > std::numeric_limits<int64_t>::max() / kQ16One) return false;
    const Real seconds = distance / speed;
    if (seconds < Real{} ||
        uint64_t(q16(seconds)) > uint64_t(std::numeric_limits<int64_t>::max()) / rate) return false;
    const uint64_t duration = uint64_t((seconds * int64_t(rate)).toInt()) + 1;
    if (duration > uint64_t(UINT32_MAX) - start) return false;
    next.eta = start + uint32_t(duration);
    c = next;
    return true;
}

void trTravel(Simulation& sim, TrafficCitizen& c, uint8_t leg, Vec2 from) {
    TrafficData& T = trafficDataOf(sim.world());
    if (!trTravelAt(T, c, leg, from, sim.tick(), sim.tickRate()))
        throw std::logic_error("traffic: trip deadline outside tick range");
}

// Only the existing canonical virtual citizen is advanced. Live bodies,
// vehicles, passengers and externally held citizens remain with their owner.
// Every completed leg starts its successor at its OWN saved deadline, not
// the round-robin poll tick. No spawn, RNG, physics or external events here.
bool trAdvanceVirtualTrip(const TrafficData& T, TrafficCitizen& citizen, uint32_t now, uint32_t rate) {
    if (citizen.e.valid() || citizen.car.valid() || citizen.held ||
        (citizen.state != kCitizenToWork && citizen.state != kCitizenToHome))
        return false;
    TrafficCitizen next = citizen;
    const auto validPlace = [&](int id) { return id >= 0 && size_t(id) < T.places.size(); };
    const auto validStop = [&](int id) { return id >= 0 && size_t(id) < T.stops.size(); };
    // At most three bus legs, one school detour and arrival; a corrupt
    // cyclic itinerary must not consume the simulation tick indefinitely.
    constexpr unsigned maxTransitions = 5;
    for (unsigned transition = 0; transition < maxTransitions; ++transition) {
        if (!validPlace(trDestOf(next)) ||
            (next.via && !validPlace(next.school)) ||
            next.leg > kLegDrive || next.left > now || next.eta <= next.left)
            return false;
        const bool boarding = next.leg == kLegToStop || next.leg == kLegAtStop;
        if ((boarding && (!validStop(next.stopA) || !validStop(next.stopB))) ||
            (next.leg == kLegRide && !validStop(next.stopB))) return false;
        if (now < next.eta) { citizen = next; return true; }
        const uint32_t at = next.eta;
        if (boarding) {
            if (!trTravelAt(T, next, kLegRide, T.stops[size_t(next.stopA)].kerb, at, rate)) return false;
        } else if (next.leg == kLegRide) {
            if (!trTravelAt(T, next, kLegWalk, T.stops[size_t(next.stopB)].kerb, at, rate)) return false;
        } else if (next.via) {
            const Vec2 school = trLegTarget(T, next);
            next.via = 0;
            if (!validPlace(trDestOf(next)) || !trTravelAt(T, next, next.leg, school, at, rate)) return false;
        } else {
            trArrive(next);
            citizen = next;
            return true;
        }
    }
    // A still-unfinished, valid next leg may be published only if it is
    // strictly in the future. Otherwise reject the whole local candidate.
    if (now >= next.eta) return false;
    citizen = next;
    return true;
}

// How long the trip takes unseen: he leaves home that much before his shift.
uint32_t trTripTicks(const TrafficData& T, const TrafficCitizen& c, int from, int to, uint32_t rate) {
    const TrafficPopulationRules& pr = T.rules.population;
    const TrafficPlace& a = T.places[size_t(from)], & b = T.places[size_t(to)];
    const Real d = (b.pos - a.pos).length();
    if (c.commute == kCommuteCar) return ticksOf(d / pr.drive, rate);
    if (c.commute == kCommuteBus && a.stop >= 0 && b.stop >= 0 && a.stop != b.stop) {
        const Vec2 ka = T.stops[size_t(a.stop)].kerb, kb = T.stops[size_t(b.stop)].kerb;
        const Real onFoot = (ka - a.pos).length() + (b.pos - kb).length();
        if (onFoot < d) return ticksOf(onFoot / pr.walk + (kb - ka).length() / pr.ride, rate);
    }
    return ticksOf(d / pr.walk, rate);
}

void trArrive(TrafficCitizen& c) {
    c.state = c.state == kCitizenToWork ? kCitizenWork : kCitizenHome;
    c.e = kNullEntity;
    c.leg = kLegWalk;
    c.via = 0;
    c.stopA = c.stopB = -1;
}

// Out of the door: by car when it stands there (or unseen), to the bus stop when the bus saves walking, else on foot.
void trDepart(Simulation& sim, GameCore& m, TrafficStore& st, int32_t id, uint8_t state) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    TrafficCitizen& c = st.citizens[size_t(id)];
    c.state = state;
    c.e = kNullEntity;
    c.stopA = c.stopB = -1;
    c.via = c.school >= 0 ? 1 : 0;   // the child first: to school in the morning, from it on the way home
    const int from = state == kCitizenToWork ? c.home : c.work, to = trDestOf(c);
    const TrafficPlace& a = T.places[size_t(from)], & b = T.places[size_t(to)];
    if (c.commute == kCommuteCar) {
        const Entity car = c.car;
        c.car = kNullEntity;
        if (living(w, car)) {
            const vehicles::VehicleDrive* dc = drivingData(sim.world()) ? drivingCar(sim, car) : nullptr;
            const Vec2 cp = v2(w.get<Transform>(car).pos);
            const bool moved = (cp - a.pos).lengthSq() > Real::fromInt(16 * 16);
            if (dc && (dc->driver.valid() || moved)) {   // his car is gone: he tells the police, and is on foot from now on
                trafficReport(sim, kIncidentCrime, a.pos, car, dc->driver, true);
                c.commute = kCommuteWalk;
                trTravel(sim, c, kLegWalk, a.pos);
                return;
            }
            if (trStartTrip(sim, m, st, id, car)) { trTravel(sim, c, kLegDrive, a.pos); c.e = car; return; }
        }
        trTravel(sim, c, kLegDrive, a.pos);
        return;
    }
    c.line = -1;
    if (c.commute == kCommuteBus) {
        // the line whose stops are nearest to both doors (no changes); without lines any bus between the nearest stops
        const Real range2 = T.rules.population.stopRange * T.rules.population.stopRange;
        int sa = T.lines.empty() ? a.stop : -1, sb = T.lines.empty() ? b.stop : -1;
        Real best = (b.pos - a.pos).length();   // the walk he saves must be worth it
        if (T.lines.empty()) { if (sa < 0 || sb < 0 || sa == sb || (T.stops[size_t(sa)].kerb - a.pos).length() + (b.pos - T.stops[size_t(sb)].kerb).length() >= best) sa = sb = -1; }
        for (size_t li = 0; li < T.lines.size(); ++li) {
            int na = -1, nb = -1;
            Real da = range2, db = range2;
            for (int32_t si : T.lines[li].stops) {
                if (T.stopCell[size_t(si)] < 0) continue;
                const Real qa = (T.stops[size_t(si)].kerb - a.pos).lengthSq(), qb = (T.stops[size_t(si)].kerb - b.pos).lengthSq();
                if (qa < da) { da = qa; na = si; }
                if (qb < db) { db = qb; nb = si; }
            }
            if (na < 0 || nb < 0 || na == nb) continue;
            const Real onFoot = (T.stops[size_t(na)].kerb - a.pos).length() + (b.pos - T.stops[size_t(nb)].kerb).length();
            if (onFoot < best) { best = onFoot; sa = na; sb = nb; c.line = int16_t(li); }
        }
        if (sa >= 0 && sb >= 0) {
            c.stopA = sa; c.stopB = sb;
            trTravel(sim, c, kLegToStop, a.pos);
            return;
        }
    }
    trTravel(sim, c, kLegWalk, a.pos);
}

// ----------------------------------------------------------------- on foot

Entity trCitizenPerson(Simulation& sim, GameCore& m, TrafficStore& st, int32_t id, Vec3 spot, int goalCell) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    TrafficCitizen& c = st.citizens[size_t(id)];
    const Entity e = m.spawn(sim, c.type, T.rules.peopleOwner, spot);
    if (!e.valid()) return e;
    c.e = e;
    TrafficPerson p;
    p.e = e; p.hp = w.get<Unit>(e).hp; p.lastPos = spot; p.until = sim.tick();
    // a grace before an unreachable walk makes him go on unseen (a script may take him over first)
    p.until += T.rules.peopleGrace;   // traffic.pedestrians.grace
    p.side = Real::fromRatio(int(id % 21) - 10, 10) * T.rules.side;
    p.citizen = id;
    p.goal = goalCell;
    insertSorted(w, std::move(p));
    return e;
}

// The whole way to the cell over the sidewalks and crossings of the map.
bool trWalkTo(Simulation& sim, GameCore& m, TrafficPerson& p, int goalCell) {
    TrafficData& T = trafficDataOf(sim.world());
    TrafficScratch& TS = trafficScratchOf(sim.world());
    const MapGrid& g = m.state(sim).grid;
    const int here = g.cellOf(sim.world().get<Transform>(p.e).pos);
    if (here < 0 || size_t(here) >= T.walk.size() || goalCell < 0 || size_t(goalCell) >= T.walk.size()) return false;
    int start = here;
    if (!T.walk[size_t(start)]) {   // off the sidewalk (out of a car, pushed): from the nearest walk cell
        const int W = T.net.w, cx = start % W, cz = start / W;
        int best = -1;
        for (int r = 1; r <= 6 && best < 0; ++r)
            for (int dz = -r; dz <= r && best < 0; ++dz)
                for (int dx = -r; dx <= r; ++dx) {
                    const int x = cx + dx, z = cz + dz;
                    if (x < 0 || z < 0 || x >= W || z >= T.net.h) continue;
                    if (T.walk[size_t(z * W + x)] && trafficStripAt(T, z * W + x) < 0) { best = z * W + x; break; }
                }
        if (best < 0) return false;
        start = best;
    }
    if (T.island[size_t(start)] != T.island[size_t(goalCell)]) return false;   // no way on foot: known without a search
    const bool okRoute = tl::trafficWalkRoute(T.net.w, T.net.h, T.walk, start, goalCell, TS.search, p.path);
    if (!okRoute || p.path.size() > 60000) { p.path.clear(); return false; }
    if (start != here) p.path.insert(p.path.begin(), start);
    p.idx = 0; p.legEnd = 0;
    return !p.path.empty();
}

// A citizen standing on the street decides what next (Traffic::people, between walks). True: p.path is his way.
bool trCitizenStep(Simulation& sim, GameCore& m, TrafficStore& st, TrafficPerson& p, Vec2 pos) {
    TrafficData& T = trafficDataOf(sim.world());
    TrafficCitizen& c = st.citizens[size_t(p.citizen)];
    const uint32_t rate = sim.tickRate();
    const int to = trDestOf(c);
    auto onFoot = [&] {   // no bus for him today
        c.leg = kLegWalk; c.stopA = c.stopB = -1;
        p.goal = to >= 0 ? T.places[size_t(to)].cell : -1;
        p.until = sim.tick() + 1;
    };
    if (c.leg == kLegAtStop) {   // waiting for the bus (Traffic::passengers takes him)
        if (sim.tick() < c.eta) p.until = sim.tick() + rate;
        else onFoot();
        return false;
    }
    const Vec2 goal{Real::fromInt(p.goal % T.net.w) + kHalf, Real::fromInt(p.goal / T.net.w) + kHalf};
    const Real d2 = p.goal >= 0 ? (pos - goal).lengthSq() : Real{};
    // the whole way when the sidewalks connect; else as near as they get (then the rest unseen)
    if (d2 > Real::fromRatio(9, 4) && (trWalkTo(sim, m, p, p.goal) || trNewWalk(sim, m, p, nullptr, p.goal))) return true;
    if (c.leg == kLegToStop) {
        if (d2 <= Real::fromInt(16)) { c.leg = kLegAtStop; c.eta = sim.tick() + rate * 120; p.until = sim.tick() + rate; }
        else onFoot();   // no way to the stop
        return false;
    }
    // there: through the door. Or the sidewalks lead no nearer (an island of them): the rest of the way unseen
    if (d2 <= Real::fromInt(16) && c.via) {   // at the school door: the child goes in (comes out), he goes on
        c.via = 0;
        const int next = trDestOf(c);
        p.goal = next >= 0 ? T.places[size_t(next)].cell : -1;
        p.until = sim.tick() + rate * 3;
        return false;
    }
    if (d2 <= Real::fromInt(16)) trArrive(c);
    else { c.e = kNullEntity; trTravel(sim, c, kLegWalk, pos); }
    p.citizen = -1;
    silentRemove(sim, p.e);
    return false;
}

// Out of sight of every hero: he goes on unseen from where he is.
void trCitizenUnseen(Simulation& sim, TrafficStore& st, TrafficPerson& p, Vec2 pos) {
    if (p.citizen < 0 || size_t(p.citizen) >= st.citizens.size()) return;
    TrafficCitizen& c = st.citizens[size_t(p.citizen)];
    c.e = kNullEntity;
    trTravel(sim, c, c.leg == kLegAtStop ? uint8_t(kLegRide) : c.leg, pos);   // nobody looks: the bus came
    p.citizen = -1;
}

// ----------------------------------------------------------------- by bus

// A bus stands at the stop. Citizens waiting here for its line get on (they are in that bus from now on); those who
// ride it to this stop get off, and so do riders nobody saw who are due here on this line.
// `p`: a person near the stop (boarding), nullptr: let the riders off.
bool trBusCitizen(Simulation& sim, GameCore& m, TrafficStore& st, int stop, TrafficPerson* p, const TrafficCar& bus) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    if (st.citizens.empty() || stop < 0 || size_t(stop) >= T.stopCell.size()) return false;   // no population on this map
    const TrafficBusStop& bs = T.stops[size_t(stop)];
    if (p) {
        if (p->citizen < 0 || size_t(p->citizen) >= st.citizens.size()) return false;
        TrafficCitizen& c = st.citizens[size_t(p->citizen)];
        if (c.leg != kLegAtStop || c.stopA != stop || p->panic || !living(w, p->e)) return false;
        if (c.line >= 0 && c.line != bus.line) return false;   // not his line
        if ((v2(w.get<Transform>(p->e).pos) - bs.kerb).lengthSq() > Real::fromInt(36)) return false;
        trTravel(sim, c, kLegRide, bs.kerb);
        c.e = bus.line >= 0 ? bus.e : kNullEntity;   // a bus of a line takes him to his stop; one that roams only out of sight
        p->citizen = -1;
        silentRemove(sim, p->e);
        return true;
    }
    const int cell = T.stopCell[size_t(stop)];
    if (cell < 0) return false;
    int off = 0;
    for (size_t id = 0; id < st.citizens.size() && off < 6; ++id) {
        TrafficCitizen& c = st.citizens[id];
        if (c.leg != kLegRide || c.stopB != stop || (c.state != kCitizenToWork && c.state != kCitizenToHome)) continue;
        if (c.e != bus.e) {   // not in this bus: an unseen rider of the line who is nearly here
            if (c.e.valid() || (c.line >= 0 && c.line != bus.line)) continue;
            if (uint64_t(sim.tick() - c.left) * 2 < uint64_t(c.eta - c.left)) continue;
        }
        const int to = trDestOf(c);
        const Vec3 spot{Real::fromInt(cell % T.net.w) + Real::fromRatio(int(id % 7) + 2, 10), Real{}, Real::fromInt(cell / T.net.w) + Real::fromRatio(int(id / 7 % 7) + 2, 10)};
        c.e = kNullEntity;
        if (!trCitizenPerson(sim, m, st, int32_t(id), spot, T.places[size_t(to)].cell).valid()) { trTravel(sim, c, kLegWalk, bs.kerb); continue; }
        c.leg = kLegWalk;
        ++off;
    }
    return off > 0;
}

// The bus leaves the street (out of sight, taken, wrecked): its riders ride on unseen from where it was.
void trBusGone(Simulation& sim, TrafficStore& st, Entity bus) {
    if (!bus.valid() || !sim.world().alive(bus)) return;
    const Vec2 at = v2(sim.world().get<Transform>(bus).pos);
    for (auto& c : st.citizens)
        if (c.e == bus && c.leg == kLegRide) { c.e = kNullEntity; trTravel(sim, c, kLegRide, at); }
}

// ----------------------------------------------------------------- bus lines

// The lines: given ones (through the road pieces nearest to their points) or laid out over the driven roads: nine
// anchors on a 3 x 3 grid of the network's extent, then a ring through the corners, the middle row and column,
// the diagonals, the top and the bottom row. A bus goes from point to point by the shortest roads and round again.
void trSetupLines(TrafficData& T) {
    T.lines.clear();
    if (T.rules.buses.empty() || T.rules.maxBuses <= 0) return;
    auto driven = [&](const tl::TrafficPiece& P) { return P.lanes > 0 && P.length() >= 5; };
    if (!T.rules.lineDefs.empty()) {
        for (auto& d : T.rules.lineDefs) {
            TrafficBusLine L; L.id = d.id;
            for (Vec2 q : d.via) { int32_t piece; Real along; if (trRoadSpot(T, q, 12, piece, along) && (L.via.empty() || L.via.back() != piece)) L.via.push_back(piece); }
            if (L.via.size() >= 2) T.lines.push_back(std::move(L));
        }
    } else if (T.rules.autoLines > 0) {
        int x0 = INT32_MAX, z0 = INT32_MAX, x1 = -1, z1 = -1;
        auto mid = [&](const tl::TrafficPiece& P) { return tl::trafficDetail::at(P, Real::fromRatio(P.along0 + P.along1 + 1, 2), P.centre()); };
        for (auto& P : T.net.pieces) {
            if (!driven(P)) continue;
            const Vec2 mp = mid(P);
            x0 = std::min(x0, int(mp.x.floorInt())); x1 = std::max(x1, int(mp.x.floorInt()));
            z0 = std::min(z0, int(mp.y.floorInt())); z1 = std::max(z1, int(mp.y.floorInt()));
        }
        if (x1 < 0) return;
        int32_t anchor[9];
        for (int g = 0; g < 9; ++g) {
            const Vec2 at{Real::fromInt(x0) + Real::fromInt(x1 - x0) * Real::fromRatio(g % 3, 2), Real::fromInt(z0) + Real::fromInt(z1 - z0) * Real::fromRatio(g / 3, 2)};
            anchor[g] = -1;
            Real best{};
            for (size_t pi = 0; pi < T.net.pieces.size(); ++pi) {
                if (!driven(T.net.pieces[pi])) continue;
                const Real d = (mid(T.net.pieces[pi]) - at).lengthSq();
                if (anchor[g] < 0 || d < best) { best = d; anchor[g] = int32_t(pi); }
            }
        }
        static const int kShape[7][4] = {{0, 2, 8, 6}, {3, 4, 5, -1}, {1, 4, 7, -1}, {0, 4, 8, -1}, {2, 4, 6, -1}, {0, 1, 2, -1}, {6, 7, 8, -1}};
        for (int li = 0; li < 7 && int(T.lines.size()) < T.rules.autoLines; ++li) {
            TrafficBusLine L; L.id = std::to_string(T.lines.size() + 1);
            for (int k = 0; k < 4 && kShape[li][k] >= 0; ++k) {
                const int32_t a = anchor[kShape[li][k]];
                if (a >= 0 && std::find(L.via.begin(), L.via.end(), a) == L.via.end()) L.via.push_back(a);
            }
            bool same = false;   // a small network gives the same points again
            for (auto& o : T.lines) same = same || o.via == L.via;
            if (L.via.size() >= 2 && !same) T.lines.push_back(std::move(L));
        }
    }
    // the loop each line drives (the same choices Traffic::extendRoute makes), and the stops on it
    for (auto& L : T.lines) {
        std::vector<TrafficBusLine::Step> walk;
        int32_t piece = L.via[0]; int dir = 1; size_t leg = 1 % L.via.size();
        size_t loopFrom = 0;
        for (size_t guard = 0; guard < T.net.pieces.size() * 4 + 16; ++guard) {
            for (size_t n = 0; n < L.via.size() && L.via[leg] == piece; ++n) leg = (leg + 1) % L.via.size();
            bool seen = false;
            for (size_t i = 0; i < walk.size() && !seen; ++i) if (walk[i].piece == piece && walk[i].dir == dir && walk[i].leg == leg) { seen = true; loopFrom = i; }
            if (seen) break;
            walk.push_back({piece, int8_t(dir), uint16_t(leg)});
            const auto& P = T.net.pieces[size_t(piece)];
            const int J = P.junction[dir > 0 ? 1 : 0];
            if (J < 0) { dir = -dir; continue; }   // dead end: back the way it came
            const int inSide = tl::trafficSideOf(P, dir > 0 ? 1 : 0);
            const int out = trExitToward(T, J, inSide, piece, L.via[leg]);
            if (out != inSide) piece = T.net.junctions[size_t(J)].piece[size_t(out)];
            dir = tl::trafficExitDirAt(T.net, J, out);
        }
        L.path.assign(walk.begin() + long(loopFrom), walk.end());
        for (auto& stp : L.path)
            for (size_t si = 0; si < T.stops.size(); ++si)
                if (T.stops[si].piece == stp.piece && T.stops[si].dir == stp.dir && std::find(L.stops.begin(), L.stops.end(), int32_t(si)) == L.stops.end()) L.stops.push_back(int32_t(si));
    }
    T.lines.erase(std::remove_if(T.lines.begin(), T.lines.end(), [](const TrafficBusLine& L) { return L.path.empty() || L.stops.size() < 2; }), T.lines.end());
}

// ----------------------------------------------------------------- by car

// Is the parking lane of side `dir` free at `a` (nothing but `self` within a car's length of it)? Nobody parks
// within about a car's length of a junction: the crossing is there, and a turning car cuts the corner through the kerb lane.
bool trKerbFree(Simulation& sim, GameCore& m, int32_t piece, int dir, Real a, Entity self) {
    TrafficData& T = trafficDataOf(sim.world());
    const auto& P = T.net.pieces[size_t(piece)];
    const Real lo = Real::fromInt(P.along0) + (P.junction[0] >= 0 ? Real::fromInt(2) : kOne);
    const Real hi = Real::fromInt(P.along1) - (P.junction[1] >= 0 ? kOne : Real{});
    if (P.lanes <= 0 || a < lo || a > hi) return false;
    World& w = sim.world();
    GameState& gs = m.state(sim);
    const Vec2 pt = tl::trafficLanePoint(T.net, P, dir, tl::trafficLanes(P, dir), a), along = tl::trafficDir(P, a, dir);
    if (!trafficOnRoad(T, pt) || !gs.grid.passableAt(v3(pt), kLayerGround)) return false;
    for (const auto& r : T.noParking)   // map traffic.noParking
        if (pt.x >= r[0] && pt.x <= r[2] && pt.y >= r[1] && pt.y <= r[3]) return false;
    bool clear = true;
    w.each<Unit, Transform>([&](Entity o, const Unit&, const Transform&) { // current-tick occupancy
        auto* ou = w.tryGet<Unit>(o);
        if (o == self || !ou || ou->hp <= Real{} || (ou->flags & kUnitOffMap) || m.rules().types[ou->type].structure) return;
        const Vec2 rel = v2(w.get<Transform>(o).pos) - pt;
        if (fxAbs(tl::trafficDetail::cross(along, rel)) < Real::fromRatio(7, 10) && fxAbs(rel.dot(along)) < Real::fromRatio(7, 5)) clear = false;
    });
    return clear;
}

// A free spot of the parking lane next to the place (side `dir` of its road), nearest to the door first.
// `from`, `ahead`: only spots at least that far ahead of a car at `from` driving `dir`.
bool trKerbSpot(Simulation& sim, GameCore& m, const TrafficPlace& pl, int dir, Real& along, Entity self, const Real* from, Real ahead) {
    TrafficData& T = trafficDataOf(sim.world());
    if (pl.piece < 0 || T.rules.net.parkingLanes <= 0) return false;
    static const int kTry[9] = {0, 3, -3, 6, -6, 9, -9, 12, -12};   // halves of a cell along the kerb
    for (int off : kTry) {
        const Real a = pl.along + Real::fromRatio(off, 2);
        if (from && (a - *from) * dir < ahead) continue;
        if (trKerbFree(sim, m, pl.piece, dir, a, self)) { along = a; return true; }
    }
    return false;
}

bool trHasLivePassengers(const World& world, Entity vehicle) {
    const auto* drive = vehicles::driveOf(world, vehicle);
    if (drive && (drive->driver.valid() || !drive->seats.occupants.empty())) return true;
    const auto* transport = world.tryGetConst<Transport>(vehicle);
    return transport && !transport->cargo.empty();
}

// His car while he is at home / at work: a real car at the kerb when a hero is around, nothing when nobody is.
void trKeepCar(Simulation& sim, GameCore& m, TrafficStore& st, TrafficCitizen& c, const std::vector<Vec2>& foci, int& parked) {
    TrafficData& T = trafficDataOf(sim.world());
    (void)st;
    World& w = sim.world();
    const TrafficPopulationRules& pr = T.rules.population;
    if (c.car.valid()) {
        if (!living(w, c.car)) { c.car = kNullEntity; return; }
        if (trHasLivePassengers(w, c.car)) return;
        if (!foci.empty() && nearestSq(foci, v2(w.get<Transform>(c.car).pos)) > T.rules.despawn * T.rules.despawn) { silentRemove(sim, c.car); c.car = kNullEntity; --parked; }
        return;
    }
    if ((c.state != kCitizenHome && c.state != kCitizenWork) || parked >= pr.parked || foci.empty() || c.carType == UINT16_MAX) return;
    const TrafficPlace& pl = T.places[size_t(c.state == kCitizenHome ? c.home : c.work)];
    const Real d2 = nearestSq(foci, pl.pos);
    const bool first = sim.tick() <= sim.tickRate() * 2 + 1;   // the first look at everybody fills the streets
    if (d2 > T.rules.spawnMax * T.rules.spawnMax || (!first && d2 < T.rules.spawnMin * T.rules.spawnMin)) return;
    Real along;
    if (!trKerbSpot(sim, m, pl, pl.dir, along, kNullEntity, nullptr, Real{})) return;
    const auto& P = T.net.pieces[size_t(pl.piece)];
    const Entity e = m.spawn(sim, c.carType, T.rules.carOwner, v3(tl::trafficLanePoint(T.net, P, pl.dir, tl::trafficLanes(P, pl.dir), along)));
    if (!e.valid()) return;
    w.get<Unit>(e).facing = v3(tl::trafficDir(P, along, pl.dir));
    c.car = e;
    ++parked;
}

// He gets into his parked car and it becomes traffic with an address.
bool trStartTrip(Simulation& sim, GameCore& m, TrafficStore& st, int32_t id, Entity car) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    const TrafficCitizen& c = st.citizens[size_t(id)];
    const int to = trDestOf(c);
    const DrivingData* drv = drivingData(sim.world());
    if (to < 0 || T.places[size_t(to)].piece < 0 || !drv || !drv->rules.enabled) return false;
    if (w.has<TrafficCar>(car)) return false;
    TrafficCar t;
    t.e = car;
    t.citizen = id;
    t.task = kTaskTrip;
    t.destPiece = T.places[size_t(to)].piece; t.destAlong = T.places[size_t(to)].along;
    t.cruise = T.rules.speedMin + (T.rules.speedMax - T.rules.speedMin) * sim.rng().unit();
    const Vec3 f = w.get<Unit>(car).facing;
    if (!trReroute(sim, t, v2(w.get<Transform>(car).pos), Vec2{f.x, f.z})) return false;
    if (!drivingAdopt(sim, m, car, Real{})) return false;
    insertSorted(w, std::move(t));
    return true;
}

// A citizen who drives unseen comes into sight: his car on the lane nearest to where he is, heading for his address.
bool trSpawnTrip(Simulation& sim, GameCore& m, TrafficStore& st, int32_t id, Vec2 at) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    GameState& gs = m.state(sim);
    TrafficCitizen& c = st.citizens[size_t(id)];
    const int to = trDestOf(c);
    const DrivingData* drv = drivingData(sim.world());
    int32_t pi; Real along;
    if (to < 0 || T.places[size_t(to)].piece < 0 || c.carType == UINT16_MAX || !drv || !drv->rules.enabled || !trRoadSpot(T, at, 6, pi, along)) return false;
    const TrafficPlace& pl = T.places[size_t(to)];
    const auto& P = T.net.pieces[size_t(pi)];
    const Vec2 here = tl::trafficLanePoint(T.net, P, 1, 0, along);
    const Real toward = pi == pl.piece ? pl.along - along : tl::trafficDir(P, along, 1).dot(pl.pos - here);
    const int s = toward >= Real{} ? 1 : -1, k = int(uint32_t(id) % uint32_t(std::max(1, tl::trafficLanes(P, toward >= Real{} ? 1 : -1))));
    const Vec2 pos = tl::trafficLanePoint(T.net, P, s, k, along), dir = tl::trafficDir(P, along, s);
    if (!gs.grid.passableAt(v3(pos), kLayerGround)) return false;
    const Real body = m.rules().types[c.carType].radius;
    bool clear = true;
    w.each<Unit, Transform>([&](Entity o, const Unit&, const Transform&) { // current-tick occupancy
        auto* ou = w.tryGet<Unit>(o);
        if (!ou || ou->hp <= Real{} || (ou->flags & kUnitOffMap) || m.rules().types[ou->type].structure) return;
        const Vec2 rel = v2(w.get<Transform>(o).pos) - pos;
        if (fxAbs(tl::trafficDetail::cross(dir, rel)) < Real::fromRatio(7, 10) && fxAbs(rel.dot(dir)) < Real::fromInt(3) + body + m.rules().types[ou->type].radius) clear = false;
    });
    if (!clear) return false;
    const Entity e = m.spawn(sim, c.carType, T.rules.carOwner, v3(pos));
    if (!e.valid()) return false;
    w.get<Unit>(e).facing = v3(dir);
    TrafficCar t;
    t.e = e;
    t.citizen = id;
    t.task = kTaskTrip;
    t.destPiece = pl.piece; t.destAlong = pl.along;
    t.cruise = T.rules.speedMin + (T.rules.speedMax - T.rules.speedMin) * sim.rng().unit();
    t.tailPiece = pi; t.tailDir = int8_t(s); t.tailLane = uint8_t(k);
    t.route.push_back({pos, -1, 0, 0});
    for (const Vec2& q : tl::trafficLaneCurve(T.net, P, s, k, along)) t.route.push_back({q, -1, 0, 0});
    t.route.push_back({tl::trafficLanePoint(T.net, P, s, k, tl::trafficPieceEnd(P, s)), int32_t(P.junction[s > 0 ? 1 : 0]), uint8_t(tl::trafficApproachAxis(P, s > 0 ? 1 : 0)), 0});
    t.wp = 1;
    drivingAdopt(sim, m, e, t.cruise * Real::fromRatio(3, 4));
    insertSorted(w, std::move(t));
    c.e = e;
    return true;
}

// Approaching the address: how far to the kerb side of its lane the car steers (into the parking lane, when the
// spot is free).
Real trTripShift(Simulation& sim, GameCore& m, const TrafficCar& c, Vec2 pos, Vec2 fwd, Vec2 target) {
    TrafficData& T = trafficDataOf(sim.world());
    if (c.task != kTaskTrip || c.destPiece < 0 || T.rules.net.parkingLanes <= 0) return Real{};
    if (const auto* stq = trafficStore(sim); stq && c.citizen >= 0 && size_t(c.citizen) < stq->citizens.size() && stq->citizens[size_t(c.citizen)].via) return Real{};   // only a stop at the school
    GameState& gs = m.state(sim);
    const int cell = gs.grid.cellOf(v3(pos));
    if (cell < 0 || size_t(cell) >= T.net.pieceAt.size() || T.net.pieceAt[size_t(cell)] != c.destPiece) return Real{};
    const auto& P = T.net.pieces[size_t(c.destPiece)];
    const int s = tl::trafficDir(P, tl::trafficAlongOf(P, pos), 1).dot(fwd) >= Real{} ? 1 : -1;
    const Real d = (c.destAlong - tl::trafficAlongOf(P, pos)) * s;
    if (d > Real::fromInt(5) || d < -kOne) return Real{};
    const bool taken = !trKerbFree(sim, m, c.destPiece, s, c.destAlong, c.e);
    return taken ? Real{} : fxAbs(tl::trafficLaneAcross(T.net, P, s, tl::trafficLanes(P, s)) - tl::trafficAcrossOf(P, target));
}

// The cars on a trip: at the address the driver gets out on the kerb side and walks to the door. The car stays at
// the kerb as his parked car; when it could not get to the kerb it drives on (somebody gave him a lift).
void trTrips(Simulation& sim, GameCore& m, TrafficStore& st) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    GameState& gs = m.state(sim);
    std::vector<Entity> parkedNow;
    auto release = [](TrafficCar& c) { c.citizen = -1; c.task = kTaskNone; c.destPiece = -1; c.dwellUntil = 0; };
    for (const Entity ce : entitiesByIndex<TrafficCar>(w)) {
        if (w.get<TrafficCar>(ce).task != kTaskTrip) continue;
        TrafficCar& c = w.get<TrafficCar>(ce);
        if (c.citizen < 0 || size_t(c.citizen) >= st.citizens.size() || st.citizens[size_t(c.citizen)].e != c.e) { release(c); continue; }
        const int32_t id = c.citizen;
        const Vec3 pos3 = w.get<Transform>(c.e).pos;
        const Vec2 pos = v2(pos3);
        const int cell = gs.grid.cellOf(pos3);
        const bool here = cell >= 0 && size_t(cell) < T.net.pieceAt.size() && T.net.pieceAt[size_t(cell)] == c.destPiece && c.destPiece >= 0;
        if (!here) { c.dwellUntil = 0; continue; }
        const auto& P = T.net.pieces[size_t(c.destPiece)];
        const Vec3 f = w.get<Unit>(c.e).facing;
        const int s = tl::trafficDir(P, tl::trafficAlongOf(P, pos), 1).dot(Vec2{f.x, f.z}) >= Real{} ? 1 : -1;
        if (sim.tick() % 10 == 0) {   // on his street: the free spot of the kerb nearest to the door that is still ahead
            const TrafficCitizen& who = st.citizens[size_t(id)];
            const int dest = trDestOf(who);
            const Real at = tl::trafficAlongOf(P, pos);
            Real spotAlong;
            if (dest >= 0 && T.places[size_t(dest)].piece == c.destPiece && (c.destAlong - at) * s > Real::fromInt(5) &&
                trKerbSpot(sim, m, T.places[size_t(dest)], s, spotAlong, c.e, &at, Real::fromInt(5))) c.destAlong = spotAlong;
        }
        if (fxAbs(drivingSpeed(sim, c.e)) >= Real::fromRatio(3, 5)) { c.dwellUntil = 0; continue; }
        const Real d = fxAbs(c.destAlong - tl::trafficAlongOf(P, pos));
        if (d > Real::fromInt(4)) { c.dwellUntil = 0; continue; }
        if (c.dwellUntil == 0) c.dwellUntil = std::max<uint32_t>(sim.tick(), 1);   // slow near the address since
        if (d > Real::fromRatio(7, 10) && sim.tick() - c.dwellUntil < sim.tickRate() * 2) continue;
        // there
        if (st.citizens[size_t(id)].via) {   // the school: the child gets out (in), the car goes on to his own address
            TrafficCitizen& parent = st.citizens[size_t(id)];
            parent.via = 0;
            const int next = trDestOf(parent);
            c.dwellUntil = 0;
            if (next >= 0 && T.places[size_t(next)].piece >= 0) { c.destPiece = T.places[size_t(next)].piece; c.destAlong = T.places[size_t(next)].along; continue; }
        }
        const Real kerbAcross = tl::trafficLaneAcross(T.net, P, s, tl::trafficLanes(P, s));
        // beside the car, clear of its body
        const Real out = (kerbAcross >= P.centre() ? kOne : -kOne) * (m.rules().types[w.get<Unit>(c.e).type].radius + Real::fromRatio(1, 4));
        Vec3 spot = v3(tl::trafficDetail::at(P, tl::trafficAlongOf(P, pos), tl::trafficAcrossOf(P, pos) + out));
        if (!gs.grid.passableAt(spot, kLayerGround)) spot = v3(tl::trafficDetail::at(P, tl::trafficAlongOf(P, pos), tl::trafficAcrossOf(P, pos) - out));
        TrafficCitizen& ct = st.citizens[size_t(id)];
        const int to = trDestOf(ct);
        const bool atKerb = T.rules.net.parkingLanes > 0 && fxAbs(tl::trafficAcrossOf(P, pos) - kerbAcross) < Real::fromRatio(9, 20);
        const Entity car = c.e;   // citizenPerson adds a TrafficPerson only; `c` (a TrafficCar) stays valid
        ct.e = kNullEntity;
        if (to < 0 || !gs.grid.passableAt(spot, kLayerGround) || !trCitizenPerson(sim, m, st, id, spot, T.places[size_t(to)].cell).valid()) trArrive(ct);
        else ct.leg = kLegWalk;
        if (atKerb) { ct.car = car; parkedNow.push_back(car); }
        else release(w.get<TrafficCar>(ce));
    }
    for (Entity e : parkedNow) w.remove<TrafficCar>(e);
}

// The car is about to leave the street (out of sight, stuck out of sight): he drives on unseen.
void trTripGone(Simulation& sim, TrafficStore& st, TrafficCar& c) {
    if (c.citizen >= 0 && size_t(c.citizen) < st.citizens.size() && st.citizens[size_t(c.citizen)].e == c.e) {
        TrafficCitizen& ct = st.citizens[size_t(c.citizen)];
        ct.e = kNullEntity;
        trTravel(sim, ct, kLegDrive, v2(sim.world().get<Transform>(c.e).pos));
    }
    c.citizen = -1;
}

// A hero took the car: its driver is on the street at `spot` and goes on on foot. Null: no citizen drove it.
Entity trTripDriverOut(Simulation& sim, GameCore& m, TrafficStore& st, TrafficCar& c, Vec3 spot, bool passable) {
    TrafficData& T = trafficDataOf(sim.world());
    if (c.citizen < 0 || size_t(c.citizen) >= st.citizens.size() || st.citizens[size_t(c.citizen)].e != c.e) { c.citizen = -1; return kNullEntity; }
    const int32_t id = c.citizen;
    c.citizen = -1;
    TrafficCitizen& ct = st.citizens[size_t(id)];
    const int to = trDestOf(ct);
    ct.e = kNullEntity;
    const Entity e = passable && to >= 0 ? trCitizenPerson(sim, m, st, id, spot, T.places[size_t(to)].cell) : kNullEntity;
    if (e.valid()) ct.leg = kLegWalk;
    else trTravel(sim, ct, kLegWalk, Vec2{spot.x, spot.z});
    return e;
}

} // namespace aiverse::game
