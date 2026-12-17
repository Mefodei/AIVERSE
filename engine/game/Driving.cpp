// Driving on a grid map (Driving.h): the grid-map host of the vehicle system (engine/vehicles/Vehicles.h) -
// vehicle adoption, getting in / out, the hero's stick as the driver's controls, the sweep of the body over the map
// grid and other units, decks, damage and the race seats. Fixed maths only; every loop runs in entity-index order.
#include "Driving.h"
#include "engine/vehicles/VehicleSystems.h"
#include "engine/core/SweptShapes.h"
namespace {
// Conservative rejection only: exact deckSpot, deck ordering and mouth rules still decide for nearby cars.
// Q16 normalization can displace a projected endpoint by < segment-length raw units per axis.
bool deckMayTouchBody(const aiverse::game::DrivingDeck& d, aiverse::Vec3 center, aiverse::Real halfBody) {
    using namespace aiverse;
    if (d.pts.size() < 2 || d.at.size() != d.pts.size()) return true;
    int64_t projectionError = 4;
    for (size_t i = 1; i < d.pts.size(); ++i) projectionError = std::max(projectionError, (d.at[i] - d.at[i - 1]).floorInt() + 4);
    const Real margin = halfBody + d.width / 2 + Real::fromRatio(1, 16) + fromQ16(projectionError);
    return lib::mayTouch(lib::polylineBounds(std::span<const Vec3>(d.pts), margin), center.x, center.z);
}
}
#include "Systems.h"
#include "../core/Archive.h"
#include "../core/FixedMath.h"
#include "../roads/RoadNet.h"
#include "engine/mechanics/VehicleData.h"
#include "engine/mechanics/VehiclePersistence.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::game {
using namespace detail;
namespace vl = lib::mechanics;
namespace vs = vehicles;

namespace {
const Real kUnit = Real::fromInt(1);
const Real kGap = Real::fromRatio(1, 64);

Vec3 forwardOf(Real yaw) { return {fxSinTurns(yaw), Real{}, fxCosTurns(yaw)}; }   // yaw 0 = +z, a quarter turn = +x
Vec3 rightOf(Vec3 f) { return {f.z, Real{}, -f.x}; }
Real number(const Json& j, const char* key, Real def, const std::string& where, bool positive) {
    Real v = j.getFx(key, def);
    if (v < Real{} || (positive && v == Real{}))
        throw std::runtime_error(where + "." + key + (positive ? ": must be positive" : ": must not be negative"));
    return v;
}
// Where a point is relative to a deck: distance along the centre line, distance from it, the way back to it.
struct DeckSpot {
    Real along, side;
    Vec3 toAxis;
    bool outside = true;   // past either end (the open mouths), or the deck has no line
};
const Real kMouth = Real::fromRatio(3, 2);   // cells from an end where the deck is still at ground height

DeckSpot deckSpot(const DrivingDeck& d, Vec3 p) {
    DeckSpot best;
    bool have = false;
    for (size_t i = 0; i + 1 < d.pts.size(); ++i) {
        const Vec3 a = flat(d.pts[i]);
        const Real len = d.at[i + 1] - d.at[i];
        const Vec3 dir = flat(d.pts[i + 1] - d.pts[i]) / len;
        const Real t = flat(p - a).dot(dir), tc = fxClamp(t, Real{}, len);
        const Vec3 dv = flat(a + dir * tc - p);
        const Real dist = dv.length();
        if (have && dist >= best.side) continue;
        best = {d.at[i] + tc, dist, dv, (i == 0 && t < Real{}) || (i + 2 == d.pts.size() && t > len)};
        have = true;
    }
    return best;
}
Real deckMouth(const DrivingDeck& d) { return fxMin(kMouth, d.length() / 2); }
// deep: far enough from both ends to be above / below the ground level
bool deckDeep(const DrivingDeck& d, Vec3 p) {
    const DeckSpot s = deckSpot(d, p);
    const Real m = deckMouth(d);
    return !s.outside && s.along > m && s.along < d.length() - m;
}
// Two bodies on different levels pass each other; near a mouth everybody is on the ground.
bool levelsApart(const std::vector<DrivingDeck>& decks, int deckA, Vec3 a, int deckB, Vec3 b) {
    if (deckA == deckB) return false;
    return (deckA < 0 || deckDeep(decks[size_t(deckA)], a)) && (deckB < 0 || deckDeep(decks[size_t(deckB)], b));
}
std::vector<DrivingDeck>& decksOf(Simulation& sim) {
    auto* d = sim.world().resource<DrivingDecks>();
    return d ? d->decks : sim.world().setResource<DrivingDecks>().decks;
}
} // namespace

// ================================================================= the vehicle system's host (Vehicles.h)

namespace {
DrivingData& drivingDataOf(const World& w) {
    static DrivingData kNone;   // no driving: an empty rule set (never written)
    const DrivingConfig* c = w.resourceConst<DrivingConfig>();
    return c && c->data ? *c->data : kNone;
}
} // namespace
static void drAdoptAndDrop(Simulation& sim, GameCore& m);
static void drAdoptOne(Simulation& sim, GameCore& m, Entity e);
static void drEnter(Simulation& sim, GameCore& m, uint8_t player, Entity hero);
static void drSeat(Simulation& sim, GameCore& m, Entity car, uint8_t player, Entity hero);
static bool drLeave(Simulation& sim, GameCore& m, Entity car, Entity hero, bool forced);
static vl::VehicleInput drHeroPedals(Simulation& sim, GameCore& m, const vs::VehicleDrive& c, bool& ok);
static bool drCollide(Simulation& sim, GameCore& m, Entity car, Vec3& pos, auto& impacts);
static const vehicles::VehicleType* drTypeOf(const DrivingData& T, uint16_t unitType);

