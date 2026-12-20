// SystemAccess declarations of GameCore's tick systems (ECS-only E3.9). Generated from measured access
// (AIVERSE_ECS_ACCESS_DISCOVERY over aiverse_tests + CTest, tools/ecs/declare_access.py), then reviewed; the access
// audit (Simulation::setAccessAudit) reports any write outside these sets. Every GameCore system emits events or
// commands whose order matters (triggers, scripts and replays see them), so all are marked hasOrderedEffects().
// A system that changes what it touches updates its entry here; rerun the discovery to regenerate. Reads of the
// gameplay data components (E4.2) are added by hand where the measured runs had none of that data.
#include "DeformationCollision.h"
#include "engine/game/ObjectDeformation.h"
#include "engine/game/MapZone.h"
#include "Internal.h"
#include "Native.h"
#include "Arsenal.h"
#include "CampaignFight.h"
#include "Career.h"
#include "Commerce.h"
#include "DirectControl.h"
#include "Driving.h"
#include "Encounters.h"
#include "Environment.h"
#include "FieldOps.h"
#include "GridFields.h"
#include "Mech.h"
#include "ModesData.h"
#include "Progression.h"
#include "Prompts.h"
#include "Raid.h"
#include "RaidData.h"
#include "Script.h"
#include "Sensors.h"
#include "ServiceState.h"
#include "Traffic.h"
#include "engine/sim/CommonComponents.h"
#include "engine/vehicles/VehicleRace.h"
#include "engine/vehicles/Vehicles.h"
#include <map>
#include <stdexcept>
#include <string>

