// The living city (rules traffic.services / traffic.incidents, Traffic.h): incidents and the services that answer
// them. A person run over leaves a body and an ambulance comes for it; a crime somebody saw brings the police, who
// get out and fight; an exploded car burns until the fire engine puts it out, then the tow truck takes the wreck to
// the lot; a car left on a driving lane is towed too. Fires hurt what stands next to them, so one thing leads to
// another. Service vehicles are traffic cars with a destination (exitToward: the shortest way over the junction
// graph) that drive out of the nearest station object, or come from out of sight when none is near.
// Fixed maths only, entity-index order, randomness from sim.rng().
#include "Traffic.h"
#include "TrafficInternal.h"
#include "Systems.h"
#include "ServiceCustody.h"
#include "../core/FixedMath.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::game {
using namespace detail;
namespace tl = lib::mechanics;

namespace {
Vec3 v3(Vec2 p) { return {p.x, Real{}, p.y}; }
Vec2 v2(Vec3 p) { return {p.x, p.z}; }
uint32_t ticksOf(Real seconds, uint32_t rate) { return uint32_t(std::max<int64_t>(0, (seconds * int64_t(rate)).toInt())); }
TrafficCar* carOf(World& w, Entity e) { return w.tryGet<TrafficCar>(e); }   // a component on the car (ECS-only E2.5)
TrafficIncident* incidentOf(TrafficStore& st, uint32_t id) {
    for (auto& i : st.incidents) if (i.id == id) return &i;
    return nullptr;
}
void silentRemove(Simulation& sim, Entity e) {
    World& w = sim.world();
    if (!e.valid() || !w.alive(e)) return;
    Unit& u = w.get<Unit>(e);
    u.flags |= kUnitSilent;
    u.hp = Real{};
}
bool living(World& w, Entity e) { return e.valid() && w.alive(e) && w.get<Unit>(e).hp > Real{}; }
const char* kKindNames[kIncidentKinds] = {"injured", "crime", "fire", "wreck"};
} // namespace

// ================================================================= data

void parseTrafficCity(const Json& j, TrafficRules& r, const std::vector<std::string>& ids, uint32_t rate) {
    auto typeOf = [&](const std::string& id, const std::string& where) {
        for (size_t i = 0; i < ids.size(); ++i) if (ids[i] == id) return uint16_t(i);
        throw std::runtime_error(where + ": unknown type '" + id + "'");
    };
    auto typeList = [&](const Json& v, const std::string& where) {
        std::vector<uint16_t> out;
        if (v.isString()) out.push_back(typeOf(v.str(), where));
        else if (v.isArray()) for (const Json& e : v.items()) out.push_back(typeOf(e.str(), where));
        else if (!v.isNull()) throw std::runtime_error(where + ": a type id or a list of type ids");
        std::sort(out.begin(), out.end());
        return out;
    };
    auto seconds = [&](const Json& o, const char* key, uint32_t def, const std::string& where) {
        if (!o.isObject() || !o.has(key)) return def;
        const Real v = o.getFx(key);
        if (v < Real{}) throw std::runtime_error(where + "." + key + ": must not be negative");
        return ticksOf(v, rate);
    };
    if (const Json& sv = j["services"]; sv.isObject())
        for (const auto& [id, v] : sv.members()) {
            const std::string where = "traffic.services." + id;
            TrafficService s;
            s.id = id;
            const std::string answers = v.getStr("answers");
            int kind = -1;
            for (int k = 0; k < kIncidentKinds; ++k) if (answers == kKindNames[k]) kind = k;
            if (kind < 0) throw std::runtime_error(where + ".answers: 'injured', 'crime', 'fire' or 'wreck' (got '" + answers + "')");
            s.answers = uint8_t(kind);
            const Json& types = v["types"];
            if (types.isArray()) for (const Json& e : types.items()) s.types.push_back({typeOf(e.str(), where + ".types"), 1});
            else if (types.isObject()) for (const auto& [tid, wgt] : types.members()) s.types.push_back({typeOf(tid, where + ".types"), int(std::clamp<int64_t>(wgt.integer(1), 1, 1000000))});
            if (s.types.empty()) throw std::runtime_error(where + ".types: the vehicle types of the service");
            s.stations = typeList(v["stations"], where + ".stations");
            if (v.has("range")) s.range = v.getFx("range");
            if (v.has("crew")) s.crew = typeOf(v.getStr("crew"), where + ".crew");
            s.crewCount = int(std::clamp<int64_t>(v.getInt("crewCount", s.crewCount), 1, 8));
            s.custody = v.getBool("custody", false);
            s.carry = v.getBool("carry", false);
            s.officers = typeList(v["officers"], where + ".officers");
            s.wards = typeList(v["wards"], where + ".wards");
            s.workTicks = std::max<uint32_t>(1, seconds(v, "work", ticksOf(Real::fromInt(5), rate), where));
            s.maxWorkTicks = std::max(s.workTicks, seconds(v, "maxWork", ticksOf(Real::fromInt(60), rate), where));
            s.max = int(std::clamp<int64_t>(v.getInt("max", 1), 1, 32));
            if (const Json& sp = v["speed"]; sp.isArray() && sp.size() == 2) { s.speedMin = sp[0].fx(); s.speedMax = sp[1].fx(); }
            else if (sp.isNumber()) s.speedMin = s.speedMax = sp.fx();
            else if (!sp.isNull()) throw std::runtime_error(where + ".speed: a number or [min, max]");
            if (s.speedMin <= Real{} || s.speedMax < s.speedMin) throw std::runtime_error(where + ".speed: 0 < min <= max");
            s.siren = v.getBool("siren", kind != kIncidentWreck);
            s.owner = uint8_t(std::clamp<int64_t>(v.getInt("owner", 0), 0, 255));
            if (r.services.size() >= 100) throw std::runtime_error("traffic.services: at most 100");
            r.services.push_back(std::move(s));
        }
    const Json& in = j["incidents"];
    if (!in.isObject()) return;
    TrafficIncidentRules& ir = r.incidents;
    const std::string where = "traffic.incidents";
    if (in.has("body")) ir.body = typeOf(in.getStr("body"), where + ".body");
    if (in.has("wreck")) ir.wreck = typeOf(in.getStr("wreck"), where + ".wreck");
    if (in.has("fire")) ir.fire = typeOf(in.getStr("fire"), where + ".fire");
    ir.bodyTicks = seconds(in, "bodyTime", ticksOf(Real::fromInt(90), rate), where);
    ir.wreckTicks = seconds(in, "wreckTime", ticksOf(Real::fromInt(300), rate), where);
    ir.burnTicks = seconds(in, "burn", ticksOf(Real::fromInt(45), rate), where);
    ir.crimeTicks = seconds(in, "crimeTime", ticksOf(Real::fromInt(60), rate), where);
    ir.timeoutTicks = std::max<uint32_t>(rate, seconds(in, "timeout", ticksOf(Real::fromInt(150), rate), where));
    ir.abandonTicks = seconds(in, "abandon", 0, where);
    ir.treatTicks = seconds(in, "treat", ticksOf(Real::fromInt(60), rate), where);
    if (in.has("fireDamage")) ir.fireDamage = in.getFx("fireDamage");
    if (in.has("fireRadius")) ir.fireRadius = in.getFx("fireRadius");
    if (in.has("witness")) ir.witness = in.getFx("witness");
    if (in.has("lethal")) ir.lethal = in.getFx("lethal");
    if (ir.fireDamage < Real{} || ir.fireRadius < Real{} || ir.witness < Real{}) throw std::runtime_error(where + ": fireDamage, fireRadius and witness must not be negative");
    ir.lots = typeList(in["lots"], where + ".lots");
    if (const Json& b = in["bodies"]; b.isObject()) {
        for (const auto& [tid, body] : b.members()) ir.bodies.push_back({typeOf(tid, where + ".bodies"), typeOf(body.str(), where + ".bodies." + tid)});
        std::sort(ir.bodies.begin(), ir.bodies.end());
    }
    if (in.has("patient")) ir.patient = typeOf(in.getStr("patient"), where + ".patient");
    for (const Json& e : in["unarmed"].items()) ir.unarmed.push_back(e.str());
}

