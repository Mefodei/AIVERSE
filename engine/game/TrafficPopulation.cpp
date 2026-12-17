// Population (rules traffic.population, Traffic.h): thousands of citizens, each with a home, most with a job and
// a shift. Homes and workplaces are places: map objects of the listed types and the entries of the map's "places".
//
// A citizen nobody is near costs nothing but a look every two seconds: at home, at work, or on his way with a
// departure time and an arrival time (his position is the straight line between the two). When that position comes
// near a hero he becomes a real pedestrian on the nearest sidewalk who walks to the door of his destination and
// goes in; when the hero leaves, he goes on unseen from where he was. So anybody can be followed to his workplace.
// A shop with one keeper is open while the keeper is in (Traffic::present). How they travel (on foot, by bus, in
// their own car) is TrafficCommute.cpp.
// Fixed maths and integers only; the citizens are created from the simulation RNG on the first tick.
#include "Traffic.h"
#include "TrafficInternal.h"
#include "engine/sim/RecurringWork.h"
#include "engine/mechanics/world/SimulationLod.h"
#include "Systems.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::game {
using namespace detail;
namespace tl = lib::mechanics;

namespace {
Vec2 v2(Vec3 p) { return {p.x, p.z}; }
uint32_t ticksOf(Real seconds, uint32_t rate) { return uint32_t(std::max<int64_t>(0, (seconds * int64_t(rate)).toInt())); }
int minutesOf(const Json& v, const std::string& where) {   // hours as a number (8.5 = 08:30)
    if (!v.isNumber()) throw std::runtime_error(where + ": hours of the day (0..24)");
    const Real h = v.fx();
    if (h < Real{} || h > Real::fromInt(24)) throw std::runtime_error(where + ": hours of the day (0..24)");
    return int((h * 60).toInt()) % 1440;
}
bool inWindow(int minute, int from, int to) { return from <= to ? (minute >= from && minute < to) : (minute >= from || minute < to); }
} // namespace