struct GridVehicleSystems {
    GridVehicleSystems() = delete;
    struct Tick { GameCore& owner; Simulation& sim; World& world; const DrivingData& config; };
    static bool controllable(Tick, Entity, const vs::VehicleDrive&) { return true; }
    static vl::VehicleInput parked(Tick, Entity, const vs::VehicleDrive&) {
        vl::VehicleInput input;
        input.handbrake = true;
        return input;
    }
    static void stepped(Tick, Entity, const vs::VehicleDrive&, const vl::VehicleStepResult&) {}
    static bool wantsRespawn(Tick, size_t, Entity, const vs::VehicleDrive&) { return false; }
    static bool active(Tick ctx, Entity e, const vs::VehicleDrive&) {
        if (!ctx.world.alive(e)) return false;
        const Unit& u = ctx.world.get<Unit>(e);
        return u.hp > Real{} && !(u.flags & kUnitInCargo);
    }
    static bool driverPedals(Tick ctx, Entity, const vs::VehicleDrive& c, vl::VehicleInput& in) {
        bool ok = false;
        in = drHeroPedals(ctx.sim, ctx.owner, c, ok);
        return ok;
    }
    // nobody at the wheel: a traffic car's bot driver (Traffic.cpp)
    static bool botPedals(Tick ctx, Entity e, const vs::VehicleDrive&, vl::VehicleInput& in) {
        return trafficData(ctx.sim.world()) && trafficAiInput(ctx.sim, e, in);
    }
    // Surfaces under each wheel from the map's surface zones (ground level only; decks keep the default surface).
    static vl::VehicleContacts ground(Tick ctx, Entity, const vs::VehicleDrive& c) {
        vl::VehicleContacts k;
        if (ctx.config.surfaceZones.empty() || c.deck >= 0) return k;
        if (const vs::VehicleType* vt = ctx.config.rules.type(c.type))
            vl::vehicleWheelSurfaces(vt->def, c.controller, ctx.config.rules.surfaces, ctx.config.surfaceZones, k, 0, ctx.config.rules.metersPerCell);
        return k;
    }
    static void sweep(Tick ctx, Entity e, vs::VehicleDrive& c, const vl::VehicleStepResult& res, auto& impacts) {
        const Real mpc = ctx.config.rules.metersPerCell;
        const Vec3 from{res.from.x / mpc, Real{}, res.from.z / mpc}, to{c.controller.position.x / mpc, Real{}, c.controller.position.z / mpc};
        const Vec3 dv = to - from;
        const int n = int(std::clamp<int64_t>(1 + (dv.length() * 4).toInt(), 1, 8));   // sub-steps of a quarter cell
        Vec3 p = from;
        for (int i = 1; i <= n; ++i) {
            p = from + dv * Real::fromRatio(i, n);
            if (drCollide(ctx.sim, ctx.owner, e, p, impacts)) break;
        }
        vs::VehicleDrive& cc = *vs::driveOf(ctx.world, e);
        cc.controller.position = {p.x * mpc, Real{}, p.z * mpc};
        Transform& tr = ctx.world.get<Transform>(e);
        tr.pos = {p.x, tr.pos.y, p.z};
    }
    static void placed(Tick ctx, Entity e, vs::VehicleDrive& c) {
        const Real mpc = ctx.config.rules.metersPerCell;
        ctx.world.get<Unit>(e).facing = forwardOf(c.controller.yaw);
        if (auto* mb = ctx.world.tryGet<Mobile>(e)) { mb->moving = false; mb->vel = {c.controller.velocity.x / mpc, Real{}, c.controller.velocity.z / mpc}; }
        if (c.driver.valid() && ctx.world.alive(c.driver)) ctx.world.get<Transform>(c.driver).pos = ctx.world.get<Transform>(e).pos;
    }
    static void damage(Tick ctx, Entity victim, Real amount, Entity by, uint8_t player) {
        if (ctx.world.alive(victim) && ctx.world.get<Unit>(victim).hp > Real{}) ctx.owner.dealDamage(ctx.sim, victim, amount, 0, by, player);
    }