bool trRoadSpot(const TrafficData& T, Vec2 p, int radius, int32_t& piece, Real& along) {
    const int cx = int(p.x.floorInt()), cz = int(p.y.floorInt());
    for (int r = 0; r <= radius; ++r)
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(dx < 0 ? -dx : dx, dz < 0 ? -dz : dz) != r) continue;   // the ring only
                const int x = cx + dx, z = cz + dz;
                if (x < 0 || z < 0 || x >= T.net.w || z >= T.net.h) continue;
                const int pi = T.net.pieceAt[size_t(z * T.net.w + x)];
                if (pi < 0 || T.net.pieces[size_t(pi)].lanes <= 0 || T.net.pieces[size_t(pi)].length() < 3) continue;
                const auto& P = T.net.pieces[size_t(pi)];
                piece = pi;
                along = fxClamp(tl::trafficAlongOf(P, p), Real::fromInt(P.along0 + 1), Real::fromInt(P.along1));
                return true;
            }
    return false;
}

void trSetupCity(Simulation& sim) {
    TrafficData& T = trafficDataOf(sim.world());
    T.stations.assign(T.rules.services.size(), {});
    T.lots.clear();
    bool any = !T.rules.incidents.lots.empty();
    for (auto& s : T.rules.services) any = any || !s.stations.empty();
    if (!any) return;
    World& w = sim.world();
    struct Found { uint32_t index; uint16_t type; Vec2 p; };
    std::vector<Found> found;
    w.each<Unit, Transform>([&](Entity e, Unit& u, Transform& t) { found.push_back({e.index, u.type, v2(t.pos)}); });
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.index < b.index; });
    for (auto& f : found) {
        if (std::binary_search(T.rules.incidents.lots.begin(), T.rules.incidents.lots.end(), f.type)) T.lots.push_back(f.p);
        for (size_t si = 0; si < T.rules.services.size(); ++si) {
            if (!std::binary_search(T.rules.services[si].stations.begin(), T.rules.services[si].stations.end(), f.type)) continue;
            TrafficStation s;
            if (!trRoadSpot(T, f.p, 8, s.piece, s.along)) continue;
            const auto& P = T.net.pieces[size_t(s.piece)];
            const bool high = tl::trafficAcrossOf(P, f.p) >= P.centre();   // pulls out on the station's side of the road
            s.dir = int8_t((tl::trafficLaneAcross(T.net, P, 1, 0) >= P.centre()) == high ? 1 : -1);
            s.pos = f.p;
            T.stations[si].push_back(s);
        }
    }
}

