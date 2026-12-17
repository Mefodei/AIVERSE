// Bunker Wars / Mushroom Wars 2 computer player, ported as code (rules "ai": {"controller": "bw"}).
// One controller per bot slot, owned by ComputerPlayer (ComputerPlayer::update hands the slot over to it). Like every bot it only
// reads the simulation and submits Commands; all its maths is Fixed so it plays the same on every machine.
// Algorithms: AI6 (ranker + worker, Domination / King of the Hill modes, per-map custom factories), Bishop (task
// queue), Ashley; per-skill casters (AISkill*), debuts (recorded openings) and map bot triggers. Data keys:
// docs/game-format.md § Bunker Wars computer player.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "engine/core/Random.h"
#include "engine/game/GameCore.h"

namespace aiverse { class Archive; class Json; }

namespace aiverse::game {

enum class BwAlgo : uint8_t { None, Ashley, Bishop, AI6 };
enum class BwRole : uint8_t { Other, House, Tower, Smithy };     // BW PointInfo.Type of a garrison structure
enum class BwMode : uint8_t { Standard, Domination, KingOfTheHill };
enum class BwCmp : uint8_t { Less, LessOrEqual, Equal, GreaterOrEqual, Greater, NotEqual };

// Piecewise linear curve (BW AnimationCurve of pointRankFactorAdjustments), keys sorted by time.
struct BwCurve { std::vector<std::pair<Real, Real>> keys; Real eval(Real t) const; };

struct BwDefeatCheck {   // AI6DefeatConditions.IDefeatCondition
    enum Kind : uint8_t { Points, Units, Morale, Time } kind = Points;
    BwCmp cmp = BwCmp::Less;
    int delta = 0;       // botPercentDelta / botPointsDelta / seconds
};
struct BwDefeat { Real timeToCheck = Real::fromInt(10); int chance = 0; std::vector<BwDefeatCheck> checks; };

// Bot casters (AISkillAssistant.SkillType): which heuristic aims a player ability.
enum class BwSkill : uint8_t {
    None, Generic, AverageMorale, BreakAllMagic, Downgrade, FireRing, FogOfWar, Freeze, Hypnosis, IgnoreDefence,
    IllusionWave, IncreaseDefence, IncreaseMorale, IncreaseProductionX2, IncreaseUnitsSpeed, Invisibility, Landing, Lock,
    Plague, Rage, Reverse, Sabotage, Shield, Spy, Teleport, WarChains, GoHome, Victim, Panic, Reaver, Invulnerability,
    Slowdown, BetrayalGarden2, EnhanceWeapon, ChickenCoop, BFG9000, Fortification, Count };
BwSkill bwSkillByName(const std::string& s);
const char* bwSkillName(BwSkill k);

// One difficulty (BW AIComplexityInfo + AI6ComplexityInfo + AI6SharedComplexityInfo + AIBishopComplexityInfo).
struct BwProfile {
    std::string name = "normal";
    int complexity = 2;                       // 1 easy .. 4 expert
    BwAlgo algorithm = BwAlgo::AI6;
    bool useSkills = true, canMoveInBlizzard = false;
    Real skillSlotAwait[4] = {Real::fromInt(70), Real::fromInt(40), Real::fromInt(20), Real::fromInt(10)};
    // AI6 shared
    Real minDelay = Real::fromInt(2), maxDelay = Real::fromInt(6);
    bool ignoreAverageActionTime = false;
    int attackLimitPerUpdate = 1, defenseLimitPerUpdate = 0;
    bool limitOneUpgrade = true, structuredAttacks = false;
    Real attackDistanceSafety = Real::fromInt(1);
    Real reserveUnitsForCounterAttackFactor{};
    Real increaseMoraleCoefficient = Real::fromInt(1), decreaseMoraleCooldownCoefficient = Real::fromInt(1);
    int minGroupSize = 16;
    // AI6
    std::vector<std::pair<int, Real>> attackTimeouts;          // point index -> seconds
    std::vector<std::pair<int, BwCurve>> pointRankFactors;      // point index -> factor over battle time
    Real counterAttackScanRadiusFactor = Real::fromInt(1), canDefendPointMinTimeFactor = Real::fromInt(1);
    Real towerRankFactor = Real::fromInt(1), smithyRankFactor = Real::fromInt(1), attackDistanceFactor = Real::fromInt(1);
    int minGroupSizeOverride = 0;
    Real upgradeTimeout{};
    bool allowConvert = true;
    std::vector<BwDefeat> defeat;
    // AI6CustomFactory: "map17005" (avoid a periodic freeze wave), "map11001" (test attack, then let the player develop)
    std::string custom;
    Real freezeWaveInterval{}; int freezeWaveAbility = -1;
    bool avoidFreezeWaveForAttacks = true, avoidFreezeWaveForDefenses = true;
    Real refreshTimeAfterFreezeWave = Real::fromInt(2);
    int testAttackTarget = 14; std::vector<int> playerSidePoints{8, 3, 2, 12, 6, 14, 5, 7};
    Real playerDevelopTimeout = Real::fromInt(30);
    // Bishop
    Real analyzePeriod = Real::fromRatio(1, 2);
    struct Act { Real delay = Real::fromRatio(1, 2); Real minPercent = Real::fromInt(25); int minCount = 5; int maxBuildings = 0; };
    Act attack, defense;
    int additionalAttackCount = 0;
    Real increaseUnitsCoefficient = Real::fromInt(2);
    int maxAttackTargets = 2;
    Real upgradePeriod = Real::fromInt(1);
    bool disablePointsConvertation = false;
    Real errorPercentPerSecond = Real::fromInt(10);
    Real firstActionDelay = Real::fromRatio(3, 2);
    uint8_t deniedConvertRoles = 0;          // bit (1 << BwRole)
    bool awaitForPlayerAction = false;