    // Race grid, seats and result use the same tick inputs.
    static void placeOnGrid(Tick ctx, size_t, Entity car, vs::VehicleDrive& c, const vl::RaceGridSlot& g) {
        const Real mpc = ctx.config.rules.metersPerCell;
        vl::respawnVehicle(ctx.config.rules.type(c.type)->def, c.controller, g.position, g.yaw);
        Transform& tr = ctx.world.get<Transform>(car);
        tr.pos = {g.position.x / mpc, tr.pos.y, g.position.z / mpc};
        ctx.world.get<Unit>(car).facing = forwardOf(g.yaw);
    }
    static bool seat(Tick ctx, size_t i, Entity car, vs::VehicleDrive& c) {
        auto* td = directControlStore(ctx.sim);
        const uint8_t player = uint8_t(std::min<size_t>(i + 1, 255));
        const Entity hero = td && player < sideCount<DirectControlPilot>(ctx.world) ? sideOf<DirectControlPilot>(ctx.world, player).hero : kNullEntity;
        const bool bot = (i < ctx.config.race->bots.size() && ctx.config.race->bots[i]) || !ctx.world.alive(hero) || ctx.world.get<Unit>(hero).hp <= Real{};
        if (!bot) {
            if (Entity other = vs::vehicleOf(ctx.world, hero); other.valid()) drLeave(ctx.sim, ctx.owner, other, hero, true);
            const Entity at = vs::driveOf(ctx.world, car)->driver;
            if (at.valid() && at != hero) drLeave(ctx.sim, ctx.owner, car, at, true);
            if (vs::driveOf(ctx.world, car)->driver != hero) drSeat(ctx.sim, ctx.owner, car, player, hero);
        } else {
            if (c.driver.valid()) drLeave(ctx.sim, ctx.owner, car, c.driver, true);
            vs::VehicleDrive& cc = *vs::driveOf(ctx.world, car);
            cc.autopilot = true;   // stepped every tick (a racing bot never sleeps)
            cc.pilot = {};
            cc.pilot.brake = kUnit;
            cc.pilot.handbrake = true;
        }
        return bot;
    }
    static vl::VehicleInput pedals(Tick ctx, size_t, Entity car, const vs::VehicleDrive& c) { return vs::ownPedals<GridVehicleSystems>(ctx, car, c); }
    static void respawned(Tick ctx, size_t, Entity car, vs::VehicleDrive& c) {
        const Real mpc = ctx.config.rules.metersPerCell;
        Transform& tr = ctx.world.get<Transform>(car);
        tr.pos = {c.controller.position.x / mpc, tr.pos.y, c.controller.position.z / mpc};
        ctx.world.get<Unit>(car).facing = forwardOf(c.controller.yaw);
        if (c.driver.valid() && ctx.world.alive(c.driver)) ctx.world.get<Transform>(c.driver).pos = tr.pos;
    }
    static int32_t raceOver(Tick ctx, int64_t winner) {   // the race decides the match: the winner's team (0: a draw)
        int team = 0;
        if (winner >= 1 && size_t(winner) <= ctx.sim.players().size()) team = ctx.sim.players()[size_t(winner - 1)].team;
        ctx.owner.state(ctx.sim).winnerTeam = team;
        return team;
    }
};

// ================================================================= data

const DrivingData* drivingData(const World& w) {
    const DrivingConfig* c = w.resourceConst<DrivingConfig>();
    return c && c->data ? c->data.get() : nullptr;
}

const std::vector<DrivingDeck>* drivingDecks(Simulation& sim) {
    DrivingData& T = drivingDataOf(sim.world());
    if (!T.rules.enabled) return nullptr;
    const auto* d = sim.world().resource<DrivingDecks>();
    return d ? &d->decks : nullptr;
}

void setupDriving(Simulation& sim, GameCore& m, const Json& rulesJson) {
    sim.world().eraseResource<DrivingConfig>();
    auto data = std::make_shared<DrivingData>();
    DrivingData& T = *data;
    std::vector<std::string> ids;
    for (auto& t : m.rules().types) ids.push_back(t.id);
    T.rules = vs::parseDriving(rulesJson["driving"], ids);
    if (!T.rules.enabled) return;
    sim.world().setResource<DrivingConfig>(DrivingConfig{std::move(data)});   // shared: snapshots copy a pointer
    if (!directControlRules(sim.world())) throw std::runtime_error("driving: needs the 'directControl' block (the hero is the driver)");
    T.rules.doorTicks = uint32_t((T.rules.doorSeconds * int64_t(sim.tickRate())).toInt());
    // how far a body of each type reaches from its centre (cars: half their length): the sweep's cheap first test
    T.reach.assign(m.rules().types.size(), Real{});
    for (size_t i = 0; i < T.reach.size(); ++i) T.reach[i] = m.rules().types[i].radius;
    for (auto& v : T.rules.vehicles) if (size_t(v.type) < T.reach.size()) T.reach[size_t(v.type)] = fxMax(v.length / 2, v.width / 2);
    sim.world().setResource<DrivingDecks>();
    drAdoptAndDrop(sim, m);
}

const vs::VehicleDrive* drivingCarOf(Simulation& sim, Entity driver) {
    DrivingData& T = drivingDataOf(sim.world());
    if (!T.rules.enabled || !driver.valid()) return nullptr;
    const vs::VehicleDrive* c = vs::driveOf(sim.world(), vs::vehicleOf(sim.world(), driver));
    return c && c->driver == driver ? c : nullptr;
}

Entity drivingVehicleOf(Simulation& sim, Entity driver) {
    return drivingCarOf(sim, driver) ? vs::vehicleOf(sim.world(), driver) : kNullEntity;
}

const vs::VehicleDrive* drivingCar(Simulation& sim, Entity vehicle) {
    DrivingData& T = drivingDataOf(sim.world());
    return T.rules.enabled ? vs::driveOf(sim.world(), vehicle) : nullptr;
}

bool drivingSetAutopilot(Simulation& sim, Entity vehicle, const vl::VehicleInput& input) {
    DrivingData& T = drivingDataOf(sim.world());
 return T.rules.enabled && vs::setAutopilot(sim.world(), vehicle, input); }
bool drivingClearAutopilot(Simulation& sim, Entity vehicle) {
    DrivingData& T = drivingDataOf(sim.world());
 return T.rules.enabled && vs::clearAutopilot(sim.world(), vehicle); }
bool drivingSetLocked(Simulation& sim, Entity vehicle, bool locked) {
    DrivingData& T = drivingDataOf(sim.world());
 return T.rules.enabled && vs::setLocked(sim.world(), vehicle, locked); }
bool drivingLocked(Simulation& sim, Entity vehicle) {
    DrivingData& T = drivingDataOf(sim.world());
 return T.rules.enabled && vs::isLocked(sim.world(), vehicle); }
Real drivingSpeed(Simulation& sim, Entity vehicle) {
    DrivingData& T = drivingDataOf(sim.world());
 return T.rules.enabled ? vs::speedOf(sim.world(), vehicle) : Real{}; }

void hashDriving(Simulation& sim, Hasher& h) {
    DrivingData& T = drivingDataOf(sim.world());
    if (!T.rules.enabled) return;
    const auto* d = drivingDecks(sim);
    vs::hashVehicles(sim.world(), h, d && !d->empty());
    if (T.race) T.race->hash(sim.world(), h);   // maps with a race only
}

