// City traffic (rules "traffic", Traffic.h): the road network from the map's tiles, signals and their light props,
// the bot driver of each traffic car, and the pedestrians. Fixed maths only; every loop runs in entity-index order,
// randomness only from sim.rng().
#include "Traffic.h"
#include "TrafficInternal.h"
#include "engine/mechanics/world/SimulationLod.h"
#include "TrafficRoads.h"
#include "Systems.h"
#include "TrafficPriority.h"
#include "ServiceCustody.h"
#include "engine/mechanics/traffic/TrafficRoutes.h"
#include "../core/Archive.h"
#include "../core/FixedMath.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::game {

TrafficData& trafficDataOf(const World& w) {
    static TrafficData kNone;   // no traffic: queries see an empty city (never written)
    const TrafficConfig* c = w.resourceConst<TrafficConfig>();
    return c && c->data ? *c->data : kNone;
}
TrafficScratch& trafficScratchOf(const World& w) {
    static TrafficScratch kNone;
    const TrafficConfig* c = w.resourceConst<TrafficConfig>();
    return c && c->scratch ? *c->scratch : kNone;
}
void trafficScaleLimits(World& w, int percent) { if (trafficData(w)) trafficScaleLimits(trafficDataOf(w), percent); }
const TrafficData* trafficData(const World& w) {
    const TrafficConfig* c = w.resourceConst<TrafficConfig>();
    return c && c->data ? c->data.get() : nullptr;
}

using namespace aiverse::roads;   // spline roads (engine/roads)
bool trafficProjectReturnCar(Simulation& sim, GameCore& m, TrafficStore& st, int id, Entity car) {
    auto& c=st.citizens[size_t(id)];c.state=kCitizenToHome;c.via=0;c.line=-1;c.stopA=c.stopB=-1;
    if(!trStartTrip(sim, m, st, id, car))return false;
    auto p=sim.world().get<Transform>(car).pos;
    trTravel(sim, c, kLegDrive, {p.x,p.z});c.e=car;c.car=kNullEntity;return true;
}

using namespace detail;
namespace tl = lib::mechanics;

namespace {
const Real kUnit = Real::fromInt(1);

Real number(const Json& j, const char* key, Real def, const std::string& where, bool positive) {
    if (!j.isObject() || !j.has(key)) return def;
    Real v = j.getFx(key, def);
    if (v < Real{} || (positive && v == Real{}))
        throw std::runtime_error(where + "." + key + (positive ? ": must be positive" : ": must not be negative"));
    return v;
}
int integer(const Json& j, const char* key, int def, int lo, int hi, const std::string& where) {
    if (!j.isObject() || !j.has(key)) return def;
    const int64_t v = j.getInt(key, def);
    if (v < lo || v > hi) throw std::runtime_error(where + "." + key + ": " + std::to_string(lo) + ".." + std::to_string(hi));
    return int(v);
}
// [min, max] pair: "key": [a, b] or a single number
void range(const Json& j, const char* key, Real& lo, Real& hi, const std::string& where) {
    if (!j.isObject() || !j.has(key)) return;
    const Json& v = j[key];
    if (v.isNumber()) { lo = hi = v.fx(); }
    else if (v.isArray() && v.size() == 2) { lo = v[0].fx(); hi = v[1].fx(); }
    else throw std::runtime_error(where + "." + key + ": a number or [min, max]");
    if (lo < Real{} || hi < lo) throw std::runtime_error(where + "." + key + ": 0 <= min <= max");
}
uint32_t ticksOf(Real seconds, uint32_t rate) { return uint32_t(std::max<int64_t>(0, (seconds * int64_t(rate)).toInt())); }
Vec3 v3(Vec2 p) { return {p.x, Real{}, p.y}; }
Vec2 v2(Vec3 p) { return {p.x, p.z}; }
Vec2 rightOnScreen(Vec2 d) { return {-d.y, d.x}; }   // +x right, +z down the screen
Real segDistSq(Vec2 p, Vec2 a, Vec2 b) {
    const Vec2 ab = b - a;
    const Real l2 = ab.lengthSq();
    Real t = l2 > Real{} ? (p - a).dot(ab) / l2 : Real{};
    t = fxClamp(t, Real{}, kUnit);
    return (p - (a + ab * t)).lengthSq();
}
// A wheeled car's axles (cells): the rear axle's offset along the car from its centre (negative: behind it) and the
// wheelbase, with the steering lock of its controller; a zero wheelbase for anything not on wheels. Traffic steers by
// the rear axle (pure pursuit, the way a long vehicle actually follows a line) and plans its turns no tighter than the
// car can drive them, so long vehicles do not swing out of their lane after a corner.
struct Axles { Real rear{}, base{}, maxSteer{}, falloff{}; };
Axles axlesOf(const vehicles::VehicleType* vt, Real mpc) {
    Axles a;
    if (!vt || vt->def.kind != lib::mechanics::VehicleKind::Wheeled || mpc <= Real{} || vt->def.wheeled.wheels.empty()) return a;
    const auto& wc = vt->def.wheeled;
    Real front = wc.wheels[0].offset.z, rear = front;
    for (auto& w : wc.wheels) { front = fxMax(front, w.offset.z); rear = fxMin(rear, w.offset.z); }
    if (front <= rear) return a;
    a.rear = rear / mpc;
    a.base = (front - rear) / mpc;
    a.maxSteer = wc.maxSteer;
    a.falloff = wc.steerFalloffSpeed;
    return a;
}
// the steering lock (turns) at `speed` m/s, as the wheeled controller limits it
Real steerLock(const Axles& a, Real speed) {
    return a.falloff > Real{} ? a.maxSteer * a.falloff / (a.falloff + fxAbs(speed)) : a.maxSteer;
}
// the tightest radius (cells) the rear axle can drive at `speed` m/s
Real minTurnRadius(const Axles& a, Real speed) {
    const Real lock = steerLock(a, speed);
    const Real sn = fxSinTurns(lock), cs = fxCosTurns(lock);
    if (sn <= Real::fromRatio(1, 100)) return Real::fromInt(1000);
    return a.base * cs / sn;
}
// the tightest radius (cells) along the quadratic Bezier e -> c (control) -> x
Real curveMinRadius(Vec2 e, Vec2 c, Vec2 x) {
    constexpr int n = 12;
    Vec2 p[n + 1];
    for (int i = 0; i <= n; ++i) {
        const Real t = Real::fromRatio(i, n), u = kUnit - t;
        p[i] = e * (u * u) + c * (u * t * 2) + x * (t * t);
    }
    Real best = Real::fromInt(1000);
    for (int i = 1; i < n; ++i) {
        const Vec2 a = p[i] - p[i - 1], b = p[i + 1] - p[i], d = p[i + 1] - p[i - 1];
        const Real cr = fxAbs(lib::mechanics::trafficDetail::cross(a, d));
        if (cr <= Real{}) continue;
        best = fxMin(best, a.length() * b.length() * d.length() / (cr * 2));
    }
    return best;
}
// A turn a long vehicle can follow: when the curve E -> C -> X is tighter than `need`, its control point moves away
// from the inside of the corner (the vehicle swings wide into the junction box, as drivers of long vehicles do)
// until the curve is wide enough, at most as far as the shorter leg is long.
Vec2 widenTurn(Vec2 e, Vec2 c, Vec2 x, Real need) {
    if (need <= Real{} || curveMinRadius(e, c, x) >= need) return c;
    const Vec2 din = lib::mechanics::trafficDetail::normalised(c - e), dout = lib::mechanics::trafficDetail::normalised(x - c);
    const Vec2 out = lib::mechanics::trafficDetail::normalised(din - dout);
    if (out.lengthSq() == Real{}) return c;
    const Real lim = fxMin((c - e).length(), (x - c).length());
    for (Real t = Real::fromRatio(1, 8); t <= lim; t += Real::fromRatio(1, 8))
        if (curveMinRadius(e, c + out * t, x) >= need) return c + out * t;
    return c + out * lim;
}
// traffic records are components on their own entity (ECS-only E2.5)
template <class T> void insertSorted(World& w, T x) { const Entity e = x.e; w.add<T>(e, std::move(x)); }
// A type change for light props: no kEvUpgraded (the view swaps the look; nothing was upgraded)
void showType(Simulation& sim, Entity e, uint16_t type) {
    World& w = sim.world();
    Unit& u = w.get<Unit>(e);
    if (u.type == type) return;
    const uint8_t owner = w.get<Owner>(e).player;
    if (owner < sideEconomySlots(w) && !sideEconomy(w, owner).typeCountAll.empty()) {
        if (sideEconomy(w, owner).typeCountAll[u.type] > 0) sideEconomy(w, owner).typeCountAll[u.type]--;
        sideEconomy(w, owner).typeCountAll[type]++;
    }
    u.type = type;
}
bool citizenHoldsBody(const TrafficStore& store, int32_t id, Entity entity) {
    if (id < 0 || size_t(id) >= store.citizens.size()) return false;
    const auto& citizen = store.citizens[size_t(id)];
    return citizen.held && citizen.e == entity;
}

bool personPinned(const World& world, const TrafficStore& store, const TrafficPerson& person) {
    const auto* service = world.tryGetConst<ServicePassenger>(person.e);
    return (service && service->claim) || citizenHoldsBody(store, person.citizen, person.e);
}

void silentRemove(Simulation& sim, Entity e) {
    World& w = sim.world();
    if (!w.alive(e)) return;
    Unit& u = w.get<Unit>(e);
    u.flags |= kUnitSilent;
    u.hp = Real{};
}
} // namespace

// ================================================================= data

TrafficRules parseTraffic(const Json& j, const std::vector<std::string>& ids, uint32_t tickRate) {
    TrafficRules r;
    if (!j.isObject() || !j.getBool("enabled", true)) return r;
    r.enabled = true;
    auto typeOf = [&](const std::string& id, const std::string& where) {
        for (size_t i = 0; i < ids.size(); ++i) if (ids[i] == id) return uint16_t(i);
        throw std::runtime_error(where + ": unknown type '" + id + "'");
    };
    auto weighted = [&](const Json& v, const std::string& where) {
        std::vector<TrafficWeighted> out;
        if (v.isArray()) {
            for (const Json& e : v.items()) {
                TrafficWeighted t;
                if (e.isString()) t.type = typeOf(e.str(), where);
                else if (e.isObject()) { t.type = typeOf(e.getStr("type"), where); t.weight = integer(e, "weight", 1, 1, 1000000, where); }
                else throw std::runtime_error(where + ": type ids or {\"type\", \"weight\"}");
                out.push_back(t);
            }
        } else if (v.isObject()) {
            for (const auto& [id, wgt] : v.members()) {
                TrafficWeighted t; t.type = typeOf(id, where);
                const int64_t n = wgt.integer(1);
                if (n < 1 || n > 1000000) throw std::runtime_error(where + "." + id + ": weight 1..1000000");
                t.weight = int(n);
                out.push_back(t);
            }
        } else if (!v.isNull()) throw std::runtime_error(where + ": a list of type ids or {id: weight}");
        return out;
    };

    const Json& roads = j["roads"];
    r.roadTiles = roads.getStr("tiles");
    r.roadNetwork = roads.getBool("network", false);
    if (r.roadTiles.empty() && !r.roadNetwork)
        throw std::runtime_error("traffic.roads.tiles: the map tile characters of road cells (or \"network\": true: the map's spline roads)");
    r.net.laneWidth = number(roads, "laneWidth", r.net.laneWidth, "traffic.roads", true);
    r.net.parkingLanes = integer(roads, "parkingLanes", 0, 0, 8, "traffic.roads");
    r.net.maxRoadWidth = integer(roads, "maxWidth", 6, 1, 64, "traffic.roads");
    const std::string side = roads.getStr("side", "right");
    if (side == "left") r.net.leftHand = true;
    else if (side != "right") throw std::runtime_error("traffic.roads.side: 'right' or 'left' (got '" + side + "')");

    const Json& c = j["cars"];
    r.cars = weighted(c["types"], "traffic.cars.types");
    r.maxCars = integer(c, "max", r.cars.empty() ? 0 : r.maxCars, 0, 512, "traffic.cars");
    r.carOwner = uint8_t(integer(c, "owner", 0, 0, 255, "traffic.cars"));
    r.spawnMin = number(c, "spawnMin", r.spawnMin, "traffic.cars", false);
    r.spawnMax = number(c, "spawnMax", r.spawnMax, "traffic.cars", true);
    r.despawn = number(c, "despawn", r.despawn, "traffic.cars", true);
    if (r.spawnMax <= r.spawnMin || r.despawn < r.spawnMax) throw std::runtime_error("traffic.cars: spawnMin < spawnMax <= despawn");
    range(c, "speed", r.speedMin, r.speedMax, "traffic.cars");
    if (r.speedMax <= Real{}) throw std::runtime_error("traffic.cars.speed: must be positive");
    r.turnSpeed = number(c, "turnSpeed", r.turnSpeed, "traffic.cars", true);
    r.decel = number(c, "decel", r.decel, "traffic.cars", true);
    r.gap = number(c, "gap", r.gap, "traffic.cars", false);
    r.straight = integer(c, "straight", r.straight, 0, 1000, "traffic.cars");
    r.turn = integer(c, "turn", r.turn, 0, 1000, "traffic.cars");
    if (r.straight + r.turn == 0) throw std::runtime_error("traffic.cars: straight + turn must be positive");
    r.driver.steerGain = number(c, "steering", r.driver.steerGain, "traffic.cars", true);

    const Json& b = j["buses"];
    r.buses = weighted(b["types"], "traffic.buses.types");
    r.maxBuses = integer(b, "max", r.buses.empty() ? 0 : 2, 0, 128, "traffic.buses");
    if (const Json& stops = b["stops"]; stops.isArray()) for (const Json& e : stops.items()) r.stopTypes.push_back(typeOf(e.str(), "traffic.buses.stops"));
    else if (stops.isString()) r.stopTypes.push_back(typeOf(stops.str(), "traffic.buses.stops"));
    std::sort(r.stopTypes.begin(), r.stopTypes.end());
    r.autoStops = integer(b, "autoStops", 0, 0, 100000, "traffic.buses");
    range(b, "speed", r.busMin, r.busMax, "traffic.buses");
    range(b, "dwell", r.dwellMin, r.dwellMax, "traffic.buses");
    r.passengers = integer(b, "passengers", r.passengers, 0, 16, "traffic.buses");
    if (const Json& ln = b["lines"]; ln.isNumber()) r.autoLines = integer(b, "lines", 4, 0, 7, "traffic.buses");
    else if (ln.isArray()) {
        r.autoLines = 0;
        for (size_t i = 0; i < ln.size(); ++i) {
            const std::string at = "traffic.buses.lines[" + std::to_string(i) + "]";
            TrafficRules::LineDef d;
            d.id = ln[i].getStr("id", std::to_string(i + 1));
            const Json& via = ln[i]["via"];
            if (!via.isArray() || via.size() < 2) throw std::runtime_error(at + ".via: at least two points [[x, z], ...]");
            for (const Json& q : via.items()) { if (q.size() < 2) throw std::runtime_error(at + ".via: points are [x, z]"); d.via.push_back({q[0].fx(), q[1].fx()}); }
            r.lineDefs.push_back(std::move(d));
        }
        if (r.lineDefs.size() > 64) throw std::runtime_error("traffic.buses.lines: at most 64");
    }
    if (const Json& dp = b["depot"]; dp.isArray()) {
        if (dp.size() < 2) throw std::runtime_error("traffic.buses.depot: [x, z]");
        r.busDepots.push_back({dp[0].fx(), dp[1].fx()});
    }
    if (const Json& ds = b["depots"]; ds.isArray())
        for (size_t i = 0; i < ds.size(); ++i) {
            if (!ds[i].isArray() || ds[i].size() < 2) throw std::runtime_error("traffic.buses.depots[" + std::to_string(i) + "]: [x, z]");
            r.busDepots.push_back({ds[i][0].fx(), ds[i][1].fx()});
        }
    if (!r.busDepots.empty()) { r.busDepot = true; r.busCrew = b.getStr("crew", ""); }
    if (!r.buses.empty() && r.busMax <= Real{}) throw std::runtime_error("traffic.buses.speed: must be positive");

    const Json& em = j["emergency"];
    r.emergency = weighted(em["types"], "traffic.emergency.types");
    for (const Json& t : j["wideRoads"].items()) r.wideRoadTypes.push_back(typeOf(t.str(), "traffic.wideRoads"));
    r.maxEmergency = integer(em, "max", r.emergency.empty() ? 0 : 1, 0, 32, "traffic.emergency");
    range(em, "speed", r.emMin, r.emMax, "traffic.emergency");
    range(em, "interval", r.emIntervalMin, r.emIntervalMax, "traffic.emergency");
    r.yieldRadius = number(em, "yield", r.yieldRadius, "traffic.emergency", false);
    if (!r.emergency.empty() && r.emMax <= Real{}) throw std::runtime_error("traffic.emergency.speed: must be positive");

    const Json& s = j["signals"];
    r.signals = !(s.type() == Json::Type::Bool && !s.boolean(true));
    r.greenS = number(s, "green", r.greenS, "traffic.signals", true);
    r.yellowS = number(s, "yellow", r.yellowS, "traffic.signals", false);
    r.allRedS = number(s, "allRed", r.allRedS, "traffic.signals", false);
    r.walkS = number(s, "walk", fxMin(r.walkS, r.greenS), "traffic.signals", false);
    r.timing.green = std::max<uint32_t>(1, ticksOf(r.greenS, tickRate));
    r.timing.yellow = ticksOf(r.yellowS, tickRate);
    r.timing.allRed = ticksOf(r.allRedS, tickRate);
    r.timing.walk = ticksOf(r.walkS, tickRate);
    const std::string off = s.getStr("offset", "random");
    if (off == "random") r.offsetMode = 0; else if (off == "wave") r.offsetMode = 1; else if (off == "none") r.offsetMode = 2;
    else throw std::runtime_error("traffic.signals.offset: 'random', 'wave' or 'none' (got '" + off + "')");
    if (const Json& lights = s["lights"]; lights.isObject()) {
        const char* names[3] = {"green", "yellow", "red"};
        for (int i = 0; i < 3; ++i) {
            const std::string id = lights.getStr(names[i]);
            if (id.empty()) throw std::runtime_error(std::string("traffic.signals.lights.") + names[i] + ": a prop type id");
            r.light[i] = typeOf(id, std::string("traffic.signals.lights.") + names[i]);
        }
    }
    r.placeLights = s.getBool("place", true);
    r.lightRadius = number(s, "radius", fxMax(r.despawn, r.spawnMax) + Real::fromInt(4), "traffic.signals", true);

    const Json& p = j["pedestrians"];
    r.walkTiles = p.getStr("walk");
    r.people = weighted(p["types"], "traffic.pedestrians.types");
    // (on spline roads the sidewalks come from the road network; tile maps name their sidewalk characters)
    if (!r.people.empty() && r.walkTiles.empty() && !(r.roadNetwork || r.roadTiles.empty()))
        throw std::runtime_error("traffic.pedestrians.walk: the map tile characters of sidewalk cells");
    r.maxPeople = integer(p, "max", r.people.empty() ? 0 : r.maxPeople, 0, 1024, "traffic.pedestrians");
    r.peopleOwner = uint8_t(integer(p, "owner", 0, 0, 255, "traffic.pedestrians"));
    r.peopleMin = number(p, "spawnMin", r.peopleMin, "traffic.pedestrians", false);
    r.peopleMax = number(p, "spawnMax", r.peopleMax, "traffic.pedestrians", true);
    r.peopleDespawn = number(p, "despawn", r.peopleDespawn, "traffic.pedestrians", true);
    r.peopleGrace = uint32_t((number(p, "grace", Real{}, "traffic.pedestrians", false) * Real::fromInt(int64_t(tickRate))).floorInt());
    if (r.peopleMax <= r.peopleMin || r.peopleDespawn < r.peopleMax) throw std::runtime_error("traffic.pedestrians: spawnMin < spawnMax <= despawn");
    Real rlo = Real::fromInt(r.routeMin), rhi = Real::fromInt(r.routeMax);
    range(p, "route", rlo, rhi, "traffic.pedestrians");
    r.routeMin = std::max(1, int(rlo.toInt())); r.routeMax = std::max(r.routeMin, int(rhi.toInt()));
    range(p, "pause", r.pauseMin, r.pauseMax, "traffic.pedestrians");
    r.side = number(p, "side", r.side, "traffic.pedestrians", false);
    if (r.side >= kHalf) throw std::runtime_error("traffic.pedestrians.side: below 0.5 cells");
    if (const Json& pn = p["panic"]; pn.isObject()) {
        r.panicRadius = number(pn, "radius", r.panicRadius, "traffic.pedestrians.panic", false);
        r.panicSeconds = number(pn, "seconds", r.panicSeconds, "traffic.pedestrians.panic", false);
        r.panicSpeed = number(pn, "speed", r.panicSpeed, "traffic.pedestrians.panic", true);
    }
    parseTrafficCity(j, r, ids, tickRate);
    parseTrafficPopulation(j, r, ids, tickRate);
    parseTrafficGangs(j, r, ids, tickRate);
    if (p.has("driver")) r.driverPerson = typeOf(p.getStr("driver"), "traffic.pedestrians.driver");
    return r;
}