// The side to leave junction `J` through on the shortest way (in road pieces) to `destPiece`.
int trExitToward(const TrafficData& T, int J, int inSide, int32_t fromPiece, int32_t destPiece) {
    if (fromPiece == destPiece) return inSide;   // drove past the address: turn round
    const auto& jn = T.net.junctions[size_t(J)];
    std::vector<int32_t> dist(T.net.junctions.size(), -1), queue;
    for (int end = 0; end < 2; ++end) {
        const int j = T.net.pieces[size_t(destPiece)].junction[size_t(end)];
        if (j >= 0 && dist[size_t(j)] < 0) { dist[size_t(j)] = 0; queue.push_back(j); }
    }
    for (size_t head = 0; head < queue.size() && dist[size_t(J)] < 0; ++head) {
        const int a = queue[head];
        for (int sd = 0; sd < 4; ++sd) {
            const int q = T.net.junctions[size_t(a)].piece[size_t(sd)];
            if (q < 0 || T.net.pieces[size_t(q)].lanes <= 0) continue;
            const auto& P = T.net.pieces[size_t(q)];
            const int b = P.junction[0] == a ? P.junction[1] : P.junction[0];
            if (b >= 0 && dist[size_t(b)] < 0) { dist[size_t(b)] = dist[size_t(a)] + 1; queue.push_back(b); }
        }
    }
    int best = inSide;
    int32_t bestCost = INT32_MAX;
    for (int sd = 0; sd < 4; ++sd) {
        const int q = jn.piece[size_t(sd)];
        if (sd == inSide || q < 0 || T.net.pieces[size_t(q)].lanes <= 0) continue;
        const auto& P = T.net.pieces[size_t(q)];
        const int b = P.junction[0] == J ? P.junction[1] : P.junction[0];
        const int32_t cost = q == destPiece ? -1 : (b >= 0 && dist[size_t(b)] >= 0 ? dist[size_t(b)] : INT32_MAX - 1);
        if (cost < bestCost) { bestCost = cost; best = sd; }
    }
    return best;
}

bool trIsCasualtyType(const TrafficData& T, uint16_t t) {
    if (trIsPersonType(T, t) || t == T.rules.driverPerson || T.rules.incidents.bodyFor(t) != UINT16_MAX) return true;
    for (auto& s : T.rules.services) if (s.crew == t) return true;
    return false;
}

// ================================================================= incidents

uint32_t trafficReport(Simulation& sim, uint8_t kind, Vec2 pos, Entity subject, Entity offender, bool witnessed) {
    TrafficData& T = trafficDataOf(sim.world());
    auto* st = trafficStore(sim);
    if (!st || kind >= kIncidentKinds) return 0;
    World& w = sim.world();
    if (kind == kIncidentCrime && !witnessed) {   // nobody saw it: nobody calls the police
        bool seen = false;
        const Real r2 = T.rules.incidents.witness * T.rules.incidents.witness;
        for (TrafficPerson& p : byIndex<TrafficPerson>(w)) if (living(w, p.e) && (v2(w.get<Transform>(p.e).pos) - pos).lengthSq() <= r2) { seen = true; break; }
        if (!seen) return 0;
    }
    // the same thing again at the same place: one incident
    const Real merge = kind == kIncidentCrime ? Real::fromInt(10) : Real::fromInt(2);
    for (auto& i : st->incidents)
        if (i.kind == kind && (i.pos - pos).lengthSq() <= merge * merge && (kind == kIncidentCrime || i.subject == subject || !subject.valid())) {
            if (kind == kIncidentCrime && i.state < 2) { i.pos = pos; if (offender.valid()) i.offender = offender; }
            return i.id;
        }
    if (st->incidents.size() >= 256) return 0;
    TrafficIncident inc;
    inc.id = st->nextIncident++;
    inc.kind = kind; inc.pos = pos; inc.subject = subject; inc.offender = offender; inc.born = sim.tick();
    st->incidents.push_back(inc);
    return inc.id;
}

