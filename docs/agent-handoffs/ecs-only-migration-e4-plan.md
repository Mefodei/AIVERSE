# ECS-only migration E4: native and Lua API on components and systems — stage plan (2026-12-16)

Audit findings 3.1 (NativeModule: ~25 virtual hooks taking `GameCore&`, module state in the untyped
`NativeState{map<string,int64>, map<string,vector<int64>>}`), 3.2 (Lua per-handler state outside components) and
3.3 (AIController virtual hierarchy). Target release 5.0.0 (API version `engine/core/ApiVersion.h`, owned by the
5.0 release thread). Saves and the native module API may break in 5.0 (user's choice of the full plan, 2026-12-14).

## What exists
- 29 native modules in the repository (examples, demos, genre samples, Bunker Wars AI, voxel sandbox, tests). They use
  `setup`, `tick`, `command`, `scriptCommand`, `liveConfig`, `inspectComponents`, `viewSnapshot`, `openLua`.
  None overrides the 15 gameplay hooks (`damage`, `unitDied`, `unitSpeed`, `allowSend`, `garrisonGrowth`,
  `upgradeOrder`, `assault`, `allowDefeat`, `filterCommand`, `sceneBodies`…); only the Lua twin adapter forwards them.
- Modules can already register persistent components / resources (`Simulation::registerPersistentComponent`) and
  add systems; `aiverse_native_sources_check` (E4.0) compiles every module source in the Linux build.
- Before E4.1: native tick ran as one undeclared system `nativeModules` after GameCore's systems.

## Stages
- E4.1 (done, see ecs-only-migration-e4-1.md) Every module tick is its own declared system `native.<id>`:
  `NativeModule::tickAccess()` (data set in the constructor, no new virtual) with `nativeOpsAccess(NativeOps)` for the
  GameCore operations; undeclared modules get the widest access; the access audit runs in lua_port_parity.
  `GameCore&` stays in the module API: GameCore holds no match data since E3.10, so it is a stateless service
  (rules, operations), allowed by the rule.
- E4.1b Typed module state (open choice put to the user: keep `NativeState` as the module's world resource, or typed
  components with reflection for saves / inspector / Lua twins). Until decided, `NativeStore` stays.
- E4.2 Gameplay hooks become data that module systems write and engine systems read (saved, hashed components;
  written in a module's setup take effect at once, written in its tick from the next tick). Lua twins write the same
  data. Design:
  - kHookSpeed -> `SpeedModifier{add, mul}` on the unit, read by `GameCore::stat` for Speed.
  - kHookSend -> `SendGate{refuseIncoming, refuseOutgoing}` on a structure, read by `canSend` / send command / bots.
  - kHookDamage -> `DamageTaken{mul}` on the target, read by `dealDamage` (0 = immune, no hit).
  - kHookDeath, kHookAssault -> the events already emitted (`kEvDied`; silent removals get their own event;
    `kEvAssault`), read in the module's tick.
  - kHookDefeat -> `DefeatGuard` on the side entity, read by match modes and the Lua `defeat`.
  - kNativeHookGarrison -> `GarrisonGrowthMod{rate, cap}` on the structure (rate replaces the default factor:
    1 owned / 0 neutral; cap >= 0 replaces the maximum).
  - kNativeHookUpgrade -> `UpgradeModifier{cost, time, replaceType, refuse}` on the structure.
  - kNativeHookCommand (filterCommand) -> E4.2b (done): the command phase runs as the declared system `commands`
    (`Simulation::setCommandAccess`); the filter stays a module function called inside that system.
  - kHookScene -> presentation entities with E7.
- E4.3 (E4.3a and E4.3b) Lua: per-entity state of handlers moves to `ScriptData` components, timers and "inside area" sets to
  components; scripts change the world only through the script systems (finding 3.2).
  - E4.3a (done): system `scripts.flush` writes `state` and entity tables into ScriptStore / ScriptData every tick.
  - E4.3b: timers -> entities with a timer component, command cooldowns -> seat component; area "inside" sets move
    onto area entities with E5.
- E4.4 AI controllers: `AIController` / `AIControllerConfig` hierarchy → controller kind as data (config resource)
  plus one system per kind (finding 3.3).
- E4.5 Port every module (29) and Bunker Wars; docs/native-modules.md, skills, examples, MCP/Studio surfaces; ratchet
  `virtual_sim` / `component_object` debt down.

Each stage lands as its own squash with Linux full build + CTest + aiverse_studio, then the Mac gate.

## E4.3a delivery, 2026-12-16

Existing ecs-only-migration area, branch claude/project-thread-pmoarn. Publish entity tables by the end of scripts.
Check visibility without observation, deterministic continuation, rollback and disk saves. Keep the global state
resource and wire format. NativeState stays pending the owner decision. No ABI, network, Studio or E7 changes.

## E4.3b delivery, 2026-12-16

Continue ecs-only-migration on claude/project-thread-pmoarn. Preserve allocation order after the E1.1 index probe.
Attach timer and area components at setup to the first permanent seat, using world singletons for seatless matches.
Check callback ordering, save byte parity, rollback, access and lua_lab seeds 1-3. Keep the historical golden intact.

## Local 5.0 follow-up · 2026-12-16

From cdc854a1f68e4670cba4ddb1f1d392ac57612dbd with origin/main 67f600ec70. E7 ownership follows the selection pass handoff d7cc309ce9. Replace the facing and vehicle history maps with detached presentation pools. Keep renderer files, pass scheduling and interpolation math unchanged. Test generation recycling, snapshots, rollback, expiry and timing.

## 2026-12-16 · 5.0 local integration checkpoint

Shared query code 61a82c7333827a456c23ae5c19b34d498a78d2d8, see native-lua-api-v2-queries.md.
Presentation history code 01d68ea2ccf06cf71ab6bdfb41458f1db50620bc, see ecs-only-migration-e7-1.md.
Three E1.1 index changes are verified and recorded. Both reports supersede the earlier golden failure.
Platform and release acceptance remain pending.

## ECS and Lua integration after main 482ab96959 · 2026-12-16

Local merge 9300a19aadee5713716c1c4d2ef5030b49d56f0c. Keep one scripts.flush after scripts,
including paused gameplay. Verify immediate global and entity visibility and stale VM isolation.
Move command deadlines onto permanent seats. Preserve the existing Lua save stream and read older
native-only saves without inventing omitted deadlines. Exercise accepted and refused native commands.
Use the existing native persistence registry for typed lifecycle systems. Preserve legacy factories
and ABI, verify declared access, validation, deep and COW rewind, disk and deterministic continuation.
This delivery excludes renderer, E7, Studio, network and the separate API version work.

Apply the typed path to the four generated ResourceGoal modules. They contain only immutable settings.
Keep the version 1 field order and checksum using a temporary projection, reject mismatched settings,
and compare old and new factories with the same commands, configuration, save bytes and hash.