TrafficStore* trafficStore(Simulation& sim) {
    TrafficData& T = trafficDataOf(sim.world());
 return trafficActive(T) ? sim.world().resource<TrafficStore>() : nullptr; }

void setupTraffic(Simulation& sim, GameCore& m, const Json& rulesJson, const Json& map) {
    sim.world().eraseResource<TrafficConfig>();
    auto data = std::make_shared<TrafficData>();
    TrafficData& T = *data;
    std::vector<std::string> ids;
    for (auto& t : m.rules().types) ids.push_back(t.id);
    const Json& mapBlock = map["traffic"];
    if (mapBlock.type() == Json::Type::Bool && !mapBlock.boolean(true)) return;   // this map has no traffic
    T.rules = parseTraffic(rulesJson["traffic"], ids, sim.tickRate());
    if (!trafficActive(T)) return;
    sim.world().setResource<TrafficConfig>(TrafficConfig{std::move(data), std::make_shared<TrafficScratch>()});   // shared: snapshots copy pointers
    T.coldTripCatchUp = world::readSimulationLod(rulesJson["simulationLod"]).enabled;
    const DrivingData* drv = drivingData(sim.world());
    std::vector<std::pair<std::string, const std::vector<TrafficWeighted>*>> fleets = {{"cars", &T.rules.cars}, {"buses", &T.rules.buses}, {"emergency", &T.rules.emergency}};
    for (auto& sv : T.rules.services) fleets.push_back({"services." + sv.id, &sv.types});
    for (auto& [name, list] : fleets) {
        if (list->empty()) continue;
        if (!drv || !drv->rules.enabled) throw std::runtime_error("traffic." + name + ": needs the 'driving' block (traffic cars are its vehicles)");
        for (auto& t : *list) {
            bool found = false;
            for (auto& v : drv->rules.vehicles) found = found || v.type == t.type;
            if (!found) throw std::runtime_error("traffic." + name + ".types: '" + ids[t.type] + "' is not in driving.vehicles");
        }
    }
    if (drv && drv->rules.enabled) T.mpc = drv->rules.metersPerCell;
    // service state (ServiceState.h): saved and hashed with the world
    sim.registerPersistentComponent<CustodyCar>("traffic.custody_car", 1);
    sim.registerPersistentComponent<InCustody>("traffic.in_custody", 1);
    sim.registerPersistentComponent<StandIn>("traffic.stand_in", 1);
    sim.registerPersistentComponent<ServicePassenger>("traffic.passenger", 1);
    sim.registerPersistentComponent<CarryCar>("traffic.carry_car", 1);
    sim.registerPersistentComponent<VehicleSignals>("traffic.vehicle_signals", 1);
    sim.registerPersistentComponent<VehicleDoor>("traffic.vehicle_door", 1);
    sim.registerPersistentComponent<ServiceHold>("traffic.service_hold", 1);
    sim.registerPersistentComponent<ServiceCrew>("traffic.service_crew", 1);
    sim.registerPersistentComponent<CrossingWait>("traffic.crossing_wait", 1);   // PedestrianVehicles.inc
    sim.registerPersistentComponent<CustodyPlayer>("traffic.custody_player", 1);   // on seat entities (ECS-only E1.4)
    sim.registerPersistentResource<ServiceLedger>("traffic.service_ledger", 2);   // v2: held players moved to CustodyPlayer
    T.noParking.clear();
    for (const Json& r : mapBlock["noParking"].items()) {   // map traffic.noParking: rectangles in cells
        if (!r.isArray() || r.size() != 4) throw std::runtime_error("traffic.noParking: expected [x0, z0, x1, z1] rectangles");
        T.noParking.push_back({r[0].fx(), r[1].fx(), r[2].fx(), r[3].fx()});
    }

    const MapGrid& g = m.state(sim).grid;
    const int w = g.w, h = g.h;
    std::vector<uint8_t> road(size_t(w) * size_t(h), 0), side(road.size(), 0);
    const Json& rn = map["roadNetwork"];
    const bool splines = rn.isObject() && rn["edges"].size() > 0 && (T.rules.roadNetwork || T.rules.roadTiles.empty());
    if (splines) {   // spline roads (TrafficRoads.cpp): curved pieces, junctions at the nodes
        const std::vector<RoadTypeDef> types = loadRoadTypes(rulesJson["roadTypes"]);
        const RoadNetwork roads = parseRoadNetwork(rn, types);
        const RoadGeometry geom = buildRoadGeometry(roads, types);
        std::vector<std::vector<Vec2>> decks;   // bridges / tunnels (docs/driving.md § Levels) join the roads at their mouths
        for (const Json& d : map["decks"].items()) {
            std::vector<Vec2> path;
            for (const Json& q : d["path"].items())
                if (q.isArray() && q.size() >= 2) path.push_back({q[0].fx(), q[1].fx()});
            if (path.size() >= 2) decks.push_back(std::move(path));
        }
        T.net = buildTrafficNetFromRoads(w, h, roads, types, geom, T.rules.net, side, decks);
        for (size_t i = 0; i < road.size(); ++i) road[i] = T.net.pieceAt[i] >= 0 || T.net.junctionAt[i] >= 0;
    } else {
        // masks from the map's tile characters
        if (T.rules.roadTiles.empty()) throw std::runtime_error("traffic: roads.network is on but the map has no roadNetwork");
        const Json& rows = map["tiles"]["rows"];
        if (!rows.isArray()) throw std::runtime_error("traffic: the map needs a tiles layer (tiles.rows) to find its roads");
        for (int z = 0; z < h && size_t(z) < rows.size(); ++z) {
            const std::string row = rows[size_t(z)].str();
            for (int x = 0; x < w && size_t(x) < row.size(); ++x) {
                if (T.rules.roadTiles.find(row[size_t(x)]) != std::string::npos) road[size_t(z * w + x)] = 1;
                else if (!T.rules.walkTiles.empty() && T.rules.walkTiles.find(row[size_t(x)]) != std::string::npos) side[size_t(z * w + x)] = 1;
            }
        }
        T.net = tl::buildTrafficNet(w, h, road, T.rules.net);
    }
    if (!T.rules.signals) for (auto& j : T.net.junctions) j.signal = false;
    // signal offsets: deterministic from the junction position (no RNG draw at setup)
    T.offset.assign(T.net.junctions.size(), 0);
    const uint32_t cyc = std::max<uint32_t>(T.rules.timing.cycle(), 1);
    for (size_t i = 0; i < T.net.junctions.size(); ++i) {
        const auto& jn = T.net.junctions[i];
        if (T.rules.offsetMode == 0) T.offset[i] = (uint32_t(jn.x0) * 73856093u ^ uint32_t(jn.z0) * 19349663u) % cyc;
        else if (T.rules.offsetMode == 1) T.offset[i] = uint32_t(((int64_t(jn.x0) + jn.z0) * sim.tickRate() / 2) % cyc);
    }
    // pedestrian graph: sidewalks + one crossing strip at each end of a piece that meets a junction
    T.walk = side;
    T.stripAt.assign(road.size(), -1);
    T.strips.clear();
    for (size_t pi = 0; pi < T.net.pieces.size(); ++pi) {
        const auto& p = T.net.pieces[pi];
        if (p.curved()) {
            // spline roads: the crossing lies where the road view paints the zebra, the first cell of the arm off a
            // junction of three or more arms; its cells are the arm's own road cells there, and it has to join the
            // sidewalks on both sides (4-neighbours walkable beyond the road), else it is left out
            for (int end = 0; end < 2; ++end) {
                const int J = p.junction[size_t(end)];
                if (J < 0 || T.net.junctions[size_t(J)].arms() < 3 || p.len < Real::fromInt(2)) continue;
                const int sd = tl::trafficSideOf(p, end);
                std::vector<int> cells;
                int x0 = w, z0 = h, x1 = -1, z1 = -1;
                for (auto& q : p.line) { x0 = std::min(x0, int(q.x.floorInt())); x1 = std::max(x1, int(q.x.floorInt())); z0 = std::min(z0, int(q.y.floorInt())); z1 = std::max(z1, int(q.y.floorInt())); }
                x0 = std::max(0, x0 - 4); z0 = std::max(0, z0 - 4); x1 = std::min(w - 1, x1 + 4); z1 = std::min(h - 1, z1 + 4);
                for (int z = z0; z <= z1; ++z)
                    for (int x = x0; x <= x1; ++x) {
                        const int cc = z * w + x;
                        if (T.net.pieceAt[size_t(cc)] != int(pi) || T.stripAt[size_t(cc)] >= 0) continue;
                        const Vec2 c{Real::fromInt(x) + kHalf, Real::fromInt(z) + kHalf};
                        const Real a = tl::trafficAlongOf(p, c), d = end == 0 ? a : p.len - a;
                        if (d >= Real{} && d < kUnit) cells.push_back(cc);
                    }
                if (cells.empty()) continue;
                // the two kerbs: walkable cells next to the strip on its two sides across the road
                bool lo = false, hi = false;
                for (int cc : cells) {
                    const int x = cc % w, z = cc / w;
                    const int nb[4][2] = {{x - 1, z}, {x + 1, z}, {x, z - 1}, {x, z + 1}};
                    for (auto& q : nb) {
                        if (q[0] < 0 || q[1] < 0 || q[0] >= w || q[1] >= h) continue;
                        const int nc = q[1] * w + q[0];
                        if (!side[size_t(nc)] || T.net.pieceAt[size_t(nc)] >= 0 || T.net.junctionAt[size_t(nc)] >= 0) continue;
                        const Real across = tl::trafficAcrossOf(p, Vec2{Real::fromInt(q[0]) + kHalf, Real::fromInt(q[1]) + kHalf});
                        (across < Real{} ? lo : hi) = true;
                    }
                }
                if (!lo || !hi) continue;
                const int id = int(T.strips.size());
                const uint8_t axis = uint8_t(sd == tl::kTrafficWest || sd == tl::kTrafficEast ? tl::TrafficAxis::X : tl::TrafficAxis::Z);
                T.strips.push_back({int32_t(pi), int32_t(J), axis});
                for (int cc : cells) { T.stripAt[size_t(cc)] = int32_t(id); T.walk[size_t(cc)] = 1; }
            }
            continue;
        }
        for (int end = 0; end < 2; ++end) {
            if (p.junction[size_t(end)] < 0 || p.length() < 2) continue;
            const int a = end == 0 ? p.along0 : p.along1;
            // a strip joins two sidewalks: the cells just outside the band on both sides must be walkable
            auto cellOf = [&](int across) { return p.axis == tl::TrafficAxis::X ? across * w + a : a * w + across; };
            const bool inside0 = p.across0 - 1 >= 0, inside1 = p.across1 + 1 < (p.axis == tl::TrafficAxis::X ? h : w);
            if (!inside0 || !inside1 || !side[size_t(cellOf(p.across0 - 1))] || !side[size_t(cellOf(p.across1 + 1))]) continue;
            const int id = int(T.strips.size());
            T.strips.push_back({int32_t(pi), int32_t(p.junction[size_t(end)]), uint8_t(p.axis)});
            for (int k = p.across0; k <= p.across1; ++k) { const int cc = cellOf(k); T.stripAt[size_t(cc)] = int32_t(id); T.walk[size_t(cc)] = 1; }
        }
    }
    for (size_t i = 0; i < side.size(); ++i) if (T.walk[i] && !g.passable(int(i % size_t(w)), int(i / size_t(w)), kLayerGround)) T.walk[i] = side[i] = 0;   // props, buildings
    T.side = std::move(side);
    // signalised junctions by bucket: light props exist only around the heroes
    T.bw = (w + 15) / 16; T.bh = (h + 15) / 16;
    T.jbucket.assign(size_t(T.bw) * size_t(T.bh), {});
    for (size_t i = 0; i < T.net.junctions.size(); ++i) {
        const auto& jn = T.net.junctions[i];
        if (jn.signal) T.jbucket[size_t(((jn.z0 + jn.z1) / 2 / 16) * T.bw + (jn.x0 + jn.x1) / 2 / 16)].push_back(int32_t(i));
    }
    // junctions with an island in the middle (a monument, a roundabout): traffic goes round it
    T.ring.assign(T.net.junctions.size(), {});
    // dead ends: toward an open end, or into a junction whose every other driven arm leads only into dead ends
    // (peeled from the leaves until nothing changes). Cars without an address never turn into them.
    T.deadEnd.assign(T.net.pieces.size() * 2, 0);
    for (bool changed = true; changed;) {
        changed = false;
        for (size_t pi = 0; pi < T.net.pieces.size(); ++pi)
            for (int end = 0; end < 2; ++end) {
                if (T.deadEnd[pi * 2 + size_t(end)] || T.net.pieces[pi].lanes <= 0) continue;
                const int J = T.net.pieces[pi].junction[size_t(end)];
                bool dead = J < 0;
                if (!dead) {
                    dead = true;
                    for (int q : T.net.junctions[size_t(J)].piece) {
                        if (q < 0 || q == int(pi) || T.net.pieces[size_t(q)].lanes <= 0) continue;
                        const auto& Q = T.net.pieces[size_t(q)];
                        const int far = Q.junction[0] == J ? 1 : 0;   // leaving J along q goes toward its other end
                        if (!T.deadEnd[size_t(q) * 2 + size_t(far)]) { dead = false; break; }
                    }
                }
                if (dead) { T.deadEnd[pi * 2 + size_t(end)] = 1; changed = true; }
            }
    }
    for (size_t i = 0; i < T.net.junctions.size() && !splines; ++i) {   // spline junctions have no box of cells to look into
        const auto& jn = T.net.junctions[i];
        int ix0 = INT32_MAX, iz0 = INT32_MAX, ix1 = -1, iz1 = -1;
        for (int z = jn.z0; z <= jn.z1; ++z)
            for (int x = jn.x0; x <= jn.x1; ++x)
                if (!road[size_t(z * w + x)]) { ix0 = std::min(ix0, x); ix1 = std::max(ix1, x); iz0 = std::min(iz0, z); iz1 = std::max(iz1, z); }
        if (ix1 < 0 || ix0 <= jn.x0 || iz0 <= jn.z0 || ix1 >= jn.x1 || iz1 >= jn.z1) continue;   // none, or not an island
        TrafficRing& r = T.ring[i];
        r.on = true;
        r.x0 = Real::fromRatio(jn.x0 + ix0, 2); r.x1 = Real::fromRatio(ix1 + 1 + jn.x1 + 1, 2);
        r.z0 = Real::fromRatio(jn.z0 + iz0, 2); r.z1 = Real::fromRatio(iz1 + 1 + jn.z1 + 1, 2);
    }
    // sidewalk islands: cells that can reach each other on foot share a number (a goal on another island is known at once)
    T.island.assign(T.walk.size(), -1);
    {
        int32_t next = 0;
        std::vector<int32_t> stack;
        for (size_t i = 0; i < T.walk.size(); ++i) {
            if (!T.walk[i] || T.island[i] >= 0) continue;
            T.island[i] = next; stack.assign(1, int32_t(i));
            while (!stack.empty()) {
                const int c = stack.back(); stack.pop_back();
                const int cx = c % w, cz = c / w;
                const int nx[4] = {cx - 1, cx + 1, cx, cx}, nz[4] = {cz, cz, cz - 1, cz + 1};
                for (int d = 0; d < 4; ++d) {
                    if (nx[d] < 0 || nz[d] < 0 || nx[d] >= w || nz[d] >= h) continue;
                    const int ni = nz[d] * w + nx[d];
                    if (T.walk[size_t(ni)] && T.island[size_t(ni)] < 0) { T.island[size_t(ni)] = next; stack.push_back(ni); }
                }
            }
            ++next;
        }
        std::vector<int32_t> size(size_t(next), 0);
        for (int32_t v : T.island) if (v >= 0) size[size_t(v)]++;
        T.mainIsland = -1;
        for (int32_t v = 0; v < next; ++v) if (T.mainIsland < 0 || size[size_t(v)] > size[size_t(T.mainIsland)]) T.mainIsland = v;   // the city's sidewalks (ties: the first)
    }
    trFindStops(sim);
    trSetupLines(T);
    trSetupCity(sim);
    trSetupPopulation(sim, map);
    sim.world().setResource<TrafficStore>();
}

// Bus stops: map objects of the stop types (shelters, signs) within 3 cells of a driven road. The bus calls on the
// side of the road the object stands on.
void trFindStops(Simulation& sim) {
    TrafficData& T = trafficDataOf(sim.world());
    T.stops.clear();
    if (T.rules.buses.empty()) return;
    World& w = sim.world();
    struct Found { uint32_t index; Vec2 p; };
    std::vector<Found> found;
    w.each<Unit, Transform>([&](Entity e, Unit& u, Transform& t) {
        if (std::binary_search(T.rules.stopTypes.begin(), T.rules.stopTypes.end(), u.type)) found.push_back({e.index, v2(t.pos)});
    });
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.index < b.index; });
    for (auto& f : found) {
        const int cx = int(f.p.x.floorInt()), cz = int(f.p.y.floorInt());
        int piece = -1;
        for (int r = 0; r <= 3 && piece < 0; ++r)
            for (int dz = -r; dz <= r && piece < 0; ++dz)
                for (int dx = -r; dx <= r; ++dx) {
                    const int x = cx + dx, z = cz + dz;
                    if (x < 0 || z < 0 || x >= T.net.w || z >= T.net.h) continue;
                    const int pi = T.net.pieceAt[size_t(z * T.net.w + x)];
                    if (pi >= 0 && T.net.pieces[size_t(pi)].lanes > 0 && T.net.pieces[size_t(pi)].length() >= 5) { piece = pi; break; }
                }
        if (piece < 0) continue;
        const auto& P = T.net.pieces[size_t(piece)];
        const bool high = tl::trafficAcrossOf(P, f.p) >= P.centre();
        TrafficBusStop s;
        s.piece = piece;
        s.dir = int8_t((tl::trafficLaneAcross(T.net, P, 1, 0) >= P.centre()) == high ? 1 : -1);
        s.along = fxClamp(tl::trafficAlongOf(P, f.p), Real::fromInt(P.along0 + 2), Real::fromInt(P.along1 - 1));
        s.kerb = f.p;
        T.stops.push_back(s);
    }
    if (T.rules.autoStops > 0)
        for (size_t pi = 0; pi < T.net.pieces.size(); pi += size_t(T.rules.autoStops)) {
            const auto& P = T.net.pieces[pi];
            if (P.lanes <= 0 || P.length() < 8) continue;
            for (int dir = -1; dir <= 1; dir += 2) {
                TrafficBusStop s;
                s.piece = int32_t(pi); s.dir = int8_t(dir);
                s.along = Real::fromRatio(P.along0 + P.along1 + 1, 2);
                const Real sign = tl::trafficLaneAcross(T.net, P, dir, 0) >= P.centre() ? kUnit : -kUnit;
                s.kerb = tl::trafficDetail::at(P, s.along, P.centre() + sign * (Real::fromInt(P.width()) / 2 + kHalf));
                T.stops.push_back(s);
            }
        }
    std::stable_sort(T.stops.begin(), T.stops.end(), [](const TrafficBusStop& a, const TrafficBusStop& b) { return a.piece != b.piece ? a.piece < b.piece : a.along < b.along; });
    // two stops within three cells on the same side are one (a shelter next to an automatic stop: the bus would call
    // at each in turn and never leave); the one placed first stays
    std::vector<TrafficBusStop> kept;
    for (auto& s : T.stops) {
        bool twin = false;
        for (auto& k : kept) twin = twin || (k.piece == s.piece && k.dir == s.dir && fxAbs(k.along - s.along) < Real::fromInt(3));
        if (!twin) kept.push_back(s);
    }
    T.stops = std::move(kept);
}