void trIncidents(Simulation& sim, GameCore& m, TrafficStore& st) {
    TrafficData& T = trafficDataOf(sim.world());
    const TrafficIncidentRules& ir = T.rules.incidents;
    if (T.rules.services.empty() && ir.body == UINT16_MAX && ir.wreck == UINT16_MAX && ir.fire == UINT16_MAX && ir.abandonTicks == 0 && st.incidents.empty()) return;
    World& w = sim.world();
    GameState& gs = m.state(sim);
    const DrivingData* drv = drivingData(sim.world());
    const DirectControlRules* td = directControlRules(sim.world());
    auto* pilots = td ? directControlStore(sim) : nullptr;
    // the hero behind an entity (himself, or the car he drives), null: none
    auto heroBehind = [&](Entity e) -> Entity {
        if (!pilots || !e.valid() || !w.alive(e)) return kNullEntity;
        Entity who = e;
        if (drv && drv->rules.enabled) if (const vehicles::VehicleDrive* c = drivingCar(sim, e); c && c->driver.valid()) who = c->driver;
        for (auto& p : allSides<DirectControlPilot>(w)) if (p.hero == who) return who;
        return kNullEntity;
    };
    auto isVehicle = [&](uint16_t t) {
        if (!drv || !drv->rules.enabled) return false;
        for (auto& v : drv->rules.vehicles) if (v.type == t) return true;
        return false;
    };

    // 1) what happened last tick
    struct Happened { uint16_t ev; uint16_t type; Vec2 pos; Entity by; Real blow; Entity who; };
    std::vector<Happened> happened;
    for (const TrafficEvent& ev : st.happened) {
        if (ev.type == kEvDied) happened.push_back({kEvDied, ev.unitType, v2(ev.pos), ev.b, ev.blow, ev.a});
        else if (ev.type == kEvAttack) happened.push_back({kEvAttack, 0, v2(ev.pos), ev.a, Real{}, kNullEntity});
    }
    for (auto& h : happened) {
        const Entity hero = heroBehind(h.by);
        if (h.ev == kEvAttack) { if (hero.valid()) trafficReport(sim, kIncidentCrime, h.pos, kNullEntity, hero); continue; }
        if ((trIsCasualtyType(T, h.type) || custodyVictim(sim,h.who)) && custodyOfficer(sim,h.by)) {
            Entity body=custodyBody(sim,h.who,h.type,victimPilot(sim,h.who),v3(h.pos));
            if(body.valid()){
                bool assigned=false;
                for(auto& call:st.incidents)if(call.kind==kIncidentCrime&&call.offender==h.who){call.offender=body;call.subject=body;call.pos=h.pos;assigned=true;}
                if(!assigned)trafficReport(sim, kIncidentCrime, h.pos, body, body, true);
                for(TrafficPerson& p:byIndex<TrafficPerson>(w))if(p.e==h.who&&p.citizen>=0){st.citizens[size_t(p.citizen)].state=kCitizenDead;st.citizens[size_t(p.citizen)].e=kNullEntity;}
            }
            continue; // Police collect their casualty. Never create an ambulance call.
        }
        if (trIsCasualtyType(T, h.type)) {
            // a citizen: he is in hospital now (back home by himself if no ambulance ever takes him there), or dead
            int32_t citizen = -1;
            const bool fatal = h.blow >= m.rules().types[h.type].maxHp * ir.lethal;
            for (TrafficPerson& p : byIndex<TrafficPerson>(w)) if (p.e == h.who) citizen = p.citizen;
            if (citizen >= 0 && size_t(citizen) < st.citizens.size()) {
                TrafficCitizen& c = st.citizens[size_t(citizen)];
                c.e = kNullEntity;
                c.state = fatal ? kCitizenDead : kCitizenHospital;
                c.eta = sim.tick() + ir.bodyTicks + ir.treatTicks;
            }
            if (ir.body != UINT16_MAX) {
                const uint16_t posedBody = ir.bodyFor(h.type);   // incidents.bodies
                const Entity body = m.spawn(sim, posedBody != UINT16_MAX ? posedBody : ir.body, 0, v3(h.pos));
                if (body.valid()) if (TrafficIncident* inc = incidentOf(st, trafficReport(sim, kIncidentInjured, h.pos, body))) {
                    inc->victim = h.type;
                    inc->citizen = citizen;
                    inc->fatal = fatal;   // a pistol shot or a slow car knocks a person down; a rocket or a car at speed kills
                }
            }
            if (hero.valid()) trafficReport(sim, kIncidentCrime, h.pos, kNullEntity, hero);
        } else if (isVehicle(h.type) && h.type != ir.wreck) {
            Entity wreck = kNullEntity;
            if (ir.wreck != UINT16_MAX && gs.grid.passableAt(v3(h.pos), kLayerGround)) {
                wreck = m.spawn(sim, ir.wreck, 0, v3(h.pos));
                int32_t piece; Real along;
                if (wreck.valid() && trRoadSpot(T, h.pos, 1, piece, along)) w.get<Unit>(wreck).facing = v3(tl::trafficDir(T.net.pieces[size_t(piece)], along, 1));
            }
            if (ir.fire != UINT16_MAX) {
                const Entity fire = m.spawn(sim, ir.fire, 0, v3(h.pos));
                if (fire.valid()) trafficReport(sim, kIncidentFire, h.pos, fire);
            }
            if (wreck.valid()) trafficReport(sim, kIncidentWreck, h.pos, wreck);
            if (hero.valid()) trafficReport(sim, kIncidentCrime, h.pos, kNullEntity, hero);
        }
    }

    const bool slow = sim.tick() % 10 == 0;
    // 2) cars the heroes drove and left on a driving lane
    if (slow && ir.abandonTicks > 0 && pilots && drv && drv->rules.enabled) {
        for (auto& p : allSides<DirectControlPilot>(w)) {
            const Entity car = p.hero.valid() && w.alive(p.hero) ? drivingVehicleOf(sim, p.hero) : kNullEntity;
            if (!car.valid()) continue;
            if (!w.has<TrafficUsedCar>(car)) w.add<TrafficUsedCar>(car, TrafficUsedCar{0});   // ECS-only E2.5: a component on the car
        }
        for (const Entity ue : entitiesByIndex<TrafficUsedCar>(w)) {
            const vehicles::VehicleDrive* c = living(w, ue) ? drivingCar(sim, ue) : nullptr;
            if (!c) { w.remove<TrafficUsedCar>(ue); continue; }
            TrafficUsedCar& u = w.get<TrafficUsedCar>(ue);
            if (c->driver.valid() || fxAbs(tl::vehicleForwardSpeed(c->controller)) > kHalf) { u.since = 0; continue; }
            if (u.since == 0) { u.since = std::max<uint32_t>(sim.tick(), 1); continue; }
            if (sim.tick() - u.since < ir.abandonTicks) continue;
            // in the way: a junction, or a driving lane (not the parking lane at the kerb)
            const Vec2 p = v2(w.get<Transform>(ue).pos);
            const int cell = gs.grid.cellOf(v3(p));
            if (cell < 0) continue;
            bool inWay = T.net.junctionAt[size_t(cell)] >= 0;
            if (const int pi = T.net.pieceAt[size_t(cell)]; pi >= 0) {
                const auto& P = T.net.pieces[size_t(pi)];
                inWay = P.lanes > 0 && fxAbs(tl::trafficAcrossOf(P, p) - P.centre()) < T.rules.net.laneWidth * P.lanes;
            }
            if (inWay) trafficReport(sim, kIncidentWreck, p, ue);
        }
    }

    // the treated walk out of the hospital and go on with their day
    if (slow)
        for (size_t i = 0; i < st.patients.size();) {
            const TrafficPatient q = st.patients[i];
            if (sim.tick() < q.release) { ++i; continue; }
            st.patients.erase(st.patients.begin() + long(i));
            if (q.citizen >= 0 && size_t(q.citizen) < st.citizens.size()) {   // a citizen: home from the hospital door, then his day goes on
                TrafficCitizen& c = st.citizens[size_t(q.citizen)];
                if (c.state == kCitizenHospital) {
                    c.state = kCitizenToHome;
                    c.stopA = c.stopB = -1;
                    trTravel(sim, c, kLegWalk, q.at);
                }
                continue;
            }
            const int cx = int(q.at.x.floorInt()), cz = int(q.at.y.floorInt());
            int cell = -1;
            for (int r = 0; r <= 5 && cell < 0; ++r)
                for (int dz = -r; dz <= r && cell < 0; ++dz)
                    for (int dx = -r; dx <= r; ++dx) {
                        const int x = cx + dx, z = cz + dz;
                        if (x < 0 || z < 0 || x >= T.net.w || z >= T.net.h || !T.side[size_t(z * T.net.w + x)]) continue;
                        cell = z * T.net.w + x; break;
                    }
            if (cell < 0) continue;
            const Vec3 spot{Real::fromInt(cell % T.net.w) + kHalf, Real{}, Real::fromInt(cell / T.net.w) + kHalf};
            const Entity e = m.spawn(sim, q.type, T.rules.peopleOwner, spot);
            if (!e.valid() || !trIsPersonType(T, q.type)) continue;   // other types (crews) just stand there for their owner
            TrafficPerson p;
            p.e = e; p.hp = w.get<Unit>(e).hp; p.lastPos = spot; p.until = sim.tick();
            w.add<TrafficPerson>(e, p);
        }

    // 3) upkeep: fires burn, bodies and wrecks do not lie there for ever, lost vehicles are replaced
    struct Burn { Entity e; Entity by; };
    std::vector<Burn> burns;
    for (size_t i = 0; i < st.incidents.size();) {
        TrafficIncident& inc = st.incidents[i];
        bool over = false;
        const uint32_t age = sim.tick() - inc.born;
        if (inc.kind == kIncidentInjured && living(w, inc.subject) && ir.isBody(w.get<Unit>(inc.subject).type))
            w.get<Transform>(inc.subject).pos = v3(inc.pos);   // a posed body (incidents.bodies) stays where it fell
        if (inc.kind != kIncidentCrime && !living(w, inc.subject)) over = true;
        else if (inc.kind == kIncidentInjured) over = inc.state == 0 && age > ir.bodyTicks;
        else if (inc.kind == kIncidentCrime) over = inc.state == 0 && age > ir.crimeTicks;
        else if (inc.kind == kIncidentWreck) over = inc.state == 0 && age > ir.wreckTicks && w.get<Unit>(inc.subject).type == ir.wreck;
        else if (inc.kind == kIncidentFire) {
            over = false; // persistent wreck fires are extinguished by responders.
            if (!over && slow && ir.fireDamage > Real{})
                gs.hash.query(v3(inc.pos), ir.fireRadius + kOne, [&](Entity o) {
                    auto* ou = w.tryGet<Unit>(o);
                    if (!ou || ou->hp <= Real{} || (ou->flags & kUnitOffMap) || o == inc.subject) return;
                    const UnitType& ot = m.rules().types[ou->type];
                    if (ot.structure || ou->type == ir.fire || ou->type == ir.wreck || ou->type == ir.body) return;
                    for (auto& s : T.rules.services) if (s.crew == ou->type) return;   // they know what they are doing
                    if (const TrafficCar* tc = carOf(w, o); tc && tc->task != kTaskNone) return;
                    if ((v2(w.get<Transform>(o).pos) - inc.pos).length() > ir.fireRadius + ot.radius) return;
                    burns.push_back({o, inc.subject});
                });
        }
        if (inc.state > 0) {   // its vehicle was wrecked, stolen or gave up: the call is open again
            const TrafficCar* c = carOf(w, inc.responder);
            if (!c || c->call != inc.id) { inc.state = 0; inc.responder = kNullEntity; }
        }
        if (over) {
            if (inc.kind != kIncidentCrime && (inc.kind != kIncidentWreck || (living(w, inc.subject) && w.get<Unit>(inc.subject).type == ir.wreck))) silentRemove(sim, inc.subject);
            st.incidents.erase(st.incidents.begin() + long(i));
            continue;
        }
        ++i;
    }
    std::sort(burns.begin(), burns.end(), [](const Burn& a, const Burn& b) { return a.e.index < b.e.index; });
    for (size_t i = 0; i < burns.size(); ++i)
        if (i == 0 || burns[i].e != burns[i - 1].e) m.dealDamage(sim, burns[i].e, ir.fireDamage / 2, 0, burns[i].by, 0);

    // 4) dispatch: the first free vehicle of a service that answers this kind. A wreck waits for the fire to be out.
    if (!slow) return;
    for (size_t i = 0; i < st.incidents.size(); ++i) {
        if (st.incidents[i].state != 0) continue;
        const TrafficIncident inc = st.incidents[i];
        if (inc.kind == kIncidentWreck) {
            bool burning = false;
            for (auto& f : st.incidents) burning = burning || (f.kind == kIncidentFire && (f.pos - inc.pos).lengthSq() < Real::fromInt(9));
            if (burning) continue;
        }
        for (size_t si = 0; si < T.rules.services.size(); ++si) {
            if (T.rules.services[si].answers != inc.kind) continue;
            int busy = 0;
            for (TrafficCar& c : byIndex<TrafficCar>(w)) busy += c.service == int(si) && c.task != kTaskNone && !(c.task == kTaskHome && c.call == 0 && c.crew.empty());
            if (busy >= T.rules.services[si].max) continue;
            if (trDispatch(sim, m, st, st.incidents[i], int(si))) break;
        }
    }
}