namespace aiverse::game {

SystemAccess coreSystemAccess(const std::string& name) {
    using Make = SystemAccess (*)();
    static const std::map<std::string, Make> table = {
        {"gameplayClock", [] {
            return SystemAccess::named("gameplayClock")
                .readResource<ProgressionConfig>()
                .writeResource<GameState, ProgressionStore>()
                .hasOrderedEffects();
        }},
        {"economy", [] {
            return SystemAccess::named("economy")
                .readResource<RulesConfig>()
                .write<Buffs, Capture, Hero, Inventory, Owner, PlayerEconomy, Production, SideRoomCells, SideTerritory, Statuses, Transform, Transport, Unit>()
                .readResource<EncounterConfig, FieldOpsRules, NeutralSideOf<SideTerritory>, ProgressionConfig, SideRoster>()
                .writeResource<FieldOpsStore, GameState, NeutralSide, NeutralSideOf<SideRoomCells>>()
                .hasOrderedEffects();
        }},
        {"fields", [] {
            return SystemAccess::named("fields")
                .readResource<RulesConfig>()
                .write<Transform, Unit>()
                .writeResource<GameState>()
                .hasOrderedEffects();
        }},
        {"production", [] {
            return SystemAccess::named("production")
                .readResource<RulesConfig>()
                .read<Garrison>()
                .write<AbilityState, Buffs, Cargo, Carrier, ClaimState, Combat, Footprint, Hero, Mobile, Needs, Orders, Owner, PlayerEconomy, PlayerInfo, Production, RallyPath, Shield, Squad, Statuses, Transform, Unit>()
                .readResource<DirectControlConfig, DrivingConfig, EncounterConfig, FieldOpsRules, PlayerRoster, ProgressionConfig, SideRoster>()
                .writeResource<GameState, ScriptStore>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"construction", [] {
            return SystemAccess::named("construction")
                .readResource<RulesConfig>()
                .write<Construction, Footprint, Inventory, Orders, Owner, PlayerEconomy, Transform, Unit>()
                .readResource<SideRoster>()
                .writeResource<GameState>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"settlers", [] {
            return SystemAccess::named("settlers")
                .readResource<RulesConfig>()
                .read<Construction>()
                .write<Buffs, Carrier, Footprint, Inventory, Mobile, Orders, Owner, PlayerEconomy, ResourceStock, Transform, Unit, Workshop>()
                .readResource<EncounterConfig, ProgressionConfig, SideRoster>()
                .writeResource<GameState>()
                .hasOrderedEffects();
        }},
        {"lanes", [] {
            return SystemAccess::named("lanes")
                .read<LaneWalker>()
                .write<Footprint, Garrison, Transform>()
                .readResource<RoutesConfig>()
                .writeResource<GameState>()
                .hasOrderedEffects();
        }},
        {"garrison", [] {
            return SystemAccess::named("garrison")
                .readResource<RulesConfig>()
                .read<GarrisonGrowthMod>()   // gameplay data (E4.2)
                .write<Buffs, Footprint, Garrison, GroupTag, LaneWalker, Mobile, ModePointStats, Orders, Owner, PlayerEconomy, Statuses, Transform, Unit>()
                .readResource<EncounterConfig, NeutralSideOf<SideMatch>, ProgressionConfig, RoutesConfig, SideRoster>()
                .writeResource<GameState, NativeStore>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"waves", [] {
            return SystemAccess::named("waves")
                .write<Buffs, Combat, Footprint, Mobile, Orders, Owner, PlayerEconomy, PlayerInfo, Statuses, Transform, Unit>()
                .readResource<PlayerRoster, SideRoster>()
                .writeResource<GameState, ScriptStore>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"neutrals", [] {
            return SystemAccess::named("neutrals")
                .readResource<RulesConfig>()
                .write<Buffs, Combat, Guard, Mobile, Owner, Transform, Unit>()
                .readResource<EncounterConfig, ProgressionConfig, SideRoster>()
                .writeResource<GameState>()
                .hasOrderedEffects();
        }},
        {"dungeon", [] {
            return SystemAccess::named("dungeon")
                .readResource<RulesConfig>()
                .write<Advancer, AutoTrainState, Buffs, CampaignFight, ClaimState, Combat, Footprint, Mobile, Needs, Orders, Owner, PlayerEconomy, PlayerInfo, PortalState, Possessed, Production, SideAbilities, SidePossessed, SideRoomCells, SideTerritory, Statuses, Transform, Unit>()
                .readResource<EncounterConfig, NeutralSideOf<SideAbilities>, NeutralSideOf<SidePossessed>, NeutralSideOf<SideRoomCells>, PlayerRoster, ProgressionConfig, SideRoster>()
                .writeResource<GameState, NeutralSideOf<SideTerritory>>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"orders", [] {
            return SystemAccess::named("orders")
                .readResource<RulesConfig>()
                .read<DamageTaken, SendGate, SpeedModifier, UpgradeModifier>()   // gameplay data (E4.2)
                .read<EnvBlizzard, SideFogMemory>()
                .write<AbilityState, Ammo, Area, Boarded, Buffs, Cargo, Carrier, Channel, Combat, Construction, Extractor, Footprint, Garrison, Hero, Inventory, ItemBag, LaneWalker, Merging, Mobile, Morale, Needs, Orders, Owner, PlayerEconomy, PlayerInfo, Production, ProgUnit, Projectile, Pulled, ResourceStock, Shield, SideTerritory, SideVision, Statuses, Trader, Transform, Transport, Unit, Veteran, Workshop>()
                .readResource<EncounterConfig, EnvironmentConfig, FieldOpsRules, GridFieldsConfig, NeutralSideOf<SideFogMemory>, NeutralSideOf<SideVision>, PlayerRoster, ProgressionConfig, SideRoster>()
                .writeResource<CoreScratch, EnvState, GameState, NativeStore, NeutralSide, NeutralSideOf<SideTerritory>, ProgressionStore>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"mech", [] {
            return SystemAccess::named("mech")
                .readResource<RulesConfig>()
                .read<DamageTaken>()   // gameplay data (E4.2)
                .write<Altitude, Ammo, Belt, Boarded, BridgeLaid, Buffs, Combat, Crafter, Footprint, Formation, GrowState, ItemBag, Mobile, Morale, Orders, Owner, PlayerEconomy, PlayerInfo, Retreating, SideVision, Stance, Statuses, Suppression, Transform, Transport, TurnBudget, Turret, Unit, Veteran>()
                .readResource<EncounterConfig, NeutralSideOf<SideVision>, PlayerRoster, ProgressionConfig, SideRoster>()
                .writeResource<GameState>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"abilities", [] {
            return SystemAccess::named("abilities")
                .readResource<RulesConfig>()
                .read<DamageTaken>()   // gameplay data (E4.2)
                .read<FieldStockpile, Retreating>()
                .write<AbilityState, Buffs, Combat, Hero, Orders, Owner, PlayerEconomy, PlayerInfo, Production, Statuses, Summon, Transform, Unit>()
                .readResource<EncounterConfig, FieldOpsRules, PlayerRoster, ProgressionConfig, SideRoster>()
                .writeResource<FieldOpsStore, GameState>()
                .hasOrderedEffects();
        }},
        {"effects", [] {
            return SystemAccess::named("effects")
                .read<DamageTaken>()   // gameplay data (E4.2)
                .write<Area, Buffs, Channel, Footprint, Garrison, GroupTag, Hero, LaneWalker, Mobile, Orders, Owner, PlayerEconomy, PlayerInfo, Production, ProgUnit, Pulled, SideAbilities, Statuses, Summon, Transfer, Transform, Unit>()
                .readResource<EncounterConfig, NeutralSideOf<SideAbilities>, PlayerRoster, ProgressionConfig, SideRoster>()
                .writeResource<GameState, ProgressionStore>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"originals", [] {
            return SystemAccess::named("originals")
                .readResource<RulesConfig>()
                .write<Buffs, Combat, Eater, Guard, Mobile, Orders, Owner, PlayerEconomy, PlayerInfo, Shield, SideTerritory, Statuses, Transform, Unit>()
                .readResource<EncounterConfig, PlayerRoster, ProgressionConfig, SideRoster>()
                .writeResource<GameState, NeutralSideOf<SideTerritory>>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"fidelity", [] {
            return SystemAccess::named("fidelity")
                .readResource<RulesConfig>()
                .read<DamageTaken>()   // gameplay data (E4.2)
                .write<Buffs, Combat, Mobile, Orders, Owner, PlayerEconomy, PlayerInfo, Statuses, TeleportBack, Transform, TrapState, Unit, Weathering>()
                .readResource<EncounterConfig, PlayerRoster, ProgressionConfig, SideRoster>()
                .writeResource<GameState>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"targeting", [] {
            return SystemAccess::named("targeting")
                .readResource<RulesConfig>()
                .read<Possessed, Retreating>()
                .write<Boarded, Buffs, CampaignFight, Combat, Guard, Hero, ItemBag, Mobile, Morale, Orders, Owner, PlayerEconomy, PlayerInfo, Projectile, SideVision, Stance, Statuses, Suppression, Transform, Unit, Veteran>()
                .readResource<EncounterConfig, NeutralSideOf<SideVision>, PlayerRoster, ProgressionConfig, SensorRules, SideRoster>()
                .writeResource<GameState, SensorContacts>()
                .hasOrderedEffects();
        }},
        {"fieldops", [] {
            return SystemAccess::named("fieldops")
                .read<Construction>()
                .write<Buffs, Combat, FieldAttackRun, FieldSelfDestruct, FieldStockpile, Mobile, Orders, Owner, PlayerEconomy, PlayerInfo, Projectile, Statuses, Transform, Unit>()
                .readResource<EncounterConfig, FieldOpsRules, PlayerRoster, ProgressionConfig, SideRoster>()
                .writeResource<FieldOpsStore, GameState>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"weapon.cadence", [] {
            return SystemAccess::named("weapon.cadence")
                .readResource<RulesConfig>()
                .write<Buffs, Combat, Hero, ItemBag, Morale, Owner, PlayerEconomy, ProgUnit, Statuses, Suppression, Transform, Unit, Veteran>()
                .readResource<EncounterConfig, ProgressionConfig, SideRoster>()
                .writeResource<GameState, NeutralSide, ProgressionStore>()
                .hasOrderedEffects();
        }},
        {"movement", [] {
            return SystemAccess::named("movement")
                .read<ObjectDeformation>().readResource<DeformationContacts>()
                .readResource<RulesConfig>()
                .read<DamageTaken, SpeedModifier>()   // gameplay data (E4.2)
                .read<EncBossState, LaneWalker, Retreating, ServiceHold, Transport>()
                .write<AbilityState, ArsenalCrate, Buffs, CampaignFight, Combat, CrossingWait, CustodyCar, DirectControlPilot, Footprint, Formation, Hero, InCustody, ItemBag, Mobile, Morale, Orders, Owner, PlayerEconomy, PlayerInfo, Possessed, ProgUnit, Projectile, ServiceCrew, ServicePassenger, SideVision, StandIn, Statuses, Suppression, TrafficCar, TrafficPerson, Transform, TurnBudget, Unit, Veteran, vehicles::VehicleDrive, vehicles::VehicleOccupant>()
                .readResource<ArsenalRules, DirectControlConfig, DrivingConfig, EncounterConfig, EnvironmentConfig, FieldOpsRules, GridFieldsConfig, NeutralSideOf<SideVision>, PlayerRoster, ProgressionConfig, SideRoster, TrafficConfig>()
                .writeResource<ArsenalStore, DirectControlStore, DrivingDecks, EncounterCasts, EncounterStore, GameState, GridFieldStore, NeutralSide, NeutralSideOf<DirectControlPilot>, ProgressionStore, ServiceLedger, TrafficStore, vehicles::RaceState>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"transit", [] {
            return SystemAccess::named("transit")
                .write<Owner, Transform, Transit, Unit>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"weapons", [] {
            return SystemAccess::named("weapons")
                .readResource<RulesConfig>()
                .read<DamageTaken>()   // gameplay data (E4.2)
                .read<EncBossState, Possessed, Retreating>()
                .write<Ammo, Buffs, CampaignFight, Combat, Eater, Footprint, Guard, Hero, ItemBag, Mobile, Morale, Orders, Owner, PlayerEconomy, PlayerInfo, ProgUnit, Projectile, Shield, Stance, Statuses, Suppression, Transform, TurnBudget, Turret, Unit, Veteran>()
                .readResource<EncounterConfig, PlayerRoster, ProgressionConfig, SensorRules, SideRoster>()
                .writeResource<EncounterCasts, EncounterStore, GameState, NeutralSide, ProgressionStore, ScriptStore>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"projectiles", [] {
            return SystemAccess::named("projectiles")
                .read<ObjectDeformation>().readResource<DeformationContacts>()
                .readResource<RulesConfig>()
                .read<DamageTaken>()   // gameplay data (E4.2)
                .read<Retreating>()
                .write<Buffs, Garrison, Mobile, Owner, PlayerEconomy, PlayerInfo, ProgUnit, Projectile, Statuses, Transform, Unit>()
                .readResource<EncounterConfig, PlayerRoster, ProgressionConfig, SideRoster>()
                .writeResource<GameState, NeutralSide, ProgressionStore>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"encounters", [] {
            return SystemAccess::named("encounters")
                .read<DamageTaken>()   // gameplay data (E4.2)
                .write<Buffs, Combat, EncAdd, EncBossState, EncMobState, Mobile, Orders, Owner, PlayerEconomy, PlayerInfo, Statuses, Transform, Unit>()
                .readResource<DirectControlConfig, EncounterConfig, PlayerRoster, ProgressionConfig, SideRoster>()
                .writeResource<EncPreferred, EncounterCasts, EncounterStore, GameState>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"commerce", [] {
            return SystemAccess::named("commerce")
                .write<DirectControlPilot, PlayerEconomy, Transform>()
                .readResource<CommerceRules, DirectControlConfig, NeutralSideOf<DirectControlPilot>, SideRoster>()
                .writeResource<CommerceStore, DirectControlStore>()
                .hasOrderedEffects();
        }},
        {"raid", [] {
            return SystemAccess::named("raid")
                .write<ItemBag, Owner, PlayerInfo, RaidPlayer, RaidUse, Transform, Unit>()
                .readResource<PlayerRoster, RaidRules, SideRoster>()
                .writeResource<GameState, RaidStore, ScriptStore>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"progression", [] {
            return SystemAccess::named("progression")
                .write<Buffs, Combat, Mobile, Orders, Owner, PlayerEconomy, PlayerInfo, ProgUnit, SideProgression, Statuses, Transform, Unit>()
                .readResource<DirectControlConfig, EncounterConfig, PlayerRoster, ProgressionConfig, SideRoster>()
                .writeResource<GameState, NeutralSideOf<SideProgression>, ProgressionStore, ScriptStore>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"environmentDamage", [] {
            return SystemAccess::named("environmentDamage")
                .read<DamageTaken, Retreating>()
                .write<Unit, Owner, Transform, Guard, Shield, Statuses, Hero, Buffs, ScriptStats,
                       PlayerEconomy, ProgUnit, Veteran, Morale, ItemBag, Suppression>()
                .readResource<EncounterConfig, SideRoster, ProgressionConfig>()
                .writeResource<GameState, NeutralSide, ProgressionStore>()
                .hasOrderedEffects();
        }},
        {"environment", [] {
            return SystemAccess::named("environment")
                .read<LaneWalker>()
                .write<Buffs, EnvBlizzard, Garrison, Owner, Statuses, Transform, Unit>()
                .readResource<EnvironmentConfig, GridFieldsConfig, RoutesConfig>()
                .writeResource<EnvState, GameState>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"death", [] {
            return SystemAccess::named("death")
                .readResource<RulesConfig>()
                .read<DamageTaken>()   // gameplay data (E4.2)
                .read<TrafficCar>()
                .write<Area, Boarded, BridgeLaid, Buffs, Combat, Footprint, Hero, ItemBag, Mobile, Morale, Orders, Owner, PlayerEconomy, PlayerInfo, Projectile, ResourceStock, Statuses, Transform, Transport, Unit, Veteran>()
                .readResource<ArsenalRules, EncounterConfig, PlayerRoster, ProgressionConfig, SideRoster, TrafficConfig>()
                .writeResource<CoreScratch, GameState, NativeStore, NeutralSide, TrafficStore>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"capture", [] {
            return SystemAccess::named("capture")
                .readResource<RulesConfig>()
                .read<Mobile>()
                .write<Capture, Owner, PlayerInfo, Production, Transform, Unit>()
                .readResource<PlayerRoster>()
                .writeResource<GameState>()
                .hasOrderedEffects();
        }},
        {"creep", [] {
            return SystemAccess::named("creep")
                .readResource<RulesConfig>()
                .write<Transform, Unit>()
                .writeResource<GameState>()
                .hasOrderedEffects();
        }},
        {"gridfields", [] {
            return SystemAccess::named("gridfields")
                .read<DamageTaken>()   // gameplay data (E4.2)
                .write<Buffs, Owner, PlayerEconomy, Statuses, Transform, Unit>()
                .readResource<EncounterConfig, GridFieldsConfig, ProgressionConfig, SideRoster>()
                .writeResource<GameState, GridFieldStore, NeutralSide>()
                .hasOrderedEffects();
        }},
        {"vision", [] {
            return SystemAccess::named("vision")
                .read<Construction>()
                .readResource<RulesConfig>()
                .write<Area, Buffs, Footprint, Hero, ItemBag, Morale, Owner, PlayerEconomy, PlayerInfo, SideFogMemory, SideVisibleCells, SideVision, Statuses, Suppression, Transform, Unit, Veteran>()
                .readResource<EncounterConfig, GridFieldsConfig, NeutralSideOf<SideVision>, PlayerRoster, ProgressionConfig, SideRoster>()
                .writeResource<GameState, GridFieldStore, NeutralSideOf<SideFogMemory>, NeutralSideOf<SideVisibleCells>, VisionScratch>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"environment3", [] {
            return SystemAccess::named("environment3")
                .write<Garrison, Owner, SideFogSeen, SideVisibleCells, SideVision, Transform>()
                .readResource<EnvironmentConfig, NeutralSideOf<SideFogSeen>, NeutralSideOf<SideVisibleCells>, NeutralSideOf<SideVision>, SideRoster>()
                .writeResource<EnvState, GameState>()
                .hasOrderedEffects();
        }},
        {"modes", [] {
            return SystemAccess::named("modes")
                .readResource<RulesConfig>()
                .readResource<ModesConfig>()
                .read<DefeatGuard>()   // gameplay data (E4.2)
                .read<Garrison>()
                .write<Footprint, Owner, PlayerEconomy, PlayerInfo, SideMatch, Transform, Unit>()
                .readResource<NeutralSideOf<SideMatch>, PlayerRoster, RoutesConfig, SideRoster>()
                .writeResource<GameState, NeutralSide>()
                .hasOrderedEffects();
        }},
        {"victory", [] {
            return SystemAccess::named("victory")
                .write<Owner, PlayerInfo, SideTerritory, Unit>()
                .readResource<NeutralSideOf<SideTerritory>, PlayerRoster, RaidRules, SideRoster>()
                .writeResource<GameState, RaidStore, ScriptStore>()
                .hasOrderedEffects();
        }},
        {"triggers", [] {
            return SystemAccess::named("triggers")
                .write<Buffs, Owner, PlayerEconomy, PlayerInfo, SideAbilities, Transform, Unit>()
                .readResource<NeutralSideOf<SideAbilities>, PlayerRoster, SideRoster>()
                .writeResource<GameState, ScriptStore>()
                .hasOrderedEffects();
        }},
        {"scripts.flush", [] {   // ScriptEngine::flush after the scripts system (ECS-only E4.3)
            return SystemAccess::named("scripts.flush").write<ScriptData>().writeResource<ScriptStore>().hasOrderedEffects();
        }},
        {"scripts", [] {
            return SystemAccess::named("scripts")
                .write<ObjectDeformation>()
                .read<DamageTaken, DefeatGuard, SendGate, SpeedModifier>()   // gameplay data (E4.2)
                .read<ResourceStock, Retreating>()
                .write<AbilityState, Buffs, Cargo, Combat, Mobile, Orders, Owner, PlayerEconomy, PlayerInfo, Production, RaidPlayer, ScriptData, ScriptStats, SideCareer, SidePrompt, SideTerritory, Stance, Statuses, Transform, Unit>()
                .readResource<CareerRules, CommerceRules, DirectControlConfig, DrivingConfig, EncounterConfig, FieldOpsRules, GridFieldsConfig, NeutralSideOf<SideCareer>, NeutralSideOf<SidePrompt>, PlayerRoster, ProgressionConfig, RaidRules, SideRoster>()
                .writeResource<CommerceStore, GameState, GridFieldStore, NeutralSide, NeutralSideOf<SideTerritory>, ProgressionStore, PromptStore, RaidStore, ScriptStore>()
                .changesStructure()
                .hasOrderedEffects();
        }},
        {"matchstats", [] {
            return SystemAccess::named("matchstats")
                .readResource<RulesConfig, ModesConfig>()
                .write<ModePointStats>()
                .changesStructure()
                .read<Garrison>()
                .write<Owner, PlayerInfo, SideMatch, Unit>()
                .readResource<NeutralSideOf<SideMatch>, PlayerRoster, SideRoster>()
                .writeResource<GameState>()
                .hasOrderedEffects();
        }},
        {"traffic", [] {
            return SystemAccess::named("traffic")
                .readResource<TrafficConfig>()
                .writeResource<TrafficStore>()
                .hasOrderedEffects();
        }},
        {"commands", [] {   // the command phase (Simulation::setCommandAccess): orders, abilities, builds, rules
            // commands (scripts and native scriptCommand) and native command filters reach every GameCore operation
            return nativeOpsAccess(NativeOps::All).include(coreSystemAccess("orders"))
                // measured with AIVERSE_ECS_ACCESS_DISCOVERY over every shipped game (E4.2b)
                .write<Owner, PlayerInfo, Transform, game::AbilityState, game::Altitude, game::Area, game::Belt, game::Boarded, game::BridgeLaid, game::Buffs, game::CampaignFight, game::Cargo, game::Combat, game::Construction, game::DirectControlPilot, game::FieldSelfDestruct, game::FieldStockpile, game::Footprint, game::Formation, game::Garrison, game::GroupTag, game::Hero, game::Inventory, game::ItemBag, game::LaneWalker, game::Merging, game::Mobile, game::Needs, game::Orders, game::PlayerEconomy, game::Possessed, game::Production, game::ProgUnit, game::Projectile, game::RaidPlayer, game::RallyPath, game::Retreating, game::SideAbilities, game::SideAllyRequests, game::SideAutoBuilt, game::SideCareer, game::SideDeck, game::SideHand, game::SidePossessed, game::SidePrompt, game::SideVision, game::Squad, game::Stance, game::Statuses, game::Summon, game::TeleportBack, game::Trader, game::Transfer, game::Transit, game::Transport, game::TrapState, game::Unit, game::Weathering, vehicles::VehicleDrive, vehicles::VehicleOccupant>()
                .writeResource<NeutralSide, game::ArsenalStore, game::CommerceStore, game::DirectControlStore, game::DrivingDecks, game::FieldOpsStore, game::GameState, game::GridFieldStore, game::NativeStore, game::ProgressionStore, game::PromptStore, game::RaidStore, game::ScriptStore>()
                .changesStructure();   // setCommandAccess names it
        }},
        {"outcome", [] {
            return SystemAccess::named("outcome")
                .readResource<RulesConfig>()
                .write<Owner, PlayerInfo, Unit>()
                .readResource<PlayerRoster, RaidRules>()
                .writeResource<GameState, MatchOutcome>()
                .hasOrderedEffects();
        }},
    };
    const auto it = table.find(name);
    if (it == table.end()) throw std::logic_error("GameCore system without an access declaration: " + name);
    auto access = it->second();
    // Any system invoking Lua may schedule game.after, including commands and hooks.
    if (name != "scripts.flush" && access.mayWriteResource(accessId<ScriptStore>()))
        access.write<ScriptTimers>().writeResource<ScriptTimers>()
            .readResource<RulesConfig, TriggersConfig, ModesConfig, ScriptCommandsConfig, TrafficConfig, RoutesConfig, TrafficStore>()
            .read<ScriptCooldowns, SideDeck, SideMatch, SideAbilities, Hero, Garrison, TrafficCar, TrafficPerson>()
            .readResource<NeutralSideOf<SideMatch>, NeutralSideOf<SideAbilities>, NeutralSideOf<SideDeck>>();
    // Lua hooks and abilities can start attacks, including while processing commands.
    if (name == "abilities" || name == "commands" || (name != "scripts.flush" && access.mayWriteResource(accessId<ScriptStore>())))
        access.readResource<EncounterConfig>().writeResource<EncounterCasts, EncounterStore>();
    if (name == "commands") access.write<ScriptCooldowns>().include(promptCommandAccess());
    if (name == "waves") access.write<MapWave>();
    if (name == "commands" || name == "capture" || name == "originals" || name == "triggers")
        access.write<MapRegion>();
    else if (name == "economy" || name == "production" || name == "orders" || name == "scripts" || name == "victory")
        access.read<MapRegion>();
    // Trigger queries, target filters, scripted effects and map hazards resolve rectangles by entity.
    if (access.mayWriteResource(accessId<ScriptStore>()) || name == "mech" || name == "abilities" ||
        name == "effects" || name == "fidelity" || name == "targeting" || name == "weapons" || name == "projectiles")
        access.read<MapZone>().readResource<MapZoneIndex>();
    if (name == "scripts")
        access.write<ScriptAreaMembership>().writeResource<ScriptAreaMembership>();
    // ECS-only E5: settler roads and lanes left GameState for their own resources (conservative: same reach).
    if (access.mayWriteResource(accessId<GameState>()))
        access.writeResource<SettlerRoads, LaneNetwork, DungeonRooms, ResurfaceQueue, TriggerState>();
    else if (std::find(access.resourceReads.begin(), access.resourceReads.end(), accessId<GameState>()) != access.resourceReads.end())
        access.readResource<SettlerRoads, LaneNetwork, DungeonRooms, ResurfaceQueue, TriggerState>();
    return access;
}

} // namespace aiverse::game