// ================================================================= queries

tl::TrafficLight trafficLight(Simulation& sim, int j, tl::TrafficAxis axis) {
    TrafficData& T = trafficDataOf(sim.world());
    if (j < 0 || size_t(j) >= T.net.junctions.size() || !T.net.junctions[size_t(j)].signal) return tl::TrafficLight::Green;
    return tl::trafficLight(T.rules.timing, T.offset[size_t(j)], sim.tick(), axis);
}

int trafficJunctionAt(const TrafficData& T, Real x, Real z) {
    const int cx = int(x.floorInt()), cz = int(z.floorInt());
    int best = -1; int64_t bd = 0;
    for (size_t i = 0; i < T.net.junctions.size(); ++i) {
        const auto& jn = T.net.junctions[i];
        const int dx = cx < jn.x0 ? jn.x0 - cx : cx > jn.x1 ? cx - jn.x1 : 0, dz = cz < jn.z0 ? jn.z0 - cz : cz > jn.z1 ? cz - jn.z1 : 0;
        const int64_t d = int64_t(dx) * dx + int64_t(dz) * dz;
        if (d > 9) continue;
        if (best < 0 || d < bd) { best = int(i); bd = d; }
    }
    return best;
}

// Is the lane a car takes out of the junction at route point `i` held up just past the box: a car (driven or
// parked, not this one) standing or crawling within its own length plus one cell of the first lane point after the
// turn, in that lane (not the kerb lane beside it)?
bool trExitBlocked(Simulation& sim, GameCore&, const TrafficCar& c, size_t i, Real halfLen) {
    size_t n = i + 1;
    while (n < c.route.size() && c.route[n].turn) ++n;
    if (n + 1 >= c.route.size()) return false;
    const Vec2 e = c.route[n].p, dir = tl::trafficDetail::normalised(c.route[n + 1].p - e);
    if (dir.lengthSq() <= Real{}) return false;
    World& w = sim.world();
    const DrivingData* drv = drivingData(sim.world());
    if (!drv || !drv->rules.enabled) return false;
    for (const Entity oe : vehicles::vehicleEntities(w)) {
        const auto& o = *vehicles::driveOf(w, oe);
        if (oe == c.e) continue;
        auto* u = w.tryGet<Unit>(oe);
        if (!u || u->hp <= Real{} || (u->flags & kUnitOffMap)) continue;
        const Vec2 rel = v2(w.get<Transform>(oe).pos) - e;
        const Real ahead = rel.dot(dir), side = tl::trafficDetail::cross(dir, rel);
        if (ahead < -kHalf || ahead > halfLen * 2 + kUnit || fxAbs(side) > Real::fromRatio(2, 5)) continue;
        if (fxAbs(tl::vehicleForwardSpeed(o.controller)) < Real::fromInt(1)) return true;
    }
    return false;
}

bool trStripAtEnd(const TrafficData& T, const tl::TrafficPiece& p, int end) {
    if (p.curved()) {   // spline roads: a strip of this piece next to that junction
        const int J = p.junction[size_t(end)];
        for (auto& st : T.strips) if (st.junction == J && size_t(st.piece) < T.net.pieces.size() && &T.net.pieces[size_t(st.piece)] == &p) return true;
        return false;
    }
    const int a = end == 0 ? p.along0 : p.along1;
    const int cell = p.axis == tl::TrafficAxis::X ? p.across0 * T.net.w + a : a * T.net.w + p.across0;
    return trafficStripAt(T, cell) >= 0;
}

bool trafficOnRoad(const TrafficData& T, Vec2 p) {
    const int x = int(p.x.floorInt()), z = int(p.y.floorInt());
    if (x < 0 || z < 0 || x >= T.net.w || z >= T.net.h) return false;
    const size_t i = size_t(z * T.net.w + x);
    return T.net.pieceAt[i] >= 0 || T.net.junctionAt[i] >= 0;
}

bool trafficWalkAllowed(Simulation& sim, int strip) {
    TrafficData& T = trafficDataOf(sim.world());
    if (strip < 0 || size_t(strip) >= T.strips.size()) return true;
    const TrafficStrip& s = T.strips[size_t(strip)];
    if (!T.net.junctions[size_t(s.junction)].signal) return true;
    // no new start in the last moments of the window: the walker would reach the road after it closed
    return tl::trafficWalk(T.rules.timing, T.offset[size_t(s.junction)], sim.tick(), tl::TrafficAxis(s.axis), sim.tickRate() * 3 / 2);
}

bool trafficAiInput(Simulation& sim, Entity vehicle, tl::VehicleInput& out) {
    auto* st = trafficStore(sim);
    if (!st) return false;
    const TrafficCar* c = sim.world().tryGetConst<TrafficCar>(vehicle);
    if (!c) return false;
    out = c->input;
    return true;
}

uint16_t trPick(Simulation& sim, const std::vector<TrafficWeighted>& list) {
    int total = 0;
    for (auto& t : list) total += t.weight;
    if (total <= 0) return UINT16_MAX;
    int r = int(sim.rng().below(uint32_t(total)));
    for (auto& t : list) { if (r < t.weight) return t.type; r -= t.weight; }
    return list.back().type;
}

bool trIsPersonType(const TrafficData& T, uint16_t t) {
    for (auto& p : T.rules.people) if (p.type == t) return true;
    for (auto& p : T.rules.population.types) if (p.type == t) return true;
    return false;
}

void trafficScaleLimits(TrafficData& T, int percent) {
    if (!T.base) { T.base = true; T.baseLimits[0] = T.rules.maxCars; T.baseLimits[1] = T.rules.maxPeople; T.baseLimits[2] = T.rules.population.live; T.baseLimits[3] = T.rules.population.parked; }
    percent = std::clamp(percent, 100, 5000);
    auto scaled = [&](int v) { return int(int64_t(v) * percent / 100); };
    T.rules.maxCars = scaled(T.baseLimits[0]); T.rules.maxPeople = scaled(T.baseLimits[1]);
    T.rules.population.live = scaled(T.baseLimits[2]); T.rules.population.parked = scaled(T.baseLimits[3]);
}

void trFocus(Simulation& sim, GameCore&, std::vector<Vec2>& out) {
    out.clear();
    const DirectControlRules* td = directControlRules(sim.world());
    auto* ts = td ? directControlStore(sim) : nullptr;
    if (!ts) return;
    World& w = sim.world();
    for (auto& p : allSides<DirectControlPilot>(w)) if (p.hero.valid() && w.alive(p.hero)) out.push_back(v2(w.get<Transform>(p.hero).pos));
}

namespace {
Real nearestSq(const std::vector<Vec2>& foci, Vec2 p) {
    Real best = Real::fromInt(1 << 20);
    for (auto& f : foci) best = fxMin(best, (f - p).lengthSq());
    return best;
}
} // namespace

// ================================================================= hash / save

void hashTraffic(Simulation& sim, Hasher& h) {
    auto* st = trafficStore(sim);
    if (!st) return;
    const World& cw = sim.world();
    const auto cars = gatherByIndex<TrafficCar>(cw);
    const auto people = gatherByIndex<TrafficPerson>(cw);
    h.u32(uint32_t(cars.size()));
    for (auto& c : cars) {
        h.u64(c.e.packed()); h.u32(c.kind); h.i32(c.lastStop); h.u32(c.dwellUntil); h.i32(c.line); h.u32(c.lineLeg);
        h.i32(c.service); h.i32(c.citizen); h.u32(c.task); h.u32(c.call); h.u32(c.taskUntil); h.i32(c.destPiece); h.i32(c.homePiece); h.fx(c.destAlong); h.fx(c.homeAlong);
        h.u32(uint32_t(c.crew.size()));
        for (Entity cm : c.crew) h.u64(cm.packed());
        h.u32(c.wp); h.i32(c.tailPiece); h.i32(c.tailDir); h.u32(c.tailLane); h.fx(c.cruise);
        h.u32(c.stopped); h.u64(c.blocker.packed()); h.u64(c.ignore.packed()); h.u32(c.ignoreUntil); h.u32(c.reverseUntil); h.u32(c.lostSince); h.fx(c.anchor.x); h.fx(c.anchor.y); h.u32(c.anchorTick);
        h.u32(uint32_t(c.route.size()));
        for (auto& p : c.route) { h.fx(p.p.x); h.fx(p.p.y); h.i32(p.junction); h.u32(uint32_t(p.axis) | uint32_t(p.turn) << 8); }
    }
    h.u32(uint32_t(people.size()));
    for (auto& p : people) {
        h.u64(p.e.packed()); h.u32(uint32_t(p.state) | uint32_t(p.panic) << 8); h.u32(p.idx); h.u32(p.legEnd); h.u32(p.until); h.u32(p.moved);
        h.i32(p.citizen); h.i32(p.goal);
        h.fx(p.side); h.fx(p.hp); h.v3(p.lastPos); h.u32(p.legPt); h.u32(uint32_t(p.leg.size()));
        for (const Vec3& q : p.leg) h.v3(q);
        h.u32(uint32_t(p.path.size()));
        for (int32_t c : p.path) h.i32(c);
    }
    h.u32(uint32_t(st->lights.size()));
    for (auto& l : st->lights) { h.u64(l.e.packed()); h.i32(l.junction); h.u32(uint32_t(l.axis) | uint32_t(l.shown) << 8); }
    h.u32(uint32_t(st->incidents.size()));
    for (auto& i : st->incidents) {
        h.u32(i.id); h.u32(uint32_t(i.kind) | uint32_t(i.state) << 8); h.fx(i.pos.x); h.fx(i.pos.y); h.u64(i.subject.packed()); h.u64(i.offender.packed());
        h.u32(i.born); h.u32(i.assigned); h.u64(i.responder.packed()); h.u32(i.victim); h.u32(i.fatal); h.i32(i.citizen);
    }
    h.u32(uint32_t(st->patients.size()));
    for (auto& q : st->patients) { h.u32(q.type); h.fx(q.at.x); h.fx(q.at.y); h.u32(q.release); h.i32(q.citizen); }
    h.u32(uint32_t(st->citizens.size())); h.u32(st->citizenCursor);
    for (auto& c : st->citizens) if (c.held || c.off || c.journey) { h.u32(c.held); h.u32(c.off); h.u32(c.journey); }
    {
        const TrafficGang& g = st->gang;
        h.u32(g.state); h.i32(g.leader); h.i32(g.target); h.i32(g.loot); h.u64(g.car.packed()); h.u32(g.until); h.u32(g.call); h.u32(g.held);
        h.u32(uint32_t(g.members.size())); for (int32_t cm : g.members) h.i32(cm);
        h.u32(uint32_t(g.crew.size())); for (Entity cm : g.crew) h.u64(cm.packed());
        h.u32(uint32_t(st->exempt.size())); for (Entity cm : st->exempt) h.u64(cm.packed());
        h.u32(st->nextGang); h.u64(uint64_t(st->gangLoot)); h.u32(st->gangRobberies); h.u32(st->gangCaught);
    }
    for (auto& c : st->citizens) {
        h.u32(uint32_t(c.type) | uint32_t(c.shift) << 16 | uint32_t(c.state) << 24); h.i32(c.home); h.i32(c.work); h.u64(c.e.packed());
        h.fx(c.from.x); h.fx(c.from.y); h.u32(c.left); h.u32(c.eta);
        h.u32(uint32_t(c.commute) | uint32_t(c.leg) << 8 | uint32_t(c.carType) << 16); h.u64(c.car.packed()); h.i32(c.stopA); h.i32(c.stopB); h.i32(c.line); h.i32(c.school); h.u32(c.via);
    }
    h.u32(uint32_t(st->blows.size()));
    for (auto& b : st->blows) { h.u64(b.e.packed()); h.fx(b.damage); h.u32(b.tick); }
    h.u32(uint32_t(st->happened.size()));
    for (auto& e : st->happened) { h.u32(uint32_t(e.type) | uint32_t(e.unitType) << 16); h.v3(e.pos); h.u64(e.a.packed()); h.u64(e.b.packed()); h.fx(e.blow); }
    h.u32(st->nextIncident); h.u32(st->towed);
    const auto used = entitiesByIndex<TrafficUsedCar>(cw);
    h.u32(uint32_t(used.size()));
    for (Entity e : used) { h.u64(e.packed()); h.u32(cw.tryGetConst<TrafficUsedCar>(e)->since); }
    h.u32(uint32_t(st->gone.size()));
    for (auto& c : st->gone) { h.u64(c.e.packed()); h.u32(c.call); h.u32(uint32_t(c.crew.size())); for (Entity cm : c.crew) h.u64(cm.packed()); }
    h.u32(uint32_t(st->lit.size()));
    for (int32_t j : st->lit) h.i32(j);
    h.u32(uint32_t(st->placed)); h.u32(st->nextAdopt); h.u32(st->nextEmergency);
}

void io(Archive& a, TrafficWaypoint& p) { a(p.p.x, p.p.y, p.junction, p.axis, p.turn); }
void io(Archive& a, TrafficCar& c) {
    a(c.service, c.task, c.call, c.taskUntil, c.destPiece, c.homePiece, c.destAlong, c.homeAlong, c.crew, c.citizen, c.line, c.lineLeg);
    a(c.e, c.kind, c.lastStop, c.dwellUntil, c.route, c.wp, c.tailPiece, c.tailDir, c.tailLane, c.cruise, c.stopped, c.blocker, c.ignore, c.ignoreUntil, c.reverseUntil, c.lostSince, c.anchor.x, c.anchor.y, c.anchorTick);
}
void io(Archive& a, TrafficPerson& p) { a(p.e, p.state, p.path, p.idx, p.legEnd, p.leg, p.legPt, p.until, p.moved, p.side, p.hp, p.lastPos, p.panic, p.citizen, p.goal); }
void io(Archive& a, TrafficCitizen& c) { a(c.type, c.home, c.work, c.shift, c.state, c.e, c.from.x, c.from.y, c.left, c.eta, c.commute, c.leg, c.carType, c.car, c.stopA, c.stopB, c.line, c.school, c.via, c.held, c.off, c.journey); }
void io(Archive& a, TrafficIncident& i) { a(i.id, i.kind, i.state, i.pos.x, i.pos.y, i.subject, i.offender, i.born, i.assigned, i.responder, i.victim, i.fatal, i.citizen); }
void io(Archive& a, TrafficPatient& q) { a(q.type, q.at.x, q.at.y, q.release, q.citizen); }
void io(Archive& a, TrafficBlow& b) { a(b.e, b.damage, b.tick); }
void io(Archive& a, TrafficEvent& e) { a(e.type, e.unitType, e.pos, e.a, e.b, e.blow); }
void io(Archive& a, TrafficLightProp& l) { a(l.e, l.junction, l.axis, l.shown); }

void ioTraffic(Simulation& sim, Archive& a) {
    auto* st = trafficStore(sim);
    if (!st) return;
    // cars, people and used cars are components (ECS-only E2.5); the stream keeps the former sorted lists
    World& w = sim.world();
    auto cars = gatherByIndex<TrafficCar>(w);
    auto people = gatherByIndex<TrafficPerson>(w);
    a(cars, people, st->lights, st->lit, st->placed, st->nextAdopt, st->nextEmergency);
    {
        const auto list = entitiesByIndex<TrafficUsedCar>(w);
        uint32_t n = a.count(uint32_t(list.size()), 12);
        std::vector<std::pair<Entity, uint32_t>> used;
        if (a.writing()) for (Entity e : list) used.push_back({e, w.tryGetConst<TrafficUsedCar>(e)->since});
        else used.resize(n);
        for (auto& [e, since] : used) { if (!a.ok()) return; a(e, since); }
        if (!a.writing() && a.ok()) {
            for (Entity e : list) w.remove<TrafficUsedCar>(e);
            for (size_t i = 0; i < used.size(); ++i) {
                if (!w.alive(used[i].first) || (i && used[i - 1].first.index >= used[i].first.index)) { a.fail(); return; }
                w.add<TrafficUsedCar>(used[i].first, TrafficUsedCar{used[i].second});
            }
        }
    }
    a(st->incidents, st->nextIncident, st->towed, st->patients, st->happened, st->blows, st->citizens, st->citizenCursor, st->gone);
    if (!a.writing() && a.ok() && (!scatterByIndex(w, std::move(cars)) || !scatterByIndex(w, std::move(people)))) { a.fail(); return; }
    {
        TrafficGang& g = st->gang;
        a(g.state, g.leader, g.target, g.loot, g.members, g.car, g.crew, g.until, g.call, g.held, st->exempt, st->nextGang, st->gangLoot, st->gangRobberies, st->gangCaught);
    }
    if (!a.writing()) for (TrafficCar& c : byIndex<TrafficCar>(w)) c.input = {};
}

// ================================================================= per tick

void tickTraffic(Simulation& sim, GameCore& m) {
    auto* st = trafficStore(sim);
    if (!st) return;
    custodyGuard(sim);   // ServiceCustody.h
    std::vector<Vec2> foci;
    trFocus(sim, m, foci);
    if (!st->placed || sim.tick() % 10 == 0) trSyncLights(sim, m, *st, foci);
    trUpdateLights(sim, *st);
    if (!st->placed) trPopulate(sim, *st);
    trIncidents(sim, m, *st);
    trCars(sim, m, *st, foci);
    trPopulation(sim, m, *st, foci);
    trGangs(sim, m, *st, foci);
    trPeople(sim, m, *st, foci);
    st->happened.clear();
    st->placed = true;
}

// The death system, before a unit leaves the world: a traffic car's record goes with its component, so it is kept
// until the next traffic tick drops its call there (its crew, the incident it answered).
void trafficUnitDied(Simulation& sim, Entity e) {
    auto* st = trafficStore(sim);
    if (!st) return;
    if (const TrafficCar* c = sim.world().tryGetConst<TrafficCar>(e)) st->gone.push_back(*c);
}

void tickTrafficCollect(Simulation& sim) {
    auto* st = trafficStore(sim);
    if (!st) return;
    st->blows.erase(std::remove_if(st->blows.begin(), st->blows.end(), [&](const TrafficBlow& b) { return b.tick + 3 < sim.tick(); }), st->blows.end());
    for (const SimEvent& ev : sim.events()) {
        const uint16_t cue = weaponCueEventType(ev.type, ev.flags);
        if (cue != kEvAttack && ev.type != kEvHit && ev.type != kEvDied) continue;
        Real blow{};
        if (ev.type == kEvHit && st->blows.size() < 1024) st->blows.push_back({ev.a, fromQ16(ev.value), sim.tick()});
        if (ev.type == kEvDied) for (auto& b : st->blows) if (b.e == ev.a) blow = fxMax(blow, b.damage);
        if (st->happened.size() < 4096) st->happened.push_back({cue, ev.type == kEvDied ? uint16_t(ev.value) : uint16_t(0), ev.pos, ev.a, ev.b, blow});
    }
}

