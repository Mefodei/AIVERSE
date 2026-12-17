// Sensors (Sensors.h): radar / sonar contacts, jammers, stealth, underwater targets, radar targeting.
#include "Sensors.h"
#include <stdexcept>
#include "Systems.h"

namespace aiverse::game {
using namespace detail;

namespace {
Real radius(const Json& j, const std::string& where) {
    if (j.isNull()) return Real{};
    const Real r = j.isObject() ? j.getFx("radius") : j.fx();
    if (r <= Real{}) throw std::runtime_error(where + ": expected a radius > 0");
    return r;
}
} // namespace

void setupSensors(Simulation& sim, GameCore& m, const Json& rulesJson) {
    World& w = sim.world();
    const Rules& R = m.rules();
    SensorRules sr;
    sr.types.assign(R.types.size(), {});
    bool any = false;
    for (const auto& [id, tj] : rulesJson["types"].members()) {
        if (!tj.isObject()) continue;
        const int ti = R.findType(id);
        if (ti < 0) continue;
        SensorTypeDef& d = sr.types[size_t(ti)];
        const std::string where = "type '" + id + "'";
        d.radar = radius(tj["radar"], where + " radar");
        d.sonar = radius(tj["sonar"], where + " sonar");
        d.jammer = radius(tj["jammer"], where + " jammer");
        d.stealth = tj.getBool("stealth", false);
        d.underwater = tj.getBool("underwater", false);
        const Json& wj = tj["weapons"];
        for (size_t i = 0; i < wj.size() && i < 8; ++i)
            if (wj[i].isObject() && wj[i].getBool("underwater", false)) d.underwaterWeapons |= uint8_t(1u << i);
        any = any || d.radar > Real{} || d.sonar > Real{} || d.jammer > Real{} || d.stealth || d.underwater || d.underwaterWeapons;
    }
    const Json& rj = rulesJson["radar"];
    if (!rj.isNull() && !rj.isObject()) throw std::runtime_error("rules radar: expected an object {\"targeting\": true}");
    sr.targeting = rj.getBool("targeting", false);
    sr.enabled = any || sr.targeting;
    if (!sr.enabled) { w.eraseResource<SensorRules>(); w.eraseResource<SensorContacts>(); return; }
    w.setResource<SensorRules>(std::move(sr));
    w.setResource<SensorContacts>();
}

const SensorRules* sensorRules(const World& w) { return w.resourceConst<SensorRules>(); }

namespace {
// the sensor system's pass: the radar / sonar / jammer sources of the units now
SensorContacts& collect(World& w, const SensorRules& sr) {
    SensorContacts& c = *w.resource<SensorContacts>();
    c.radars.clear(); c.sonars.clear(); c.jammers.clear();
    w.each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& tr) {
        if (o.player == 0 || u.hp <= Real{} || u.type >= sr.types.size()) return;
        if (u.flags & (kUnitUnderConstruction | kUnitDisabled | kUnitInCargo | kUnitOffMap)) return;   // unpowered radars go dark
        const SensorTypeDef& d = sr.types[u.type];
        if (d.radar > Real{}) c.radars.push_back({tr.pos, d.radar, o.player});
        if (d.sonar > Real{}) c.sonars.push_back({tr.pos, d.sonar, o.player});
        if (d.jammer > Real{}) c.jammers.push_back({tr.pos, d.jammer, o.player});
    });
    return c;
}

bool covered(Simulation& sim, GameCore& m, const std::vector<SensorSource>& list, Vec3 p, uint8_t side) {
    for (const SensorSource& s : list) {
        if (s.owner != side && (s.owner == 0 || m.hostile(sim, s.owner, side))) continue;   // the side and its allies
        if (dist2D(s.pos, p) <= s.radius) return true;
    }
    return false;
}

// with the current contacts
bool contact(Simulation& sim, GameCore& m, const SensorRules& sr, const SensorContacts& c, Entity e, uint8_t viewer) {
    World& w = sim.world();
    const auto* u = w.tryGetConst<Unit>(e);
    const auto* o = w.tryGetConst<Owner>(e);
    if (!u || !o || viewer == 0 || u->hp <= Real{} || u->type >= sr.types.size()) return false;
    if (o->player == 0 || !m.hostile(sim, viewer, o->player)) return false;
    if (u->flags & (kUnitInCargo | kUnitOffMap)) return false;
    const SensorTypeDef& d = sr.types[u->type];
    if (d.stealth) return false;
    const Vec3 p = w.get<Transform>(e).pos;
    if (!covered(sim, m, d.underwater ? c.sonars : c.radars, p, viewer)) return false;
    // jammed: a jammer of the unit's side (its owner or an ally, hostile to the viewer) covers it
    for (const SensorSource& j : c.jammers)
        if ((j.owner == o->player || !m.hostile(sim, j.owner, o->player)) && m.hostile(sim, j.owner, viewer) && dist2D(j.pos, p) <= j.radius)
            return false;
    return true;
}
} // namespace

bool onRadar(Simulation& sim, GameCore& m, Entity e, uint8_t viewer) {
    const SensorRules* sr = sensorRules(sim.world());
    if (!sr) return false;
    const SensorContacts& c = collect(sim.world(), *sr);
    return contact(sim, m, *sr, c, e, viewer);
}

std::vector<Entity> radarBlips(Simulation& sim, GameCore& m, uint8_t viewer) {
    std::vector<Entity> out;
    const SensorRules* sr = sensorRules(sim.world());
    if (!sr || viewer == 0) return out;
    const SensorContacts& c = collect(sim.world(), *sr);
    if (c.radars.empty() && c.sonars.empty()) return out;
    World& w = sim.world();
    w.each<Unit, Owner, Transform>([&](Entity e, Unit&, Owner&, Transform& tr) {
        if (!contact(sim, m, *sr, c, e, viewer)) return;
        if (m.isVisible(sim, viewer, tr.pos) && m.canSee(sim, e, viewer)) return;   // seen: no blip
        out.push_back(e);
    });
    return out;
}

bool radarTargeting(const World& w) { const SensorRules* sr = sensorRules(w); return sr && sr->targeting; }

void beginRadarTargeting(Simulation& sim) {
    if (const SensorRules* sr = sensorRules(sim.world()); sr && sr->targeting) collect(sim.world(), *sr);
}

bool radarTracked(Simulation& sim, GameCore& m, Entity e, uint8_t viewer) {
    const Vec3 p = sim.world().get<Transform>(e).pos;
    if (m.isVisible(sim, viewer, p)) return true;
    const SensorRules* sr = sensorRules(sim.world());
    const SensorContacts* c = sim.world().resourceConst<SensorContacts>();
    return sr && c && contact(sim, m, *sr, *c, e, viewer);
}

bool weaponHitsTarget(const World& w, uint16_t firer, size_t weapon, uint16_t target) {
    const SensorRules* sr = sensorRules(w);
    if (!sr || target >= sr->types.size() || !sr->types[target].underwater) return true;
    return firer < sr->types.size() && weapon < 8 && (sr->types[firer].underwaterWeapons & (1u << weapon));
}

bool anyWeaponHitsTarget(const World& w, uint16_t firer, uint16_t target) {
    const SensorRules* sr = sensorRules(w);
    if (!sr || target >= sr->types.size() || !sr->types[target].underwater) return true;
    return firer < sr->types.size() && sr->types[firer].underwaterWeapons != 0;
}

} // namespace aiverse::game
