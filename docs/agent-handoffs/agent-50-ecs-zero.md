# agent-50-ecs-zero: strict ECS gate for 5.0.0 (theme 1)

Branch `agent-50-ecs-zero`, based on `main` 4f8862a3. The branch is committed locally only. Per the owner rule it is not pushed, has no PR and triggers no CI. MAIN reads it from the shared repository.

## Starting state (measured, not taken from older notes)

`python3 tools/ecs/check_ecs.py --report` on 4f8862a3 printed `PASS ecs_only_engine: zero findings`.
There is no allowance file (`tools/ecs/ecs_debt.json` is gone), every finding fails, and the checker runs
as CTest `ecs_only_engine` and as the `aiverse_ecs_check` dependency of `aiverse_engine`. CTest
`ecs_strict_gate` (`tests/ecs/strict_gate.py`) proves each rule rejects a fixture and that no `--init` /
`--lower` ratchet exists. The figures of 288–305 "known" findings in `release-50-pr-integration.md` predate that change and no longer apply.
So the 5.0 goal of zero findings under a hard ban was already met on `main`.

Evasion check: searched the scanned trees for entity-keyed maps spelled with a namespace
(`ecs::Entity`, `::aiverse::Entity`), `std::pmr` maps, multimaps, `EntityId`/`EntityPacked` keys, map
aliases and macros that expand to `virtual`, and for empty `SystemAccess{}` passed to `addSystem`. Nothing
was found. The only `virtual` words in `engine/game` appear in comments and strings.

## Stage G1 — 8702fd70

- `tools/ecs/check_ecs.py`: `entity_map` now also matches namespace-qualified `Entity` keys, `std::pmr`
  maps and (unordered) multimaps, and the same forms for `uint64_t` keys in presentation code. Findings on the tree: 0 before, 0 after.
- `tests/ecs/strict_gate.py`: rejects `std::unordered_map<aiverse::ecs::Entity,…>`,
  `std::pmr::map<::aiverse::Entity,…>`, `std::multimap<Entity,…>` and a `uint64_t` multimap in
  `engine/view`.
- `docs/agents/ecs-only-audit.md` (row "Gate"), `docs/features/ecs-only-migration.json`.

Evidence (Linux x64, run locally):
- `python3 tools/ecs/check_ecs.py` → `PASS ecs_only_engine: zero findings`.
- `python3 tests/ecs/strict_gate.py` → all rejections printed, `PASS strict ECS gate`.
- The new gate cases were run against the previous checker and failed with an AssertionError on the qualified-key fixture, so they cover the change.
- `python3 tools/agents/check_feature.py docs/features/ecs-only-migration.json` → 0 errors.
- No C++ was changed, so no C++ target was built and no save, replay or checksum test applies. `ecs_system_access` and the determinism tests were **not run** here.
- The Mac quick gate cannot be run here. CI was not run for this branch: the owner rule allows a single CI run on `main` after integration. That run covers all other platforms.

## Stage E7-Spine — 8cba8eb0

- `SpinePlayer` and `SpineFrame` (object per portrait and its scoped wrapper) are removed. Each portrait
  remains a `SpinePlayback` component in the presentation World of `ClientSpine`. Free functions over the
  component data do the work: `makePose`, `makeTracks`, `stepSkeleton`, `playAnimation`, `setPoseSkin`,
  `poseBounds` (`engine/spine/SpineSkeleton.h`, GPU-free) and `makePlayback`, `stepPlayback`, `drawSkeleton`
  (`engine/spine/SpineRender.h`). The runtime classes borrow the buffers for one call and always give them
  back, also on throw.
- The component case (`tests/render/spine_playback.inc`) now runs in its own CTest `spine_components`
  (`tests/render/spine_components.cpp`, links only `aiverse_spine`). Before, it ran in `aiverse_tests`, which
  needs the template packages. The case additionally checks that an unknown animation or skin changes
  nothing, that buffers keep their addresses across steps, that no listener is kept, that a copied World
  steps independently (its 0.75 s event fires there only) and the framing bounds.