// ----------------------------------------------------------------- lights

// Light props exist only at the junctions within signals.radius of a hero (the signal phases themselves are a pure
// function of the tick, so nothing is lost while a junction has no props): a city of any size costs the same.
void trSyncLights(Simulation& sim, GameCore& m, TrafficStore& st, const std::vector<Vec2>& foci) {
    TrafficData& T = trafficDataOf(sim.world());
    if (!T.rules.placeLights || T.rules.light[0] == UINT16_MAX || foci.empty()) return;
    World& w = sim.world();
    const Real R = T.rules.lightRadius, out = R + Real::fromInt(4);
    // too far from every hero: remove (with some slack, so a hero pacing at the edge does not churn them)
    for (size_t i = 0; i < st.lit.size();) {
        if (nearestSq(foci, T.net.junctions[size_t(st.lit[i])].centre()) <= out * out) { ++i; continue; }
        const int32_t j = st.lit[i];
        for (size_t k = 0; k < st.lights.size();) {
            if (st.lights[k].junction != j) { ++k; continue; }
            silentRemove(sim, st.lights[k].e);
            st.lights.erase(st.lights.begin() + long(k));
        }
        st.lit.erase(st.lit.begin() + long(i));
    }
    for (const Vec2& f : foci) {
        const int bx0 = std::max(0, int((f.x - R).floorInt()) / 16), bx1 = std::min(T.bw - 1, int((f.x + R).floorInt()) / 16);
        const int bz0 = std::max(0, int((f.y - R).floorInt()) / 16), bz1 = std::min(T.bh - 1, int((f.y + R).floorInt()) / 16);
        for (int bz = bz0; bz <= bz1; ++bz)
            for (int bx = bx0; bx <= bx1; ++bx)
                for (int32_t j : T.jbucket[size_t(bz * T.bw + bx)]) {
                    if ((T.net.junctions[size_t(j)].centre() - f).lengthSq() > R * R) continue;
                    auto it = std::lower_bound(st.lit.begin(), st.lit.end(), j);
                    if (it != st.lit.end() && *it == j) continue;
                    st.lit.insert(it, j);
                    trPlaceLightsAt(sim, m, st, j);
                }
    }
    (void)w;
}

void trPlaceLightsAt(Simulation& sim, GameCore& m, TrafficStore& st, int junction) {
    TrafficData& T = trafficDataOf(sim.world());
    const size_t ji = size_t(junction);
    {
        const auto& jn = T.net.junctions[ji];
        for (int sd = 0; sd < 4; ++sd) {
            const int pi = jn.piece[size_t(sd)];
            if (pi < 0 || T.net.pieces[size_t(pi)].lanes <= 0) continue;
            const auto& p = T.net.pieces[size_t(pi)];
            const int out = tl::trafficExitDirAt(T.net, int(ji), sd), in = -out;   // traffic of this arm drives `in` into the box
            if (tl::trafficLanes(p, in) <= 0) continue;                    // a one-way arm leaving the box
            const Real edge = tl::trafficPieceEnd(p, in);                 // stop line
            // the curb on the right of the incoming traffic, just outside the band, a little before the stop line
            const Real laneOuter = tl::trafficLaneAcross(T.net, p, in, 0) - p.centre();
            const Real sign = laneOuter >= Real{} ? kUnit : -kUnit;
            const Real across = p.centre() + sign * (Real::fromInt(p.width()) / 2 + Real::fromRatio(3, 10));
            const Real back = trStripAtEnd(T, p, in > 0 ? 1 : 0) ? Real::fromRatio(13, 10) : Real::fromRatio(3, 10);   // before the crossing
            const Real along = edge - Real::fromInt(in) * back;
            const Vec2 pos = tl::trafficDetail::at(p, along, across);
            const Entity e = m.spawn(sim, T.rules.light[0], 0, v3(pos));
            if (!e.valid()) continue;
            const Vec2 face = tl::trafficDir(p, along, out);              // looks at the incoming traffic
            sim.world().get<Unit>(e).facing = v3(face);
            st.lights.push_back({e, int32_t(ji), uint8_t(tl::trafficApproachAxis(p, in > 0 ? 1 : 0)), 255});
        }
    }
}

void trUpdateLights(Simulation& sim, TrafficStore& st) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    for (auto& l : st.lights) {
        if (!w.alive(l.e) || w.get<Unit>(l.e).hp <= Real{}) continue;
        const uint8_t s = uint8_t(trafficLight(sim, l.junction, tl::TrafficAxis(l.axis)));
        if (s == l.shown) continue;
        l.shown = s;
        if (T.rules.light[s] != UINT16_MAX) showType(sim, l.e, T.rules.light[s]);
    }
}

// ----------------------------------------------------------------- cars

void trExtendRoute(Simulation& sim, GameCore&, TrafficCar& c) {
    TrafficData& T = trafficDataOf(sim.world());
    // how tight a turn this car can follow at turning speed (with a margin for its slow steering rack)
    Real needR{};
    if (const DrivingData* drv = drivingData(sim.world()); drv && sim.world().alive(c.e) && sim.world().has<Unit>(c.e)) {
        const uint16_t ty = sim.world().get<Unit>(c.e).type;
        for (auto& t : drv->rules.vehicles)
            if (t.type == ty) {
                const Axles ax = axlesOf(&t, T.mpc);
                if (ax.base > Real{}) {
                    const Real ts = t.length / 2 > Real::fromRatio(4, 5) ? fxMin(T.rules.turnSpeed, Real::fromRatio(5, 2)) : T.rules.turnSpeed;
                    needR = minTurnRadius(ax, ts) * Real::fromRatio(5, 4);
                }
                break;
            }
    }
    for (int guard = 0; guard < 4 && c.route.size() < size_t(c.wp) + 6; ++guard) {
        if (c.tailPiece < 0 || size_t(c.tailPiece) >= T.net.pieces.size()) return;
        const auto& P = T.net.pieces[size_t(c.tailPiece)];
        const int s = c.tailDir, k = c.tailLane;
        const Vec2 E = c.route.empty() ? tl::trafficLanePoint(T.net, P, s, k, tl::trafficPieceEnd(P, s)) : c.route.back().p;
        const int J = P.junction[s > 0 ? 1 : 0];
        std::vector<Vec2> pts;
        int Q = c.tailPiece, s2 = -s;
        if (J < 0) {   // dead end / map edge: turn around on the road
            const int k2 = std::min(k, std::max(P.lanes - 1, 0));
            const Real back = fxMin(Real::fromInt(2), tl::trafficPieceLength(P));
            const Vec2 X = tl::trafficLanePoint(T.net, P, s2, k2, tl::trafficPieceEnd(P, s) - Real::fromInt(s) * back);
            const Vec2 C = (E + X) * kHalf + tl::trafficDir(P, tl::trafficPieceEnd(P, s), s) * Real::fromRatio(1, 2);
            tl::trafficCurve(E, C, X, 5, pts);
            for (auto& q : pts) c.route.push_back({q, -1, 0, 1});
            c.tailDir = int8_t(s2); c.tailLane = uint8_t(k2);
            const auto& PP = T.net.pieces[size_t(Q)];
            const int jEnd = PP.junction[s2 > 0 ? 1 : 0];
            for (const Vec2& q : tl::trafficLaneCurve(T.net, PP, s2, k2, tl::trafficPieceEnd(P, s) - Real::fromInt(s) * back)) c.route.push_back({q, -1, 0, 0});
            c.route.push_back({tl::trafficLanePoint(T.net, PP, s2, k2, tl::trafficPieceEnd(PP, s2)), int32_t(jEnd), uint8_t(tl::trafficApproachAxis(PP, s2 > 0 ? 1 : 0)), 0});
            continue;
        }
        const auto& jn = T.net.junctions[size_t(J)];
        const int inSide = tl::trafficSideOf(P, s > 0 ? 1 : 0);
        int total = 0, cand[4] = {-1, -1, -1, -1}, wgt[4] = {0, 0, 0, 0};
        for (int sd = 0; sd < 4; ++sd) {
            const int q = jn.piece[size_t(sd)];
            if (sd == inSide || q < 0 || T.net.pieces[size_t(q)].lanes <= 0) continue;
            if (tl::trafficLanes(T.net.pieces[size_t(q)], tl::trafficExitDirAt(T.net, J, sd)) <= 0) continue;   // one-way, the other way
            cand[sd] = q;
            wgt[sd] = (sd ^ 1) == inSide ? T.rules.straight : T.rules.turn;   // the opposite side: straight on
            total += wgt[sd];
        }
        int exitSide = inSide;
        if (c.destPiece >= 0 && (c.task == kTaskGoing || c.task == kTaskHome || c.task == kTaskTrip || c.task == 250 || c.task == kTaskGang)) {   // on call, a citizen's trip: the way to the address
            exitSide = trExitToward(T, J, inSide, c.tailPiece, c.destPiece); if(c.kind==kTrafficEmergency && T.rules.wideRoads(sim.world().get<Unit>(c.e).type))exitSide=lib::mechanics::trafficWideExit(T.net,J,inSide,c.tailPiece,c.destPiece,exitSide);
        } else if (c.kind == kTrafficBus && c.line >= 0 && size_t(c.line) < T.lines.size()) {   // the line: on to its next point
            const auto& via = T.lines[size_t(c.line)].via;
            for (size_t n = 0; n < via.size() && via[c.lineLeg % via.size()] == c.tailPiece; ++n) c.lineLeg = uint16_t((c.lineLeg + 1) % via.size());
            exitSide = trExitToward(T, J, inSide, c.tailPiece, via[c.lineLeg % via.size()]);
        } else if (total > 0) {
            // nobody drives into a dead end without business there (unless every way on is one)
            int liveTotal = 0;
            int liveW[4] = {0, 0, 0, 0};
            for (int sd = 0; sd < 4; ++sd) {
                if (cand[sd] < 0) continue;
                const int toward = tl::trafficExitDirAt(T.net, J, sd) > 0 ? 1 : 0;
                if (!T.deadEnd.empty() && T.deadEnd[size_t(cand[sd]) * 2 + size_t(toward)]) continue;
                liveW[sd] = wgt[sd]; liveTotal += wgt[sd];
            }
            const int* w = liveTotal > 0 ? liveW : wgt;
            int r = int(sim.rng().below(uint32_t(liveTotal > 0 ? liveTotal : total)));
            for (int sd = 0; sd < 4; ++sd) { if (cand[sd] < 0 || w[sd] <= 0) continue; if (r < w[sd]) { exitSide = sd; break; } r -= w[sd]; }
        }
        Q = exitSide == inSide ? c.tailPiece : cand[exitSide];
        const auto& QP = T.net.pieces[size_t(Q)];
        s2 = tl::trafficExitDirAt(T.net, J, exitSide);
        const int k2 = std::max(0, std::min(k, tl::trafficLanes(QP, s2) - 1));
        const Vec2 X = tl::trafficLanePoint(T.net, QP, s2, k2, tl::trafficPieceStart(QP, s2));
        if (const TrafficRing& rg = T.ring[size_t(J)]; rg.on) {   // round the island, keeping it on the driver's side
            // corners in driving order (right-hand traffic: SE, NE, NW, SW on a map with z down the screen)
            const Vec2 rh[4] = {{rg.x1, rg.z1}, {rg.x1, rg.z0}, {rg.x0, rg.z0}, {rg.x0, rg.z1}};
            const Vec2 lh[4] = {{rg.x0, rg.z1}, {rg.x0, rg.z0}, {rg.x1, rg.z0}, {rg.x1, rg.z1}};
            // first corner by the side the car comes in through, last one by the side it leaves through
            static const int inRh[4] = {3, 1, 2, 0}, outRh[4] = {2, 0, 1, 3};   // index: kTrafficWest, East, North, South
            static const int inLh[4] = {1, 3, 2, 0}, outLh[4] = {0, 2, 1, 3};
            const bool left = T.rules.net.leftHand;
            int k0 = (left ? inLh : inRh)[inSide];
            const int k1 = (left ? outLh : outRh)[exitSide];
            for (int n = 0; n < 4; ++n) { pts.push_back((left ? lh : rh)[k0]); if (k0 == k1) break; k0 = (k0 + 1) % 4; }
            pts.push_back(X);
        } else if (Q == c.tailPiece) {   // nowhere else to go: U-turn inside the box
            const Real depth = Real::fromInt(P.axis == tl::TrafficAxis::X ? jn.x1 - jn.x0 + 1 : jn.z1 - jn.z0 + 1);
            const Vec2 C = (E + X) * kHalf + tl::trafficDir(P, tl::trafficPieceEnd(P, s), s) * (depth * Real::fromRatio(3, 4));
            tl::trafficCurve(E, C, X, 6, pts);
        } else if (!P.curved() && !QP.curved() && QP.axis == P.axis) {
            pts.push_back(X);
        } else if (!P.curved() && !QP.curved()) {
            const Vec2 C = widenTurn(E, P.axis == tl::TrafficAxis::X ? Vec2{X.x, E.y} : Vec2{E.x, X.y}, X, needR);
            tl::trafficCurve(E, C, X, 6, pts);
        } else {   // spline roads: the curve through the point where the way in and the way out meet
            const Vec2 din = tl::trafficDir(P, tl::trafficPieceEnd(P, s), s), dout = tl::trafficDir(QP, tl::trafficPieceStart(QP, s2), s2);
            const Real den = tl::trafficDetail::cross(din, dout);
            Vec2 C = (E + X) * kHalf;
            if (fxAbs(den) > Real::fromRatio(1, 20)) {
                const Real u = tl::trafficDetail::cross(X - E, dout) / den;
                if (u > Real{} && u < (X - E).length() * 2) C = widenTurn(E, E + din * u, X, needR);
            }
            tl::trafficCurve(E, C, X, 6, pts);
        }
        const bool through = P.curved() || QP.curved() ? (exitSide ^ 1) == inSide : QP.axis == P.axis;
        const uint8_t turning = through && Q != c.tailPiece && !T.ring[size_t(J)].on ? 0 : 1;
        for (auto& q : pts) c.route.push_back({q, -1, 0, turning});
        const int jEnd = QP.junction[s2 > 0 ? 1 : 0];
        for (const Vec2& q : tl::trafficLaneCurve(T.net, QP, s2, k2, tl::trafficPieceStart(QP, s2))) c.route.push_back({q, -1, 0, 0});
        c.route.push_back({tl::trafficLanePoint(T.net, QP, s2, k2, tl::trafficPieceEnd(QP, s2)), int32_t(jEnd), uint8_t(tl::trafficApproachAxis(QP, s2 > 0 ? 1 : 0)), 0});
        c.tailPiece = int32_t(Q); c.tailDir = int8_t(s2); c.tailLane = uint8_t(k2);
    }
}

// New route from where the car is (pushed off its lane, just adopted): the lane of the piece under it that runs most
// like its heading, or the arm of the junction it is in that it faces.
bool trReroute(Simulation& sim, TrafficCar& c, Vec2 pos, Vec2 fwd) {
    TrafficData& T = trafficDataOf(sim.world());
    (void)sim;
    const int w = T.net.w, h = T.net.h;
    const int cx = int(pos.x.floorInt()), cz = int(pos.y.floorInt());
    int piece = -1, junction = -1;
    for (int r = 0; r <= 2 && piece < 0 && junction < 0; ++r)
        for (int dz = -r; dz <= r && piece < 0 && junction < 0; ++dz)
            for (int dx = -r; dx <= r; ++dx) {
                const int x = cx + dx, z = cz + dz;
                if (x < 0 || z < 0 || x >= w || z >= h) continue;
                const size_t i = size_t(z * w + x);
                if (T.net.pieceAt[i] >= 0 && T.net.pieces[size_t(T.net.pieceAt[i])].lanes > 0) { piece = T.net.pieceAt[i]; break; }
                if (T.net.junctionAt[i] >= 0) { junction = T.net.junctionAt[i]; break; }
            }
    c.route.clear(); c.wp = 0;
    if (piece < 0 && junction >= 0) {
        const auto& jn = T.net.junctions[size_t(junction)];
        Real best{}; int bestSide = -1;
        for (int sd = 0; sd < 4; ++sd) {
            const int q = jn.piece[size_t(sd)];
            if (q < 0 || T.net.pieces[size_t(q)].lanes <= 0) continue;
            const int od = tl::trafficExitDirAt(T.net, junction, sd);
            if (tl::trafficLanes(T.net.pieces[size_t(q)], od) <= 0) continue;
            const Real d = tl::trafficDir(T.net.pieces[size_t(q)], tl::trafficPieceStart(T.net.pieces[size_t(q)], od), od).dot(fwd);
            if (bestSide < 0 || d > best) { best = d; bestSide = sd; }
        }
        if (bestSide < 0) return false;
        piece = jn.piece[size_t(bestSide)];
        const auto& P = T.net.pieces[size_t(piece)];
        const int s = tl::trafficExitDirAt(T.net, junction, bestSide);
        c.route.push_back({tl::trafficLanePoint(T.net, P, s, 0, tl::trafficPieceStart(P, s)), -1, 0, 1});
        c.tailPiece = int32_t(piece); c.tailDir = int8_t(s); c.tailLane = 0;
        for (const Vec2& q : tl::trafficLaneCurve(T.net, P, s, 0, tl::trafficPieceStart(P, s))) c.route.push_back({q, -1, 0, 0});
        c.route.push_back({tl::trafficLanePoint(T.net, P, s, 0, tl::trafficPieceEnd(P, s)), int32_t(P.junction[s > 0 ? 1 : 0]), uint8_t(tl::trafficApproachAxis(P, s > 0 ? 1 : 0)), 0});
        return true;
    }
    if (piece < 0) return false;
    const auto& P = T.net.pieces[size_t(piece)];
    int s = tl::trafficDir(P, tl::trafficAlongOf(P, pos), 1).dot(fwd) >= Real{} ? 1 : -1;
    if (tl::trafficLanes(P, s) <= 0) s = -s;   // a one-way road: its own way
    if (tl::trafficLanes(P, s) <= 0) return false;
    int lane = 0; Real bd{};
    for (int k = 0; k < tl::trafficLanes(P, s); ++k) {
        const Real d = fxAbs(tl::trafficLaneAcross(T.net, P, s, k) - tl::trafficAcrossOf(P, pos));
        if (k == 0 || d < bd) { bd = d; lane = k; }
    }
    // rejoin a little ahead of where the car is
    const Real along = fxClamp(tl::trafficAlongOf(P, pos) + Real::fromInt(s) * Real::fromRatio(3, 2), tl::trafficPieceStart(P, 1), tl::trafficPieceEnd(P, 1));
    c.route.push_back({tl::trafficLanePoint(T.net, P, s, lane, along), -1, 0, 0});
    c.tailPiece = int32_t(piece); c.tailDir = int8_t(s); c.tailLane = uint8_t(lane);
    for (const Vec2& q : tl::trafficLaneCurve(T.net, P, s, lane, along)) c.route.push_back({q, -1, 0, 0});
    c.route.push_back({tl::trafficLanePoint(T.net, P, s, lane, tl::trafficPieceEnd(P, s)), int32_t(P.junction[s > 0 ? 1 : 0]), uint8_t(tl::trafficApproachAxis(P, s > 0 ? 1 : 0)), 0});
    return true;
}