// The vehicles themselves are unit pools (VehicleDrive, VehicleOccupant: Save.cpp); here the decks and the race.
void ioDriving(Simulation& sim, Archive& a) {
    DrivingData& T = drivingDataOf(sim.world());
    if (!T.rules.enabled) return;
    auto& decks = decksOf(sim);
    uint32_t nd = uint32_t(decks.size());
    aiverse::io(a, nd);
    if (!a.writing()) { if (nd > 100000) { a.fail(); return; } decks.assign(nd, {}); }
    for (auto& d : decks) a(d.id, d.width, d.pts, d.at);
    if (!a.writing()) {
        World& w = sim.world();
        for (Entity e : vs::vehicleEntities(w)) {
            const vs::VehicleDrive& c = *vs::driveOf(w, e);
            if (!vs::valid(c) || c.deck >= int(nd) || !w.has<Unit>(e) || !T.rules.type(c.type)) { a.fail(); return; }
        }
    }
    if (T.race) {   // maps with a race only: layout unchanged otherwise
        auto* rs = vs::VehicleRace::state(sim.world());
        vs::VehicleRace::io(a, rs ? *rs : sim.world().setResource<vs::RaceState>());
    }
}

// ================================================================= levels

void drivingLoadMap(Simulation& sim, const Json& map, const Json& roadTypes) {
    DrivingData& T = drivingDataOf(sim.world());
    if (!T.rules.enabled) return;
    auto& decks = decksOf(sim);
    decks.clear();
    // map "surfaces": road surface zones in cells (names from rules driving.surfaces / the built-in table)
    T.surfaceZones.clear();
    if (map.has("surfaces")) T.surfaceZones = vl::readVehicleSurfaceZones(map["surfaces"], T.rules.surfaces, "map surfaces");
    Json list = map["decks"];
    if (!list.isNull() && !list.isArray()) throw std::runtime_error("map decks: expected a list");
    // spline roads: their bridge and tunnel spans are decks too (heights over the ground, engine/roads roadDecks)
    if (map["roadNetwork"].isObject()) {
        const std::vector<roads::RoadTypeDef> types = roads::loadRoadTypes(roadTypes);
        const roads::RoadNetwork net = roads::parseRoadNetwork(map["roadNetwork"], types);
        const Json more = roads::roadDecks(net, types, roads::buildRoadGeometry(net, types));
        if (more.size() > 0) {
            if (list.isNull()) list = Json::array();
            for (auto& d : more.items()) list.push(d);
        }
    }
    if (list.isNull()) return;
    for (auto& dj : list.items()) {
        DrivingDeck d;
        d.id = dj.getStr("id");
        const std::string where = "map decks" + (d.id.empty() ? std::string() : " '" + d.id + "'");
        d.width = number(dj, "width", Real::fromInt(2), where, true);
        const Json& path = dj["path"];
        if (!path.isArray() || path.size() < 2) throw std::runtime_error(where + ".path: needs at least two points [x, z] or [x, z, height]");
        for (auto& pj : path.items()) {
            if (!pj.isArray() || pj.size() < 2 || pj.size() > 3) throw std::runtime_error(where + ".path: a point is [x, z] or [x, z, height]");
            const Vec3 p{pj[size_t(0)].fx(), pj.size() > 2 ? pj[size_t(2)].fx() : Real{}, pj[size_t(1)].fx()};
            Real at{};
            if (!d.pts.empty()) {
                const Real len = flat(p - d.pts.back()).length();
                if (len < Real::fromRatio(1, 16)) throw std::runtime_error(where + ".path: two points in the same place");
                at = d.at.back() + len;
            }
            d.pts.push_back(p);
            d.at.push_back(at);
        }
        if (decks.size() >= 32000) throw std::runtime_error("map decks: too many");
        decks.push_back(std::move(d));
    }
}

int drivingDeckOf(Simulation& sim, Entity vehicle) {
    const vs::VehicleDrive* c = drivingCar(sim, vehicle);
    return c ? c->deck : -1;
}

int drivingDeckIndex(Simulation& sim, const std::string& id) {
    if (const auto* d = drivingDecks(sim))
        for (size_t i = 0; i < d->size(); ++i) if ((*d)[i].id == id) return int(i);
    return -1;
}

Real drivingHeight(Simulation& sim, Entity vehicle) {
    DrivingData& T = drivingDataOf(sim.world());
    const auto* ds = drivingDecks(sim);
    const vs::VehicleDrive* c = drivingCar(sim, vehicle);
    if (!ds || !c || c->deck < 0) return {};
    const DrivingDeck& d = (*ds)[size_t(c->deck)];
    const Real mpc = T.rules.metersPerCell;
    const DeckSpot s = deckSpot(d, Vec3{c->controller.position.x / mpc, Real{}, c->controller.position.z / mpc});
    for (size_t i = 0; i + 1 < d.pts.size(); ++i)
        if (s.along <= d.at[i + 1] || i + 2 == d.pts.size())
            return d.pts[i].y + (d.pts[i + 1].y - d.pts[i].y) * fxClamp((s.along - d.at[i]) / (d.at[i + 1] - d.at[i]), Real{}, kUnit);
    return {};
}

bool drivingSetDeck(Simulation& sim, Entity vehicle, int deck) {
    const auto* ds = drivingDecks(sim);
    vs::VehicleDrive* c = ds ? vs::driveOf(sim.world(), vehicle) : nullptr;
    if (!c || deck < -1 || deck >= int(ds->size())) return false;
    if (deck >= 0) {
        const DrivingDeck& d = (*ds)[size_t(deck)];
        const DeckSpot s = deckSpot(d, sim.world().get<Transform>(vehicle).pos);
        if (s.outside || s.side > d.width / 2) return false;
    }
    c->deck = int16_t(deck);
    return true;
}