void parseTrafficPopulation(const Json& j, TrafficRules& r, const std::vector<std::string>& ids, uint32_t rate) {
    const Json& p = j["population"];
    if (!p.isObject()) return;
    TrafficPopulationRules& pr = r.population;
    const std::string where = "traffic.population";
    auto typeOf = [&](const std::string& id, const std::string& at) {
        for (size_t i = 0; i < ids.size(); ++i) if (ids[i] == id) return uint16_t(i);
        throw std::runtime_error(at + ": unknown type '" + id + "'");
    };
    const int64_t count = p.getInt("count", 0);
    if (count < 0 || count > 200000) throw std::runtime_error(where + ".count: 0..200000");
    pr.count = int(count);
    auto boundedInteger=[&](const char* key,uint32_t maximum){
        if(!p.has(key))return uint32_t(0);
        const auto& value=p[key];
        if(!value.isNumber()||q16(value.fx())%kQ16One||
           value.integer()<0||uint64_t(value.integer())>maximum)
            throw std::runtime_error(where+"."+key+": expected integer in 0.."+std::to_string(maximum));
        return uint32_t(value.integer());
    };
    pr.updatePeriodTicks=boundedInteger("updatePeriodTicks",36000);
    pr.maxUpdatesPerTick=boundedInteger("maxUpdatesPerTick",200000);
    const Real day = p.getFx("dayLength", Real::fromInt(1200));
    if (day < Real::fromInt(24)) throw std::runtime_error(where + ".dayLength: at least 24 seconds");
    pr.dayTicks = std::max<uint32_t>(1440 / 60, ticksOf(day, rate));
    if (p.has("startHour")) pr.startMinute = minutesOf(p["startHour"], where + ".startHour");
    if (p.has("walk")) pr.walk = p.getFx("walk");
    if (pr.walk <= Real{}) throw std::runtime_error(where + ".walk: must be positive");
    pr.live = int(std::clamp<int64_t>(p.getInt("live", pr.live), 0, 2000));
    pr.parents = int(std::clamp<int64_t>(p.getInt("parents", 0), 0, 100));
    pr.carShare = int(p.getInt("car", 0));
    pr.busShare = int(p.getInt("bus", 0));
    if (pr.carShare < 0 || pr.busShare < 0 || pr.carShare + pr.busShare > 100) throw std::runtime_error(where + ": car + bus are percent of the citizens (0..100 together)");
    if (p.has("drive")) pr.drive = p.getFx("drive");
    if (p.has("ride")) pr.ride = p.getFx("ride");
    if (pr.drive <= Real{} || pr.ride <= Real{}) throw std::runtime_error(where + ": drive and ride must be positive");
    pr.parked = int(std::clamp<int64_t>(p.getInt("parked", pr.parked), 0, 500));
    if (p.has("stopRange")) pr.stopRange = fxClamp(p.getFx("stopRange"), Real{}, Real::fromInt(1000));
    {
        const Json& ct = p["carTypes"];
        if (ct.isArray()) for (const Json& e : ct.items()) pr.carTypes.push_back({typeOf(e.str(), where + ".carTypes"), 1});
        else if (ct.isObject()) for (const auto& [tid, wgt] : ct.members()) pr.carTypes.push_back({typeOf(tid, where + ".carTypes"), int(std::clamp<int64_t>(wgt.integer(1), 1, 1000000))});
        if (pr.carTypes.empty()) pr.carTypes = r.cars;
        if (pr.carShare > 0 && pr.carTypes.empty()) throw std::runtime_error(where + ".car: needs carTypes (or cars.types): what they drive");
        if (pr.busShare > 0 && r.buses.empty()) throw std::runtime_error(where + ".bus: needs traffic.buses");
    }
    if (const Json& kinds = p["kinds"]; kinds.isObject())
        for (const auto& [id, v] : kinds.members()) {
            TrafficPlaceKind k;
            k.id = id;
            k.lives = int(std::clamp<int64_t>(v.getInt("lives", 0), 0, 100000));
            k.jobs = int(std::clamp<int64_t>(v.getInt("jobs", 0), 0, 100000));
            k.children = int(std::clamp<int64_t>(v.getInt("children", 0), 0, 100000));
            k.liveWithin = int(std::clamp<int64_t>(v.getInt("liveWithin", 0), 0, 100000));
            if (const Json& sh = v["shifts"]; sh.isArray())
                for (size_t i = 0; i < sh.size(); ++i) {
                    const std::string at = where + ".kinds." + id + ".shifts[" + std::to_string(i) + "]";
                    if (!sh[i].isArray() || sh[i].size() != 2) throw std::runtime_error(at + ": [from, to] hours");
                    k.shifts.push_back({minutesOf(sh[i][0], at), minutesOf(sh[i][1], at)});
                }
            if (k.jobs > 0 && k.shifts.empty()) k.shifts.push_back({9 * 60, 18 * 60});
            if (k.shifts.size() > 8) throw std::runtime_error(where + ".kinds." + id + ".shifts: at most 8");
            pr.kinds.push_back(std::move(k));
        }
    if (const Json& objs = p["objects"]; objs.isObject())
        for (const auto& [type, kind] : objs.members()) {
            const std::string kid = kind.str();
            size_t ki = pr.kinds.size();
            for (size_t i = 0; i < pr.kinds.size(); ++i) if (pr.kinds[i].id == kid) ki = i;
            if (ki == pr.kinds.size()) throw std::runtime_error(where + ".objects." + type + ": unknown kind '" + kid + "'");
            pr.objects.push_back({typeOf(type, where + ".objects"), uint16_t(ki)});
        }
    std::sort(pr.objects.begin(), pr.objects.end());
    const Json& types = p["types"];
    if (types.isArray()) for (const Json& e : types.items()) pr.types.push_back({typeOf(e.str(), where + ".types"), 1});
    else if (types.isObject()) for (const auto& [tid, wgt] : types.members()) pr.types.push_back({typeOf(tid, where + ".types"), int(std::clamp<int64_t>(wgt.integer(1), 1, 1000000))});
    if (pr.types.empty()) pr.types = r.people;
    if (pr.count > 0 && pr.types.empty()) throw std::runtime_error(where + ".types: the citizens' unit types (or pedestrians.types)");
    if (pr.count > 0 && r.walkTiles.empty()) throw std::runtime_error(where + ": needs pedestrians.walk (the sidewalk tiles they walk on)");
}