// A random cell of the square around a hero that is a lane of a driven road, in the spawn ring: the cost does not
// depend on the size of the city.
bool trSpawnCar(Simulation& sim, GameCore& m, TrafficStore& /*st*/, const std::vector<Vec2>& foci, Real minDist, uint8_t kind, int service, Entity* out) {
    TrafficData& T = trafficDataOf(sim.world());
    const auto& fleet = service >= 0 ? T.rules.services[size_t(service)].types : kind == kTrafficBus ? T.rules.buses : kind == kTrafficEmergency ? T.rules.emergency : T.rules.cars;
    if (fleet.empty()) return false;
    World& w = sim.world();
    GameState& gs = m.state(sim);
    const int R = int(T.rules.spawnMax.toInt()) + 1;
    for (int attempt = 0; attempt < 10; ++attempt) {
        int cx, cz;
        if (!foci.empty()) {
            const Vec2 f = foci[sim.rng().below(uint32_t(foci.size()))];
            const int fx = int(f.x.floorInt()), fz = int(f.y.floorInt());   // the square around the hero, cut to the map
            cx = sim.rng().range(std::max(0, fx - R), std::max(0, std::min(T.net.w - 1, fx + R)));
            cz = sim.rng().range(std::max(0, fz - R), std::max(0, std::min(T.net.h - 1, fz + R)));
        } else { cx = int(sim.rng().below(uint32_t(T.net.w))); cz = int(sim.rng().below(uint32_t(T.net.h))); }
        // a bus of a line: somewhere on the line that is shortest of buses (lines take turns to be tried first)
        const TrafficBusLine::Step* onLine = nullptr;
        int line = -1;
        if (kind == kTrafficBus && service < 0 && !T.lines.empty()) {
            int bestCount = 0;
            const size_t turn = sim.tick() / 20;
            for (size_t n = 0; n < T.lines.size(); ++n) {
                const size_t li = (n + turn) % T.lines.size();
                int count = 0;
                for (TrafficCar& o : byIndex<TrafficCar>(w)) count += o.kind == kTrafficBus && o.line == int(li);
                if (line < 0 || count < bestCount) { line = int(li); bestCount = count; }
            }
            const auto& path = T.lines[size_t(line)].path;
            onLine = T.rules.busDepot ? trDepotStep(T, line) : &path[sim.rng().below(uint32_t(path.size()))];
            if (!onLine) onLine = &path[sim.rng().below(uint32_t(path.size()))];
            const auto& LP = T.net.pieces[size_t(onLine->piece)];
            if (LP.length() < 3) continue;
            const int a = sim.rng().range(LP.along0 + 1, LP.along1 - 1);
            if (LP.curved()) {
                const Vec2 q = tl::trafficDetail::curvePoint(LP, Real::fromInt(a));
                cx = int(q.x.floorInt()); cz = int(q.y.floorInt());
            } else {
                cx = LP.axis == tl::TrafficAxis::X ? a : LP.across0;
                cz = LP.axis == tl::TrafficAxis::X ? LP.across0 : a;
            }
        }
        if (cx < 0 || cz < 0 || cx >= T.net.w || cz >= T.net.h) continue;
        const int pi = T.net.pieceAt[size_t(cz * T.net.w + cx)];
        if (pi < 0) continue;
        const auto& P = T.net.pieces[size_t(pi)];
        const Vec2 cellMid{Real::fromInt(cx) + kHalf, Real::fromInt(cz) + kHalf};
        // spline roads: the along of the cell on the centre line (whole cells, as the grid has them)
        const int ac = P.curved() ? int(tl::trafficAlongOf(P, cellMid).floorInt()) : P.axis == tl::TrafficAxis::X ? cx : cz;
        if (P.lanes <= 0 || P.length() < 3 || ac <= P.along0 || ac >= P.along1) continue;   // keep away from the junctions
        int s = sim.rng().below(2) ? 1 : -1;
        if (!foci.empty()) {   // heading toward the hero rather than out of the simulated area
            Vec2 near = foci[0];
            const Vec2 here{Real::fromInt(cx) + kHalf, Real::fromInt(cz) + kHalf};
            for (auto& f : foci) if ((f - here).lengthSq() < (near - here).lengthSq()) near = f;
            const Real toward = tl::trafficDir(P, Real::fromInt(ac), 1).dot(near - here);
            if (fxAbs(toward) > Real::fromInt(3)) s = toward > Real{} ? 1 : -1;
        }
        if (onLine) s = onLine->dir;
        if (tl::trafficLanes(P, s) <= 0) { if (onLine) continue; s = -s; }   // one-way roads
        const uint16_t lineLeg = onLine ? onLine->leg : 0;
        const int nl = tl::trafficLanes(P, s);
        const int k = kind == kTrafficBus ? nl - 1 : int(sim.rng().below(uint32_t(nl)));   // buses keep to the kerb
        const Real along = Real::fromInt(ac) + Real::fromRatio(int(sim.rng().below(8)), 8);
        const Vec2 pos = tl::trafficLanePoint(T.net, P, s, k, along);
        if (!foci.empty() && !(onLine && T.rules.busDepot)) {   // a depot's bus comes out at the depot, seen or not
            const Real d2 = nearestSq(foci, pos);
            if (d2 < minDist * minDist || d2 > T.rules.spawnMax * T.rules.spawnMax) continue;
        }
        if (!gs.grid.passableAt(v3(pos), kLayerGround)) continue;
        // the lane must be free a few cells around the spot (parked cars at the curb next to it are fine)
        const Vec2 dir = tl::trafficDir(P, along, s);
        bool clear = true;
        const uint16_t type = trPick(sim, fleet);
        if (type == UINT16_MAX) return false;
        const Real body = m.rules().types[type].radius;
        w.each<Unit, Transform>([&](Entity o, const Unit&, const Transform&) { // current-tick occupancy
            auto* ou = w.tryGet<Unit>(o);
            if (!ou || ou->hp <= Real{} || (ou->flags & kUnitOffMap) || m.rules().types[ou->type].structure) return;
            const Vec2 rel = v2(w.get<Transform>(o).pos) - pos;
            if (fxAbs(tl::trafficDetail::cross(dir, rel)) < Real::fromRatio(7, 10) &&
                fxAbs(rel.dot(dir)) < Real::fromInt(3) + body + m.rules().types[ou->type].radius) clear = false;
        });
        if (!clear) continue;
        const Entity e = m.spawn(sim, type, service >= 0 ? T.rules.services[size_t(service)].owner : T.rules.carOwner, v3(pos));
        if (!e.valid()) return false;
        w.get<Unit>(e).facing = v3(dir);
        TrafficCar c;
        c.e = e;
        c.kind = kind;
        const Real lo = service >= 0 ? T.rules.services[size_t(service)].speedMin : kind == kTrafficBus ? T.rules.busMin : kind == kTrafficEmergency ? T.rules.emMin : T.rules.speedMin;
        const Real hi = service >= 0 ? T.rules.services[size_t(service)].speedMax : kind == kTrafficBus ? T.rules.busMax : kind == kTrafficEmergency ? T.rules.emMax : T.rules.speedMax;
        c.service = int8_t(service);
        c.line = int16_t(line); c.lineLeg = lineLeg;
        if (out) *out = e;
        c.cruise = lo + (hi - lo) * sim.rng().unit();
        c.tailPiece = int32_t(pi); c.tailDir = int8_t(s); c.tailLane = uint8_t(k);
        c.route.push_back({pos, -1, 0, 0});
        for (const Vec2& q : tl::trafficLaneCurve(T.net, P, s, k, along)) c.route.push_back({q, -1, 0, 0});
        c.route.push_back({tl::trafficLanePoint(T.net, P, s, k, tl::trafficPieceEnd(P, s)), int32_t(P.junction[s > 0 ? 1 : 0]), uint8_t(tl::trafficApproachAxis(P, s > 0 ? 1 : 0)), 0});
        c.wp = 1;
        drivingAdopt(sim, m, e, c.cruise * Real::fromRatio(3, 4));
        insertSorted(w, std::move(c));
        return true;
    }
    return false;
}

void trCars(Simulation& sim, GameCore& m, TrafficStore& st, const std::vector<Vec2>& foci) {
    TrafficData& T = trafficDataOf(sim.world());
    TrafficScratch& TS = trafficScratchOf(sim.world());
    World& w = sim.world();
    const DrivingData* drv = drivingData(sim.world());
    if (!drv || !drv->rules.enabled) return;
    // gone, wrecked or taken by a hero: no longer traffic
    // cars destroyed since the last tick (their component went with them): their calls are dropped
    for (TrafficCar& g : st.gone) trDropCall(sim, st, g);
    st.gone.clear();
    for (const Entity ce : entitiesByIndex<TrafficCar>(w)) {
        TrafficCar& c = w.get<TrafficCar>(ce);
        const vehicles::VehicleDrive* dc = w.get<Unit>(c.e).hp > Real{} ? drivingCar(sim, c.e) : nullptr;
        if (dc && !dc->driver.valid()) continue;
        if (dc && dc->driver.valid() && (T.rules.driverPerson != UINT16_MAX || c.citizen >= 0)) {   // hijacked: the driver gets out on the far side
            const Vec3 cp = w.get<Transform>(c.e).pos, hp = w.get<Transform>(dc->driver).pos;
            Vec3 away = flat(cp - hp);
            const Real l = away.length();
            away = l > Real{} ? away / l : Vec3{kUnit, Real{}, Real{}};
            Vec3 spot = cp + away * Real::fromRatio(4, 5);
            if (!m.state(sim).grid.passableAt(spot, kLayerGround)) spot = cp - away * Real::fromRatio(4, 5);
            const bool room = m.state(sim).grid.passableAt(spot, kLayerGround);
            if (c.citizen >= 0) {   // a citizen on his way: he is on the street now and goes on on foot
                const Entity pe = trTripDriverOut(sim, m, st, c, spot, room);
                if (pe.valid()) trPanic(sim, m, w.get<TrafficPerson>(pe), v2(hp));
            } else if (room) {
                const Entity pe = m.spawn(sim, T.rules.driverPerson, T.rules.peopleOwner, spot);
                if (pe.valid()) {
                    TrafficPerson p; p.e = pe; p.hp = w.get<Unit>(pe).hp; p.lastPos = spot;
                    p.side = Real::fromRatio(int(sim.rng().below(21)) - 10, 10) * T.rules.side;
                    insertSorted(w, p);
                    trPanic(sim, m, w.get<TrafficPerson>(pe), v2(hp));
                }
            }
        }
        TrafficCar& gc = w.get<TrafficCar>(ce);   // the people spawned above may have moved the pools: fetch again
        if (gc.kind == kTrafficBus) trBusGone(sim, st, ce);   // taken by a hero or wrecked: everybody out (unseen)
        trDropCall(sim, st, gc);
        w.remove<TrafficCar>(ce);
    }
    // too far from every hero: gone (when nobody watches)
    if (!foci.empty())
        for (TrafficCar& c : byIndex<TrafficCar>(w)) {
            if (c.task != kTaskNone && c.task != kTaskTrip) continue;   // on call: it gets there wherever the heroes are
            const bool depotBus = T.rules.busDepot && c.kind == kTrafficBus && c.service < 0;   // depot buses run citywide
            const Vec2 p = v2(w.get<Transform>(c.e).pos);
            const Real d2 = nearestSq(foci, p);
            const bool stuckAway = c.stopped > sim.tickRate() * 30 && d2 > T.rules.spawnMin * T.rules.spawnMin;
            const bool lostAway = c.lostSince && sim.tick() - c.lostSince > sim.tickRate() * 5 && d2 > T.rules.spawnMin * T.rules.spawnMin;
            // a depot bus wedged or off the road out of sight is towed in: its driver brings the next one out of the depot
            if ((!depotBus && d2 > T.rules.despawn * T.rules.despawn) || stuckAway || lostAway) {
                if (trHasLivePassengers(w, c.e) || citizenHoldsBody(st, c.citizen, c.e)) continue;
                trTripGone(sim, st, c);
                if (c.kind == kTrafficBus) trBusGone(sim, st, c.e);
                silentRemove(sim, c.e);
            }
        }
    for (const Entity ce : entitiesByIndex<TrafficCar>(w))
        if (w.get<Unit>(ce).hp <= Real{}) { trDropCall(sim, st, w.get<TrafficCar>(ce)); w.remove<TrafficCar>(ce); }
    trResponders(sim, m, st);
    trTrips(sim, m, st);
    for (const Entity ce : entitiesByIndex<TrafficCar>(w))   // drove into its station
        if (w.get<Unit>(ce).hp <= Real{}) w.remove<TrafficCar>(ce);
    // top up: the first tick fills the whole area, later ones only out of sight; a couple per tick at most
    const Real minDist = st.placed ? T.rules.spawnMin : Real::fromInt(4);
    int count[3] = {0, 0, 0};
    for (TrafficCar& c : byIndex<TrafficCar>(w)) if (c.service < 0) count[c.kind]++;
    int budget = st.placed ? (T.base ? std::max(1, (T.rules.maxCars - count[kTrafficCar]) / 10) : 1) : T.rules.maxCars * 3;   // the first tick fills the streets; scaled limits (a server) catch up fast
    if (!st.placed || sim.tick() % 5 == 0)
        while (budget-- > 0 && count[kTrafficCar] < T.rules.maxCars)
            if (trSpawnCar(sim, m, st, foci, minDist, kTrafficCar)) ++count[kTrafficCar];
    int busLimit = T.rules.maxBuses;
    if (T.rules.busDepot) {
        const int drivers = trBusDrivers(T, st);
        if (drivers >= 0) busLimit = std::min(busLimit, drivers);
        st.busDrivers = drivers;
        st.buses = count[kTrafficBus];
        // a driver's shift is over: the first bus past the depot goes in (its riders get off there)
        if (count[kTrafficBus] > busLimit && sim.tick() % 20 == 0)
            for (const Entity ce : entitiesByIndex<TrafficCar>(w)) {
                TrafficCar& c = w.get<TrafficCar>(ce);
                if (c.kind != kTrafficBus || c.service >= 0 || c.line < 0) continue;
                const TrafficBusLine::Step* ds = trDepotStep(T, c.line);
                if (!ds) continue;
                const auto& P = T.net.pieces[size_t(ds->piece)];
                const Vec2 at = v2(w.get<Transform>(c.e).pos);
                const Real reach = Real::fromInt(int(P.length()) / 2 + 2);
                const Vec2 mid = tl::trafficLanePoint(T.net, P, ds->dir, 0, (Real::fromInt(P.along0) + Real::fromInt(P.along1)) / 2);
                if ((at - mid).lengthSq() > reach * reach || trHasLivePassengers(w, c.e)) continue;
                trTripGone(sim, st, c); trBusGone(sim, st, ce); silentRemove(sim, ce);
                w.remove<TrafficCar>(ce);
                --count[kTrafficBus];
                break;
            }
    }
    if ((!st.placed || sim.tick() % 20 == 0) && count[kTrafficBus] < busLimit) trSpawnCar(sim, m, st, foci, minDist, kTrafficBus);
    if (T.rules.maxEmergency > 0 && !T.rules.emergency.empty()) {   // a call-out now and then
        auto draw = [&] { return sim.tick() + std::max<uint32_t>(1, ticksOf(T.rules.emIntervalMin + (T.rules.emIntervalMax - T.rules.emIntervalMin) * sim.rng().unit(), sim.tickRate())); };
        if (st.nextEmergency == 0) st.nextEmergency = draw();
        else if (sim.tick() >= st.nextEmergency) {
            if (count[kTrafficEmergency] < T.rules.maxEmergency) trSpawnCar(sim, m, st, foci, T.rules.spawnMin, kTrafficEmergency);
            st.nextEmergency = draw();
        }
    }
    TS.occupied.clear();
    for (TrafficCar& c : byIndex<TrafficCar>(w)) {
        const int cell = m.state(sim).grid.cellOf(w.get<Transform>(c.e).pos);
        const int j = cell >= 0 && size_t(cell) < T.net.junctionAt.size() ? T.net.junctionAt[size_t(cell)] : -1;
        if (j < 0 || !T.ring[size_t(j)].on) continue;
        bool longOne = false;
        for (auto& t : drv->rules.vehicles) if (t.type == w.get<Unit>(c.e).type) longOne = t.length > Real::fromInt(2);
        auto it = std::lower_bound(TS.occupied.begin(), TS.occupied.end(), j, [](const TrafficOccupied& o, int32_t q) { return o.junction < q; });
        if (it == TS.occupied.end() || it->junction != j) it = TS.occupied.insert(it, {j, 0, false});
        it->count++; it->longOne = it->longOne || longOne;
    }
    TS.sirens.clear();
    if(drv->rules.enabled)for(const Entity ce:vehicles::vehicleEntities(w)){const auto& car=*vehicles::driveOf(w,ce);
        if(beaconEnabled(m,sim,ce))TS.sirens.push_back({v2(w.get<Transform>(ce).pos),{fxSinTurns(car.controller.yaw),fxCosTurns(car.controller.yaw)}});}
    for (TrafficCar& c : byIndex<TrafficCar>(w)) trPlan(sim, m, st, c);
}

