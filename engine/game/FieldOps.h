// Field operations (docs/game-format.md § Field operations): what builders and long-range weapons do in
// flow-economy wars, as optional blocks.
//
//  - rules "repair": {"cost": 0, "units": true}: repair price (share of the build cost for a full repair,
//    default 0.3) and whether mobile units can be repaired; kCmdRepair orders it explicitly.
//  - rules "reclaim": {"units": true, "refund": 1}: builders take units (own or enemy) apart for that share of
//    their cost (kCmdReclaim; on a resource node it is a gather order). Reclaimed units leave no wreck.
//  - type "assist": true: a builder guarding (kCmdGuard) an own factory adds its build power to the factory.
//  - type "patrolWork": true: a builder on patrol repairs damaged allies and reclaims resource nodes it passes.
//  - rules "selfDestruct": {"time": 5}: kCmdSelfDestruct arms a countdown (again: disarms); at zero the unit
//    dies with its death effects.
//  - type "stockpile": {"max": 5, "time": 60, "cost": {...}, "abilities": ["nuke"]}: builds charges, paying the
//    cost while it builds (stalls when short); the listed abilities (default: all of the type) need and use one.
//  - type "intercept": {"radius": 40, "tags": ["nuke"]}: destroys hostile projectiles shot by types with those
//    tags inside the radius, one stockpile charge each when the type has a stockpile.
//  - rules / map "ambient": {"wind": {"min": 0, "max": 25, "every": [15, 45]}, "tidal": 18} and type
//    "ambientIncome": {"wind": {"energy": 1}}: income that follows a changing wind or the map's tide.
//  - type "attackRun": {"overshoot": 4}: an aircraft attacks in passes over its target instead of hovering.
//  - type "repairPad": {"heal": 40, "radius": 1.5} heals units resting on it; type "seekRepair": 0.3 sends an idle
//    unit below that health share to the nearest own pad.
//
// State: the FieldOpsStore world resource (wind) and the FieldSelfDestruct / FieldStockpile / FieldAttackRun
// components on the units (hashed and saved in entity index order, copied by rollback snapshots). Games without
// any of these blocks have no store, no extra system and keep their checksums.
#pragma once
#include <cstdint>
#include <vector>
#include "../core/ECS.h"
#include "../core/Fixed.h"
#include "GameData.h"

namespace aiverse { class Simulation; class Hasher; class Archive; class Json; struct Command; }

namespace aiverse::game {

class GameCore;
struct Order;

struct StockpileDef { int max = 0; Real time = Real::fromInt(60); std::vector<Amount> cost; uint8_t abilities = 0xFF; };
struct InterceptDef { Real radius{}; uint64_t tags = 0; };
struct AmbientIncome { uint8_t source = 0; uint16_t res = 0; Real amount{}; };   // source: 0 wind, 1 tidal

struct FieldOpsTypeDef {
    bool assist = false, patrolWork = false;
    StockpileDef stockpile;
    InterceptDef intercept;
    std::vector<AmbientIncome> ambient;
    Real overshoot{};                     // attackRun
    Real padHeal{}, padRadius = Real::fromRatio(3, 2);
    Real seekRepair{};
};

struct AmbientDef {
    bool wind = false;
    Real windMin{}, windMax = Real::fromInt(20), everyMin = Real::fromInt(15), everyMax = Real::fromInt(45);
    Real tidal{};
};

// Per unit (ECS-only E2.1): components on the unit entities.
struct FieldSelfDestruct { uint32_t at = 0; };                     // armed countdown: dies at this tick
struct FieldStockpile { int count = 0; Real progress{}; };         // stockpiled charges, progress of the next
struct FieldAttackRun { Entity target; Vec3 goal{}; Vec3 dir{}; };  // aircraft pass over its target
struct FieldOpsStore {
    Real wind{};
    uint32_t nextWind = 0;
};

// kEvFieldOp values (event value = kind | data << 8)
enum FieldOpEvent : int64_t { kFieldOpArmed = 1, kFieldOpDisarmed = 2, kFieldOpStockpiled = 3, kFieldOpIntercepted = 4, kFieldOpWind = 5 };

// Field operations as data (ECS-only E3.4): rules / type blocks parsed at setup, present as a resource only when
// any of them is used.
struct FieldOpsRules {
    bool enabled = false, anyStock = false, anyIntercept = false, anyRun = false, anyPad = false, anyPatrol = false, anyAssist = false;
    bool selfDestructOn = false, reclaimUnits = false, repairUnits = false;
    Real selfDestructTime = Real::fromInt(5), repairCost = Real::fromRatio(3, 10), reclaimRefund = Real::fromInt(1);
    AmbientDef ambient;
    std::vector<FieldOpsTypeDef> types;   // [unit type]
};

void setupFieldOps(Simulation& sim, GameCore& m, const Json& rulesJson, const Json& map);
const FieldOpsRules* fieldOpsRules(const World& w);           // null: the game uses no field operations
FieldOpsStore* fieldOpsStore(Simulation& sim);
const FieldOpsStore* fieldOpsStore(const World& w);
const FieldOpsTypeDef* fieldOpsDef(const World& w, uint16_t type);
bool fieldOpsCommand(Simulation& sim, GameCore& m, const Command& cmd);   // kCmdRepair / kCmdReclaim / kCmdSelfDestruct
void tickFieldOps(Simulation& sim, GameCore& m);              // after targeting: countdowns, stockpiles, interceptors, runs, pads
void fieldOpsEconomy(Simulation& sim);                        // sysEconomy: ambient income
void hashFieldOps(Simulation& sim, Hasher& h);
void ioFieldOps(Simulation& sim, Archive& a);
// hooks into the generic code
Real fieldOpsAssistMult(Simulation& sim, GameCore& m, Entity producer);   // sysProduction: 1 + assisting build power
bool fieldOpsCastReady(Simulation& sim, Entity caster, int ability);      // canCast: a stockpile charge is there
void fieldOpsOnCast(Simulation& sim, Entity caster, int ability);         // castAbility: uses the charge
bool fieldOpsRunReclaim(Simulation& sim, GameCore& m, Entity e, Order& o);   // OrderType::Reclaim
int fieldOpsStockpile(Simulation& sim, Entity e);                         // charges ready (-1: no stockpile)
uint32_t fieldOpsSelfDestructAt(Simulation& sim, Entity e);               // 0: not armed
Real fieldOpsWind(Simulation& sim);

} // namespace aiverse::game