bool trDispatch(Simulation& sim, GameCore& m, TrafficStore& st, TrafficIncident& inc, int si) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    GameState& gs = m.state(sim);
    const TrafficService& sv = T.rules.services[size_t(si)];
    int32_t destPiece; Real destAlong;
    if (!trRoadSpot(T, inc.pos, 10, destPiece, destAlong)) return false;
    // Reuse a free returning crew before allocating another station vehicle.
    // CrewBack is deliberately ineligible: everyone must board first.
    std::vector<std::pair<Real, Entity>> availableCrews;
    for (const TrafficCar& c : byIndex<TrafficCar>(w)) {
        if (c.service != si || c.call || !c.crew.empty() ||
            (c.task != kTaskHome && c.task != kTaskNone) || !living(w,c.e)) continue;
        const auto* dc=drivingData(sim.world()) ? drivingCar(sim, c.e) : nullptr;
        if (!dc || dc->driver.valid() || (w.get<Unit>(c.e).flags & kUnitOffMap)) continue;
        const Real distance=(v2(w.get<Transform>(c.e).pos)-inc.pos).lengthSq();
        if(distance<=sv.range*sv.range) availableCrews.push_back({distance,c.e});
    }
    std::sort(availableCrews.begin(),availableCrews.end(),[](const auto& a,const auto& b){
        return a.first!=b.first ? a.first<b.first : a.second.index<b.second.index;
    });
    for(const auto& candidate:availableCrews) {
        auto* c=carOf(w,candidate.second);
        const TrafficCar previous=*c;
        c->task=kTaskGoing;c->call=inc.id;c->destPiece=destPiece;c->destAlong=destAlong;
        c->kind=sv.siren?kTrafficEmergency:kTrafficCar;
        const auto f=w.get<Unit>(c->e).facing;
        if(!trReroute(sim, *c, v2(w.get<Transform>(c->e).pos), {f.x,f.z})) {*c=previous;continue;}
        c->stopped=0;c->lostSince=0;c->reverseUntil=0;
        inc.state=1;inc.responder=c->e;inc.assigned=sim.tick();
        ++serviceLedger(w).dispatchReused;
        return true;
    }
    const TrafficStation* from = nullptr;
    Real best{};
    for (auto& s : T.stations[size_t(si)]) {
        const auto& piece=T.net.pieces[size_t(s.piece)];
        const Vec2 gate=tl::trafficLanePoint(T.net,piece,s.dir,0,s.along);
        const Vec2 direction=tl::trafficDir(piece,s.along,s.dir);
        bool available=true;
        gs.hash.query(v3(gate),Real::fromInt(5),[&](Entity o){
            const auto* u=w.tryGet<Unit>(o);
            if(!u||u->hp <= Real{}||(u->flags&kUnitOffMap)||m.rules().types[u->type].structure)return;
            const Vec2 rel=v2(w.get<Transform>(o).pos)-gate;
            if(fxAbs(tl::trafficDetail::cross(direction,rel))<Real::fromRatio(7,10)&&fxAbs(rel.dot(direction))<Real::fromInt(3)+m.rules().types[u->type].radius)available=false;
        });
        if(!available)continue;
        const Real d = (s.pos - inc.pos).lengthSq();
        if (d <= sv.range * sv.range && (!from || d < best)) { from = &s; best = d; }
    }
    Entity e = kNullEntity;
    if (from) {   // out of the station gate
        const auto& P = T.net.pieces[size_t(from->piece)];
        const uint16_t type = trPick(sim, sv.types);
        const Vec2 pos = tl::trafficLanePoint(T.net, P, from->dir, 0, from->along), dir = tl::trafficDir(P, from->along, from->dir);
        const Real body = m.rules().types[type].radius;
        bool clear = true;
        gs.hash.query(v3(pos), Real::fromInt(3) + body, [&](Entity o) {
            auto* ou = w.tryGet<Unit>(o);
            if (!ou || ou->hp <= Real{} || (ou->flags & kUnitOffMap) || m.rules().types[ou->type].structure) return;
            const Vec2 rel = v2(w.get<Transform>(o).pos) - pos;
            if (fxAbs(tl::trafficDetail::cross(dir, rel)) < Real::fromRatio(7, 10) && fxAbs(rel.dot(dir)) < Real::fromRatio(3, 2) + body + m.rules().types[ou->type].radius) clear = false;
        });
        if (!clear) return false;   // the gate is blocked: next time
        e = m.spawn(sim, type, sv.owner, v3(pos));
        if (!e.valid()) return false;
        w.get<Unit>(e).facing = v3(dir);
        TrafficCar c;
        c.e = e;
        c.cruise = sv.speedMin + (sv.speedMax - sv.speedMin) * sim.rng().unit();
        c.tailPiece = from->piece; c.tailDir = from->dir; c.tailLane = 0;
        c.route.push_back({pos, -1, 0, 0});
        for (const Vec2& q : tl::trafficLaneCurve(T.net, P, from->dir, 0, from->along)) c.route.push_back({q, -1, 0, 0});
        c.route.push_back({tl::trafficLanePoint(T.net, P, from->dir, 0, tl::trafficPieceEnd(P, from->dir)), int32_t(P.junction[from->dir > 0 ? 1 : 0]), uint8_t(tl::trafficApproachAxis(P, from->dir > 0 ? 1 : 0)), 0});
        c.wp = 1;
        c.service = int8_t(si);
        c.homePiece = from->piece; c.homeAlong = from->along;
        drivingAdopt(sim, m, e, Real{});
        w.add<TrafficCar>(e, std::move(c));
    } else {   // Services without authored stations may enter from the map edge.
        if (!T.stations[size_t(si)].empty()) return false;
        const std::vector<Vec2> around{inc.pos};
        if (!trSpawnCar(sim, m, st, around, T.rules.spawnMin, kTrafficCar, si, &e)) return false;
    }
    TrafficCar* c = carOf(w, e);
    if (!c) return false;
    c->kind = sv.siren ? kTrafficEmergency : kTrafficCar;
    c->task = kTaskGoing; c->call = inc.id;
    c->destPiece = destPiece; c->destAlong = destAlong;
    inc.state = 1; inc.responder = e; inc.assigned = sim.tick();
    return true;
}