// Places: map objects of the listed types (entity order) and then the map's "places": [{"kind", "pos": [x, z]}].
// A place needs a sidewalk cell within 6 cells: that is its door.
void trSetupPopulation(Simulation& sim, const Json& map) {
    TrafficData& T = trafficDataOf(sim.world());
    T.places.clear();
    const TrafficPopulationRules& pr = T.rules.population;
    if (pr.count <= 0) return;
    auto door = [&](Vec2 p) { return trSidewalkNear(T, p, 6, true); };
    struct Found { Entity e; uint16_t kind; Vec2 p; };
    std::vector<Found> found;
    if (!pr.objects.empty())
        sim.world().each<Unit, Transform>([&](Entity e, Unit& u, Transform& t) {
            auto it = std::lower_bound(pr.objects.begin(), pr.objects.end(), std::pair<uint16_t, uint16_t>{u.type, 0});
            if (it != pr.objects.end() && it->first == u.type) found.push_back({e, it->second, v2(t.pos)});
        });
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.e.index < b.e.index; });
    if (const Json& list = map["places"]; list.isArray())
        for (size_t i = 0; i < list.size(); ++i) {
            const Json& v = list[i];
            const std::string kid = v.getStr("kind");
            size_t ki = pr.kinds.size();
            for (size_t k = 0; k < pr.kinds.size(); ++k) if (pr.kinds[k].id == kid) ki = k;
            if (ki == pr.kinds.size()) throw std::runtime_error("map places[" + std::to_string(i) + "]: unknown kind '" + kid + "' (traffic.population.kinds)");
            const Json& pos = v["pos"];
            if (pos.size() < 2) throw std::runtime_error("map places[" + std::to_string(i) + "].pos: [x, z]");
            found.push_back({kNullEntity, uint16_t(ki), Vec2{pos[0].fx(), pos[1].fx()}});
        }
    for (auto& f : found) {
        const int cell = door(f.p);
        if (cell >= 0 && T.places.size() < 1000000) { TrafficPlace pl; pl.kind = f.kind; pl.pos = f.p; pl.cell = cell; pl.object = f.e; T.places.push_back(pl); }
    }
    trSetupCommute(T);
    T.gangTargets.clear();
    for (size_t i = 0; i < T.places.size(); ++i)
        for (auto& t : T.rules.gangs.targets) if (t.first == T.places[i].kind && T.places[i].piece >= 0) T.gangTargets.push_back({int32_t(i), t.second});
}

int trafficMinuteOfDay(Simulation& sim) {
    TrafficData& T = trafficDataOf(sim.world());
    const TrafficPopulationRules& pr = T.rules.population;
    return int((int64_t(pr.startMinute) + int64_t(sim.tick()) * 1440 / pr.dayTicks) % 1440);
}