- Presentation only: no simulation, save stream or checksum change.

Evidence (Linux x64, gcc 13, Release, -j1):
- `aiverse_spine_components_test` → `15 checks, 0 failed`.
- `g++ -fsyntax-only` passed for `engine/spine/SpineRender.cpp`, `apps/client/ClientSpine.cpp`,
  `apps/client/ClientSpineDisabled.cpp` (with `AIVERSE_CLIENT_NO_SPINE`) and `tests/tests_gameplay_kits.cpp`.
  The client targets are not configured in this build tree, so these files were not linked.
- Not run: on-screen portrait rendering. This needs a GPU and a client build; that check is left to the final
  main run.

## Stage E3 tail — 1dd6df20

- No system captures its host any more. GameCore registers these without `this`, through free functions or
  captureless lambdas: the Lua systems (`waves`, `victory`, `triggers`, `scripts`, `scripts.flush`),
  `weapon.cadence`, the subsystem ticks, `outcome`, `gameplayClock` and the gameplay-scale wrapper. Rules and
  triggers come from World resources (`gameRules`, `triggerSet`); the Lua VM and host services are reached
  through `hostOf(sim)`. ActorHost (five systems), `actor.regionResidency` and the voxel host do the same
  through `actor::host(sim)` / `voxelgame::host(sim)`.
- `gameplayRun_` stays on GameCore (read through `hostOf`). A first attempt moved it into `CoreScratch`, but
  that made every wrapped system of other installers read an undeclared resource: CTest `ecs_derived`
  failed for `nereid.sphere.drift`. Moving it properly needs a `Simulation` API that extends the wrapped
  systems' declarations.
- System order, save stream and checksums are unchanged.

## Stage E5.5 — fdaede17 (+ 3e1cb5e2)

- `SettlerRoads` (map road graph, per-cell road components), `LaneNetwork` (lanes, signature, round robin
  per garrison), `DungeonRooms` and `ResurfaceQueue` are World resources of their own, created at setup.
  They are reached through `settlerRoads(w)`, `laneNetwork(w)`, `dungeonRooms(w)` and `resurfaceQueue(w)`; the
  const overloads never create a resource. `Save.cpp` and `hashState` write the same fields in the same order,
  so there is no save version change.
- Declarations are conservative: every GameCore system that may write GameState may also write these
  resources, every reader may read them, and native `Match` access likewise.
- 3e1cb5e2 renames the road resource. It was first called `game::RoadNetwork`, which shadowed
  `roads::RoadNetwork` in `engine/game/Traffic.cpp` and broke the macOS build.

## Stage E5.6 — 397278f6

- `TriggerState` (trigger handler pool, script variables, message texts) is a World resource reached through
  `triggerState(w)`. The save stream keeps it at its former place in the GameState block, and the checksum
  hashes it in the former order.
- `scriptHud` takes the `TriggerState`. The client, editor, city net, view, Bunker Wars AI and tests read the
  resource directly.

## Stage Gate+ — 61a8391f

- `check_ecs.py` gains two hard rules. `captured_host`: a lambda given to
  `addSystem`/`insertSystem`/`wrapSystems` that captures `this`, `*this`, `[=]` or `[&]`. `gamestate_list`:
  a container of records among the fields of `struct GameState`.
- `ecs_strict_gate` covers the banned and the allowed forms. The architecture contract lists both bans.

## Evidence for 1dd6df20..3e1cb5e2 (Mac runner job 1797587107-ecs-s123b, macOS arm64, Release)

- The job built `aiverse_headless`, `aiverse_tests`, `aiverse_native_sources_check`, `aiverse_bunker_wars_tests`, `aiverse_spine_components_test` and
  the ECS, map, script, native, actor and voxel test targets at 3e1cb5e2: rc 0. It also built `aiverse_headless` at `main` 4f8862a3 as the
  baseline.
- `.github/scripts/headless-checksums.sh` over the template packages: 108 lines (36 games x seeds 1/3/7). Base and tip are
  identical.
