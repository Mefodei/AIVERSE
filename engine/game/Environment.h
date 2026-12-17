// Map environment, docs/game-format.md § Map environment: weather (rain puddles, snow, blizzard, lightning),
// directional wind, map zones, trample fields over grid fields (grass, snow), abilities emitted along splines
// (moving hazards), fog options (no explored memory, start reveal).
//
// Data: rules "environment" (defaults) + map "environment" (merged key by key). Everything is optional:
// a game without the block has no Environment state and keeps its checksums and saves.
// State: the EnvState world resource (rollback copies it, saves append it, hashState hashes it).
// Determinism: Fixed math only, sim.rng() in a fixed order, units visited in ECS order.
// Game-specific actors on top of it (bosses, scripted directors) are native modules: they read environmentDef(w) / envState(sim).
#pragma once
#include <memory>
#include <cstdint>
#include <string>
#include <vector>
#include "../core/ECS.h"
#include "../core/Fixed.h"

namespace aiverse { class Simulation; class Hasher; class Archive; class Json; }

namespace aiverse::game {

class GameCore;

// ---------------------------------------------------------------- shared geometry
// Catmull-Rom through the control points (10 nodes per segment), walked by distance.
struct EnvSpline {
    std::string id;
    std::vector<Vec3> points, nodes;
    std::vector<Real> cum;      // distance at each node
    Real length{};
    bool loop = false;
    // auto skill: emits `skill` at the first point and moves its areas along the spline
    int16_t skill = -1;          // player ability index (rules playerAbilities); -1 = path only
    Real velocity = Real::fromInt(100), emitPeriod = Real::fromInt(10), firstEmission = Real::fromInt(-1);
    bool enabled = true;
    void build(const std::vector<Vec3>& pts, bool loop, int smooth = 10);
    Vec3 at(Real d) const;      // by distance from the start, clamped to [0, length]
};

enum class EnvZoneKind : uint8_t { Water = 0, Road = 1, Other = 3 };
struct EnvZone {
    std::string id, tag;         // tag: the "kind" string as written (game modules find their own zones by it)
    EnvZoneKind kind = EnvZoneKind::Other;
    std::vector<Vec3> poly;      // polygon (x, z); a rect / circle is converted to a polygon / radius
    Vec3 center{}; Real radius{};   // radius > 0: circle zone
    Real slowdown = Real::fromInt(1);   // speed / slowdown inside
    bool contains(Vec3 p) const;
};

// ---------------------------------------------------------------- definitions
struct EnvWeatherDef {
    bool rain = false, snow = false, lightning = false, blizzard = false, winter = false;
    Real puddlesFill = Real::fromInt(20), puddlesDry = Real::fromInt(20), rainWait = Real::fromInt(60), noRainWait = Real::fromInt(30);
    Real snowRestore = Real::fromRatio(5, 1000), snowWait = Real::fromInt(30), snowFillChance = Real::fromRatio(6, 10);
    Real snowFillMin = Real::fromInt(40), snowFillMax = Real::fromInt(60);
    Real blizzardWait = Real::fromInt(30), blizzardFill = Real::fromInt(40), blizzardKillSpeed = Real::fromInt(5);
    Real blizzardSpeed = Real::fromRatio(1, 2), blizzardResistMin = Real::fromInt(1), blizzardResistMax = Real::fromInt(2);
    Real lightningKillTime = Real::fromInt(2), lightningRange = Real::fromInt(80), lightningTime = Real::fromInt(30), lightningWait = Real::fromInt(30);
    int lightningKillChance = 70, lightningStructureKill = 10;
    std::string burnId;
    Real rainSpread = Real::fromRatio(1, 2);   // rain scales the fire spread of trample killFields
    std::string blizzardVar = "blizzard";      // trigger var set to 1 while the blizzard blows (bots, scripts)
    int16_t burnField = -1; int32_t burnValue = 100; Real burnRadius{};   // lightning sets a grid field (fire / snow)
};
struct EnvWindDef {
    bool enabled = false;
    Real idleMin = Real::fromInt(5), idleMax = Real::fromInt(10), blowMin = Real::fromInt(5), blowMax = Real::fromInt(10);
    Real forceMin = Real::fromInt(40), forceMax = Real::fromInt(80);
};
struct EnvTrampleDef {          // units wear a grid field (fixed 0..1) down / up: grass, snow
    std::string fieldId, killId;  // grid field ids (rules "fields"), resolved at setup
    int16_t field = -1;
    Real perSecond{};          // added under every moving ground unit (winter: +0.1 trampled, grass: -scaleSpeed)
    std::vector<std::pair<Real, Real>> speed;   // winter: [health, mul] (last row with value <= health wins)
    Real lerpSpeed = Real::fromInt(-1);         // grass: speed lerp(1, lerpSpeed, value) while value > 0
    Real restore{};            // per second toward 0 while the weather's snow phase restores (winter)
    bool snowRestore = false;
    int16_t killField = -1; int32_t killAbove = 1;  // units on cells of killField >= killAbove die (burning grass)
    int16_t hideStatus = -1; Real hideAbove{};     // status while standing in value > hideAbove (grass hides units)
    bool skipRoads = true;                          // road zones: no speed table
};
struct EnvFogDef { bool memory = true; Real startSize{}, startTime{}; };   // explored memory, start reveal

struct EnvDef {
    bool active = false;
    Real scale = Real::fromInt(1);        // authored distance units per world unit (distances / speeds divide by it)
    EnvWeatherDef weather;
    EnvWindDef wind;
    std::vector<EnvZone> zones;
    std::vector<EnvSpline> splines;
    std::vector<EnvTrampleDef> trample;
    EnvFogDef fog;
};

// kEvEnv value = kind << 16 | data (presentation: weather / wind sounds and effects)
enum EnvEventKind : int64_t {
    kEnvWeather = 1,      // data: weather bits | phase << 8 (rain 1, snow 2, blizzard 4, lightning 8)
    kEnvLightning = 2,    // pos: strike, a: unit (if any)
    kEnvWind = 3,         // data: direction 0..7 (blow start) or 0xFF (calm)
};

// ---------------------------------------------------------------- state
struct EnvAuto { Real timer{}; bool late = false; struct Moving { Entity area = kNullEntity; Real dist{}; }; std::vector<Moving> moving; };
// Blizzard health of a mobile ground unit, a component on the unit (ECS-only E2.3; it dies with the unit).
struct EnvBlizzard { Real blizzard = Real::fromInt(1), resist = Real::fromInt(1); };

// Per side (ECS-only E1.5): cells visible after the last vision pass (fog without memory), on the seat entities.
struct SideFogSeen { std::vector<int32_t> cells; };

struct EnvState {
    // weather
    uint8_t puddlesState = 0, snowState = 0, blizzardState = 0, lightningState = 0;
    Real puddles{}, rainTimer{}, snowTimer{}, snowFill{}, blizzardTimer{}, lightningTimer{}, lightningKill{};
    Vec3 lightningPos{};
    // wind
    Vec3 windForce{}; Real windBlow{}, windIdle{}; int windDir = 0, windVisual = -1;
    std::vector<EnvAuto> autos;           // per spline with a skill
    std::vector<uint64_t> weatherKilled;  // units the weather killed this tick (lightning, blizzard); cleared every tick
};

// ---------------------------------------------------------------- runtime
// Environment rules (rules / map "environment" blocks). Set only when the environment is active; read-only after
// setup (shared so world snapshots copy a pointer). Mutable state: the EnvState resource.
struct EnvironmentConfig { std::shared_ptr<const EnvDef> def; };
const EnvironmentConfig* environmentConfig(const World& w);   // null: the game has no environment
const EnvDef* environmentDef(const World& w);
inline bool envHasFog(const EnvDef& d) { return !d.fog.memory || d.fog.startTime > Real{}; }

// setup after setupMap (map entities exist)
void setupEnvironment(Simulation& sim, GameCore& m, const Json& rules, const Json& map);
void tickEnvironment(Simulation& sim, GameCore& m);       // the "environment" system (before death)
void tickEnvironmentFog(Simulation& sim, GameCore& m);    // after vision: fog without explored memory, start reveal
void hashEnvironment(Simulation& sim, Hasher& h);
void ioEnvironment(Simulation& sim, Archive& a);
EnvState* envState(Simulation& sim);

void envSpeed(Simulation& sim, const GameCore& m, Entity e, Real& add, Real& mul);   // wind, puddles, zones, blizzard, trample (GameCore::stat)
Real envWindMultiplier(Simulation& sim, Vec3 dir);                  // distance per second the wind adds along `dir`
bool envKilledByWeather(Simulation& sim, Entity e);                   // this tick (death hooks: such units leave nothing)
// casts a player ability at a point for `player` (0: neutral) without its cost; `areas` collects the areas it starts
void envCast(Simulation& sim, GameCore& m, uint8_t player, int skill, Vec3 point, Entity target = kNullEntity, std::vector<Entity>* areas = nullptr);

} // namespace aiverse::game