// Homes fill in place order, jobs shift by shift; who is left over stays at home (out of work).
void trPopulate(Simulation& sim, TrafficStore& st) {
    TrafficData& T = trafficDataOf(sim.world());
    const TrafficPopulationRules& pr = T.rules.population;
    if (pr.count <= 0 || !st.citizens.empty()) return;
    struct Slot { int32_t place; uint8_t shift; };
    std::vector<int32_t> beds;
    std::vector<Slot> jobs;
    for (size_t i = 0; i < T.places.size(); ++i) {
        const TrafficPlaceKind& k = pr.kinds[T.places[i].kind];
        for (int n = 0; n < k.lives && beds.size() < size_t(pr.count); ++n) beds.push_back(int32_t(i));
        for (size_t s = 0; s < k.shifts.size(); ++s)
            for (int n = 0; n < k.jobs && jobs.size() < size_t(pr.count) * 2; ++n) jobs.push_back({int32_t(i), uint8_t(s)});
    }
    if (beds.empty()) return;   // nowhere to live: no population on this map
    // shuffle the jobs (Fisher-Yates): who works where is random, every job has the same chance to be taken
    for (size_t i = jobs.size(); i > 1; --i) std::swap(jobs[i - 1], jobs[sim.rng().below(uint32_t(i))]);
    std::vector<Slot> serviceJobs;
    for(size_t i=0;i<T.places.size();++i){
        const auto& kind=pr.kinds[T.places[i].kind];
        if(kind.id!="tow_depot"&&kind.liveWithin<=0)continue;
        for(size_t shift=0;shift<kind.shifts.size();++shift)
            for(int j=0;j<kind.jobs;++j)serviceJobs.push_back({int32_t(i),uint8_t(shift)});
    }
    jobs.erase(std::remove_if(jobs.begin(),jobs.end(),[&](const Slot& slot){const auto& k=pr.kinds[T.places[size_t(slot.place)].kind];return k.id=="tow_depot"||k.liveWithin>0;}),jobs.end());
    jobs.insert(jobs.begin(),serviceJobs.begin(),serviceJobs.end());
    const int n = std::min<int>(pr.count, int(beds.size()));
    st.citizens.resize(size_t(n));
    for (int i = 0; i < n; ++i) {
        TrafficCitizen& c = st.citizens[size_t(i)];
        c.type = trPick(sim, pr.types);
        c.home = beds[size_t(i)];
        if (size_t(i) < jobs.size()) { c.work = jobs[size_t(i)].place; c.shift = jobs[size_t(i)].shift; }
        c.state = kCitizenHome;
        // how he gets about: one draw each, so the shares hold whatever the map
        const int roll = int(sim.rng().below(100));
        c.commute = roll < pr.carShare ? kCommuteCar : roll < pr.carShare + pr.busShare ? kCommuteBus : kCommuteWalk;
        if (c.commute == kCommuteCar) c.carType = trPick(sim, pr.carTypes);
    }
    // workers who must live near their work (bus drivers by the depot): they swap homes with a neighbour of the
    // workplace whose own work has no such need, and walk to work
    for (auto& c : st.citizens) {
        if (c.work < 0) continue;
        const int within = pr.kinds[T.places[size_t(c.work)].kind].liveWithin;
        if (within <= 0) continue;
        const Vec2 at = T.places[size_t(c.work)].pos;
        const Real r2 = Real::fromInt(within) * Real::fromInt(within);
        c.commute = kCommuteWalk;
        if ((T.places[size_t(c.home)].pos - at).lengthSq() <= r2) continue;
        TrafficCitizen* best = nullptr; Real bestD{};
        for (auto& o : st.citizens) {
            if (&o == &c || (o.work >= 0 && pr.kinds[T.places[size_t(o.work)].kind].liveWithin > 0)) continue;
            const Real d = (T.places[size_t(o.home)].pos - at).lengthSq();
            if (d <= r2 && (!best || d < bestD)) { best = &o; bestD = d; }
        }
        if (best) std::swap(c.home, best->home);
    }
    // children: a working parent with a day shift who walks or drives takes his to the nearest school with room
    std::vector<int32_t> room(T.places.size(), 0);
    bool schools = false;
    for (size_t i = 0; i < T.places.size(); ++i) { room[i] = pr.kinds[T.places[i].kind].children; schools = schools || room[i] > 0; }
    if (schools && pr.parents > 0)
        for (auto& c : st.citizens) {
            if (c.work < 0 || c.commute == kCommuteBus) continue;
            const int from = pr.kinds[T.places[size_t(c.work)].kind].shifts[c.shift].first;
            if (from < 5 * 60 || from > 12 * 60 || int(sim.rng().below(100)) >= pr.parents) continue;
            Real best{};
            for (size_t i = 0; i < T.places.size(); ++i) {
                if (room[i] <= 0) continue;
                const Real d = (T.places[i].pos - T.places[size_t(c.home)].pos).lengthSq();
                if (c.school < 0 || d < best) { best = d; c.school = int32_t(i); }
            }
            if (c.school >= 0) room[size_t(c.school)]--;
        }
    // whoever is on shift at the start is at work already
    const int minute = trafficMinuteOfDay(sim);
    for (auto& c : st.citizens) if (trOnShift(T, c, minute, 0)) c.state = kCitizenWork;
}

