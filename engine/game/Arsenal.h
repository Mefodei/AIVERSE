// Arsenal: a directly controlled unit's weapons, ammo and money. rules "arsenal" (docs/arsenal.md).
//
// The hero carries a row of weapon slots (fists, pistol, machine gun, ...), each with its own ammo; one is in hand.
// Slots name weapons of the hero's unit type, so damage, range, cooldown, projectile speed, splash and the projectile
// program ("flight": radius, walls, fly-through, ricochet) stay ordinary weapon data. Holding fire (the fire bit, or
// the aim when directControl.aim.fires) shoots the weapon in hand along the aim, else along the facing; there is no target
// lock (a soft snap toward a hostile inside directControl.aim.snapCone). Bullets are projectile programs launched at a
// point, so they stop at walls and hit the first body in their way; "hitsNeutral" lets them hit passive neutral
// objects too (parked cars). Projectile speed 0 is a hit-scan along the aim (fists). An empty weapon switches to the
// next lower slot that has ammo.
//
// Pickups are units of the types listed in arsenal.pickups (crates on the map, placed by the map or spawned later):
// walking (or driving) over one gives ammo, money or health, or sells a weapon for money (price). A taken crate is
// off the map (kUnitInCargo) until it respawns. Money is a stock resource ("money"); unit bounties pay into it, and
// "payNeutral" also pays the bounty of passive neutral victims (cars). A dead hero loses his weapons
// ("loseOnDeath") and pays "deathFine".
//
// State lives in the ArsenalStore world resource: hashed, saved after the vehicles, copied by rollback snapshots.
// Games without the block keep their checksums and save layout.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../core/ECS.h"
#include "../core/Fixed.h"
#include "../data/Json.h"

namespace aiverse { class Simulation; class Hasher; class Archive; struct Command; }

namespace aiverse::game {

class GameCore;

// kCmdDirectControlWeapon param: kWeaponNext / kWeaponPrev cycle through the slots that have ammo, kWeaponSlot + i selects
// slot i (ignored when it is empty).
constexpr int64_t kWeaponNext = 1, kWeaponPrev = -1, kWeaponSlot = 100;
// Projectile::layers bit: the projectile also hits passive neutral units (owner 0), not only hostile ones.
constexpr uint8_t kLayerHitsNeutral = 0x80;
// Projectile::layers bit: a free-fire shot (no target): a splash weapon goes off where its flight ends, kEvShotEnd is reported.
constexpr uint8_t kLayerFreeFire = 0x40;

struct ArsenalWeapon {
    std::string weapon;                 // weapon id on the hero types
    std::string name;                   // HUD
    std::string icon;                   // HUD picture (content path; view only)
    int32_t start = 0;                  // ammo at the start and after a respawn (-1: unlimited)
    int32_t max = 999;                  // ammo cap (unlimited weapons ignore it)
    int pellets = 1;                    // projectiles per shot (shotgun), fanned over `spread`
    Real spread{};                     // turns (data: degrees)
    bool windup = true;                 // "windup": false: no aimWindup delay before its first shot (fists)
    std::vector<int16_t> index;         // weapon index per unit type (-1: the type has no such weapon)
};

struct ArsenalPickupType {
    uint16_t type = UINT16_MAX;
    int16_t weapon = -1;                // arsenal slot it fills
    int32_t ammo = 0;
    Real money{}, heal{}, price{};     // heal: hit points; price: paid from the money resource (gun shop)
    Real respawnSeconds = Real::fromInt(30);   // 0: never comes back
    uint32_t respawnTicks = 0;
};

struct ArsenalRules {
    bool enabled = false;
    std::vector<ArsenalWeapon> weapons;            // slot order (cycling, number keys)
    std::vector<ArsenalPickupType> pickups;        // sorted by type
    int16_t money = -1;                            // resource index of the money (-1: no money)
    bool loseOnDeath = true, hitsNeutral = true, payNeutral = true;
    Real deathFine{};
    Real pickupReach = Real::fromRatio(1, 4);    // cells added to the body radii
    bool aimWindup = false;                        // a firearm is raised for a quarter second before its first shot
    bool preciseCadence = false;                   // derived at setup: a hero weapon uses the fractional cooldown
};

struct ArsenalHand {
    Entity hero = kNullEntity;                     // the hero this loadout belongs to (a new hero: respawn)
    int16_t current = 0;
    uint32_t readyAt = 0;                          // next shot tick
    std::vector<int32_t> ammo;                     // per slot (-1: unlimited)
    // rule aimWindup: the weapon is raised (aimActive) since aimSlot was chosen; a tap is kept (aimPending) until aimUntil
    bool aimActive = false, aimTrigger = false, aimPending = false;
    int16_t aimSlot = -1;
    uint32_t aimUntil = 0;
    Real preciseRemaining{}; // shared hand cooldown, in unscaled weapon seconds
};

// A pickup on the map, a component on the pickup unit (ECS-only E2.4).
struct ArsenalCrate {
    uint16_t kind = 0;                             // index into ArsenalRules::pickups
    uint32_t respawnAt = 0;                        // taken: back at this tick (0: on the map; UINT32_MAX: gone for good)
};

struct ArsenalStore {
    std::vector<ArsenalHand> hands;                // by player slot (0 unused)
};

// Arsenal as ECS (E3.4): the rules are the ArsenalRules resource (present only with rules "arsenal"), the state the
// ArsenalStore resource and ArsenalCrate components; everything else is a free function. Functions that damage,
// pay or ask the hero / vehicle take GameCore directly.
ArsenalRules parseArsenal(const Json& j, const std::vector<std::string>& typeIds, const std::vector<std::string>& resourceIds);   // throws
void setupArsenal(Simulation& sim, GameCore& m, const Json& rulesJson);
const ArsenalRules* arsenalRules(const World& w);              // null: the game has no arsenal
ArsenalStore* arsenalStore(Simulation& sim);
const ArsenalStore* arsenalStore(const World& w);
bool arsenalCommand(Simulation& sim, const Command& cmd);      // true: kCmdDirectControlWeapon handled
void tickArsenal(Simulation& sim, GameCore& m);               // after the vehicles: crates, loadouts, firing
void hashArsenal(Simulation& sim, Hasher& h, bool includeCadence = true);
void ioArsenal(Simulation& sim, Archive& a);
const ArsenalHand* arsenalHand(Simulation& sim, uint8_t player);
bool arsenalIsCrate(Simulation& sim, Entity e);
// kill rewards for passive neutral victims ("payNeutral"): the bounty of the type, paid to `killer`
void arsenalNeutralKill(Simulation& sim, GameCore& m, Entity victim, uint8_t killer);

} // namespace aiverse::game