// ================================================================= getting in and out

static void drAdoptAndDrop(Simulation& sim, GameCore& m) {
    DrivingData& T = drivingDataOf(sim.world());
    World& w = sim.world();
    // gone or destroyed vehicles: the driver is thrown out where the wreck is (in the vehicles' entity order)
    struct Gone { Entity car, hero; };
    std::vector<Gone> gone;
    w.eachExisting<vs::VehicleDrive>([&](Entity e, vs::VehicleDrive& c) { if (w.get<Unit>(e).hp <= Real{}) gone.push_back({e, c.driver}); });
    w.eachExisting<vs::VehicleOccupant>([&](Entity hero, vs::VehicleOccupant& o) { if (!w.alive(o.vehicle)) gone.push_back({o.vehicle, hero}); });
    std::sort(gone.begin(), gone.end(), [](const Gone& a, const Gone& b) { return a.car.index < b.car.index; });
    for (const Gone& g : gone) {
        if (g.hero.valid()) drLeave(sim, m, g.car, g.hero, true);
        if (w.alive(g.car)) w.remove<vs::VehicleDrive>(g.car);
    }
    std::vector<Entity> fresh;
    w.each<Unit, Transform>([&](Entity e, Unit& u, Transform&) {
        if (u.hp <= Real{} || (u.flags & (kUnitOffMap | kUnitUnderConstruction)) || !drTypeOf(T, u.type)) return;
        if (!w.has<vs::VehicleDrive>(e)) fresh.push_back(e);
    });
    std::sort(fresh.begin(), fresh.end(), [](Entity a, Entity b) { return a.index < b.index; });
    for (Entity e : fresh) drAdoptOne(sim, m, e);
}

static void drAdoptOne(Simulation& sim, GameCore& m, Entity e) {
    DrivingData& T = drivingDataOf(sim.world());
    World& w = sim.world();
    Unit& u = w.get<Unit>(e);
    const vs::VehicleType& vt = *drTypeOf(T, u.type);
    const Vec3 p = w.get<Transform>(e).pos;
    vs::addVehicle(w, e, vt, {p.x * T.rules.metersPerCell, Real{}, p.z * T.rules.metersPerCell}, fromQ16(directControlAngleOf(u.facing)));
    w.get<Unit>(e).flags |= kUnitPossessed;          // unit orders and the movement system leave it to this file
    if (auto* o = w.tryGet<Orders>(e)) o->queue.clear();
    if (w.has<Mobile>(e)) m.stopMoving(sim, e);
}

bool drivingAdopt(Simulation& sim, GameCore& m, Entity e, Real speed) {
    DrivingData& T = drivingDataOf(sim.world());
    World& w = sim.world();
    if (!T.rules.enabled || !w.alive(e) || !w.has<Transform>(e)) return false;
    Unit& u = w.get<Unit>(e);
    if (u.hp <= Real{} || (u.flags & (kUnitOffMap | kUnitUnderConstruction)) || !drTypeOf(T, u.type)) return false;
    if (!w.has<vs::VehicleDrive>(e)) drAdoptOne(sim, m, e);
    vs::VehicleDrive* c = vs::driveOf(w, e);
    if (!c) return false;
    const Vec3 f = forwardOf(c->controller.yaw);
    c->controller.velocity = Vec3{f.x * speed, Real{}, f.z * speed};
    return true;
}

Entity drivingEnterTarget(Simulation& sim, GameCore& m, Entity hero) {
    DrivingData& T = drivingDataOf(sim.world());
    World& w = sim.world();
    const auto* ds = drivingDecks(sim);
    if (!ds || !w.alive(hero)) return kNullEntity;
    const Unit& hu = w.get<Unit>(hero);
    if (hu.hp <= Real{} || (hu.flags & kUnitOffMap)) return kNullEntity;
    const Vec3 hp = w.get<Transform>(hero).pos;
    const Real hr = m.rules().types[hu.type].radius;
    Entity best = kNullEntity;
    Real bestD{};
    for (Entity e : vs::vehicleEntities(w)) {
        const vs::VehicleDrive& c = *vs::driveOf(w, e);
        if (c.driver.valid()) continue;
        const Unit& cu = w.get<Unit>(e);
        if (cu.hp <= Real{}) continue;
        const Real d = flat(w.get<Transform>(e).pos - hp).length() - drTypeOf(T, cu.type)->length / 2 - hr;
        if (d > T.rules.enterRange) continue;
        if (c.deck >= 0 && deckDeep((*ds)[size_t(c.deck)], w.get<Transform>(e).pos)) continue;   // above / below the hero
        if (!best.valid() || d < bestD) { best = e; bestD = d; }   // entity order: ties keep the lower index
    }
    return best;
}

static void drEnter(Simulation& sim, GameCore& m, uint8_t player, Entity hero) {
    const Entity best = drivingEnterTarget(sim, m, hero);
    if (!best.valid() || vs::isLocked(sim.world(), best)) return;   // a locked door: the game says so and decides who opens it
    drSeat(sim, m, best, player, hero);
}

static void drSeat(Simulation& sim, GameCore&, Entity car, uint8_t player, Entity hero) {
    DrivingData& T = drivingDataOf(sim.world());
    World& w = sim.world();
    vs::seatDriver(w, car, *vs::driveOf(w, car), hero, player, sim.tick() + T.rules.doorTicks);
    w.get<Unit>(hero).flags |= kUnitInCargo;   // off the map: not hit, not targeted, not drawn; it follows the car
    if (auto* c = w.tryGet<Combat>(hero)) c->target = kNullEntity;
    if (auto* td = directControlStore(sim); td && player < sideCount<DirectControlPilot>(sim.world())) { sideOf<DirectControlPilot>(sim.world(), player).vel = {}; sideOf<DirectControlPilot>(sim.world(), player).target = kNullEntity; }
    w.get<Transform>(hero).pos = w.get<Transform>(car).pos;
}