// Is it his working time (`lead` minutes early: time to leave home)?
bool trOnShift(const TrafficData& T, const TrafficCitizen& c, int minute, int lead) {
    if (c.work < 0) return false;
    const auto& sh = T.rules.population.kinds[T.places[size_t(c.work)].kind].shifts[c.shift];
    return inWindow(minute, ((sh.first - lead) % 1440 + 1440) % 1440, sh.second);
}

const TrafficCitizen* trafficCitizenOf(Simulation& sim, Entity e) {
    auto* st = trafficStore(sim);
    if (!st) return nullptr;
    int32_t id = -1;
    const World& w = sim.world();
    if (const TrafficPerson* p = w.tryGetConst<TrafficPerson>(e)) id = p->citizen;
    else if (const TrafficCar* c = w.tryGetConst<TrafficCar>(e)) id = c->citizen;
    return id >= 0 && size_t(id) < st->citizens.size() ? &st->citizens[size_t(id)] : nullptr;
}

int trafficPresent(Simulation& sim, int place) {
    auto* st = trafficStore(sim);
    int n = 0;
    if (st) for (auto& c : st->citizens) n += c.work == place && c.state == kCitizenWork;
    return n;
}

void trPopulation(Simulation& sim, GameCore& m, TrafficStore& st, const std::vector<Vec2>& foci) {
    TrafficData& T = trafficDataOf(sim.world());
    if (st.citizens.empty()) return;
    World& w = sim.world();
    const TrafficPopulationRules& pr = T.rules.population;
    const int minute = trafficMinuteOfDay(sim);
    const uint32_t rate = sim.tickRate();
    const int64_t minuteTicks = std::max<int64_t>(1, pr.dayTicks / 1440);
    int live = 0, driving = 0, parked = 0;
    w.eachExistingConst<TrafficPerson>([&](Entity, const TrafficPerson& p) { live += p.citizen >= 0; });
    w.eachExistingConst<TrafficCar>([&](Entity, const TrafficCar& c) { driving += c.citizen >= 0; });
    if (pr.carShare > 0) for (auto& c : st.citizens) parked += c.car.valid();
    const int cap = pr.live, carCap = std::max(4, T.rules.maxCars / 2);
    // Recurring discretionary population decisions use the existing saved
    // cursor. Do not apply this budget to vehicle physics, pedestrian motion,
    // collision, or service incidents, which retain their ordinary tick order.
    const auto n=uint32_t(st.citizens.size());
    const auto plan=sim::planRecurringWork(n,
        pr.updatePeriodTicks?pr.updatePeriodTicks:rate*2,pr.maxUpdatesPerTick);
    if(!plan.valid)return;
    for(uint32_t k=0;k<plan.visitsPerTick;++k){
        const size_t id=*sim::nextRecurringIndex(n,st.citizenCursor);
        TrafficCitizen& c = st.citizens[id];
        if (c.held) continue;   // a script / native module runs him (TrafficCitizen::held)
        if (c.state == kCitizenDead || c.state == kCitizenGang) continue;
        if (c.state == kCitizenJail) { if (sim.tick() >= c.eta) c.state = kCitizenHome; continue; }
        if (c.e.valid() && !(w.alive(c.e) && w.get<Unit>(c.e).hp > Real{})) {   // his body (his car) vanished without a report: assume the hospital
            c.e = kNullEntity;
            if (c.state == kCitizenToWork || c.state == kCitizenToHome) { c.state = kCitizenHospital; c.eta = sim.tick() + T.rules.incidents.treatTicks; }
        }
        if (c.commute == kCommuteCar) trKeepCar(sim, m, st, c, foci, parked);
        if (c.state == kCitizenHospital) {   // nobody brought him back: he is home again after a while
            if (sim.tick() >= c.eta) { c.state = kCitizenHome; c.leg = kLegWalk; }
            continue;
        }
        // A trip a script / native module asked for (TrafficCitizen::journey): 1 to work, 2 home (from home: via the school).
        const bool off=c.off;
        const int request=c.journey;
        if(request && (c.state==kCitizenHome || c.state==kCitizenWork)) {
            const int savedWork=c.work;
            if(request==2 && c.state==kCitizenHome)c.work=c.home;
            if(c.work>=0)trDepart(sim, m, st, int32_t(id), request==1?kCitizenToWork:kCitizenToHome);
            c.work=savedWork;c.journey=0;
            continue;
        }
        if (c.state == kCitizenHome) {
            if (off || c.work < 0) continue;
            // leave early enough to get there, and not all at the same minute
            const int64_t way = c.school >= 0 ? int64_t(trTripTicks(T, c, c.home, c.school, rate)) + trTripTicks(T, c, c.school, c.work, rate) : int64_t(trTripTicks(T, c, c.home, c.work, rate));
            const int lead = int(std::min<int64_t>(600, way / minuteTicks)) + int(id * 2654435761u % 20);
            if (trOnShift(T, c, minute, lead)) trDepart(sim, m, st, int32_t(id), kCitizenToWork);
            continue;
        }
        if (c.state == kCitizenWork) {
            if (off || !trOnShift(T, c, minute, 120)) trDepart(sim, m, st, int32_t(id), kCitizenToHome);   // in early is not "after work"
            continue;
        }
        // on his way
        if (c.e.valid()) continue;   // as a real person or in his real car: Traffic::people / Traffic::cars move him
        if (T.coldTripCatchUp && !c.car.valid() && sim.tick() >= c.eta) {
            if (!trAdvanceVirtualTrip(T, c, sim.tick(), rate))
                throw std::logic_error("traffic: invalid virtual trip catch-up");
            if (c.state != kCitizenToWork && c.state != kCitizenToHome) continue;
            // The remaining leg is already at its correct virtual time;
            // the existing pedestrian/car spawn path below may reify it.
        } else if (sim.tick() >= c.eta) {   // the end of the leg
            if ((c.leg == kLegToStop || c.leg == kLegAtStop) && c.stopA >= 0) trTravel(sim, c, kLegRide, T.stops[size_t(c.stopA)].kerb);
            else if (c.leg == kLegRide && c.stopB >= 0) trTravel(sim, c, kLegWalk, T.stops[size_t(c.stopB)].kerb);
            else if (c.via) { const Vec2 school = trLegTarget(T, c); c.via = 0; trTravel(sim, c, c.leg, school); }   // by the school, then on
            else trArrive(c);
            continue;
        }
        const int to = trDestOf(c);
        if (foci.empty() || c.leg == kLegRide) continue;   // a rider gets off when a bus calls at his stop (Traffic::passengers)
        const Real t = Real::fromRatio(int64_t(sim.tick() - c.left), std::max<int64_t>(1, int64_t(c.eta - c.left)));
        const Vec2 at = c.from + (trLegTarget(T, c) - c.from) * t;
        Real d2 = Real::fromInt(1 << 20);
        for (auto& f : foci) d2 = fxMin(d2, (f - at).lengthSq());
        if (c.leg == kLegDrive) {   // his car drives into sight
            if (driving < carCap && d2 <= T.rules.spawnMax * T.rules.spawnMax && d2 >= T.rules.spawnMin * T.rules.spawnMin && trSpawnTrip(sim, m, st, int32_t(id), at)) ++driving;
            continue;
        }
        if (live >= cap) continue;
        // into sight from the edge of it; out of a door he may come right in front of the hero
        const bool atDoor = sim.tick() - c.left <= rate * 3;
        if (d2 > T.rules.peopleMax * T.rules.peopleMax || (!atDoor && d2 < T.rules.peopleMin * T.rules.peopleMin)) continue;
        const int cell = atDoor ? trSidewalkNear(T, c.from, 6, true) : trSidewalkNear(T, at, 5, true);
        const int goal = c.leg == kLegToStop && c.stopA >= 0 ? T.stopCell[size_t(c.stopA)] : T.places[size_t(to)].cell;
        if (cell < 0) continue;
        const Vec3 spot{Real::fromInt(cell % T.net.w) + kHalf, Real{}, Real::fromInt(cell / T.net.w) + kHalf};
        if (trCitizenPerson(sim, m, st, int32_t(id), spot, goal).valid()) ++live;
    }
}

} // namespace aiverse::game
