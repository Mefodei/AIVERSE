# AGENTS.md — mandatory AIVERSE agent entry point

**Using AIVERSE from another project, not changing the engine?** Start with [docs/agents/using-aiverse.md](docs/agents/using-aiverse.md); it says which of these rules apply to you.

Read this file completely before changing anything. The linked contracts are binding. Load the common contracts first and the relevant area contracts before touching their code. Do not treat a shorter entry point as a relaxation of any owner rule.

## Universal rules

- **Local path privacy, always.** Never disclose the user’s drive names, mount points, account names, absolute local paths or private directory structure in any output. This applies to replies, instructions, source, documentation, examples, commands shown to users, commits, PRs, issues, logs, test evidence, handoffs, screenshots, metadata, source maps, binaries, archives and published sites. Resolve paths privately at execution time. Use repository-relative paths, public URLs or unexpanded variables such as `$BUILD_ROOT` when communicating. This rule overrides conflicting examples anywhere in the repository.
- Before sharing, committing, pushing or publishing, inspect the diff, generated files and archive contents for private paths, including embedded strings and visual captures. Remove leaks at the source, regenerate and recheck affected output. Never quote a discovered private path, even when reporting an error.

- NO GENRE SPLIT — EVER. All capabilities are shared engine/library code; legacy modules are adapters only. Simulation state is ECS, with one authority, deterministic ticks and explicit dependencies. Every scene object is an Entity.
- **InputFlow is mandatory for all interactive engine, game, SDK, plugin, tool and Studio controls.** Use the canonical [InputFlow API](docs/enhanced-input.md) and [input skill](skills/ui/aiverse-input/SKILL.md) for all user-driven actions, including camera Pan/Orbit/Zoom/Fly, picking, gizmos and gestures. Platform/DOM events may only capture, normalize and forward input; never implement a second action resolver, hardcoded device-to-camera/gameplay dispatch or local binding system. Keep separate owner-scoped contexts for each viewport, gameplay and modal/UI capture; cancel on focus/capture loss, preserve rebinding and never feed raw input to authoritative ECS. Programmatic camera setters and ordinary widget/text editing are not physical action mappings. If the required shared API is missing, extend InputFlow/its host adapter first; do not bypass it. Review and migrate existing bypasses when touching their code; add regression evidence before acceptance.
- Reuse existing owners, libraries, skills and native APIs before implementing. Never introduce a competing solver or game-specific code into the engine.
- **ECS only — no objects, ever.** Every engine and game system is written for ECS: all state is data in components, all logic is in systems with explicit reads/writes. Never build game objects: no `GameObject`/`Actor`/`Unit` class hierarchies with virtual `Update`/`Tick`, no per-entity behaviour objects or scripts, no managers holding vectors of world objects beside the ECS world, no mirror objects of ECS state; an entity's kind is the set of components it has. Applies to engine, libraries, games, SDKs, plugins, mods and Lua. Existing object-style code is debt: do not extend or copy it; new work moves what it needs to components and systems. See [Architecture](docs/agents/contracts/architecture-common.md#ecs-only--no-object-model-ever-owner-rule-2026-12-14).
- **GPU twin for every computational algorithm.** Each new or moved computationally significant engine algorithm (spatial, navigation, physics, world simulation and similar bulk work) ships with a GPU twin (Vulkan / GLES / Metal from one shader body) checked against the CPU reference. Fixed point is optional: only projects in the deterministic numeric mode (lockstep MP, input replays/rollback, cross-machine checksums) use it, and there simulation results are compared bit for bit; in the float mode (default: single-player, authoritative-server MP) and for anything the simulation does not depend on (baked data, rendering, VFX) compare by a stated tolerance (max error / PSNR). Shared algorithms must not hard-wire fixed point. Port before rewriting; control, I/O and rare code are out of scope; any exemption is explicit with a `GPU-TWIN: exempt — <reason>` comment and its reason in the area doc. See [Architecture](docs/agents/contracts/architecture-common.md#gpu-twin-for-every-computational-algorithm-owner-rule-2026-12-12).
- **SIMD path for every computational CPU loop.** Hot CPU code (spatial, navigation, physics, grids and fields, world simulation, culling, mesh/texture processing and similar bulk per-element work) is written with a SIMD path and a scalar reference next to it, through the shared layer `engine/core/simd/Simd.h` (SSE2 everywhere on x86, AVX2 chosen at run time, NEON on arm64, WASM SIMD128 on the web, scalar fallback). Every backend returns the same bits as the scalar reference and the GPU twin's oracle: integer and fixed-point lanes freely; float only with the same IEEE operations in the same order and no FMA contraction (`AIVERSE_SIMD_STRICT_FP`), never fast-math, approximate reciprocals or reassociated reductions, so lockstep simulation never sees a different result. A parity test runs every compiled backend against the scalar path, and the change records before/after timings. Scalar-only hot code is debt: add the vector path when you touch it, or mark `SIMD: exempt — <reason>`. See [Architecture](docs/agents/contracts/architecture-common.md#simd-path-for-every-computational-cpu-loop-owner-rule-2026-12-16) and [docs/simd.md](docs/simd.md).
- **Prepare each release on a shared branch named exactly `X.Y.Z`** (for example `5.1.0`). Start work for that version in your own feature branch/worktree from the latest `origin/X.Y.Z` and target all its PRs and fixes at `X.Y.Z`. Only the MAIN integrator brings the verified version branch into `main`. See [Version branches](docs/agents/contracts/workflow-parallel.md#version-branches).
- Sync the target branch and preserve other agents' work. Never force-push or prune another worktree. Limit active capability areas to five. Finish or hand back an area before starting another.
- Squash each completed branch into its target as one commit including code, tests, docs and handoffs. Keep the branch's stage commits and handoff history intact; do not rewrite or force-push it. Never use a regular merge commit or fast-forward that brings the branch's individual commits into `main`.
- Before implementation update roadmap, feature delivery record and feature manifest. After every stage commit a separate handoff with exact SHA, paths, real test evidence and next step, including failed stages.
- Never claim unrun tests passed. Run the merged-tree Mac quick gate before main except for [documentation and site metadata only](docs/agents/contracts/build-testing.md#documentation-and-site-metadata-only). Build outputs and caches go to $BUILD_VOLUME; no silent fallback on Mac.
- For local verification, build the smallest targets that exercise the changed code, then run the relevant tests. Reuse a compatible build tree on the designated external drive so unchanged objects and libraries stay compiled. Follow the target-selection and cache rules in [Build and testing](docs/agents/contracts/build-testing.md); focused checks cannot replace a required Mac quick run.
- Default HTML5 builds to [fast startup](docs/agents/contracts/build-testing.md#html5-fast-startup). Verify the first interactive screen on a cold and a repeat visit.
- Every applicable feature exposes native API, skill, MCP and Studio, with appropriate persistence, tests and examples. Visible features require real captures and web demos subject to the publishing contract.
- **Merged to `main` — update the site.** The agent that squashes user-visible work (a feature, a noticeable fix, a roadmap item) into `main` adds or updates its devlog entry with frames, flips the roadmap items to `done`, regenerates `docs/devlog/live/` with `python3 tools/site/build.py feed`, then checks that the `Site` workflow published the pushed `main` (if that run failed: `python3 tools/site/build.py check` and `python3 tools/site/build.py publish` from clean `origin/main`). Purely internal changes (refactoring, tests, infrastructure, agent rules) need no site update. See [Release and site](docs/agents/contracts/release-site.md#ход-разработки-на-сайте--обязательная-запись-2026-11-21-указание-пользователя).
- Current release: 4.2.0 released; next 5.0.0. MAIN integrator owns release tags and publication.

## Contract routing

Read every row marked **always**, plus all relevant conditional rows (cross-subsystem tasks may need several). Original section numbering is preserved in extracted documents. Paths in those documents are relative to the repository root.

| Scope | Mandatory contract |
|---|---|
| Always: feature lifecycle | [Feature contract](docs/agents/feature-contract.md), [new-feature skill](skills/workflow/aiverse-new-feature/SKILL.md) |
| Always: architecture, naming, ECS, code, data | [Architecture](docs/agents/contracts/architecture-common.md) |
| Always: parallel ownership, handoff, Git | [Workflow](docs/agents/contracts/workflow-parallel.md) |
| Always: build, tests, packaging | [Build and testing](docs/agents/contracts/build-testing.md) |
| Always: release, roadmap, site, README | [Release and site](docs/agents/contracts/release-site.md) |
| Creating or updating engine plugins, including catalog packages | Follow [plugin branding](docs/plugins.md#writing-a-plugin) and the [brand guide](site/brand/AIVERSE-EN.pdf) (pp. 6–7) for logos, README headers and covers. Use the [SVG templates](site/brand/AIVERSE.zip) and check both themes. Create and maintain [plugin READMEs in all supported languages](docs/plugins.md#plugin-readme-languages) together in one commit. |
| New capability, library, meta or skill | [Reuse and skills](docs/agents/contracts/reuse-skills.md) |
| World, terrain, water, weather, physics | [World ownership](docs/agents/contracts/world-ownership.md) |
| Rendering, GPU, post-processing or VFX | [Render ownership](docs/agents/contracts/render-contract.md) |
| Editor or Studio UI | [Studio contract](docs/agents/contracts/studio-contract.md) |
| Editor or MCP operations | [MCP contract](docs/agents/contracts/mcp-contract.md), [MCP coverage](docs/agents/mcp-coverage.md) |

## Area rules — read the file for your area before changing it

Subsystem contracts and stage logs live next to the docs, not here. Before you touch an area, read its
file completely; it is as binding as this one. Add new stage notes to that file (or to your handoff), never
back into AGENTS.md: this file holds only rules that apply to every agent.

| Area | Mandatory file |
|---|---|
| lighting, GI, sky, fog, LENS | [docs/agents/lighting.md](docs/agents/lighting.md) — Lighting, dynamic GI, physical sky / local fog, LENS captured frames |
| particles, VFX emitters, fx graphs | [docs/agents/spectrafx.md](docs/agents/spectrafx.md) — SpectraFX universal VFX: status, APIs, stage log |
| GPU resources, textures, model upload/retirement, batching, geometry pool | [docs/agents/render-resources.md](docs/agents/render-resources.md) — Shared textures/streaming, render resource lifetime (Stages 99-108), CPU MDI and geometry pool (Stages 35-56) |
| virtualized geometry, LOD, GPU culling | [docs/agents/strata.md](docs/agents/strata.md) — STRATA virtualized geometry: stages 12-17.4, skill and MCP authoring |
| gameplay ECS packages, persistence, authority migration | [docs/agents/ecs.md](docs/agents/ecs.md) — ECS mechanics inventory, FPS ECS authority migration, ECS 2.0, native ECS state registration |
| Editor scene adapters, inspector (shared editor core; the ImGui editor was removed in 5.0) | [docs/agents/editor-unification.md](docs/agents/editor-unification.md) — Editor unification work (PR #7) |
| input actions, bindings | [docs/agents/inputflow.md](docs/agents/inputflow.md) — InputFlow (formerly Enhanced Input) staged handoff |
| water bodies, flow, buoyancy | [docs/agents/nereid.md](docs/agents/nereid.md) — NEREID water framework summary |
| weather, wind, fire, quake, nature fields | [docs/agents/physis.md](docs/agents/physis.md) — PHYSIS environmental ECS: diagnostics, stages 15-79, map authoring |
| build monitor, CI triage | [docs/agents/build-monitor.md](docs/agents/build-monitor.md) — Terminal build monitor, warnings/errors reporting |
| caves, subterranean SDF, Carve/Fill, cave navigation/streaming | [docs/agents/caverns.md](docs/agents/caverns.md) — Caverns owner rules, Stage 1–45 handoffs |
| terrain, foliage, shoreline, erosion, ecology | [docs/agents/terraweave.md](docs/agents/terraweave.md) — TerraWeave terrain/foliage/ecology stages 53-65, cosmetic rocks |
| animation, VIVID digital humans, View model lifetime, LOD retarget | [docs/agents/motionweave.md](docs/agents/motionweave.md) — MotionWeave / Universal View stages 117-161, VIVID digital humans, animation reporting rule |
| climbing, legged locomotion | [docs/agents/surface-locomotion.md](docs/agents/surface-locomotion.md) — Procedural climbing, spider gaits and surface locomotion |
| destruction, fracture, debris, breakables | [docs/agents/destruction.md](docs/agents/destruction.md) — SHATTER destruction owner: ownership, determinism, GPU twins, stage log |
| XR headsets and phone AR: OpenXR/WebXR input, XR rig, grab, teleport, in-world UI, ARKit/ARCore | [docs/agents/xr.md](docs/agents/xr.md) — XR and AR owner rules, GPU-twin exemptions, stage log (roadmap xr-ar) |
| volumetric liquids, particle fluids, lava, mud | [docs/agents/liqua.md](docs/agents/liqua.md) — LIQUA particle liquids: ownership, solver and GPU twin contract, stages |


## World Processes skill routing

For ECHO, FRACTURE, AETHER, MORPH, CROWD, IMPRINT, CIRCUIT, GRANULAR, EVOLVE or SOCIETY, read the matching `skills/world/aiverse-<mechanic>/SKILL.md`. For cross-system work also read `skills/world/aiverse-world-processes/SKILL.md`. These opt-in ECS capabilities are indexed in the generated `skills/catalog.json` through `tools/skills/catalog.py`; do not maintain a second index or invent a CMake target per skill. Respect existing subsystem ownership and verify the latest stage handoff before claiming acceptance. The experimental World Processes PR #112 remains draft.

For cross-subsystem work start with `skills/workflow/aiverse-orchestrator/SKILL.md` and search the catalog. For a new gameplay mechanic also load `skills/workflow/aiverse-new-mechanic/SKILL.md`. For all tasks read the latest applicable handoff.

## Mandatory feature delivery gate

Before implementing any new or expanded capability, read `docs/agents/feature-contract.md` and `skills/workflow/aiverse-new-feature/SKILL.md`. Create and maintain its feature manifest; the integrator checks it with `tools/agents/check_feature.py --ready` before main. Follow the area rules and the main gate defined above. Do not claim feature readiness from structural validation alone.