// The bot driver: route upkeep, the speed it may go (cruise, turns, stop lines, whatever is ahead) and the pedals.
void trPlan(Simulation& sim, GameCore& m, TrafficStore& st, TrafficCar& c) {
    TrafficData& T = trafficDataOf(sim.world());
    TrafficScratch& TS = trafficScratchOf(sim.world());
    World& w = sim.world();
    const bool responsePriority=beaconEnabled(m,sim,c.e);
    const bool fireResponse=(c.kind==kTrafficEmergency && T.rules.wideRoads(w.get<Unit>(c.e).type)) || (responsePriority && c.ignore.valid() && sim.tick()<c.ignoreUntil && c.wp<c.route.size() && c.route[c.wp].junction==-2);
    const DrivingData* drv = drivingData(sim.world());
    const vehicles::VehicleDrive* dc = drivingCar(sim, c.e);
    if (!dc) { c.input = {}; c.input.handbrake = true; return; }
    if (c.task == kTaskCrewOut || c.task == kTaskWorking || c.task == kTaskCrewBack) {   // at the scene
        c.input = {}; c.input.handbrake = true; c.stopped = 0; c.blocker = kNullEntity;
        return;
    }
    const Vec2 pos = v2(w.get<Transform>(c.e).pos);
    const Real yaw = dc->controller.yaw;
    const Vec2 fwd{fxSinTurns(yaw), fxCosTurns(yaw)};
    const Real v = tl::vehicleForwardSpeed(dc->controller);
    const auto* vt = [&]() -> const vehicles::VehicleType* { for (auto& t : drv->rules.vehicles) if (t.type == w.get<Unit>(c.e).type) return &t; return nullptr; }();
    const Real halfLen = vt ? vt->length / 2 : kHalf, halfWid = vt ? vt->width / 2 : Real::fromRatio(1, 4);

    // advance along the route
    while (c.wp < c.route.size()) {
        const Vec2 q = c.route[c.wp].p;
        if ((q - pos).lengthSq() < (fireResponse&&c.ignore.valid()&&sim.tick()<c.ignoreUntil?Real::fromRatio(1,25):Real::fromRatio(9,25))) { ++c.wp; continue; }
        if (c.wp > 0 && (pos - q).dot(q - c.route[c.wp - 1].p) > Real{}) { ++c.wp; continue; }   // passed it
        break;
    }
    if (c.wp > 8) { c.route.erase(c.route.begin(), c.route.begin() + (c.wp - 1)); c.wp = 1; }
    if(fireResponse && c.ignore.valid() && c.wp<c.route.size() && c.route[c.wp].junction!=-2){c.ignore=kNullEntity;c.ignoreUntil=0;}
    trExtendRoute(sim, m, c);
    // pushed off the route (hit by the hero, a crash): find the road again
    const Vec2 from = c.wp > 0 ? c.route[c.wp - 1].p : pos;
    const bool off = c.wp >= c.route.size() || segDistSq(pos, from, c.route[c.wp].p) > Real::fromRatio(9, 4);
    if (off) {
        if (trReroute(sim, c, pos, fwd)) { c.lostSince = 0; trExtendRoute(sim, m, c); }
        else if (!c.lostSince) c.lostSince = std::max<uint32_t>(sim.tick(), 1);
    }
    if (c.wp >= c.route.size()) { c.input = {}; c.input.handbrake = true; return; }

    std::vector<Vec2> pts;   // the last point passed, then the ones ahead
    pts.push_back(c.wp > 0 ? c.route[c.wp - 1].p : pos);
    for (size_t i = c.wp; i < c.route.size() && pts.size() < 9; ++i) pts.push_back(c.route[i].p);
    // a wide vehicle (a lorry, a bus) in a narrow lane of a spline road keeps to the right of it, wheels near the kerb,
    // so two of them meeting pass each other instead of brushing mirrors over the centre line
    if (vt && !fireResponse) {
        const int hc = m.state(sim).grid.cellOf(v3(pos));
        const int pi = hc >= 0 && size_t(hc) < T.net.pieceAt.size() ? T.net.pieceAt[size_t(hc)] : -1;
        if (pi >= 0 && T.net.pieces[size_t(pi)].curved()) {
            const Real lw = T.net.pieces[size_t(pi)].laneW;
            if (lw > Real{} && vt->width * 4 > lw * 3) {
                const Real bias = fxMin(fxMax((lw - vt->width) / 2, Real{}) + Real::fromRatio(1, 10), Real::fromRatio(1, 5));
                for (size_t i = 0; i + 1 < pts.size(); ++i) {
                    const Vec2 d = tl::trafficDetail::normalised(pts[i + 1] - pts[i]);
                    if (q16(d.lengthSq())) pts[i] = pts[i] + rightOnScreen(d) * bias;
                }
                if (pts.size() >= 2) { const Vec2 d = tl::trafficDetail::normalised(pts.back() - pts[pts.size() - 2]); if (q16(d.lengthSq())) pts.back() = pts.back() + rightOnScreen(d) * bias; }
            }
        }
    }
    const Real vc = fxMax(v, Real{}) / T.mpc;   // cells/s
    const Real look = fireResponse && c.ignore.valid() && sim.tick()<c.ignoreUntil ? Real::fromRatio(3,5) : (fireResponse?fxMax(Real::fromRatio(6,5),halfLen*3):Real::fromRatio(6,5)) + vc*Real::fromRatio(1,5);
    Vec2 target = tl::trafficPursuit(pos, pts, look);
    const Vec2 target0 = target;   // what follows may move it (sirens, the kerb, round a parked car)
    Vec2 dirRef = tl::trafficDetail::normalised(target - pos);
    if (dirRef.lengthSq() == Real{}) dirRef = fwd;
    // sirens: an emergency vehicle rides the centre line. Whoever drives the same way ahead of it keeps going, close
    // to the kerb and through red lights (a queue that stops would trap it); everybody else near it keeps to the
    // kerb side of its lane and waits at the next junction instead of driving into it.
    const bool priorityCar=beaconEnabled(m,sim,c.e);
    bool yielding = false, escort = false;
    Real shift{};
    if (priorityCar) shift = -Real::fromRatio(35, 100);
    else
        for (auto& sr : TS.sirens) {
            const Vec2 rel = pos - sr.pos;
            if (rel.lengthSq() > T.rules.yieldRadius * T.rules.yieldRadius || rel.dot(sr.fwd) <= -kUnit) continue;
            if (fwd.dot(sr.fwd) > kHalf && rel.dot(sr.fwd) > Real{}) { escort = true; shift = Real::fromRatio(3, 10); }
            else { yielding = true; shift = Real::fromRatio(3, 10); }
            break;
        }
    if (shift == Real{}) shift = trTripShift(sim, m, c, pos, fwd, target);   // pulling in to the kerb at his address
    if (shift != Real{}) {
        const Vec2 rv = rightOnScreen(dirRef) * (T.rules.net.leftHand ? -shift : shift);
        target += rv;
        const Vec2 d2 = tl::trafficDetail::normalised(target - pos);
        if (d2.lengthSq() > Real{}) dirRef = d2;
    }

    Real want = c.cruise;
    const MapGrid& gs0 = m.state(sim).grid;
    // long vehicles swing wide: they take bends at walking pace (slower than anything that would run a person over)
    const Real turnSpeed = halfLen > Real::fromRatio(4, 5) ? fxMin(T.rules.turnSpeed, Real::fromRatio(5, 2)) : T.rules.turnSpeed;
    // turns and signals ahead, by distance along the route
    bool heldBySignal = false;
    Real dist = (c.route[c.wp].p - pos).length();
    for (size_t i = c.wp; i < c.route.size() && dist < Real::fromInt(24); ++i) {
        const TrafficWaypoint& q = c.route[i];
        if (q.turn) want = fxMin(want, tl::trafficStopSpeed(fxMax(dist - kHalf, Real{}) * T.mpc, T.rules.decel) + turnSpeed);
        bool leftYield=false;
        if(q.junction>=0 && !priorityCar) {
            const auto& junction=T.net.junctions[size_t(q.junction)];
            const Vec2 centre{Real::fromRatio(junction.x0+junction.x1+1,2),Real::fromRatio(junction.z0+junction.z1+1,2)};
            Vec2 incoming=tl::trafficDetail::axisDir(tl::TrafficAxis(q.axis),1);
            if(incoming.dot(centre-pos)<Real{})incoming=incoming*Real::fromInt(-1);
            const Vec2 right=rightOnScreen(incoming);
            Vec2 outgoing=incoming;
            for(size_t n=i+1;n<c.route.size();++n)if(!c.route[n].turn){outgoing=tl::trafficDetail::normalised(c.route[n].p-centre);break;}
            if(outgoing.dot(right)<-kHalf && (pos-centre).dot(incoming)<Real{}) {
                if(drv->rules.enabled)for(const Entity oe:vehicles::vehicleEntities(w)) {
                    const auto& other=*vehicles::driveOf(w,oe);
                    if(oe==c.e)continue;
                    auto* unit=w.tryGet<Unit>(oe);if(!unit||unit->hp <= Real{}||(unit->flags&kUnitOffMap))continue;
                    const Vec2 rel=v2(w.get<Transform>(oe).pos)-centre;
                    const Vec2 heading{fxSinTurns(other.controller.yaw),fxCosTurns(other.controller.yaw)};
                    const Real speed=tl::vehicleForwardSpeed(other.controller);
                    // Only an approaching car on the right. Parked/departing cars
                    // and traffic held by its red signal cannot deadlock this turn.
                    if(rel.dot(right)<=kHalf || rel.lengthSq()>Real::fromInt(64) || heading.dot(right)>-kHalf || speed<Real::fromRatio(1,5))continue;
                    auto axis=tl::TrafficAxis(q.axis==0?1:0);
                    if(junction.signal && trafficLight(sim, q.junction, axis)==tl::TrafficLight::Red && !beaconEnabled(m,sim,oe))continue;
                    leftYield=true;break;
                }
            }
        }
        if (q.junction >= 0 && (leftYield || yielding || T.net.junctions[size_t(q.junction)].signal || T.ring[size_t(q.junction)].on)) {
            const tl::TrafficLight L = trafficLight(sim, q.junction, tl::TrafficAxis(q.axis));   // green without a signal
            // the nose stops at the line; the line is before the pedestrian crossing when there is one
            const Vec2 back = i > 0 ? tl::trafficDetail::normalised(c.route[i - 1].p - q.p) * kHalf : Vec2{};
            const int lineCell = gs0.cellOf(v3(q.p + back));
            const Real strip = lineCell >= 0 && trafficStripAt(T, lineCell) >= 0 ? kUnit : Real{};
            const Real stopAt = dist - halfLen - Real::fromRatio(1, 5) - strip;
            bool stop = (L == tl::TrafficLight::Red && !escort) || yielding || leftYield;
            // don't block the box: a car that has not reached the line waits there while the lane it leaves the
            // junction by is held up just past it (a queue, a breakdown), so the cross traffic still gets through
            if (!stop && !priorityCar && stopAt > -halfLen && trExitBlocked(sim, m, c, i, halfLen)) stop = true;
            if (L == tl::TrafficLight::Yellow) {   // stop when it comfortably can, else go through
                const Real need = v * v / (T.rules.decel * 2) / T.mpc;
                stop = (stopAt > need && !escort) || yielding || leftYield;
            }
            // the lane round an island is tight: nobody joins a long vehicle on it, and a long vehicle waits for it to
            // be empty (a bus and a car side by side in the bend wedge each other)
            if (T.ring[size_t(q.junction)].on && !priorityCar) {
                auto it = std::lower_bound(TS.occupied.begin(), TS.occupied.end(), q.junction, [](const TrafficOccupied& o, int32_t j) { return o.junction < j; });
                if (it != TS.occupied.end() && it->junction == q.junction && (it->longOne || halfLen > kUnit)) stop = true;
            }
            if (stop && priorityCar) {   // through the red light, carefully
                want = fxMin(want, tl::trafficStopSpeed(fxMax(stopAt, Real{}) * T.mpc, T.rules.decel) + T.rules.turnSpeed);
            } else if (stop && stopAt > -halfLen) {
                const Real vs = stopAt > Real{} ? tl::trafficStopSpeed(stopAt * T.mpc, T.rules.decel) : Real{};
                if (vs < want) { want = vs; heldBySignal = true; }
            }
            break;   // only the next signal matters
        }
        if (i + 1 < c.route.size()) dist = dist + (c.route[i + 1].p - q.p).length();
    }

    // what is ahead: cars, people, the hero, parked cars; a corridor along the pursuit direction
    GameState& gs = m.state(sim);
    const int hereCell = gs.grid.cellOf(v3(pos));
    const bool inMap = hereCell >= 0 && size_t(hereCell) < T.net.pieceAt.size();
    if ((c.task == kTaskGoing || c.task == kTaskHome || c.task == kTaskTrip || c.task == 250 || c.task == kTaskGang) && inMap && T.net.pieceAt[size_t(hereCell)] == c.destPiece && c.destPiece >= 0) {
        const auto& P = T.net.pieces[size_t(c.destPiece)];   // pull up at the address
        const int s = tl::trafficDir(P, tl::trafficAlongOf(P, pos), 1).dot(fwd) >= Real{} ? 1 : -1;
        const Real d = (c.destAlong - tl::trafficAlongOf(P, pos)) * s;
        if (d > -kHalf) { want = fxMin(want, tl::trafficStopSpeed(fxMax(d - Real::fromRatio(1, 10), Real{}) * T.mpc, T.rules.decel)); if (d < Real::fromInt(3)) heldBySignal = true; }
    }
    if (c.kind == kTrafficBus) {
        if (sim.tick() < c.dwellUntil) { want = Real{}; heldBySignal = true; }
        else if (const int pi = inMap ? T.net.pieceAt[size_t(hereCell)] : -1; pi >= 0) {
            const auto& P = T.net.pieces[size_t(pi)];
            const Real a = tl::trafficAlongOf(P, pos);
            const int s = tl::trafficDir(P, a, 1).dot(fwd) >= Real{} ? 1 : -1;
            auto it = std::lower_bound(T.stops.begin(), T.stops.end(), pi, [](const TrafficBusStop& b, int q) { return b.piece < q; });
            for (; it != T.stops.end() && it->piece == pi; ++it) {
                const int idx = int(it - T.stops.begin());
                const Real d = (it->along - a) * s;
                if (it->dir != s || idx == c.lastStop || d < -kHalf) continue;
                if (d < Real::fromRatio(35, 100) && v < Real::fromRatio(3, 5)) {   // at the stop: doors
                    c.lastStop = idx;
                    c.dwellUntil = sim.tick() + std::max<uint32_t>(1, ticksOf(T.rules.dwellMin + (T.rules.dwellMax - T.rules.dwellMin) * sim.rng().unit(), sim.tickRate()));
                    trPassengers(sim, m, st, *it, c);
                    want = Real{};
                } else want = fxMin(want, tl::trafficStopSpeed(fxMax(d - Real::fromRatio(15, 100), Real{}) * T.mpc, T.rules.decel));
                // pulling in to the stop is no standstill; standing short of it (wedged against a parked car) is
                if (d < Real::fromInt(3) && (v > Real::fromRatio(1, 5) || d < Real::fromRatio(35, 100))) heldBySignal = true;
                break;
            }
        }
    }
    const Real range = Real::fromInt(3) + vc * Real::fromRatio(3, 2);
    Entity blocker = kNullEntity;
    Real bestGap = range;
    gs.hash.query(v3(pos), range + Real::fromInt(1), [&](Entity o) {
        if (o == c.e) return; // Never disable physical obstacle awareness to break a deadlock.
        auto* ou = w.tryGet<Unit>(o);
        if (!ou || ou->hp <= Real{} || (ou->flags & kUnitOffMap)) return;
        const UnitType& ot = m.rules().types[ou->type];
        if (ot.structure || (ot.layer & kLayerAir)) return;
        const Vec2 op = v2(w.get<Transform>(o).pos);
        if (!trafficOnRoad(T, op)) return;   // lamp posts, light props, people on the sidewalk
        const Vec2 rel = op - pos;
        const Real ahead = rel.dot(dirRef), lat = fxAbs(tl::trafficDetail::cross(dirRef, rel));
        if (ahead <= Real{} || ahead > range + Real::fromInt(1)) return;
        Real orad = ot.radius, olen = ot.radius;
        Vec2 ofwd{};
        if (const vehicles::VehicleDrive* oc = drivingCar(sim, o)) {
            for (auto& t : drv->rules.vehicles) if (t.type == ou->type) { orad = t.width / 2; olen = t.length / 2; }
            // Emergency vehicles also retain obstacle awareness.
            ofwd = Vec2{fxSinTurns(oc->controller.yaw), fxCosTurns(oc->controller.yaw)};
            // oncoming cars in their own lane pass by
            if (ofwd.dot(dirRef) < -kHalf && lat > halfWid + orad) return;
        }
        // A tight rejoin may point across a car we are already moving away from.
        // Let the chassis clear it at walking pace before turning; never disable
        // front obstacles or pedestrians, and retain the physical collision sweep.
        if(ofwd.lengthSq() > Real{} && rel.dot(fwd)<-halfLen/2 && fwd.dot(dirRef)>Real{} && v>=Real{}) {
            want=fxMin(want,Real::fromRatio(3,2)); return;
        }
        // people get a wide berth: they step into the lane from the side (crossings, a turn across a crossing)
        const bool walker = ofwd.lengthSq() == Real{} && ot.speed > Real{};
        const Real margin = walker ? Real::fromRatio(3, 5) : Real::fromRatio(15, 100);
        const Real across = ofwd.lengthSq() > Real{} ? fxAbs(ofwd.dot(dirRef))*orad + fxAbs(tl::trafficDetail::cross(ofwd,dirRef))*olen : orad;
        if (lat > halfWid + across + margin) return;
        // off the path the car follows (it drifted toward a parked car at the curb and is steering back): not ahead
        Real pathD2 = segDistSq(op, pts[0], pts[1]);
        for (size_t i = 1; i + 1 < pts.size() && i < 4; ++i) pathD2 = fxMin(pathD2, segDistSq(op, pts[i], pts[i + 1]));
        const Real clearance = halfWid + across + (walker ? Real::fromRatio(3, 5) : Real::fromRatio(1, 10));
        if ((c.kind != kTrafficEmergency || fireResponse) && ahead > halfLen + olen + kHalf && pathD2 > clearance * clearance) return;
        // the other body's extent along our direction
        const Real along = ofwd.lengthSq() > Real{} ? fxAbs(ofwd.dot(dirRef)) * olen + fxAbs(tl::trafficDetail::cross(ofwd, dirRef)) * orad : orad;
        const Real gap = ahead - halfLen - along;
        if (gap < bestGap || (gap == bestGap && (!blocker.valid() || o.index < blocker.index))) { bestGap = gap; blocker = o; }
    });
    if (blocker.valid()) {
        Real lead{};
        if (const vehicles::VehicleDrive* oc = drivingCar(sim, blocker)) lead = fxMax(Vec2{oc->controller.velocity.x,oc->controller.velocity.z}.dot(dirRef), Real{});
        const Real room = fxMax(bestGap - T.rules.gap, Real{});
        const Real vf = tl::trafficStopSpeed(room * T.mpc, T.rules.decel) + lead / 2;
        want = fxMin(want, room > Real{} ? vf : Real{});
    }
    // waiting: deadlock breaks and detours
    const bool standing = v < Real::fromRatio(1, 2) && (!heldBySignal || ((fireResponse || responsePriority) && blocker.valid()));
    c.stopped = standing ? c.stopped + 1 : 0;
    if (c.anchorTick == 0 || (pos - c.anchor).lengthSq() > Real::fromRatio(9, 4) || sim.tick() < c.dwellUntil) { c.anchor = pos; c.anchorTick = sim.tick(); }
    c.blocker = standing ? blocker : kNullEntity;
    if (standing && blocker.valid() && c.stopped > sim.tickRate() * 2) {
        TrafficCar* other = w.tryGet<TrafficCar>(blocker);
        const bool person = trIsPersonType(T, w.get<Unit>(blocker).type) || !drivingCar(sim, blocker);
        if (!(fireResponse || responsePriority) && person && !other && m.rules().types[w.get<Unit>(blocker).type].speed > Real{}) {
            if(c.kind!=kTrafficEmergency || (fireResponse || responsePriority)){if (c.stopped > sim.tickRate()*4) { c.reverseUntil=sim.tick()+sim.tickRate()*2; c.stopped=0; }}else{if (c.stopped > sim.tickRate() * 3) { c.ignore = blocker; c.ignoreUntil = sim.tick() + sim.tickRate() * 3 / 2; }}   // creep on: people step aside
        } else if (!(fireResponse || responsePriority) && c.kind == kTrafficEmergency && (sim.world().has<CarryCar>(c.e) && sim.world().get<CarryCar>(c.e).owned) && c.stopped > sim.tickRate()*4) {
            c.reverseUntil=sim.tick()+sim.tickRate()*2;c.stopped=0;
        } else if (c.kind == kTrafficEmergency && !(fireResponse || responsePriority)) { c.ignore=c.e; c.ignoreUntil=sim.tick()+sim.tickRate()*2; }
        else if (!(fireResponse || responsePriority) && other && other->blocker == c.e && c.e.index < blocker.index) {   // they wait for each other: the lower index goes
            c.reverseUntil = sim.tick() + sim.tickRate()*2; c.stopped = 0; // lower ID backs out, with rear clearance below
        } else if (((fireResponse || responsePriority) || !other || (other->task == kTaskNone && other->cruise == Real{})) && c.stopped > sim.tickRate() * 4) {
            const vehicles::VehicleDrive* oc = drivingCar(sim, blocker);
            const bool parked = oc ? !oc->driver.valid() : (m.rules().types[w.get<Unit>(blocker).type].speed == Real{});
            bool straight = T.net.junctionAt[size_t(gs.grid.cellOf(v3(pos)))] < 0;
            for (size_t i = c.wp; i < c.route.size() && i < size_t(c.wp) + 2; ++i) straight = straight && !c.route[i].turn;
            // a wreck or a prop is gone round anywhere, a junction included (it will not move); a parked car only on a straight
            const bool wreck = !oc && m.rules().types[w.get<Unit>(blocker).type].speed == Real{};
            if ((parked || (fireResponse || responsePriority)) && (straight || wreck || (fireResponse || responsePriority))) {   // a parked car, a wreck, a prop in the lane: drive round it on the side of the centre line
                const Vec2 bp = v2(w.get<Transform>(blocker).pos);
                Vec2 left = rightOnScreen(dirRef) * -kUnit;
                if (T.rules.net.leftHand) left = left * -kUnit;
                const Real shift = T.rules.net.laneWidth * Real::fromRatio(11, 10);
                if(c.kind==kTrafficEmergency && !(fireResponse || responsePriority)){
                const Vec2 a = pos + dirRef * Real::fromRatio(4, 5) + left * shift, b = bp + dirRef * Real::fromRatio(8, 5) + left * shift;
                c.route.insert(c.route.begin() + c.wp, {TrafficWaypoint{a, -1, 0, 0}, TrafficWaypoint{b, -1, 0, 0}});
                c.ignore = blocker; c.ignoreUntil = sim.tick() + sim.tickRate() * 5;
                c.stopped = 0;
                }else{
                if((fireResponse || responsePriority)){
                    struct Obstacle{Vec2 pos,axis;Real length,width;};std::vector<Obstacle> obstacles;
                    gs.hash.query(v3(pos),Real::fromInt(10),[&](Entity e){if(e==c.e)return;auto*u=w.tryGet<Unit>(e);auto*tr=w.tryGet<Transform>(e);if(!u||!tr||(u->flags&kUnitOffMap))return;
                        if(auto*car=drivingCar(sim, e)){for(const auto&type:drv->rules.vehicles)if(type.type==u->type){obstacles.push_back({v2(tr->pos),{fxSinTurns(car->controller.yaw),fxCosTurns(car->controller.yaw)},type.length/2,type.width/2});break;}}
                        else {const auto&type=m.rules().types[u->type];if(u->hp > Real{} && !(type.layer&kLayerAir)){Real r=type.radius+(type.speed > Real{}?Real::fromRatio(3,5):Real{});obstacles.push_back({v2(tr->pos),{kUnit,Real{}},r,r});}}
                    });
                    Vec2 axis=fwd;int cell=gs.grid.cellOf(v3(pos));int piece=cell>=0?T.net.pieceAt[size_t(cell)]:-1;
                    if(piece>=0){const auto& rp=T.net.pieces[size_t(piece)];auto roadAxis=tl::trafficDir(rp,tl::trafficAlongOf(rp,pos),1);axis=roadAxis*(roadAxis.dot(fwd)>=Real{}?kUnit:-kUnit);}
                    const Real radius=halfWid+Real::fromRatio(1,10);
                    auto clear=[&](Vec2 q){for(int x:{-1,1})for(int z:{-1,1}){auto sample=q+Vec2{radius*x,radius*z};if(!trafficOnRoad(T, sample)||!gs.grid.passableAt(v3(sample),kLayerGround))return false;}
                        for(const auto&o:obstacles){auto delta=q-o.pos;Real along=fxMax(fxAbs(delta.dot(o.axis))-o.length,Real{}),across=fxMax(fxAbs(tl::trafficDetail::cross(delta,o.axis))-o.width,Real{});if(along*along+across*across<radius*radius)return false;}return true;};
                    auto points=lib::mechanics::trafficLocalDetour(pos,bp+axis*Real::fromInt(3),clear);
                    if(points.size()>1){bool active=c.ignore.valid()&&sim.tick()<c.ignoreUntil;Vec2 end=points.back();while(c.wp<c.route.size()&&(c.route[c.wp].p-end).dot(axis)<Real{})++c.wp;
                        std::vector<TrafficWaypoint> route;for(auto p:points)route.push_back({p,-2,0,0});c.route.insert(c.route.begin()+c.wp,route.begin(),route.end());c.ignore=blocker;c.ignoreUntil=sim.tick()+sim.tickRate()*60;if(!active)c.reverseUntil=sim.tick()+sim.tickRate()*2;
                    }else c.reverseUntil=sim.tick()+sim.tickRate()*2;
                    c.stopped=0;
                }else{
                bool found=false;
                for(int side:{1,-1}){
                    const Vec2 a=pos+dirRef*Real::fromRatio(4,5)+left*(shift*side);
                    const Vec2 b=bp+dirRef*Real::fromRatio(8,5)+left*(shift*side);
                    bool clear=true;
                    for(auto point:{a,b})for(int edge:{-1,0,1}){auto probe=point+left*((halfWid+Real::fromRatio(1,10))*edge);if(!trafficOnRoad(T, probe)||!gs.grid.passableAt(v3(probe),kLayerGround))clear=false;}
                    if(!clear)continue;
                    c.route.insert(c.route.begin()+c.wp,{TrafficWaypoint{a,-1,0,0},TrafficWaypoint{b,-1,0,0}});found=true;break;
                }
                if(!found)c.reverseUntil=sim.tick()+sim.tickRate()*2;
                c.stopped=0;
                }
                }
            } else if (c.stopped > sim.tickRate() * 8) {   // no way round (a car shoved into a junction): nudge it aside
                c.reverseUntil = sim.tick() + sim.tickRate()*2; c.stopped = 0;
            }
        }
    }
    // creeping past a person it stopped for: walking pace (never fast enough to run anybody over)
    if (c.ignore.valid() && c.ignore != c.e && sim.tick() < c.ignoreUntil && w.alive(c.ignore) && !drivingCar(sim, c.ignore))
        want = fxMin(want, Real::fromInt(2));
    // wedged (full throttle, nothing ahead, not moving): back off a little and try again
    if (standing && !blocker.valid() && want > Real::fromInt(1) && c.stopped > sim.tickRate() * 4) { trReroute(sim, c, pos, fwd); c.reverseUntil = sim.tick() + sim.tickRate() * 3; c.stopped = 0; }
    if (sim.tick() < c.reverseUntil) {
        bool clear=true;
        const Vec2 rear=pos-fwd*(halfLen+Real::fromRatio(35,100));
        if(!trafficOnRoad(T, rear)||!gs.grid.passableAt(v3(rear),kLayerGround))clear=false;
        gs.hash.query(v3(pos),halfLen+Real::fromInt(3),[&](Entity e){
            if(e==c.e)return;
            const auto* u=w.tryGet<Unit>(e);const auto* tr=w.tryGet<Transform>(e);
            if(!u||!tr||(u->flags&kUnitOffMap))return;
            Real along=m.rules().types[u->type].radius,across=along;
            if(const auto* other=drivingCar(sim, e))for(const auto& type:drv->rules.vehicles)if(type.type==u->type){
                const Vec2 axis{fxSinTurns(other->controller.yaw),fxCosTurns(other->controller.yaw)};
                const Real dot=fxAbs(axis.dot(fwd)),cross=fxAbs(tl::trafficDetail::cross(axis,fwd));
                along=dot*type.length/2+cross*type.width/2;across=dot*type.width/2+cross*type.length/2;
                // The other body's axes matter too: two diagonal boxes can have
                // overlapping forward/side projections while remaining disjoint.
                const Real sweep=Real::fromRatio(35,100),margin=Real::fromRatio(1,20);
                const Vec2 separation=v2(tr->pos)-(pos-fwd*(sweep/2));
                if(fxAbs(separation.dot(axis))>(halfLen+sweep/2)*dot+(halfWid+margin)*cross+type.length/2 ||
                   fxAbs(tl::trafficDetail::cross(separation,axis))>(halfLen+sweep/2)*cross+(halfWid+margin)*dot+type.width/2)return;
            }
            const Vec2 rel=v2(tr->pos)-pos;
            if(rel.dot(fwd)<Real{} && rel.dot(fwd)>-halfLen-along-Real::fromRatio(35,100) && fxAbs(tl::trafficDetail::cross(fwd,rel))<halfWid+across+Real::fromRatio(1,20))clear=false;
        });
        c.input={};
        if(clear){c.input.steer=fireResponse?Real{}:-tl::trafficDriverInput(T.rules.driver,yaw,v,pos,target,want).steer;if(v> -Real::fromInt(1))c.input.brake=Real::fromRatio(3,10);}
        else { c.input.handbrake=true; c.reverseUntil=0; if(!fireResponse)trReroute(sim, c, pos, fwd); }
        return;
    }
    if(fwd.dot(dirRef)<-kHalf && v<Real::fromRatio(1,2) && want>Real{}) {
        trReroute(sim, c, pos, fwd); c.reverseUntil=sim.tick()+sim.tickRate()*2; c.input={}; c.input.handbrake=true; return;
    }
    if(fwd.dot(dirRef)<-kHalf)want=Real{};
    // A checked detour can creep out of the broad pedestrian comfort zone.
    // Keep a swept chassis margin against every nearby person before moving.
    // Driving still performs its normal swept-body collision checks.
    if(fireResponse && c.ignore.valid() && sim.tick()<c.ignoreUntil){want=fxMin(want,Real::fromRatio(5,2));if(blocker.valid()){
        bool safe=true;
        gs.hash.query(v3(pos),halfLen+Real::fromInt(2),[&](Entity e){if(e==c.e||drivingCar(sim, e))return;auto*u=w.tryGet<Unit>(e);auto*tr=w.tryGet<Transform>(e);if(!u||!tr||u->hp <= Real{}||(u->flags&kUnitOffMap))return;const auto&type=m.rules().types[u->type];if(type.structure||(type.layer&kLayerAir))return;
            const Vec2 d=v2(tr->pos)-pos;const Real along=d.dot(fwd),side=fxAbs(tl::trafficDetail::cross(d,fwd));
            const Real dx=fxMax(fxMax(-halfLen-along,along-halfLen-Real::fromRatio(1,4)),Real{}),dy=fxMax(side-halfWid,Real{}),margin=type.radius+Real::fromRatio(1,5);
            if(dx*dx+dy*dy<margin*margin)safe=false;
        });
        if(safe)want=fxMax(want,Real::fromRatio(1,2));
    }}
    c.input = tl::trafficDriverInput(T.rules.driver, yaw, v, pos, target, want);
    // a wheeled car steers by its rear axle (pure pursuit): the point `ld` ahead of the rear axle on the route sets
    // the curvature, the steering angle for it is atan(2 * wheelbase * sin(alpha) / ld). Pointing the middle of a
    // long body at a point close ahead cuts corners and then overshoots out of the lane.
    const Axles ax = axlesOf(vt, T.mpc);
    // (only following its route at speed: pulling round a parked car, to the kerb or out of the way of a siren, at a
    // crawl, it steers straight at its point as before)
    if (ax.base > Real{} && v > Real::fromRatio(4, 5) && target == target0 && !(fireResponse && c.ignore.valid() && sim.tick() < c.ignoreUntil)) {
        const Vec2 rearP = pos + fwd * ax.rear;
        const Real ld = fxMax(look - ax.rear, ax.base * Real::fromRatio(8, 5));
        const Vec2 tgt = tl::trafficPursuit(rearP, pts, ld);
        const Vec2 d = tgt - rearP;
        if (d.lengthSq() > Real{}) {
            const Real alpha = lib::mechanics::vehicleDetail::wrap(fxAtan2Turns(d.x, d.y) - yaw);
            const Real delta = fxAtan2Turns(ax.base * fxSinTurns(alpha) * 2, d.length());
            const Real lock = steerLock(ax, v);
            if (lock > Real{}) c.input.steer = fxClamp(delta / lock, -kUnit, kUnit);
        }
    }
}