// ================================================================= the vehicles on call

void trDropCall(Simulation& sim, TrafficStore& st, TrafficCar& c) {
    for (Entity cm : c.crew) silentRemove(sim, cm);
    c.crew.clear();
    if (TrafficIncident* inc = incidentOf(st, c.call); inc && inc->responder == c.e) { inc->state = 0; inc->responder = kNullEntity; }
    c.call = 0; c.task = kTaskNone;
}

// The work is done (or cannot be): the crew walks back, then the vehicle goes home.
void trFinish(Simulation& sim, GameCore& m, TrafficStore& st, TrafficCar& c, bool done) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    if (!done) if (TrafficIncident* inc = incidentOf(st, c.call); inc && inc->responder == c.e) { inc->state = 0; inc->responder = kNullEntity; }
    c.call = 0;
    c.crew.erase(std::remove_if(c.crew.begin(), c.crew.end(), [&](Entity cm) { return !living(w, cm); }), c.crew.end());
    if (!c.crew.empty()) {
        Order back; back.type = OrderType::Move; back.point = w.get<Transform>(c.e).pos;
        for (Entity cm : c.crew) m.issue(sim, cm, back, false);
        c.task = kTaskCrewBack;
        c.taskUntil = sim.tick() + sim.tickRate() * 12;
        return;
    }
    const Vec2 pos = v2(w.get<Transform>(c.e).pos);
    const Vec3 f = w.get<Unit>(c.e).facing;
    if (c.homePiece >= 0) {
        c.destPiece = c.homePiece; c.destAlong = c.homeAlong;
        c.task = kTaskHome;
        c.taskUntil = sim.tick() + T.rules.incidents.timeoutTicks;
    } else {   // came from out of sight: leaves the same way, as ordinary traffic
        c.destPiece = -1; c.task = kTaskNone; c.service = -1; c.kind = kTrafficCar;
    }
    trReroute(sim, c, pos, Vec2{f.x, f.z});
}

