# AIVERSE mandatory architecture-common rules

Extracted verbatim from the previous root AGENTS.md; original section numbering and repository-root-relative paths remain intentional. Follow cross-references via the root routing table. These rules are binding, not optional guidance.

## NO GENRE SPLIT — EVER (owner rule, 2026-11-21, highest priority for every agent)

**Features are never divided, gated or duplicated by genre.** AIVERSE has no "RTS features", "FPS features",
"racing features" or "city-game features": every mechanic, system, view feature, editor tool, asset pipeline and
data block must be usable by any project, whatever its genre or legacy module.

- Never add genre-named modes, flags or branches: no `actor.mode "race"`, no `isFps()` / `isRts()` gates, no
  `if (module == "rts")`, no "only in the top-down host". A project enables capabilities by data (components,
  systems, rules/map blocks), not by picking a genre.
- Never implement the same capability twice for two modules, and never limit new work to the one module that
  happens to have a prerequisite today. If what you need lives only inside `modules/rts`, `modules/fps` or another
  legacy module (examples already extracted: spline roads `engine/roads`, vehicles `engine/vehicles` with thin host
  world queries `RtsDriving` / `FpsVehicles`), the task **includes extracting it** into shared `engine/` / `libraries/` code
  with a thin adapter in each legacy module — not building around the split.
- `modules/rts` / `modules/fps` are legacy hosts. New code goes to shared engine/library systems; legacy modules
  only get adapters. Their names stay for compatibility (see "Engine naming").
- Templates may showcase a genre; the code under them must not know which genre it serves.
- Plans, skills, docs and status files describe capabilities, not genre silos. If a plan or a skill says "in the
  X module only" or "for genre Y", stop and redesign it as a shared capability before writing code. When you find
  an existing genre split, record it in your handoff as debt to remove, do not extend it.
- **Everything runs on ECS (owner rule, 2026-11-21).** Simulation state of every project is entities and components
  in the shared ECS world - no parallel object models such as `fps::Actor`, `Projectile`, `Loot`, `Vehicle` vectors
  or per-genre stores. `Rts*` and `Fps*` code is shared engine code that any project uses; it gets capability names as
  it moves out of `modules/`. Old paths are deleted when replaced: no compatibility mirrors, dual "legacy / ECS"
  modes or authority switches are kept (old saves and replays may break; record the break in the handoff and update
  checksum baselines on purpose). Only templates are per genre; every skill and library works with any project.
- Recipe: `skills/workflow/aiverse-shared-capability/SKILL.md` (move without compatibility headers, data blocks,
  adapters, checksum A/B). Examples: races (`docs/races.md`), spline roads (`engine/roads`), `mechanics/VehicleDrive.h`.

## GPU twin for every computational algorithm (owner rule, 2026-12-12)

**Every computationally significant algorithm in the engine ships with a GPU twin.** This covers new algorithms and
algorithms moved into `engine/` / `libraries/` from legacy modules, games or other repositories: spatial structures
and queries, navigation and pathfinding, physics, world simulations (terrain, water, weather, fields, crowds) and any
other bulk per-element computation.

- **Port first, then twin.** The reuse rule still comes first: search for an existing implementation and move it
  with bit-identical results instead of rewriting it. The moved CPU code stays the reference; the GPU twin is added
  next to it, not instead of it.
- **One shader body, every GPU backend.** The twin runs on Vulkan, OpenGL ES and Metal from one shader source,
  through the existing RHI and compute paths (no private GPU owner, pool or dispatcher).
- **Fixed point is optional: it belongs to the deterministic numeric mode only** (owner rule, 2026-12-12). A project
  runs its simulation in one of two numeric modes:
  - **deterministic** (fixed point, Q47.16 `Fixed`, integer math, fixed iteration order and tie breaks): only for
    projects that need identical results on every machine and build: lockstep multiplayer, rollback netcode that
    exchanges inputs, input-only replays and checksums shared between machines, server re-simulation of a client's
    input to verify a result, and seed-only procedural content or saves that re-run simulation on another device;
  - **float** (native floating point): the default for everything else, including single-player games and
    multiplayer with an authoritative server (clients predict and are corrected; nothing needs bit identity).
  Shared engine algorithms must not hard-wire fixed point: new and moved simulation code is written against the
  engine's simulation scalar so that it runs in both modes. Until the numeric-mode switch lands, existing `Fixed` code
  is the deterministic mode; do not add new hard-wired `Fixed` to shared algorithms where the scalar can be used,
  and do not mass-convert existing areas outside the staged migration plan.