    int minGroup() const { return minGroupSizeOverride > 0 ? minGroupSizeOverride : minGroupSize; }
    Real attackTimeout(int point) const;
    Real rankFactor(int point, Real time) const;
};

// Recorded opening (DebutPlayer): commands at fixed ticks while the bot's points look like the recording.
struct BwDebut {
    int complexity = 0, slot = 0;              // 0: any
    BwMode mode = BwMode::Standard; bool anyMode = true;
    struct Act { uint32_t tick = 0; uint8_t kind = 0; int from = -1, to = -1, count = 0; uint16_t type = 0; int ability = -1; Vec3 point{}; };  // kind 0 send, 1 upgrade, 2 skill
    struct State { uint32_t tick = 0; int point = 0; uint16_t type = 0; };   // expected type of an own point
    std::vector<Act> actions;
    std::vector<State> states;
};

// Map bot triggers (Database/AI TriggerInfo): groups of elements, each fires its actions once when its conditions hold.
struct BwTrigger {
    struct Cond { uint8_t kind = 0; std::string name; BwCmp cmp = BwCmp::GreaterOrEqual; Real value{}; int point = -1, from = -1, to = -1, minCount = -1; uint8_t who = 0; Real progress = Real::fromInt(-1); };
    // kind: 0 instant, 1 timer, 2 value, 3 pointCaptured, 4 unitsMove, 5 time. who: 0 any, 1 me, 2 allies (and me), 3 enemies
    struct Action { uint8_t kind = 0; std::string name; Real value{}; std::vector<int> a, b; int count = -1, from = -1, to = -1; bool flag = false, flag2 = false; uint8_t mask = 0; };
    // kind: 0 setTimer, 1 setValue, 2 botAttack, 3 botIgnore, 4 botDisable, 5 botReset, 6 botMoveUnits, 7 groupSetState, 8 botEnable(attack/relocation/defense/upgrade)
    struct Element { bool all = true; std::vector<Cond> conds; std::vector<Action> actions; };
    struct Group { std::string name; bool enabled = true; std::vector<Element> elements; };
    std::vector<Group> groups;
};

struct BwAIConfig {
    std::map<std::string, BwProfile> profiles;            // by name (easy, normal, hard, expert + custom)
    std::string defaultProfile = "normal";
    std::map<int, std::string> slotProfile;              // slot -> profile name
    std::vector<int> botSlots;                           // slots played by bots (ActionDetector ignores them)
    BwMode mode = BwMode::Standard; bool modeAuto = true;
    uint64_t roleTags[4] = {};                           // explicit role tags (0: inferred from the type)
    uint64_t dominationTags = 0, kothTags = 0;
    std::vector<std::pair<int, BwSkill>> skills;         // player ability -> caster
    Real pxPerCell = Real::fromInt(40);                // BW pixel distances (200 px rules) in cells
    std::string blizzardVar = "blizzard", kothScoreVar = "koth_{player}", kothMaxVar = "koth_max";
    std::vector<BwDebut> debuts;
    BwTrigger triggers;
    const BwProfile& profileFor(int slot) const;
};
// rules ai.bw (+ map "ai" block): throws std::runtime_error("ai.bw...: ...") with a readable message.
std::shared_ptr<const BwAIConfig> loadBwAIConfig(const Json& rulesAi, const Json& map, const Rules& R);
// The controller kind "bw" (pointStats on); registered at static initialization by BwAI.cpp.
AIControllerKind bwAIControllerKind();

// ---- one think's view of the battle (points, players, groups in transit); built from the simulation
struct BwPoint {
    Entity e; uint16_t type = 0; uint8_t owner = 0; BwRole role = BwRole::Other; int level = 1;
    int value = 0, max = 0, pendingOut = 0;
    Vec3 pos{};
    Real def = Real::fromInt(1), defNext = Real::fromInt(1);   // full defense coefficient (now / at next morale level)
    Real prod{};                                                // units per second
    bool upgrading = false, dom = false, koth = false, tower = false;
    bool onScreen = true; Real screenTime{};                    // BW IsPointInsideScreen / inScreenBattleTime
    Real towerRange{}, towerCooldown = Real::fromInt(1), towerKills = Real::fromInt(1);
    int nextLevel = -1; int convertTo[4] = {-1, -1, -1, -1};     // upgrade types (rules type index)
    int upgradeCost = 0; int convertCost[4] = {};
    int produced = 0, kills = 0;                                 // HouseModule.producedUnits / TowerModule.killCount (match stats)
};
struct BwPlayer { bool alive = false, neutral = true; uint8_t team = 0; Real damage = Real::fromInt(1), speed = Real::fromInt(1);
                  int units = 0, maxUnits = 0, smithy = 0; Real morale{}; int moraleLevel = 0; uint16_t unitType = 0; };
struct BwGroup {
    uint32_t id = 0; uint8_t owner = 0; int from = -1, to = -1;
    int count = 0, pending = 0;                                  // in flight / still inside the source
    Real minDist{}, maxDist{}, routeLen{};                      // along the route (BW minDistanceToTarget / route.GetLength)
    bool fake = false;
    std::vector<Vec3> units;                                     // positions (heatmap)
    std::vector<Entity> ents;
    bool closed() const { return pending == 0; }
    int need() const { return count + pending; }
};
struct BwWorld {
    std::vector<BwPoint> pts;
    std::vector<BwPlayer> players;                               // by slot (0 = neutral)
    std::vector<BwGroup> groups;
    Real time{}, releaseRate = Real::fromInt(40), mapW = Real::fromInt(64), mapH = Real::fromInt(64);
    Real rowDistance{};                                         // BW units.rowsOffset (routes.groups rowSpacing, else 70 px)
    bool rows = false;                                           // BW groups (rows of rules lanes.routes.lines)
    std::vector<uint8_t> open;                                   // n*n: route open now (RoutesModule.FindUnlocked)
    uint32_t tick = 0;
    int pointOf(Entity e) const;
};

// Routes between points: lengths and tower coverage, rebuilt when the lanes change (not saved: derived).
struct BwRoutes {
    uint32_t signature = 0; std::vector<Entity> nodes; bool lanes = false;
    std::vector<Real> len;                                     // n*n BW AI length (Route.GetAILength), < 0: no route
    std::vector<Real> geo;                                     // n*n line 0 length (Route.GetLength)
    std::vector<std::vector<Real>> laneCum;                    // per GameState lane: cumulative length along its points
    size_t lanesCount = 0;
    std::vector<std::vector<Vec3>> poly;                        // n*n (built on demand)
    std::vector<int32_t> cover;                                 // n*n*n coverage of tower k on route i-j (raw/64, -1 unknown)
    std::vector<int> roadsInRange;                              // per tower point, -1 unknown
};

// Registered as the computer controller "bw" (rules ai.controller "bw", settings ai.bw + map "ai").
struct BwAI {
    BwAI(uint8_t player, uint64_t seed) : player_(player), rng_(seed ^ 0xb3a1u, player) {}
    struct Ctx;   // per-update context (BwAIInternal.h)
    // The bot's state below is plain data shared by the BwAI*.cpp files (saved by archiveBwAI).
    uint8_t player_;
    Random rng_;
    bool init_ = false;
    uint32_t lastTick_ = 0;
    // AIBase
    Real timeout_{};
    bool disabled_ = false, useAllUnitsForAttack_ = false, attackTesting_ = false;
    bool enableAttack_ = true, enableRelocation_ = true, enableDefense_ = true, enableUpgrade_ = true;
    std::vector<int> objSources_, objTargets_, ignore_;
    int objCount_ = -1;
    bool hasObjSources_ = false, hasObjTargets_ = false, hasIgnore_ = false;
    std::vector<int> reserved_;                                   // AI6MapState.reservedUnits per point
    struct Pending { Entity e; int units = 0; uint32_t until = 0; bool upgrade = false; };
    std::vector<Pending> pending_;                               // own commands not executed yet
    // AI6
    bool attackStrategy_ = false;
    struct Deferred { int batch = 0; Entity from, to; int units = 0; Real left{}; bool dead = false; };
    std::vector<Deferred> deferred_;
    std::vector<int> actionCounts_; Real actionClock_{}, avgActionTime_{}, lastAvgActionTime_{}; uint64_t cmdCursor_ = 0;
    Real defeatClock_{};
    uint8_t customState_ = 0; std::vector<uint8_t> customFlags_;
    // skills
    struct Caster { int ability = -1, slot = 0; BwSkill kind = BwSkill::None; Real timer{}, heat{}; Entity a, b; int n = 0; };
    std::vector<Caster> casters_;
    struct MoveTask { Entity from; uint8_t owner = 0; Real timer{}, duration{}; Real percent{}; };
    std::vector<MoveTask> moveTasks_;
    uint32_t lastGroupId_ = 0;                                     // OnGroupStarted: groups above this id are new
    // AI6MapState (refreshed when the bot thinks; skills read it in between)
    struct PS {
        int total = 0, attackers = 0, defenders = 0, firstEnemy = -1;
        std::vector<int> byPlayer, byTeam;
        Real available{}, attackOnWay{}, defenseOnWay{}, attack{}, defense{};
        Real minTimeAttack{}, minTimeDefense{}, lastTimeAttack{}, lastTimeDefense{};
        Real protection() const { return defense + defenseOnWay; }
        Real fullDefense() const { return protection() - attackOnWay; }
    };
    std::vector<PS> ms_;
    int ownPoints_ = 0;
    // debut / triggers
    int debut_ = -1; bool debutPlaying_ = false; uint32_t debutCursor_ = 0;
    std::vector<uint8_t> trigGroupOn_, trigArrived_;
    std::map<std::string, std::pair<Real, uint8_t>> trigTimers_; // name -> (left, 1 running / 2 arrived)
    std::map<std::string, Real> trigValues_;
    std::vector<uint8_t> lastOwners_, prevOwners_;
    // Ashley
    Real ashleyTimer_{};
    std::vector<std::pair<Entity, Real>> activeTargets_;          // (target, battle time it frees up)
    std::vector<std::pair<Entity, int>> ashleyNeed_;               // needUnitsToUpgrade
    std::vector<std::pair<Entity, uint32_t>> screenSince_;         // point -> tick it came on screen (inScreenBattleTime)
    // Bishop
    Real bScan_{}, bAttack_{}, bDefense_{}, bUpgrade_{}, bAwait_ = Real::fromInt(-1), bError_{};
    bool bReady_ = false;
    struct TaskSrc { Entity from; int count = 0; Real timer{}; };
    struct Task { uint8_t type = 0; Entity target; std::vector<TaskSrc> src; };   // 0 attack, 1 defense
    std::vector<Task> tasks_;
    int bAttacks_ = 0;                                            // myAttacksCount
    struct BPoint {                                               // AIBishop.PointData (scan result, not saved: rescanned)
        int point = -1; Real nearest{}, incomeDamage{}, incomeDefense{}, attackValue{}, potByMe{}, potDefense{}, potDamage{}, real{};
        Real danger{}, timeToAttack{}, timeToDefence{}, waveDuration{}, myAttack{}, potDamageT{}, potDefenseT{}, minTimeEnemies{}, minTimeAllies{};
        Real avgLenEnemies{}; int reserved = 0, incomeDefenseCount = 0;
        Real protection{}; Real fullDefense() const { return incomeDefense + protection - incomeDamage; }
    };
    std::vector<BPoint> bScanData_;
    std::vector<std::vector<int>> bClusters_;
    std::vector<int> bMine_;
    Real bMaxRoute_{};
    // derived (not saved)
    BwRoutes routes_;
};

} // namespace aiverse::game