// What the service does to the incident it worked on.
void trResolve(Simulation& sim, GameCore& m, TrafficStore& st, TrafficIncident& inc) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    const TrafficIncidentRules& ir = T.rules.incidents;
    if (inc.kind == kIncidentInjured) {   // to the hospital the ambulance came from; treated there, then back on his feet
        if (const TrafficCar* c = carOf(w, inc.responder); c && c->homePiece >= 0 && inc.victim != UINT16_MAX && !inc.fatal && st.patients.size() < 256)
            for (auto& s : T.stations[size_t(c->service)])
                if (s.piece == c->homePiece && s.along == c->homeAlong) { st.patients.push_back({inc.victim, s.pos, sim.tick() + ir.treatTicks, inc.citizen}); break; }
        silentRemove(sim, inc.subject);
    } else if (inc.kind == kIncidentFire) silentRemove(sim, inc.subject);
    else if (inc.kind == kIncidentWreck && living(w, inc.subject)) {
        const vehicles::VehicleDrive* dc = drivingData(sim.world()) ? drivingCar(sim, inc.subject) : nullptr;
        if (!(dc && dc->driver.valid())) {   // somebody got back in: it stays
            const uint16_t type = w.get<Unit>(inc.subject).type;
            const uint8_t owner = w.get<Owner>(inc.subject).player;
            silentRemove(sim, inc.subject);
            if (!T.lots.empty()) {   // to the lot: rows of four next to the nearest lot object
                Vec2 lot = T.lots[0];
                for (auto& l : T.lots) if ((l - inc.pos).lengthSq() < (lot - inc.pos).lengthSq()) lot = l;
                const uint32_t n = st.towed++ % 16;
                const Vec3 spot{lot.x + Real::fromRatio(int(n % 4) * 13 - 20, 10), Real{}, lot.y + Real::fromRatio(15 + int(n / 4) * 9, 10)};
                if (m.state(sim).grid.passableAt(spot, kLayerGround)) m.spawn(sim, type, owner, spot);
            }
        }
    }
    const uint32_t id = inc.id;
    for (size_t i = 0; i < st.incidents.size(); ++i) if (st.incidents[i].id == id) { st.incidents.erase(st.incidents.begin() + long(i)); break; }
}