// The car's pose comes from its VehicleDrive, or (the car is gone) from the driver's VehicleOccupant.
static bool drLeave(Simulation& sim, GameCore& m, Entity car, Entity hero, bool forced) {
    DrivingData& T = drivingDataOf(sim.world());
    World& w = sim.world();
    vs::VehicleDrive* c = w.alive(car) ? vs::driveOf(w, car) : nullptr;
    if (!w.alive(hero)) { if (c) { c->driver = kNullEntity; c->player = 0; } return true; }
    const vs::VehicleOccupant* o = w.tryGet<vs::VehicleOccupant>(hero);
    if (!c && !o) return true;
    const Vec3 at = c ? c->controller.position : o->position;
    const Real yaw = c ? c->controller.yaw : o->yaw, v = c ? vl::vehicleForwardSpeed(c->controller) : o->speed;
    const int deck = c ? c->deck : o->deck;
    if (!forced && fxAbs(v) > T.rules.exitSpeed) return false;
    Unit& hu = w.get<Unit>(hero);
    const UnitType& ht = m.rules().types[hu.type];
    const MapGrid& g = m.state(sim).grid;
    const Vec3 pos{at.x / T.rules.metersPerCell, w.get<Transform>(hero).pos.y, at.z / T.rules.metersPerCell};
    if (const auto* ds = drivingDecks(sim); ds && deck >= 0 && deck < int(ds->size()) && !forced && deckDeep((*ds)[size_t(deck)], pos)) return false;   // no way down from a bridge, no door room in a tunnel
    const Vec3 f = forwardOf(yaw), r = rightOf(f);
    Real len = kUnit, wid = kHalf;
    if (w.alive(car)) if (auto* vt = drTypeOf(T, w.get<Unit>(car).type)) { len = vt->length; wid = vt->width; }
    const Real side = wid / 2 + ht.radius + Real::fromRatio(1, 10), ends = len / 2 + ht.radius + Real::fromRatio(1, 10);
    const Vec3 spots[4] = {pos + r * side, pos - r * side, pos - f * ends, pos + f * ends};   // driver's door (left on screen) first
    Vec3 out = pos;
    bool found = false;
    for (const Vec3& s : spots) if (g.passableAt(s, ht.pathLayer)) { out = s; found = true; break; }
    if (!found && !forced) return false;
    hu.flags = uint16_t(hu.flags & ~kUnitInCargo);
    w.get<Transform>(hero).pos = out;
    hu.facing = f;
    vs::unseatDriver(w, c, hero, sim.tick() + T.rules.doorTicks);
    if (forced && T.rules.wreckDamage > Real{}) m.dealDamage(sim, hero, T.rules.wreckDamage, 0, car, 0);
    return true;
}

bool drivingPoliceExit(Simulation& sim, GameCore& m, Entity hero) {
    DrivingData& T = drivingDataOf(sim.world());
    if (!T.rules.enabled) return false;
    const Entity car = vs::vehicleOf(sim.world(), hero);
    if (!car.valid()) return true;
    if (fxAbs(drivingSpeed(sim, car)) > T.rules.exitSpeed) return false;
    return drLeave(sim, m, car, hero, true);
}

bool drivingCommand(Simulation& sim, GameCore& m, const Command& cmd) {
    DrivingData& T = drivingDataOf(sim.world());
    if (cmd.type != kCmdDirectControlEnter) return false;
    auto* td = T.rules.enabled ? directControlStore(sim) : nullptr;
    if (!td || cmd.player == 0 || cmd.player >= sideCount<DirectControlPilot>(sim.world())) return true;
    const Entity hero = sideOf<DirectControlPilot>(sim.world(), cmd.player).hero;
    if (!sim.world().alive(hero)) return true;
    if (const Entity car = vs::vehicleOf(sim.world(), hero); car.valid()) {
        if (!T.race || !T.race->holds(sim.world(), car)) drLeave(sim, m, car, hero, false);
        return true;
    }
    drEnter(sim, m, cmd.player, hero);
    return true;
}

// ================================================================= per tick

// the hero's sticky top-down input through the shared screen-stick mapping (mechanics/VehicleDrive.h)
static vl::VehicleInput drHeroPedals(Simulation& sim, GameCore&, const vs::VehicleDrive& c, bool& ok) {
    DrivingData& T = drivingDataOf(sim.world());
    auto* td = directControlStore(sim);
    ok = td && c.player < sideCount<DirectControlPilot>(sim.world());
    if (!ok) return {};
    const direct_control::Input& s = sideOf<DirectControlPilot>(sim.world(), c.player).input;
    const vl::DriveScreenStick stick{fromQ16(s.moveAngle), Real::fromRatio(s.moveMag, direct_control::kMagMax), s.fire};
    return vs::stickPedals(T.rules, stick, c.controller);
}

void tickDriving(Simulation& sim, GameCore& m) {
    DrivingData& T = drivingDataOf(sim.world());
    if (!T.rules.enabled) return;
    World& w = sim.world();
    drAdoptAndDrop(sim, m);
    GridVehicleSystems::Tick ctx{m, sim, w, T};
    vs::VehicleFrames frames;
    if (T.race && vs::VehicleRace::state(w)) {
        if (!T.race->started(w)) { const auto cars = vs::vehicleEntities(w); T.race->start<GridVehicleSystems>(ctx, T.rules, cars, sim.tick()); }
        frames = T.race->pedals<GridVehicleSystems>(ctx, sim.tick());
    }
    vs::stepVehicles<GridVehicleSystems>(ctx, T.rules, sim.tick(), sim.dt(), frames, T.race.get());
    if (T.race) T.race->after<GridVehicleSystems>(ctx, T.rules, sim.tick());
}

