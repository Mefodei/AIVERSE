// Sensors: radar, sonar, jammers, stealth and the underwater layer (docs/game-format.md § Radar, sonar and jammers).
//
// A radar (type "radar": radius) shows enemies inside its circle to its owner and allies as contacts
// ("blips") even outside sight; sonar ("sonar": radius) does the same for underwater units ("underwater": true),
// which radar does not see. A jammer ("jammer": radius) hides its own side's units inside its circle from enemy
// radar and sonar; "stealth": true units never show on radar. With rules "radar": {"targeting": true} units
// acquire targets beyond their sight up to their weapon range when an ally sees the target or it is a contact
// (long-range artillery firing at radar dots). Underwater units are hit only by weapons with "underwater": true.
//
// No state of its own: contacts are a pure function of the units, recomputed when asked, so saves, replays and
// rollback need nothing extra. Games without any of these keys keep their checksums.
#pragma once
#include <cstdint>
#include <vector>
#include "../core/ECS.h"
#include "../core/Fixed.h"

namespace aiverse { class Simulation; class Json; }

namespace aiverse::game {

class GameCore;

struct SensorTypeDef {
    Real radar{}, sonar{}, jammer{};      // radii (cells); 0 = none
    bool stealth = false;                  // never a radar / sonar contact
    bool underwater = false;               // only "underwater" weapons hit it; sonar (not radar) tracks it
    uint8_t underwaterWeapons = 0;         // bit per weapon (0..7): hits underwater units
};

// Sensors as data and systems (ECS-only E3.1; formerly the Sensors host object). SensorRules is set once at setup
// (immutable); SensorContacts holds the source lists derived from the units for the current query or targeting
// pass. Both are World resources; neither is saved: rules come from setup, contacts are recomputed.
struct SensorRules {
    bool enabled = false, targeting = false;   // any sensor key / rules radar.targeting
    std::vector<SensorTypeDef> types;          // by unit type
    const SensorTypeDef* def(uint16_t type) const { return type < types.size() ? &types[type] : nullptr; }
};
struct SensorSource { Vec3 pos; Real radius; uint8_t owner; };
struct SensorContacts { std::vector<SensorSource> radars, sonars, jammers; };

void setupSensors(Simulation& sim, GameCore& m, const Json& rulesJson);   // throws on bad keys
const SensorRules* sensorRules(const World& w);    // null: the game has no sensors (checksums unchanged)
// Radar / sonar contact: an enemy of `viewer` inside the viewer team's radar (sonar for underwater units),
// not covered by a jammer of its own side and not stealthy. Says nothing about sight.
bool onRadar(Simulation& sim, GameCore& m, Entity e, uint8_t viewer);
// Contacts the viewer does not see (for the view and scripts): enemies on radar outside the viewer's sight.
std::vector<Entity> radarBlips(Simulation& sim, GameCore& m, uint8_t viewer);
// targeting (Combat.cpp): refresh the contacts once per pass, then ask per candidate
bool radarTargeting(const World& w);
void beginRadarTargeting(Simulation& sim);
bool radarTracked(Simulation& sim, GameCore& m, Entity e, uint8_t viewer);   // seen by the viewer's side or a contact
bool weaponHitsTarget(const World& w, uint16_t firer, size_t weapon, uint16_t target);   // false: underwater target, weapon can't
bool anyWeaponHitsTarget(const World& w, uint16_t firer, uint16_t target);

} // namespace aiverse::game