void trResponders(Simulation& sim, GameCore& m, TrafficStore& st) {
    TrafficData& T = trafficDataOf(sim.world());
    World& w = sim.world();
    GameState& gs = m.state(sim);
    const DrivingData* drv = drivingData(sim.world());
    for (TrafficCar& c : byIndex<TrafficCar>(w)) {
        if (c.task == kTaskNone || c.task == kTaskTrip || c.task == 250 || c.task == kTaskGang) continue;
        const TrafficService& sv = T.rules.services[size_t(c.service)];
        TrafficIncident* inc = incidentOf(st, c.call);
        const Vec3 pos3 = w.get<Transform>(c.e).pos;
        const Vec2 pos = v2(pos3);
        const bool slowNow = fxAbs(drivingSpeed(sim, c.e)) < Real::fromRatio(3, 5);
        auto atAddress = [&]() {
            const int cell = gs.grid.cellOf(pos3);
            if (cell < 0 || T.net.pieceAt[size_t(cell)] != c.destPiece || c.destPiece < 0) return false;
            return fxAbs(c.destAlong - tl::trafficAlongOf(T.net.pieces[size_t(c.destPiece)], pos)) < Real::fromRatio(7, 10);
        };
        c.crew.erase(std::remove_if(c.crew.begin(), c.crew.end(), [&](Entity cm) { return !living(w, cm); }), c.crew.end());
        if (sv.carry) {     // rule traffic.services.<id>.carry: the crew carries the patient and delivers him
        #include "ServiceCarry.inc"
        }
        if (sv.custody) {   // rule traffic.services.<id>.custody: officers detain instead of fighting
        #include "ServiceCustody.inc"
        }
        switch (c.task) {
        case kTaskGoing: {
            if (!inc) { trFinish(sim, m, st, c, false); break; }   // it is over already
            if (sim.tick() - inc->assigned > T.rules.incidents.timeoutTicks) { trFinish(sim, m, st, c, false); break; }   // cannot get there
            if (!slowNow || !(atAddress() || (pos - inc->pos).lengthSq() < (sv.answers==kIncidentFire ? Real::fromInt(16) : Real::fromRatio(9, 4)))) break;
            inc->state = 2;
            inc->assigned = sim.tick();
            if (sv.crew == UINT16_MAX) { c.task = kTaskWorking; c.taskUntil = sim.tick() + sv.workTicks; break; }
            // the crew gets out on the kerb side and goes to the scene
            const Vec3 f = w.get<Unit>(c.e).facing;
            Vec3 right{-f.z, Real{}, f.x};
            if ((v3(inc->pos)-pos3).dot(right) < Real{}) right=right*Real::fromInt(-1);
            // Outside the separation body, on the patient's side: a straight path
            // from the far-side door otherwise gets pinned against the ambulance.
            const Real exitDistance=m.rules().types[w.get<Unit>(c.e).type].radius+m.rules().types[sv.crew].radius+Real::fromRatio(1,5);
            for (int i = 0; i < sv.crewCount; ++i) {
                Vec3 spot = pos3 + right * (sv.answers==kIncidentFire ? fxMax(exitDistance,Real::fromRatio(9,10)) : exitDistance) + f * Real::fromRatio(i * 2 - (sv.crewCount - 1), 5);
                if (!gs.grid.passableAt(spot, kLayerGround)) spot = pos3 - right * exitDistance;
                if (!gs.grid.passableAt(spot, kLayerGround)) continue;
                const Entity crewE = m.spawn(sim, sv.crew, sv.owner, spot);
                if (!crewE.valid()) continue;
                Order go; go.point = v3(inc->pos);
                go.type = sv.answers == kIncidentCrime ? OrderType::AttackMove : OrderType::Move;
                m.issue(sim, crewE, go, false);
                c.crew.push_back(crewE);
                w.add<ServiceCrew>(crewE, ServiceCrew{c.e, sim.tick()});
            }
            c.task = c.crew.empty() ? kTaskWorking : kTaskCrewOut;
            c.taskUntil = sim.tick() + (c.crew.empty() ? sv.workTicks : sim.tickRate() * 15);
            break;
        }
        case kTaskCrewOut: {
            if (!inc || c.crew.empty()) { trFinish(sim, m, st, c, false); break; }
            const Real reach = sv.answers == kIncidentCrime ? Real::fromInt(3) : Real::fromRatio(9, 10);
            bool there = sv.answers != kIncidentFire && sv.answers != kIncidentInjured && sim.tick() >= c.taskUntil;
            for (Entity cm : c.crew) there = there || (v2(w.get<Transform>(cm).pos) - inc->pos).lengthSq() < reach * reach;
            if (w.has<ServiceHold>(c.e)) break;   // a script / native module runs the work at the scene
            if (there) { c.task = kTaskWorking; c.taskUntil = sim.tick() + sv.workTicks; }
            break;
        }
        case kTaskWorking: {
            if (!inc || (sv.crew != UINT16_MAX && c.crew.empty())) { trFinish(sim, m, st, c, false); break; }
            if (sv.answers == kIncidentCrime && sim.tick() % sim.tickRate() == 0 && living(w, inc->offender) && !(w.get<Unit>(inc->offender).flags & kUnitOffMap)) {
                // the offender is still around: they go for him, and stay as long as it lasts
                const Vec3 op = w.get<Transform>(inc->offender).pos;
                if ((v2(op) - inc->pos).lengthSq() < Real::fromInt(15 * 15)) {
                    Order at; at.type = OrderType::Attack; at.target = inc->offender; at.point = op;
                    for (Entity cm : c.crew) if (auto* o = w.tryGet<Orders>(cm); o && o->queue.empty()) m.issue(sim, cm, at, false);
                    if (sim.tick() - inc->assigned < sv.maxWorkTicks) c.taskUntil = std::max(c.taskUntil, sim.tick() + sim.tickRate() * 3);
                }
            }
            if (sim.tick() < c.taskUntil) break;
            trResolve(sim, m, st, *inc);
            trFinish(sim, m, st, c, true);
            break;
        }
        case kTaskCrewBack: {
            if (w.has<ServiceHold>(c.e)) break;   // a script / native module brings the crew back in
            bool back = sv.answers != kIncidentFire && sim.tick() >= c.taskUntil;
            if (!back) { back = true; for (Entity cm : c.crew) back = back && (v2(w.get<Transform>(cm).pos) - pos).lengthSq() < Real::fromRatio(36, 25); }
            if (!back) break;
            for (Entity cm : c.crew) silentRemove(sim, cm);
            c.crew.clear();
            trFinish(sim, m, st, c, true);
            break;
        }
        case kTaskHome:
            if (slowNow && atAddress()) silentRemove(sim, c.e);   // through the gate
            else if (sim.tick() >= c.taskUntil) { c.homePiece = -1; trFinish(sim, m, st, c, true); }
            break;
        default: break;
        }
    }
}

} // namespace aiverse::game