- **Twin check per mode.** In the deterministic mode a result that feeds simulation state is compared CPU vs GPU bit
  for bit ("close enough" is a failure), using the fixed-point shader helpers (`engine/spatial/GpuFixedPoint.h`). In
  the float mode the same twin is compared by a stated tolerance (maximum absolute / relative error), with the
  threshold written in the fixture and the area doc. A simulation algorithm ships fixtures for both modes once the
  switch exists.
- **No fixed point where the simulation does not depend on it.** Baked data, rendering, visual effects and other
  presentation-only results stay in float in every mode: do not convert them to fixed point. Their GPU twin is compared
  with the CPU reference by a stated tolerance (maximum absolute / relative error, or PSNR for images). If such a
  result later starts to feed simulation state, it follows the per-mode rule above.
- **Register the fixture** in the per-backend GPU test targets of the owning library (pattern: `aiverse_nav_gpu_vulkan`,
  `aiverse_nav_gpu_gles`, `aiverse_nav_gpu_metal`; `aiverse_spatium_gpu_vulkan`). Record which backends really ran
  in the handoff; an unrun backend is NOT RUN, never PASS.
- **Document the twin.** The owning area doc lists each algorithm with its CPU header and its GPU twin header
  (model: the algorithm table in `docs/nav.md`). A missing twin is shown as `-` with its reason.
- **Out of scope:** control flow, orchestration, input/output, parsing, serialization, editor/tool code and code that
  runs rarely or on tiny inputs (setup, one-off bakes), where a GPU dispatch cannot pay off.
- **Exceptions are explicit.** If a twin makes no sense or cannot be made deterministic (inherently sequential
  algorithm, data-dependent recursion, float behaviour that cannot be pinned down), say so on purpose: put a
  `GPU-TWIN: exempt — <reason>` comment next to the CPU entry point and repeat the reason in the area doc table and
  the handoff. No silent omissions; "later" is not a reason, open debt is recorded as debt in the handoff.
- The feature manifest's `performance` and `platforms` evidence for such a feature names the parity fixture and the
  backends it ran on, or the documented exemption.

## SIMD path for every computational CPU loop (owner rule, 2026-12-16)

**Computational CPU code is written with SIMD.** The owner's words: "agents use SIMD everywhere". Hand-written
assembly is not used; vector intrinsics through one shared layer are. This covers new code and code you touch in
spatial structures and queries, navigation, physics, grids and fields, world simulation, visibility and culling,
mesh, texture and audio processing, and any other bulk per-element loop. It sits next to the GPU twin rule: the GPU
twin moves large batches to the GPU, the SIMD path makes the CPU reference and the CPU fallback fast.