// People near the stop who are standing about get on, others get off onto the sidewalk next to it.
void trPassengers(Simulation& sim, GameCore& m, TrafficStore& st, const TrafficBusStop& stop, const TrafficCar& bus) {
    TrafficData& T = trafficDataOf(sim.world());
    if (T.rules.passengers <= 0 || T.rules.people.empty()) return;
    World& w = sim.world();
    const int stopIndex = int(&stop - T.stops.data());
    int on = int(sim.rng().below(uint32_t(T.rules.passengers + 1)));
    for (TrafficPerson& p : byIndex<TrafficPerson>(w)) {
        if (personPinned(w, st, p)) continue;
        if (p.citizen >= 0) { trBusCitizen(sim, m, st, stopIndex, &p, bus); continue; }   // citizens take the bus at their own stop only
        if (on <= 0) continue;
        if (p.panic || p.state != PedState::Pause || !w.alive(p.e) || w.get<Unit>(p.e).hp <= Real{}) continue;
        if ((v2(w.get<Transform>(p.e).pos) - stop.kerb).lengthSq() > Real::fromInt(4)) continue;
        silentRemove(sim, p.e);
        --on;
    }
    trBusCitizen(sim, m, st, stopIndex, nullptr, bus);
    const int off = int(sim.rng().below(uint32_t(T.rules.passengers + 1)));
    const int cx = int(stop.kerb.x.floorInt()), cz = int(stop.kerb.y.floorInt());
    int cell = -1;
    for (int r = 0; r <= 2 && cell < 0; ++r)
        for (int dz = -r; dz <= r && cell < 0; ++dz)
            for (int dx = -r; dx <= r; ++dx) {
                const int x = cx + dx, z = cz + dz;
                if (x < 0 || z < 0 || x >= T.net.w || z >= T.net.h || !T.side[size_t(z * T.net.w + x)]) continue;
                cell = z * T.net.w + x; break;
            }
    if (cell < 0) return;
    for (int i = 0; i < off && int(w.countExisting<TrafficPerson>()) < T.rules.maxPeople + T.rules.passengers; ++i) {
        const Vec3 pos{Real::fromInt(cell % T.net.w) + Real::fromRatio(int(sim.rng().below(7)) + 2, 10), Real{},
                       Real::fromInt(cell / T.net.w) + Real::fromRatio(int(sim.rng().below(7)) + 2, 10)};
        const uint16_t type = trPick(sim, T.rules.people);
        const Entity e = type == UINT16_MAX ? kNullEntity : m.spawn(sim, type, T.rules.peopleOwner, pos);
        if (!e.valid()) return;
        TrafficPerson p;
        p.e = e; p.hp = w.get<Unit>(e).hp; p.lastPos = pos;
        p.side = Real::fromRatio(int(sim.rng().below(21)) - 10, 10) * T.rules.side;
        p.until = sim.tick() + uint32_t(i) * sim.tickRate() / 2;
        insertSorted(w, p);
    }
}

int trafficKindOf(Simulation& sim, Entity vehicle) {
    auto* st = trafficStore(sim);
    if (!st) return -1;
    const TrafficCar* c = sim.world().tryGetConst<TrafficCar>(vehicle);
    return c ? int(c->kind) : -1;
}

// ----------------------------------------------------------------- people

bool trNewWalk(Simulation& sim, GameCore& m, TrafficPerson& p, const Vec2* threat, int goalCell) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    const MapGrid& g = m.state(sim).grid;
    const Vec3 pos = w.get<Transform>(p.e).pos;
    int start = g.cellOf(pos);
    const int W = T.net.w;
    if (start < 0 || size_t(start) >= T.walk.size()) return false;
    if (!T.walk[size_t(start)]) {   // off the sidewalk (thrown out of a car, pushed): the nearest walk cell
        const int cx = start % W, cz = start / W;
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
    // the search runs in a window around the walker (any city size costs the same)
    const int R = T.rules.routeMax + 8, sx = start % W, sz = start / W;
    const int x0 = std::max(0, sx - R), z0 = std::max(0, sz - R), x1 = std::min(W - 1, sx + R), z1 = std::min(T.net.h - 1, sz + R);
    const int lw = x1 - x0 + 1, lh = z1 - z0 + 1;
    std::vector<uint8_t> mask(size_t(lw) * size_t(lh));
    for (int z = 0; z < lh; ++z)
        for (int x = 0; x < lw; ++x) mask[size_t(z * lw + x)] = T.walk[size_t((z0 + z) * W + x0 + x)];
    auto global = [&](int local) { return (z0 + local / lw) * W + x0 + local % lw; };
    std::vector<int32_t> dist, parent;
    tl::trafficWalkField(lw, lh, mask, (sz - z0) * lw + (sx - x0), dist, parent, T.rules.routeMax + 8);
    int goal = -1;
    if (threat) {   // the reachable cell farthest from the threat (ties: the lower cell index)
        Real best{};
        for (size_t i = 0; i < dist.size(); ++i) {
            const int gc = global(int(i));
            if (dist[i] < 4 || trafficStripAt(T, gc) >= 0) continue;
            const Vec2 c{Real::fromInt(gc % W) + kHalf, Real::fromInt(gc / W) + kHalf};
            const Real d = (c - *threat).lengthSq();
            if (goal < 0 || d > best) { best = d; goal = int(i); }
        }
    } else if (goalCell >= 0) {   // toward an address: the reachable cell of the window nearest to it
        const Vec2 to{Real::fromInt(goalCell % W) + kHalf, Real::fromInt(goalCell / W) + kHalf};
        Real best{};
        for (size_t i = 0; i < dist.size(); ++i) {
            const int gc = global(int(i));
            if (dist[i] < 1 || (trafficStripAt(T, gc) >= 0 && gc != goalCell)) continue;
            const Vec2 c{Real::fromInt(gc % W) + kHalf, Real::fromInt(gc / W) + kHalf};
            const Real d = (c - to).lengthSq();
            if (goal < 0 || d < best) { best = d; goal = int(i); }
        }
        // no cell of the window is nearer than where he stands: he is as near as the sidewalks get
        const Vec2 here{Real::fromInt(sx) + kHalf, Real::fromInt(sz) + kHalf};
        if (goal >= 0 && best >= (here - to).lengthSq()) goal = -1;
    } else {
        uint32_t seen = 0;
        for (size_t i = 0; i < dist.size(); ++i) {
            if (dist[i] < T.rules.routeMin || dist[i] > T.rules.routeMax || trafficStripAt(T, global(int(i))) >= 0) continue;
            if (sim.rng().below(++seen) == 0) goal = int(i);   // reservoir: uniform over the candidates
        }
    }
    if (goal < 0) return false;
    p.path = tl::trafficWalkPath(parent, dist, goal);
    for (int32_t& c : p.path) c = global(c);
    if (start != g.cellOf(pos)) p.path.insert(p.path.begin(), start);
    p.idx = 0; p.legEnd = 0;
    return !p.path.empty();
}

// Hands the next leg of the walk to the movement system: sidewalk cells up to the next crossing, or the crossing and
// the first sidewalk cell beyond it.
void trStartLeg(Simulation& sim, TrafficPerson& p) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    const int W = T.net.w;
    size_t end = p.idx;
    const bool crossing = trafficStripAt(T, p.path[p.idx]) >= 0;
    while (end < p.path.size() && (trafficStripAt(T, p.path[end]) >= 0) == crossing) ++end;
    if (crossing && end < p.path.size()) ++end;
    std::vector<Vec3> pts;
    Vec3 prev = w.get<Transform>(p.e).pos;
    auto centre = [&](int cell) { return Vec3{Real::fromInt(cell % W) + kHalf, Real{}, Real::fromInt(cell / W) + kHalf}; };
    for (size_t i = p.idx; i < end; ++i) {
        const Vec3 c = centre(p.path[i]);
        const Vec3 nxt = i + 1 < p.path.size() ? centre(p.path[i + 1]) : c;
        Vec2 d = tl::trafficDetail::normalised(v2(nxt - c));
        const Vec2 din = tl::trafficDetail::normalised(v2(c - prev));
        if (d.lengthSq() == Real{}) d = din;
        // straight on: skip the cell (one waypoint per run)
        if (i + 1 < end && i > p.idx && d == din) { prev = c; continue; }
        const Vec2 r = rightOnScreen(tl::trafficDetail::normalised(d + din)) * (T.rules.net.leftHand ? -p.side : p.side);
        pts.push_back(c + v3(r));
        prev = c;
    }
    p.legEnd = uint16_t(end);
    p.leg = std::move(pts);
    p.legPt = 0;
    if (p.leg.empty()) return;
    if (auto* o = w.tryGet<Orders>(p.e)) o->queue.clear();
    p.state = PedState::Walk;
    p.moved = sim.tick();
    trNextPoint(sim, p);
}

// One point at a time: when the walker is blocked the movement system re-paths only to the next corner of the
// sidewalk, never across the road to the end of the leg.
void trNextPoint(Simulation& sim, TrafficPerson& p) {
    if (p.legPt >= p.leg.size()) return;
    if (auto* mb = sim.world().tryGet<Mobile>(p.e)) {
        const Vec3 q = p.leg[p.legPt++];
        mb->path.assign(1, q); mb->pathPos = 0; mb->goal = q; mb->goalRadius = Real::fromRatio(1, 10);
        mb->moving = true; mb->stuck = Real{}; mb->flow = false; mb->roadPath.clear();
    }
}

void trPanic(Simulation& sim, GameCore& m, TrafficPerson& p, Vec2 threat) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    const bool was = p.panic;
    if (!trNewWalk(sim, m, p, &threat)) return;
    p.panic = true;
    p.until = sim.tick() + ticksOf(T.rules.panicSeconds, sim.tickRate());
    if (!was) if (auto* b = w.tryGet<Buffs>(p.e)) b->list.push_back({Stat::Speed, Real{}, T.rules.panicSpeed, p.until, kNoType});
    trStartLeg(sim, p);
}