- In-repo projects (demos, examples, games), seed 1 checksum plus a seed 7 restore verification (save at 20 s, 200 per-tick
  checks): base and tip are identical. 14 projects report `Restore OK (fresh serialized)`. Projects whose native modules are not
  compiled into the headless binary exit with 2 on both binaries; `lua_port_parity` covers those.
- CTest, 18 of 18 passed: `ecs_system_access_test`, `ecs_player_entities_test`, `ecs_derived`, `map_waves`, `map_regions`,
  `script_data`, `native_system`, `prompt_ecs`, `aiverse_tests` (114 s), `ecs_real_host_replay_test`, `lua_port_parity`,
  `ecs_only_engine`, `ecs_strict_gate`, `spine_components`, `actor_region_residency_test`, `bunker_wars_ai`, `actor`,
  `voxel_game`.
- On Linux (gcc 13, -j1), an earlier E3-tail variant with the same captures produced 48 headless runs identical to the
  `main` build (16 projects; seeds 1 and 3, plus a seed 7 restore). The Mac checksums of the shared projects match those
  Linux numbers.
- A first Mac job (1797586280-ecs-s123) at 61a8391f failed to compile: `game::RoadNetwork` was shadowing `roads::RoadNetwork`.
  3e1cb5e2 fixes it.
- Client, Studio and server targets were not configured (`AIVERSE_BUILD_CLIENT/STUDIO_HTML5/SERVER=OFF`). `apps/client`, `apps/editor`
  and `engine/net/city` edits (E5.6, Spine) still need the final run on `main`. Windows, Web, Android and iOS were not built.

## Evidence for 397278f6 + 852b86ab (E5.6; Mac runner job 1797592542-ecs-s56b)

- The first job at 397278f6 (1797589518-ecs-s56) failed to compile `aiverse_tests`. The trigger-state rewrite had cut test
  lines (a dangling `mod(*`, a dropped `CHECK(`). 852b86ab repairs them.
- At 852b86ab every target from the earlier job built (rc 0). The 108 template checksums are identical to `main` 4f8862a3, the
  in-repo project checksums are identical, and 14 projects report `Restore OK`. CTest passed 18 of 18, `aiverse_tests` included (160 s).

## Remaining object-model debt (inventory)

| Area | What | Where | Stage |
|---|---|---|---|
| Scene objects | The planet surface (`surface`, `authoredSurface`, `planetTerrainRevision`) is still a GameState field. It is a shared immutable `Surface`, not a record list, but it belongs in a resource of its own. About 110 references in libraries (World Processes declare `readResource<GameState>` for it), Studio, client and headless | `engine/game/GameState.h`, `engine/game/PlanetSurfaceState.h` | E5 |
| Presentation | Map lamps are a `std::vector<MapLight>` in `GameLights`; there is no point/spot `Light` component yet. Light baking and the editor's Lighting window read them | `engine/view/game/GameLights.h` | E5/E7 (6.2) |
| Host state | `GameCore::gameplayRun_`, the per-tick gameplay-scale flag, read by the wrapper through `hostOf`. Moving it needs a `Simulation` API that adds the wrapper's read to wrapped declarations | `engine/game/GameCore.h` | E3 |
| Systems | Systems holding mutable state in their captures: `cache=PowerCache{}` (CircuitEcs), `cache=SupportCache{}` (FractureEcs), `work=FlipWork{}` (LiquaInstall), `scratch` vectors (LiquaLatticeEcs) | libraries/include/aiverselib/world, engine/world, engine/fluid | E6 |
| Net | `net::city::Mirror` maps server ids to local entities (S4) | `engine/net/city/CityMirror.h` | E7 (7.3) |
| SDK | Hospital and Simulation SDKs are separate repositories, outside this tree | — | E9 |

## Next step

MAIN squashes this branch with the others and runs the single CI pass on `main`. That pass is the first build
of the client, Studio and server edits in this branch, and the first run on Windows, Web, Android and iOS.
The next ECS work on the branch is the planet surface resource, then map lamps as `Light` components.