- **One shared layer.** Include `engine/core/simd/Simd.h` (foundation tier, usable from `engine/` and
  `libraries/`). It detects SSE2 (x86 baseline), AVX2 (compiled with a per-function target attribute and chosen at run
  time from CPU and OS support, never assumed), NEON (AArch64 baseline: Apple silicon, Android arm64-v8a) and WASM
  SIMD128 (web builds pass `-msimd128`, option `AIVERSE_WEB_SIMD`). Kernels take a `SimdBackend` argument with `Auto`
  as the default and resolve it with `simdResolve`; `AIVERSE_SIMD=scalar|sse2|avx2|neon|wasm128` caps the choice for a
  whole process (A/B timing, bisecting). Do not add another detection header or a private dispatcher; do not raise the
  x86 baseline with `-mavx`/`-march` (players' CPUs differ).
- **Scalar reference stays.** Every vector path has a scalar path next to it that defines the result (usually the code
  that was there before). The Scalar backend and the tails/borders of a vector loop run it.
- **Same bits on every backend.** The result of every backend equals the scalar reference bit for bit, and therefore
  the GPU twin's oracle:
  - integer and fixed-point kernels: any lane order is fine; keep the scalar wrap, truncation-toward-zero and
    saturation rules exactly (for example sign-magnitude shifts instead of arithmetic shifts for division);
  - float kernels: the same IEEE operations in the same order per lane; put `AIVERSE_SIMD_STRICT_FP` at the start of
    the scalar reference body and of every vector body and `AIVERSE_SIMD_NO_CONTRACT` before them, so no compiler
    fuses `a*b+c` into an FMA in one path and not in the other; never `-ffast-math`, approximate `rcp`/`rsqrt`,
    reassociated horizontal sums or a different reduction order;
  - lockstep simulation (deterministic numeric mode) gets integer/fixed-point SIMD freely and float SIMD only when it
    is bit-identical by construction as above. A float kernel that cannot be made identical stays presentation-only.
- **Prove it.** A parity test runs every compiled backend (`Scalar`, `Sse2`, `Avx2`, `Neon`, `Wasm128`) against the
  scalar reference on random and edge-case input (NaN, infinities, signed zero, extreme values, sizes below and around
  the lane width) and is registered in CTest (pattern: `tests/simd/`). Record which backends really ran: NEON on a Mac
  or under `qemu-aarch64`, WASM SIMD128 under node; an unrun backend is NOT RUN. The handoff and the area doc state
  before/after timings from `aiverse_simd_bench` or the area bench (same workload, median of runs, machine named).
- **Use it where it pays.** Vectorize loops whose per-element work is independent or row/column separable. Control
  flow, orchestration, I/O, parsing and rarely run code are out of scope. A hot loop that cannot be vectorized
  (sequential dependence, data-dependent recursion, scattered memory) carries a `SIMD: exempt — <reason>` comment at
  the entry point and the reason in the area doc; "later" is not a reason.
- **Existing scalar hot code is debt.** Do not copy scalar-only patterns into new code. When you touch a hot loop,
  add its vector path with a parity test, or record why not. The kernel table in `docs/simd.md` lists what is
  vectorized, its parity test and the measured speedup.

## ECS only — no object model, ever (owner rule, 2026-12-14)

**Every engine and game system is written for ECS: data lives in components, logic lives in systems. AIVERSE never
builds game objects.** This applies to all new work in `engine/`, `libraries/`, `modules/`, `games/*/native`, SDKs,
plugins, mods, Lua and every other place where world, scene or gameplay state is created or changed.

- **Components are plain data.** A component is a struct of values: no virtual methods, no behaviour, no `update()`,
  no owning pointers or references to other entities (link with generation-safe `Entity` handles), no hidden caches
  that outlive a tick. Small pure helpers that only read the component's own fields (validation, packing) are allowed.
- **Systems hold the logic.** A system iterates a query of components with explicit reads/writes, resources and a
  tick stage. A capability is a set of components plus the systems that process them; an entity takes part by having
  the components, never by being of a class.
- **Forbidden, without exception:** `GameObject` / `Actor` / `Unit` / `Pawn` / `Character` class hierarchies with
  virtual `Update` / `Tick`; per-entity behaviour objects or scripts in the MonoBehaviour style; a manager that owns a
  `std::vector<Thing>` (or map, list, pool) of world objects next to the ECS world; mirrors or "shadow" objects that
  copy ECS state for another subsystem to own; inheritance or `dynamic_cast` to tell one kind of entity from another
  (kind = which components it has). Composition of components replaces every such design.
- **Scripts and data follow the same rule.** Lua, visual graphs, mods and Studio tools read and write components
  through systems and command buffers; they do not keep their own object per entity.
- **Not world objects** (and therefore allowed as ordinary C++ types): math and value types, containers, the ECS
  itself, engine services and backends (RHI, file I/O, network transport, audio device, asset loaders), editor UI
  widgets and tool code. They must not own world or gameplay state: such state is a component, and systems reach a
  service through an ECS resource. GPU resources and presentation-only data stay out of authoritative simulation,
  as the entity rule below says, but are still attached to entities through components.
- **Existing code is not refactored for this rule alone.** Legacy object-style code (`GameCore` fields, `fps::Actor`,
  per-module vectors) is debt: do not extend it, do not copy its pattern, and when new work needs it, move the part you
  need to components and systems (see "Everything runs on ECS" above and the universal ECS mechanic contract below).
- **Review gate.** A design, plan, skill or patch that introduces an object model for world or gameplay state is
  rejected and redone as components and systems before any code lands. If a shared ECS API you need is missing,
  extend the ECS first; never work around it with objects.
- **Declared access and the debt guard (2026-12-14).** Register every new system with a `SystemAccess`
  declaration (`engine/sim/SystemAccess.h`): `sim.addSystem(SystemAccess::named("x").read<A>().write<B>()
  .writeResource<R>().stage("..."), fn)`. `Simulation::setAccessAudit(true)` (tests, Studio profiler) reports every
  component or resource a declared system changes without declaring it. CTest `ecs_only_engine`
  (`tools/ecs/check_ecs.py`) rejects undeclared systems, objects in components, per-entity stores
  and maps, virtual methods in simulation code, system callables that capture `this` or everything by
  default (reach a host's services through its registration, e.g. `hostOf(sim)`), and containers of records
  in `GameState` (lists of map or scene objects go on entities or into resources of their own). There is no
  debt allowance.
  Use `--report` for totals. Audit and migration stages E0-E9:
  `docs/agents/ecs-only-audit.md`.

## Все объекты сцены — Entity (обязательное правило, 2026-11-20)

Любой объект сцены/мира должен быть entity с устойчивой идентичностью и
компонентами. Это относится в том числе к источникам света, камерам, мешам,
коллайдерам, точкам появления, VFX, звуковым источникам и триггерам. Нельзя
создавать отдельную модель объектов для каждого типа или жанра.

- Hierarchy, Inspector, выбор во viewport, transform, Undo/Redo и сохранение
  должны обращаться к одной entity и её компонентам.
- Свет — компонент entity; панель Lighting является представлением/редактором
  этих же данных, а не владельцем отдельного списка независимых объектов.
- При миграции старых форматов разрешены совместимые адаптеры с явно указанным
  каноническим владельцем; запрещены две независимо изменяемые копии состояния.
  Не объявлять миграцию завершённой, пока старые объекты лишь отображаются как
  строки Hierarchy без единой идентичности, компонентов и операций.
- Presentation-компоненты и GPU-ресурсы не переносить в авторитетную
  детерминированную симуляцию; сохранять существующие ECS-контракты проекта.
- Общее окружение/настройки сцены и определения ресурсов сами по себе не являются
  размещёнными объектами. Любой их экземпляр в мире подчиняется правилу entity.

## AIVERSE View — canonical scene for EVERY genre (2026-11-18)

The canonical engine View is `aiverse::View` from
`engine/view/View.h` and CMake `AIVERSE::View`. Never include
RTS/FPS/game/editor modules in `engine/view`. The dependency
direction is always host adapter -> View -> Renderer/MotionWeave.

`game::GameView` is **legacy compatibility only** for historical
terrain, fog, roads, unit state and specialized effects; don't
add new general render/animation logic there. Move reusable
algorithms and scene packets into View, keeping game rules
and decision-making inside their owning adapters.

Generic scene packets are `view::Object` (model/material/
transform/optional Graph), `view::MeshObject` (mesh/transform/
color/flags), and common presentation ECS records. Existing
host adapters may migrate incrementally but must NOT evaluate
or draw a source twice.

Read `docs/view.md` and `skills/gameplay/aiverse-view/SKILL.md`.
Every bounded implementation must be followed by its own
committed agent handoff. User deferred actual tests: mark
NOT RUN until executed.

## Mandatory universal ECS mechanic contract (2026-11-18)

**Games are compositions of components and systems, NOT fixed RTS/FPS feature silos.**
This section supersedes older genre-specific implementation instructions elsewhere in
this file or in skills. Every new or refactored gameplay mechanic MUST have:

1. **ECS components** holding all mutable authoritative state: e.g. `ProjectileFlight`,
   `DamagePayload`, `WeaponState`, `Inventory`, `VehicleMotion`, `Team`.
   Use generation-safe Entity links, Fixed/integer values and explicit versioned
   configuration. Do not hide gameplay state in global variables, module objects,
   ephemeral mirrors or untracked vectors.
2. **Reusable ECS systems** implementing one feature or stage, with explicit
   `reads`, `writes`, resource/structural dependencies and a deterministic tick
   stage. A system consumes the components it needs; no requirement that the
   hosting game is RTS, FPS, racing, RPG or another predefined genre.
3. **Pure/shared algorithms or policies** when possible, located in
   `libraries/include/aiverselib/` (or shared `engine/` when engine-owned).
   Genre-specific modules only map input/config/presentation and assemble
   shared systems. Never duplicate the same core algorithm in RTS and FPS.
4. **Composable execution**: systems opt in per project through data/config,
   run with deterministic ordering and explicit barriers, and interoperate
   through components, events and deferred command buffers. A single Entity
   may use any combination of shooting, inventory, driving, crafting, AI,
   abilities and other mechanics. Missing components mean a system skips
   that Entity; no hard-coded genre switch or mutually exclusive feature list.
5. **Gameplay determinism and rollback**: all state that affects outcome is
   hashed/serialized/snapshotted, input is a validated Command, RNG is injected
   from Simulation and consumed in canonical order, structural changes are
   deferred, and cross-worker writes are protected. No presentation floats
   in authoritative logic.
6. **Native-project usability**: a standalone game's C++ source must be able
   to include, configure and register the components and systems through public
   AIVERSE targets, without editing the engine or depending on `GameCore&`
   / `fps::Module`. Optional adapters for legacy modules are allowed, but the
   reusable mechanic itself must have no such dependency.
7. **Cross-genre proof**: before calling a mechanic reusable, compile and
   exercise it in at least TWO independent module hosts (e.g. shooter and
   strategy), plus a combined-mechanics scenario. Validate checksum parity,
   save/load, rollback, component lifecycle and permissions; add CTest/CI.
   No green tests => mark unverified, do not claim production-ready.
8. **Documentation on every feature change**: update the feature skill,
   `docs/ecs-mechanic-composition.md`, the relevant API guide and the current
   branch's agent handoff after EACH implementation commit. The handoff must
   distinguish implemented code from native test results.

**Projectile example:** RTS turret, FPS rifle, missile launcher and RPG spell
must all use shared flight/trajectory/collision/impact policies driven by
`ProjectileFlight` / `ProjectileState` / `Target` / `DamagePayload`
components. Separate launch, motion/homing, collision, damage, effects and
despawn systems; adapt genre-specific rules at the edges. Reuse existing
`engine/sim/ProjectileData.h` and `engine/mechanics/Weapons.h` as a base,
not duplicate trajectory physics inside each genre module. Parameterize bullet,
shell and rocket behavior rather than branching on the genre name.

**Migration rule:** legacy `GameCore` or `fps::Module` methods are not
considered universal simply because both run on an ECS World. Extract common
mechanic state + behavior into reusable ECS units, keep old public/save/network
contracts through thin adapters until parity tests pass, then remove duplicated
implementations. See `docs/ecs-mechanic-composition.md` and
`skills/workflow/aiverse-new-mechanic/SKILL.md`.

## 1. What this is

AIVERSE is a from-scratch C++20 game engine with RTS and FPS modules. The RTS module covers
real-time strategy games (Warcraft, StarCraft, Red Alert, Dune II,
Total Annihilation, Age of Empires, Company of Heroes, They Are Billions, Northgard, Mushroom
Wars, lane battlers, ...). Targets: Windows, macOS, iOS, Android, HTML5. No third-party engine.

**The engine is a fixed library of mechanics; games are data.** A game is a project folder
anywhere on disk (`<project>/`, created in the editor from a template package of the catalog) with `game.json`, `rules.json`, `maps/*.json`, `ui/`, `models/`, ... Agents that
build *games* (through the editor or the MCP server) never touch engine code. Agents that work on
the *engine* add mechanics generically — never a special case for one game.

## Engine naming (all agents)

- Product name: **AIVERSE**. Use this name in UI, documentation, logs and agent responses.
- Shared C++ namespace: `aiverse`; CMake project/exports: `AIVERSE` / `AIVERSE::`.
- Common targets, macros and environment variables use `aiverse_` / `AIVERSE_`.
- Apps: `AiverseStudio` (HTML5 Studio), `AiverseGame`; tools: `aiversebuild`, `aiversemcp`.
- RTS is a genre, not the engine name: keep `modules/rts`, `GameCore`, `RtsData`,
  `Rts*` gameplay types and JSON `module: "rts"`. FPS remains `modules/fps`.
- Keep existing project/save/pack formats, published URLs and compatibility fields stable.
  Binary magic values and the release-index `rtsmcp` key are intentional legacy names. Project files are
  `<Title>.aiverse`; the legacy `<Title>.rtsproj` is still read, rewritten in place and never renamed.
- See `docs/aiverse-migration.md` for native project and build configuration migration.

## 2. Layout

| Path | What | Notes |
|---|---|---|
| `engine/core` | Fixed (Q47.16), Random (PCG32), Hash (FNV-1a), ECS (sparse sets) | sim-safe primitives |
| `engine/data` | JSON reader (comments allowed, numbers parsed as Fixed) | no floats in parsing |
| `engine/sim` | Simulation (lockstep tick, commands, events, checksums), Replay | deterministic |
| `engine/nav` | genre-independent navigation mesh: walkability source -> rectangles + portals, A* + funnel, tile refresh (docs/nav.md) | deterministic; no genre types |
| `engine/gfx` | RHI `Gfx.h`; backends `gl/` (GLES3, WebGL2, GL 3.3), `metal/` and `vulkan/` (Windows, Linux, Android on request; the GLSL compiled to SPIR-V, docs/vulkan.md) | never call GL/Metal/Vulkan outside |
| `engine/fx` | particles: effect data (`FxEffect`), `ParticleSystem` (CPU sim, RHI draw, quality tiers), own GLSL + MSL shaders; textures via `render::TextureCache` (docs/particles.md) | float OK, presentation only |
| `engine/render` | Renderer3D (forward, shadows, PCF tiers), shaders (GLSL + MSL in `Shaders.h`, `ModelShaders.h`), models (glTF/OBJ, `Model.h`), animation (`Animation.h`), ImGui layer, camera math | float OK; format: docs/models.md |
| `engine/platform` | Cocoa, UIKit, Android NativeActivity, Emscripten, Win32, X11 | `Platform.h` is the only API |
| `engine/services`, `plugins/` | store / ads / analytics / privacy APIs over native plugins (Java, Obj-C, JS, C++); ready plugins: App Store, Google Play, RuStore, Yandex Games, Steam, Yandex Ads, AdMob, AppLovin MAX, ironSource LevelPlay, GameAnalytics, Facebook, AppMetrica, ATT; a build carries only the plugins the game selects (CI: check-plugin-isolation.py) | docs/plugins.md |
| `engine/assets` | fonts, default assets copied into every build | data only (no code: it is bundled) |
| `tools/pkg` | package catalog client `aiverse_pkg.py`: search / add / install / verify optional content from AIVERSE-PACKAGES into projects (`game.json` "packages" + `aiverse.lock`); `engine/pack/Packages.h` finds cached packages for host tools | docs/packages.md, skill `aiverse-packages` |
| `engine/atlas` | texture atlas manifest + `.rtex` pages, `TextureLibrary` (path -> texture + uv + trim) | packer in `tools/atlas` (host only) |
| `engine/pack` | resource packs `.rpak`: reader (`Pack`), writer (`PackWriter`, host tools only) | zstd, reproducible output |
| `modules/rts` | generic RTS gameplay: data model (`RtsData`), map/pathfinding (`RtsMap`), module (`GameCore*.cpp`, `RtsEconomy`, `RtsUnits`, `RtsCombat`, `RtsWorld`, `RtsTriggers`), AI (`ComputerPlayer`) | deterministic |
| `modules/rts/view` | presentation of the sim (shapes, terrain, fog, overlays) | float OK, read-only on sim |
| `apps/client` | the game executable | |
| `apps/editor` | editor: dockable windows (Scene, Game + device simulator, Hierarchy, Inspector, Tools, Project, Rules, Statistics, Agent, Console); `core/` = Workspace/MapDoc shared with the MCP server | new windows: docs/editor-windows.md |
| `tools/mcp` | `aiversemcp`: MCP server (stdio) for agents; forwards to the running editor | game data only, never engine code |
| `apps/headless` | bot matches, replays, CI | |
| `apps/modelview` | model viewer and type gallery (`--game`) through the real view | models agent |
| `tools/aiversebuild` | packager: macOS .app, iOS Xcode project, Android Gradle project, web, Windows | ships content as `content.rpak` |
| `tools/assetpipe` | build / list / verify / extract / diff `.rpak`, import foreign archives (`--json` for MCP) | |
| `tools/unpackers` | unpacker plugins for foreign archive formats (zip, tar, dmg, Warcraft WAR, Westwood PAK, Z PAC/RSC) | protocol: `tools/unpackers/PROTOCOL.md`; host tools only |
| `tools/importers` | importers of old games into game folders (`dune2/import.py` → 2D game: tiles + sprites), Westwood codecs | Python stdlib; output is external data |
| `$AIVERSE_TEMPLATES_DIR/*` | sample games: official template packages of AIVERSE-PACKAGES, installed by `tools/pkg/fetch_templates.py` (not in this repository) | data only |
| `tools/wizard/kit` | runtime kit of the game wizard (Lua + RmlUi) | data only |
| `tools/templates` | generators of sample-game content (maps, branding); they edit the installed packages | host only |
| `tests/tests.cpp` | unit + mechanics + determinism tests | must stay green |
| `third_party/` | vendored libraries with licenses | MIT/BSD/zlib/OFL/CC0/CC-BY only; glslang (BSD with Apache-2.0 files and the Bison exception) allowed by the owner for the Vulkan backend |

## 3. Non-negotiable rules

**Determinism (simulation = `engine/core`, `engine/sim`, `modules/rts` except `view/`):** these rules bind the
deterministic numeric mode (lockstep, input replays, checksums); fixed point itself is optional per project, see the
GPU twin rule above. Ordering, RNG, command and hashing rules below apply in every mode.
- In the deterministic mode no `float`/`double` in simulation state or logic: use `Fixed`, integer math, `fxSqrt`.
- Randomness only via `sim.rng()`; never `rand()`, time, addresses, thread ids, `std::hash`, unordered containers iteration.
- Iterate in deterministic order (ECS order, sorted vectors, `std::map`). Tie-break by entity index.
- Never add/remove components or create entities inside `world.each<...>()` — collect, then apply after the loop. Destroy with `destroyLater`.
- Everything that influences outcomes must be hashed in `GameCore::hashState`.
- Input reaches the sim only as `Command`s; invalid commands are ignored silently (never assert/crash).
- Presentation reads sim state and `SimEvent`s; it never writes into the sim.
- After touching the sim run the determinism tests and a headless bot match on every sample game.

**Rendering/platform:**
- Before shader or Shader Graph work, read [the agent guide](docs/shader-graph-agents.md)
  and follow its validation, preview and application workflow.
- All GPU work through `gfx::Device` (RHI). Every shader exists in GLSL *and* MSL in the same change.
  Vulkan compiles the same GLSL: uniforms only in blocks `U<slot>`, samplers `tex<slot>` (docs/vulkan.md).
- Must run on weak Android GPUs: every expensive feature has a quality tier (`ShadowQuality`, etc.).
- Content files are read via `platform::readContentFile` (works on Android assets, web preload, packs).
- No threads in code that runs on the web build unless guarded.

**Editor windows:** see `docs/editor-windows.md` (one class per file in `apps/editor/windows/`, `AIVERSE_EDITOR_WINDOW`).

**Data model:**
- New mechanics = new optional JSON blocks on types/rules/maps, parsed in `GameData.cpp`, with
  readable errors (`type 'x': unknown resource 'y'`). Old game files must keep loading.
- When a fixed block can't express something, extend the trigger system (`RtsTriggers`) instead
  of special-casing a game.
- **Keep a game's rules.json small** (games, importers, the wizard, MCP agents; docs/game-format.md
  § Splitting rules.json). One file holding the whole game grows to hundreds of KB that nobody (and no
  agent context) can read:
  - split by topic with `"include"` (`rules/units.json`, `rules/abilities.json`, `rules/ai.json`, ...);
    a collection may span files (half the types in one, half in another), each key / id lives in one file;
  - shared values go into an `"abstract": true` base and entries `"extends"` it, instead of copying
    the same health / move / cost / effects block into every type or ability;
  - `levels` hold only what changes per level (they merge into the base entry); never a full copy;
  - importer provenance (source paths, client ids) goes into the game's sidecar files, not into rules;
  - don't write values equal to the engine defaults.
  Readers of rules go through `readComposedJson` / `composeJson` (`engine/data/JsonCompose.h`), never
  `Json::parseFile(rules.json)`; data hashes use `hashGameData`. The editor saves each entry back to
  the file it came from.

**Games stay out of the engine repo (owner's rule, all agents):**
- A concrete game project (a port, a commercial game, the owner's or a user's project) is never
  committed here: not as a game folder, not as data dumps in `tests/`, `tools/` or `docs/`.
  Even the engine's own sample games are template packages in AIVERSE-PACKAGES (see §4 for how
  tests get them); only small test fixtures live in `tests/` (e.g. `tests/checksums/games`). A game lives in its own folder with its
  own git repository outside the engine checkout (the owner's projects: on the external drive,
  e.g. `$BUILD_VOLUME/<Project>/games/<game>`); scratch and test games go next to it, not here.
- Game-specific code lives only in the game project: C++ in `<project>/native/` as native modules
  (`docs/native-modules.md`, `aiverse_native_module`, rules.json `nativeModules`,
  `aiverse_native_use_meta` for a meta backend), platform SDKs as plugins (`docs/plugins.md`).
  This covers bots / AI ports, backend and meta adapters, server stats, importers and converters
  of that game's assets, its skills / modes / map actors, HUD and tutorial glue, input schemes,
  its docs and its tests.
- The engine gets only generic, game-agnostic mechanics and extension points. If the native
  module API lacks a hook, add a small generic one (documented in `docs/native-modules.md`, with a
  synthetic test) and implement the game part in the project. No game names in engine
  identifiers, file names, JSON keys, CMake targets, docs or AGENTS.md rows.
- The engine must build and pass every test without any external game. A test that needs a real
  game takes its folder from an environment / CMake variable and skips when it is absent;
  per-game checksum baselines live in the game's folder, not in `tests/checksums/baseline.txt`.
- Importers and tools never write into the installed template packages by default: the game folder is an explicit
  argument.
- Branches and worktrees of game work are not created in the engine repository. Keep them in the
  project's own repository (it may fetch the engine's `main` as a remote); only generic engine
  changes come back to the engine, through the integrator.