void trAdoptPeople(Simulation& sim, TrafficStore& st) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    std::vector<Entity> fresh;
    st.exempt.erase(std::remove_if(st.exempt.begin(), st.exempt.end(), [&](Entity e) { return !w.alive(e) || w.get<Unit>(e).hp <= Real{}; }), st.exempt.end());
    w.each<Unit, Transform>([&](Entity e, Unit& u, Transform&) {
        if (u.hp <= Real{} || (u.flags & kUnitOffMap) || !trIsPersonType(T, u.type) || !w.has<Mobile>(e)) return;
        if (std::binary_search(st.exempt.begin(), st.exempt.end(), e, [](Entity a, Entity b) { return a.index < b.index; })) return;
        if (!w.has<TrafficPerson>(e)) fresh.push_back(e);
    });
    std::sort(fresh.begin(), fresh.end(), [](Entity a, Entity b) { return a.index < b.index; });
    for (Entity e : fresh) {
        TrafficPerson p;
        p.e = e; p.hp = w.get<Unit>(e).hp; p.lastPos = w.get<Transform>(e).pos;
        p.side = Real::fromRatio(int(sim.rng().below(21)) - 10, 10) * T.rules.side;
        p.until = sim.tick() + sim.rng().below(sim.tickRate() * 3 + 1);
        insertSorted(w, p);
    }
}

bool trSpawnPerson(Simulation& sim, GameCore& m, TrafficStore& /*st*/, const std::vector<Vec2>& foci, Real minDist) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    GameState& gs = m.state(sim);
    const int W = T.net.w, R = int(T.rules.peopleMax.toInt()) + 1;
    for (int attempt = 0; attempt < 12; ++attempt) {
        int cx, cz;   // a random sidewalk cell of the square around a hero
        if (!foci.empty()) {
            const Vec2 f = foci[sim.rng().below(uint32_t(foci.size()))];
            const int fx = int(f.x.floorInt()), fz = int(f.y.floorInt());   // the square around the hero, cut to the map
            cx = sim.rng().range(std::max(0, fx - R), std::max(0, std::min(T.net.w - 1, fx + R)));
            cz = sim.rng().range(std::max(0, fz - R), std::max(0, std::min(T.net.h - 1, fz + R)));
        } else { cx = int(sim.rng().below(uint32_t(W))); cz = int(sim.rng().below(uint32_t(T.net.h))); }
        if (cx < 0 || cz < 0 || cx >= W || cz >= T.net.h || !T.side[size_t(cz * W + cx)]) continue;
        const int cell = cz * W + cx;
        const Vec2 pos{Real::fromInt(cell % W) + Real::fromRatio(int(sim.rng().below(9)) + 1, 10),
                       Real::fromInt(cell / W) + Real::fromRatio(int(sim.rng().below(9)) + 1, 10)};
        if (!foci.empty()) {
            const Real d2 = nearestSq(foci, pos);
            if (d2 < minDist * minDist || d2 > T.rules.peopleMax * T.rules.peopleMax) continue;
        }
        bool clear = true;
        gs.hash.query(v3(pos), Real::fromRatio(1, 2), [&](Entity o) {
            auto* ou = w.tryGet<Unit>(o);
            if (ou && ou->hp > Real{} && !(ou->flags & kUnitOffMap) && (flat(w.get<Transform>(o).pos) - v3(pos)).length() < Real::fromRatio(1, 2)) clear = false;
        });
        if (!clear) continue;
        const uint16_t type = trPick(sim, T.rules.people);
        if (type == UINT16_MAX) return false;
        const Entity e = m.spawn(sim, type, T.rules.peopleOwner, v3(pos));
        if (!e.valid()) return false;
        TrafficPerson p;
        p.e = e; p.hp = w.get<Unit>(e).hp; p.lastPos = v3(pos);
        p.side = Real::fromRatio(int(sim.rng().below(21)) - 10, 10) * T.rules.side;
        p.until = sim.tick();
        insertSorted(w, p);
        return true;
    }
    return false;
}

void trPeople(Simulation& sim, GameCore& m, TrafficStore& st, const std::vector<Vec2>& foci) {
    TrafficData& T = trafficDataOf(sim.world());
    if (T.rules.people.empty() && st.citizens.empty()) return;
    World& w = sim.world();
    // People taken over by a service or a script (ServicePassenger, ServiceState.h) keep their citizen record and
    // the standard sidewalk / signal walker, which answers their walk requests.
    auto claimed=[&](Entity e) {const auto* sp=w.tryGet<ServicePassenger>(e);return sp && sp->claim;};
    if (sim.tick() >= st.nextAdopt) { trAdoptPeople(sim, st); st.nextAdopt = sim.tick() + sim.tickRate(); }
    for (const Entity e : entitiesByIndex<TrafficPerson>(w))
        if (!(w.get<Unit>(e).hp > Real{} && (!(w.get<Unit>(e).flags & kUnitOffMap) || claimed(e)))) w.remove<TrafficPerson>(e);
    for(TrafficPerson& p:byIndex<TrafficPerson>(w)) {
        auto* sp=w.tryGet<ServicePassenger>(p.e);
        const bool held=sp && sp->claim,wasHeld=sp && sp->seen;
        auto& unit=w.get<Unit>(p.e);
        if(held && sp->aboard) unit.flags|=kUnitInCargo;
        else if(wasHeld || held) unit.flags&=~kUnitInCargo;
        if(!held && wasHeld) {
            if(auto* orders=w.tryGet<Orders>(p.e)) orders->queue.clear();
            m.stopMoving(sim,p.e);p.path.clear();p.leg.clear();p.idx=p.legEnd=p.legPt=0;p.state=PedState::Pause;p.until=sim.tick();p.panic=false;
            if(p.citizen>=0 && size_t(p.citizen)<st.citizens.size()) {
                auto& citizen=st.citizens[size_t(p.citizen)];citizen.leg=kLegWalk;citizen.stopA=citizen.stopB=-1;
                int dest=citizen.via && citizen.school>=0?citizen.school:citizen.state==kCitizenToWork?citizen.work:citizen.home;
                p.goal=dest>=0?T.places[size_t(dest)].cell:-1;
            }
        }
        if(sp) sp->seen=held;
        if(!held) { if(sp && !wasHeld) w.remove<ServicePassenger>(p.e); continue; }   // released and reset: gone
        const int32_t request=sp->walkRequest;
        if(request>0 && std::abs(sp->walkResult)!=request) {
            if(auto* orders=w.tryGet<Orders>(p.e)) orders->queue.clear();
            m.stopMoving(sim,p.e);p.path.clear();p.leg.clear();p.idx=p.legEnd=p.legPt=0;p.state=PedState::Pause;p.panic=false;
            Vec2 goal{sp->walkX,sp->walkZ};
            int cell=trSidewalkNear(T, goal, 3);
            bool ok=trWalkTo(sim, m, p, cell);
            if(!ok && cell>=0 && m.state(sim).grid.cellOf(w.get<Transform>(p.e).pos)==cell) ok=true;
            sp->walkResult=ok?request:-request;
            sp->walkDone=0;
            if(ok && !p.path.empty()) {if(trafficStripAt(T, p.path[0])>=0&&!trafficWalkAllowed(sim, trafficStripAt(T, p.path[0])))p.state=PedState::Wait;else trStartLeg(sim, p);}
        }
        if(p.state==PedState::Pause && p.idx>=p.path.size() && sp->walkResult==request)
            sp->walkDone=request;
    }
    if (!foci.empty())
        for (TrafficPerson& p : byIndex<TrafficPerson>(w))
            if (!personPinned(w, st, p) && nearestSq(foci, v2(w.get<Transform>(p.e).pos)) > T.rules.peopleDespawn * T.rules.peopleDespawn) {
                trCitizenUnseen(sim, st, p, v2(w.get<Transform>(p.e).pos));   // a citizen goes on unseen, from where he is
                silentRemove(sim, p.e);
            }
    for (const Entity e : entitiesByIndex<TrafficPerson>(w))
        if (w.get<Unit>(e).hp <= Real{}) w.remove<TrafficPerson>(e);
    const Real minDist = st.placed ? T.rules.peopleMin : Real::fromInt(3);
    int budget = st.placed ? (T.base ? std::max(1, (T.rules.maxPeople - int(w.countExisting<TrafficPerson>())) / 10) : 1) : T.rules.maxPeople * 3;   // the first tick fills the streets (a failed try is just a bad spot)
    if (!st.placed || sim.tick() % 4 == 0)
        while (budget-- > 0 && int(w.countExisting<TrafficPerson>()) < T.rules.maxPeople) trSpawnPerson(sim, m, st, foci, minDist);

    // threats this tick: shots, hits, deaths; fast cars driven by heroes
    std::vector<Vec2> threats;
    for (const TrafficEvent& ev : st.happened) threats.push_back(v2(ev.pos));
    // fast: driven by a hero (people run from them); coming: anything that rolls (people in its way jump aside)
    struct Fast { Vec2 p, v; };
    struct Coming { Vec2 p, dir; Real speed, half; };
    std::vector<Fast> fast;
    std::vector<Coming> coming;
    if (const DrivingData* drv = drivingData(sim.world()); drv && drv->rules.enabled)
        for (const Entity ce : vehicles::vehicleEntities(w)) {
                const auto& c = *vehicles::driveOf(w, ce);
                const Vec2 cp{c.controller.position.x / T.mpc, c.controller.position.z / T.mpc}, cv{c.controller.velocity.x / T.mpc, c.controller.velocity.z / T.mpc};
                if (c.driver.valid() && fxAbs(tl::vehicleForwardSpeed(c.controller)) > Real::fromInt(6)) fast.push_back({cp, cv});
                const Real sp = cv.length();
                if (sp * T.mpc < Real::fromInt(3) || !w.alive(ce)) continue;
                Real half = Real::fromRatio(1, 4);
                for (auto& t : drv->rules.vehicles) if (t.type == w.get<Unit>(ce).type) half = t.width / 2;
                coming.push_back({cp, cv / sp, sp, half});
            }

    const Real r2 = T.rules.panicRadius * T.rules.panicRadius;
    for (TrafficPerson& p : byIndex<TrafficPerson>(w)) {
        const Unit& u = w.get<Unit>(p.e);
        const Vec3 pos3 = w.get<Transform>(p.e).pos;
        const Vec2 pos = v2(pos3);
        if(claimed(p.e)) {p.hp=u.hp;if(u.flags&kUnitInCargo)continue;}
        // panic triggers
        const Vec2* threat = nullptr;
        Vec2 hurtAt = pos - Vec2{Real::fromRatio(1, 10), Real{}};
        const bool hurt = u.hp < p.hp;
        if (hurt) threat = &hurtAt;
        for (auto& t : threats) if (!threat && (t - pos).lengthSq() <= r2) threat = &t;
        for (auto& f : fast) {
            if (threat) break;
            const Vec2 rel = pos - f.p;
            if (rel.lengthSq() < Real::fromInt(9) && rel.dot(f.v) > Real{}) threat = &f.p;
        }
        p.hp = u.hp;
        // a car about to hit him: a jump to the side, out of its way (wherever that is; back to the sidewalk afterwards)
        const bool dodging = p.state == PedState::Walk && p.path.empty();
        if (!claimed(p.e) && !dodging && u.hp > Real{})
            for (auto& cm : coming) {
                const Vec2 rel = pos - cm.p;
                const Real ahead = rel.dot(cm.dir), lat = tl::trafficDetail::cross(cm.dir, rel);
                if (ahead <= Real{} || ahead > cm.speed * Real::fromRatio(6, 5) + kUnit || fxAbs(lat) > cm.half + Real::fromRatio(2, 5)) continue;
                // to the side he is already on (dead centre: by his entity index), as far as there is room
                const bool neg = lat != Real{} ? lat < Real{} : (p.e.index & 1) != 0;
                Vec2 perp{-cm.dir.y, cm.dir.x};   // cross(dir, perp) > 0
                if (neg) perp = perp * -kUnit;
                static const int kStep[4] = {12, 8, -12, -8};   // tenths of a cell: his side first, then the other
                for (int stp : kStep) {
                    const Vec3 to = v3(pos + perp * Real::fromRatio(stp, 10));
                    if (!m.state(sim).grid.passableAt(to, kLayerGround)) continue;
                    if (auto* o = w.tryGet<Orders>(p.e)) o->queue.clear();
                    p.path.clear(); p.idx = 0; p.legEnd = 0;
                    p.leg.assign(1, to); p.legPt = 0;
                    p.state = PedState::Walk; p.moved = sim.tick(); p.lastPos = pos3;
                    if (!p.panic) if (auto* b = w.tryGet<Buffs>(p.e)) b->list.push_back({Stat::Speed, Real{}, T.rules.panicSpeed * 2, sim.tick() + sim.tickRate(), kNoType});
                    trNextPoint(sim, p);
                    break;
                }
                break;
            }
        const bool finishingDodge = p.state == PedState::Walk && p.path.empty() && !hurt;
        if (!finishingDodge && !claimed(p.e) && threat && (!p.panic || hurt)) { trPanic(sim, m, p, *threat); continue; }
        if (threat && p.panic) p.until = std::max(p.until, sim.tick() + ticksOf(T.rules.panicSeconds, sim.tickRate()) / 2);

        auto* mb = w.tryGet<Mobile>(p.e);
        auto* ord = w.tryGet<Orders>(p.e);
        if (!mb) continue;
        switch (p.state) {
        case PedState::Pause:
            if(personPinned(w, st, p)) break;
            if (sim.tick() < p.until) break;
            if (p.citizen >= 0 && size_t(p.citizen) >= st.citizens.size()) p.citizen = -1;
            if (p.citizen >= 0 && !p.panic) {   // on his way to an address: the next stretch, the bus stop, the door
                if (!trCitizenStep(sim, m, st, p, pos)) break;
            } else if (!trNewWalk(sim, m, p, nullptr)) { p.until = sim.tick() + sim.tickRate() * 2; break; }
            if (trafficStripAt(T, p.path[0]) >= 0 && !trafficWalkAllowed(sim, trafficStripAt(T, p.path[0]))) { p.state = PedState::Wait; break; }   // starts at the kerb
            trStartLeg(sim, p);
            break;
        case PedState::Wait:
            if (p.idx >= p.path.size()) { p.state = PedState::Pause; break; }
            if (p.panic || trafficWalkAllowed(sim, trafficStripAt(T, p.path[p.idx]))) trStartLeg(sim, p);
            break;
        case PedState::Walk: {
            // someone else gave it orders (a script, the computer player): the walk is over
            if (ord && !ord->queue.empty()) { p.state = PedState::Pause; p.until = sim.tick() + sim.tickRate() * 5; break; }
            if ((pos3 - p.lastPos).lengthSq() > Real::fromRatio(1, 400)) { p.moved = sim.tick(); p.lastPos = pos3; }
            if (mb->moving && sim.tick() - p.moved < sim.tickRate() * 4) break;
            if (mb->moving) { m.stopMoving(sim, p.e); p.state = PedState::Pause; p.until = sim.tick() + sim.tickRate(); break; }   // stuck
            if (p.legPt < p.leg.size()) { trNextPoint(sim, p); break; }
            p.idx = p.legEnd;
            if (p.idx >= p.path.size()) {
                if (p.panic && sim.tick() < p.until && trNewWalk(sim, m, p, &hurtAt)) { trStartLeg(sim, p); break; }   // keep running
                p.panic = false;
                p.state = PedState::Pause;
                if (p.citizen >= 0) { p.until = sim.tick(); break; }   // no strolling: the next stretch at once
                p.until = sim.tick() + ticksOf(T.rules.pauseMin + (T.rules.pauseMax - T.rules.pauseMin) * sim.rng().unit(), sim.tickRate());
                break;
            }
            if (trafficStripAt(T, p.path[p.idx]) >= 0 && !p.panic && !trafficWalkAllowed(sim, trafficStripAt(T, p.path[p.idx]))) { p.state = PedState::Wait; break; }
            trStartLeg(sim, p);
            break;
        }
        }
    }
}

// ----------------------------------------------------------------- bus depot

int trBusDrivers(const TrafficData& T, TrafficStore& st) {
    if (T.rules.busCrew.empty()) return -1;
    int kind = -1;
    for (size_t k = 0; k < T.rules.population.kinds.size(); ++k) if (T.rules.population.kinds[k].id == T.rules.busCrew) kind = int(k);
    if (kind < 0) return -1;
    int n = 0;
    for (const auto& c : st.citizens)
        if (c.state == kCitizenWork && c.work >= 0 && size_t(c.work) < T.places.size() && T.places[size_t(c.work)].kind == kind) ++n;
    return n;
}

const TrafficBusLine::Step* trDepotStep(const TrafficData& T, int line) {
    if (!T.rules.busDepot || line < 0 || size_t(line) >= T.lines.size()) return nullptr;
    const TrafficBusLine::Step* best = nullptr; Real bestD{};
    for (const auto& s : T.lines[size_t(line)].path) {
        const auto& P = T.net.pieces[size_t(s.piece)];
        if (P.length() < 3) continue;
        const Vec2 mid = tl::trafficLanePoint(T.net, P, s.dir, 0, (Real::fromInt(P.along0) + Real::fromInt(P.along1)) / 2);
        Real d{};bool first = true;
        for (const Vec2& dp : T.rules.busDepots) { const Real q = (mid - dp).lengthSq(); if (first || q < d) { d = q; first = false; } }
        if (!best || d < bestD) { best = &s; bestD = d; }
    }
    return best;
}


// former inline accessors of the class (ECS-only E3)
bool trafficActive(const TrafficData& T) { return T.rules.enabled; }
const TrafficRules& trafficRules(const TrafficData& T) { return T.rules; }
const lib::mechanics::TrafficNet& trafficNet(const TrafficData& T) { return T.net; }
const std::vector<TrafficPlace>& trafficPlaces(const TrafficData& T) { return T.places; }
size_t trafficLineCount(const TrafficData& T) { return T.lines.size(); }
const std::string& trafficLineId(const TrafficData& T, int line) { static const std::string none; return line >= 0 && size_t(line) < T.lines.size() ? T.lines[size_t(line)].id : none; }
const std::vector<int32_t>& trafficLineStops(const TrafficData& T, int line) { return T.lines[size_t(line)].stops; }
uint32_t trafficOffset(const TrafficData& T, int junction) { return junction >= 0 && size_t(junction) < T.offset.size() ? T.offset[size_t(junction)] : 0; }
int trafficStripAt(const TrafficData& T, int cell) { return cell >= 0 && size_t(cell) < T.stripAt.size() ? T.stripAt[size_t(cell)] : -1; }
// Project-owned jobs reuse the authoritative lane planner and citizen scheduler.
bool trafficProjectRoute(Simulation& sim, TrafficCar& c, Vec2 goal, Vec2 pos, Vec2 fwd) {
    TrafficData& T = trafficDataOf(sim.world());
    if (!trRoadSpot(T, goal, 10, c.destPiece, c.destAlong)) return false;
    c.task = 250; return trReroute(sim, c, pos, fwd);
}
bool trafficProjectSidewalk(const TrafficData& T, Vec2 p) {
    int x = int(p.x.floorInt()), z = int(p.y.floorInt());
    return x >= 0 && z >= 0 && x < T.net.w && z < T.net.h && T.side[size_t(z * T.net.w + x)];
}
bool trafficProjectOnShift(const TrafficData& T, const TrafficCitizen& c, int minute) { return trOnShift(T, c, minute, 0); }
void trafficProjectHome(Simulation& sim, GameCore& m, TrafficStore& st, int id) { trDepart(sim, m, st, id, kCitizenToHome); }
int trDestOf(const TrafficCitizen& c) { return c.via && c.school >= 0 ? c.school : c.state == kCitizenToWork ? c.work : c.home; }   // where this stretch ends

} // namespace aiverse::game