// The world query of the sweep: the body is three circles along the car. Returns true when something was hit (the
// rest of the tick's motion is dropped); every pass goes to `impacts` (damage at once).
static bool drCollide(Simulation& sim, GameCore& m, Entity car, Vec3& pos, auto& impacts) {
    DrivingData& T = drivingDataOf(sim.world());
    World& w = sim.world();
    GameState& gs = m.state(sim);
    const MapGrid& g = gs.grid;
    std::vector<DrivingDeck>& decks = decksOf(sim);
    vs::VehicleDrive& c = *vs::driveOf(w, car);
    const Unit& u = w.get<Unit>(car);
    const UnitType& t = m.rules().types[u.type];
    const vs::VehicleType& vt = *drTypeOf(T, u.type);
    const Real mpc = T.rules.metersPerCell;
    const Real r = vt.width / 2, half = fxMax(vt.length / 2 - r, Real{});
    const Vec3 f = forwardOf(c.controller.yaw);
    const Real offs[3] = {-half, Real{}, half};
    vs::VehicleSweep out;
    Real& crash = out.impact;

    // levels: any part of the body inside a mouth puts the car on that deck; the whole body past an end takes it off
    if (c.deck >= 0) {
        bool allOut = true;
        for (Real off : offs) if (!deckSpot(decks[size_t(c.deck)], pos + f * off).outside) allOut = false;
        if (allOut) c.deck = -1;
    }
    for (size_t i = 0; i < decks.size() && c.deck < 0; ++i) {
        const DrivingDeck& d = decks[i];
        if (!deckMayTouchBody(d, pos, half)) continue;
        const Real mouth = deckMouth(d);
        for (Real off : offs) {
            const DeckSpot s = deckSpot(d, pos + f * off);
            if (!s.outside && s.side <= d.width / 2 && (s.along <= mouth || s.along >= d.length() - mouth)) { c.deck = int16_t(i); break; }
        }
    }

    // walls: push out of the deepest overlap, a few times
    for (int pass = 0; pass < 4; ++pass) {
        Real deepest{};
        Vec3 normal{};
        for (Real off : offs) {
            const Vec3 cp = pos + f * off;
            if (c.deck >= 0) {   // on a deck its own walls count, not the map under / around it; the mouths are open
                const DrivingDeck& d = decks[size_t(c.deck)];
                const DeckSpot s = deckSpot(d, cp);
                const Real room = fxMax(d.width / 2 - r, Real{});
                if (s.outside || s.side <= room) continue;
                if (s.side - room + kGap > deepest) { deepest = s.side - room + kGap; normal = s.toAxis / s.side; }
                continue;
            }
            const int x0 = g.cellX(cp.x - r), x1 = g.cellX(cp.x + r), y0 = g.cellY(cp.z - r), y1 = g.cellY(cp.z + r);
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    if (g.passable(x, y, t.pathLayer)) continue;
                    const Vec3 q{fxClamp(cp.x, Real::fromInt(x), Real::fromInt(x + 1)), Real{}, fxClamp(cp.z, Real::fromInt(y), Real::fromInt(y + 1))};
                    const Vec3 dv = flat(cp - q);
                    const Real dist = dv.length();
                    if (dist >= r) continue;
                    Vec3 nrm;
                    if (dist > Real{}) nrm = dv / dist;
                    else {   // the centre is inside the cell: leave through the nearest face
                        const Real l = cp.x - Real::fromInt(x), rr = Real::fromInt(x + 1) - cp.x, tp = cp.z - Real::fromInt(y), bt = Real::fromInt(y + 1) - cp.z;
                        const Real mn = fxMin(fxMin(l, rr), fxMin(tp, bt));
                        if (mn == l) nrm = Vec3{-kUnit, Real{}, Real{}};
                        else if (mn == rr) nrm = Vec3{kUnit, Real{}, Real{}};
                        else if (mn == tp) nrm = Vec3{Real{}, Real{}, -kUnit};
                        else nrm = Vec3{Real{}, Real{}, kUnit};
                    }
                    const Real depth = r - dist + kGap;
                    if (depth > deepest) { deepest = depth; normal = nrm; }
                }
        }
        if (deepest <= Real{}) break;
        pos += normal * deepest;
        crash = fxMax(crash, vl::vehicleResolveCollision(c.controller, c.controller.position, normal, T.rules.restitution));
        c.controller.yawRate = c.controller.yawRate / 2;
        out.hit = true;
    }

    // other bodies
    struct Near { Entity e; Vec3 p; Real r; };
    std::vector<Near> near;
    gs.hash.query(pos, vt.length + Real::fromInt(2), [&](Entity o) {
        if (o == car || o == c.driver) return;
        auto* ou = w.tryGet<Unit>(o);
        if (!ou || ou->hp <= Real{} || (ou->flags & kUnitOffMap)) return;
        const UnitType& ot = m.rules().types[ou->type];
        if (ot.structure || (ot.layer & kLayerAir)) return;
        // too far to touch whatever the headings (no square root; a city block has dozens of bodies in the query)
        const Vec3 op = w.get<Transform>(o).pos;
        const Real touch = half + r + T.reach[ou->type] + Real::fromRatio(1, 32);   // (a little over: the exact test follows)
        if (flat(pos - op).lengthSq() >= touch * touch) return;
        near.push_back({o, op, ot.radius});
    });
    std::sort(near.begin(), near.end(), [](const Near& a, const Near& b) { return a.e.index < b.e.index; });
    for (auto& o : near) {
        vs::VehicleDrive* oc = vs::driveOf(w, o.e);
        if (levelsApart(decks, c.deck, pos, oc ? oc->deck : -1, o.p)) continue;   // one of them is on a bridge or in a tunnel
        const vs::VehicleType* ovt = oc ? drTypeOf(T, w.get<Unit>(o.e).type) : nullptr;
        const Real orad = ovt ? ovt->width / 2 : o.r;
        const Real ohalf = ovt ? fxMax(ovt->length / 2 - orad, Real{}) : Real{};
        const Vec3 of = oc ? forwardOf(oc->controller.yaw) : Vec3{};
        const Real ooffs[3] = {-ohalf, Real{}, ohalf};
        Real deepest{};
        Vec3 normal{};
        for (Real off : offs)
            for (int k = 0; k < (oc ? 3 : 1); ++k) {
                const Vec3 dv = flat(pos + f * off - (o.p + of * ooffs[k]));
                const Real dist = dv.length(), minD = r + orad;
                if (dist >= minD) continue;
                if (minD - dist > deepest) { deepest = minD - dist; normal = dist > Real{} ? dv / dist : Vec3{} - f; }
            }
        if (deepest <= Real{}) continue;
        if (oc) {   // car against car: share the push, exchange the closing speed
            pos += normal * (deepest / 2);
            const Vec3 shift = normal * (deepest / 2);
            oc->controller.position = {oc->controller.position.x - shift.x * mpc, oc->controller.position.y, oc->controller.position.z - shift.z * mpc};
            Transform& otr = w.get<Transform>(o.e);
            otr.pos = {otr.pos.x - shift.x, otr.pos.y, otr.pos.z - shift.z};
            // equal masses: half the closing speed each way (the shared pair rule, VehicleControllers.h)
            const Real j = vl::vehicleResolvePair(c.controller, oc->controller, normal, T.rules.restitution);
            if (j > Real{}) {
                crash = fxMax(crash, j);
                out.hits.push_back({vs::VehicleHit::Crash, o.e, j});
            }
            out.hit = true;
            continue;
        }
        const UnitType& ot = m.rules().types[w.get<Unit>(o.e).type];
        if (ot.speed <= Real{}) {   // things that never move (trees, lamp posts, hydrants) are solid
            pos += normal * deepest;
            crash = fxMax(crash, vl::vehicleResolveCollision(c.controller, c.controller.position, normal, T.rules.restitution));
            out.hit = true;
            continue;
        }
        const Real closing = -c.controller.velocity.dot(normal);
        if (closing > T.rules.runOverMinSpeed) {   // run over: the car barely notices
            out.hits.push_back({vs::VehicleHit::RunOver, o.e, closing});
            c.controller.velocity = c.controller.velocity * Real::fromRatio(98, 100);
            continue;
        }
        const Vec3 np = o.p - normal * deepest;
        if (g.passableAt(np, ot.pathLayer)) {   // slow: people step aside
            Transform& otr = w.get<Transform>(o.e);
            otr.pos = {np.x, otr.pos.y, np.z};
        } else {
            pos += normal * deepest;
            vl::vehicleResolveCollision(c.controller, c.controller.position, normal, Real{});
            out.hit = true;
        }
    }
    // static colliders (Colliders.h): solid like the bodies above that never move (bollards, benches, beds)
    if (!gs.colliders.empty() && c.deck < 0)
        gs.colliders.query(pos.xz(), half + r, kLayerGround, [&](size_t, const StaticColliders::Item& o) {
            Real deepest{};
            Vec3 normal{};
            for (Real off : offs) {
                const Vec3 dv = flat(pos + f * off - Vec3{o.p.x, Real{}, o.p.y});
                const Real dist = dv.length(), minD = r + o.r;
                if (dist >= minD) continue;
                if (minD - dist > deepest) { deepest = minD - dist; normal = dist > Real{} ? dv / dist : Vec3{} - f; }
            }
            if (deepest <= Real{}) return;
            pos += normal * deepest;
            crash = fxMax(crash, vl::vehicleResolveCollision(c.controller, c.controller.position, normal, T.rules.restitution));
            out.hit = true;
        });
    const bool hit = out.hit;
    impacts(out);   // crash / run-over damage (driving.crash, driving.runOver; racers: race.crashDamage)
    return hit;
}