- Found game-specific code already in the engine? Move it out to the project (see commit
  "Move the Drone Fall backend adapter out of the engine") instead of extending it.

**Licenses/assets:** only vendor code/assets with permissive licenses and keep their license files.
Original assets of commercial games are never committed; importers read them from the user's own
copy and builds mark them external.

**Heavy content lives in the package catalog, not here (owner's rule, 2026-11-22).** Material and
texture libraries, their bake sources, project templates, model / sound / effect packs go to
[AIVERSE-PACKAGES](https://github.com/chromealex/AIVERSE-PACKAGES) by pull request (owner approves), in
`<category>/<id>/` (templates, materials, textures, models, audio, vfx, ui, scripts, plugins, tools).
Projects install them with `tools/pkg/aiverse_pkg.py add <id> --project P`; tools read bake inputs with
`aiverse_pkg.package_dir('<id>')`; a skill that needs one lists it in its frontmatter
`packages: a, b`. The engine keeps only minimal defaults (fonts, UI, the checkerboard terrain).
See docs/packages.md and skills/workflow/aiverse-packages.

**Model packs: every texture once.** A pack of models (`.glb`) that share materials must not embed the
same images in every file: a 4-texture path kit became 1.4 GB (31 files x 42 MB of identical PNGs, 6 MB of
geometry) and the client no longer fitted in memory. Before a pack goes into a game folder:
- textures are external shared files next to the models (`tex/<hash>.png`, glTF `images[].uri`), one copy
  per distinct image — `tools/citygen/make_city.py: copy_model(src, dst)` does this for any `.glb`;
- texture size fits the game's zoom (tiling surfaces of a top-down game: 512 px; say so when you keep more);
- the pack's install / build script does it itself, so a rebuild does not bring the copies back;
- check the result: `du -sh` of the installed folder against the distinct-texture size, and state both in
  the pack's README. A pack whose size is mostly repeated images is not finished.

## 6. Code style

- C++20, no exceptions in per-frame/per-tick paths (loaders may throw `std::runtime_error` with
  readable messages), no RTTI-heavy designs, no global singletons beyond platform state.
- Concise code; comments explain *why*, not what. Keep files focused (< ~1000 lines).
- Names: `camelCase` functions/variables, `PascalCase` types, `kConstant`, members `name_`.
- User-facing strings go through `i18n::Localization::tr()` with keys in `engine/assets/lang/en.json`
  and `ru.json` (see `engine/i18n/README.md`); never concatenate sentences. Code, comments, logs in English.

## Mandatory interactive input ownership

All engine, editor, game, SDK and plugin interaction (including Pan, Orbit, Zoom, Fly, picking, gizmos and gestures) must route physical controls through the canonical InputFlow action/context pipeline. DOM/native hosts are device adapters only; semantic actions drive camera/tool controllers and validated commands drive simulation. Do not duplicate mappings or trigger evaluation, or bypass InputFlow with raw event-to-camera/gameplay calls. Each preview/gameplay owner has isolated input state; UI/modal capture and focus loss cancel the relevant controls. Preserve rebinding. Programmatic camera APIs and ordinary widget/text editing are distinct from physical action resolution. Extend the shared engine API if a consumer lacks access. See `skills/ui/aiverse-input/SKILL.md` and `docs/enhanced-input.md`.