// ================================================================= races (engine/vehicles/VehicleRace.h)

void drivingLoadRace(Simulation& sim, const Json& rules, const Json& map) {
    DrivingData& T = drivingDataOf(sim.world());
    T.race.reset();
    if (!map.has("race")) return;
    if (!T.rules.enabled) throw std::runtime_error("map race: the cars are the vehicles of rules \"driving\"");
    T.race = vs::VehicleRace::read(sim.world(), rules, map, T.rules.metersPerCell, sim.tickRate(), T.rules);   // map cells -> metres
}

bool drivingRacing(Simulation& sim) {
    DrivingData& T = drivingDataOf(sim.world());
 return T.race && vs::VehicleRace::state(sim.world()); }

vl::RaceView drivingRaceView(Simulation& sim, uint8_t player) {
    DrivingData& T = drivingDataOf(sim.world());
    return T.race ? T.race->view(sim.world(), player, sim.tick()) : vl::RaceView{};
}

// former inline accessors of the class (ECS-only E3)
bool drivingIsDriving(Simulation& sim, Entity hero) { return drivingCarOf(sim, hero) != nullptr; }
static const vehicles::VehicleType* drTypeOf(const DrivingData& T, uint16_t unitType) { return T.rules.type(unitType); }

} // namespace aiverse::game
