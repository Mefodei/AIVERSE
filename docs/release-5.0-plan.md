# AIVERSE 5.0.0 plan

5.0.0 is the major release that breaks compatibility once so later minor versions do not have to:
**strict ECS across the engine and a stable public API**. It carries almost no new features; those go to 4.2.x and 5.1.
Roadmap items carry `target: "5.0.0"` in `docs/devlog/systems.json`.

## Themes

| # | Theme | Roadmap items |
|---|---|---|
| 1 | Strict ECS, stages E1-E9 of the ECS audit; `tools/ecs/ecs_debt.json` removed at the end (hard ban) | `ecs/ecs-only-migration` |
| 2 | Native and Lua API v2 on components (public API 5.0, native binary ABI 3, rebuild modules built for ABI 1 or 2) | `ecs/native-lua-api-v2` |
| 3 | One API version for native ABI, Lua, MCP and Studio plugins; deprecation policy (breaks only in majors) | `build/api-version-policy` |
| 4 | Project format 5, `aiversebuild migrate` + Studio wizard; 4.x saves (v17) and replays v2 are refused, not converted | `build/project-migrate-5` |
| 5 | Remove legacy: A/B flags (not the `legacy-models` build module: `AIVERSE_LEGACY_MODELS` stays, it keeps old importers out of games that do not need them, user decision 2026-12-15), non-InputFlow fallbacks in `apps/client`, old aliases (`aiverse_fps`, royale, `topDown`, old input contexts), `engine/experiments` | `build/legacy-removal-5` |
| 6 | Engine tier inversions to zero (`tools/layers/engine_tiers.json`) | `build/engine-layers-clean` |
| 7 | Split Renderer3D together with E7 (presentation on ECS) | `render/renderer3d-split` |
| 8 | GPU twins for algorithms moved in E3-E7; WebGPU joins the twin backend family | `render/gpu-twins-webgpu` |
| 9 | HTML5 Studio only: remove the ImGui editor `apps/editor` once `studio-only-editor` is complete | `studio/imgui-editor-removal` |

## Stages

1. P0 (after the 4.2.0 tag): `release/4.2` branch for 4.2.x fixes, `main` becomes 5.0; breaking-change list, deprecation policy, `migrate` skeleton, project format version.
2. P1: E1-E3 (player entities, stores to components, GameCore split), new save format.
3. P2: E4 API v2; examples and `games/*` converted.
4. P3: E5-E7, presentation world decision, Renderer3D split, GPU twins.
5. P4: E8-E9 (AI players, SDKs), legacy removal, ECS and layer hard bans.
6. P5: package migration, full platform gate, migration guide, tag v5.0.0.

Out of scope: a save converter, migrating external games pinned with `engine-lock.json`, AIVERSE-paid servers.

## Branch model and 4.2 leftovers (2026-12-15)

v4.2.0 is tagged (5d29655ded). There is no `release/4.2` branch yet: if a 4.2.1 is needed, it is cut from the
`v4.2.0` tag then. `main` is 5.0. The 4.2.0 items that only waited for devices or platform runs (`xr-ar` headset,
`video-mocap` live camera, `reel-video-playback` / `reel-clip-recording` on Android and Windows,
`gaussian-splat-scenes` G6-G8, `terrain-season-cover` Mac capture, `webgpu-tools-relative-dir`) now carry
`target: "5.0.0"`; they do not hold the 5.0.0 tag.

## What holds the 5.0.0 tag

Items 1-9 of the themes table, saves v17 / replays v2 refused with a readable error, packages and SDKs
(AIVERSE-PACKAGES, Hospital, Simulation, Human Creator) migrated, the 4.x -> 5.0 migration guide (ru + en)
with the breaking-change list, and the full platform gate. PULSE and LIQUA items with target 5.0.0 may move
to 5.1 if they are not ready.

Owners: the ECS migration thread owns E1-E9, `native-lua-api-v2`, `renderer3d-split` (with E7) and the save
version; the release thread owns `api-version-policy`, `project-migrate-5`, `legacy-removal-5` and
`engine-layers-clean`.

## Additional 5.0.0 roadmap work (2026-12-16)

- Difficulty presets and player adaptation (`gameplay/difficulty-profiles`). Ten template curves, eight adaptive modes, ten profile probes, mirrored GameCore trials with optional hero levels from project XP rules and a plan fitted across cohorts. Add allowlisted parameter search, composite player power and the level heatmap with paired progression checks.
- Campaign balancing and forecasting in 5.0. Read operator-selected server snapshots bound to the project and plan. Compare aggregate first-attempt losses with targets and review A/B plans with rollback (`gameplay/difficulty-telemetry`). Forecast completion, retries, duration and resource pressure by stage from explicit assumptions or observed rates (`gameplay/difficulty-campaign-forecast`).
- Studio difficulty curve editor (`gameplay/difficulty-curve-editor`). Draw a loss-rate curve or set per-level bounds and review measured results before adopting a preset sequence.
- MARKUP causal chains (`markup/markup-causal-chains`). Trace the selected change to its originating events and commands with evidence for each link.
- PULSE quality selection (`agents/pulse-autotune-lod-textures`). Include geometry LOD and textures within frame-time and memory budgets, with matched visual comparisons.

## Moved to 5.1 (owner decision 2026-12-18)

- The rest of E5: the planet surface (`surface`, `authoredSurface`, `planetTerrainRevision` in GameState, bound to
  `grid.surf`/`hash.surf`) and map lights as a `Light` component (today a vector in `GameLights`). Roadmap item
  `ecs-planet-surface-lights`, target 5.1.0. The ECS checks already ban new host captures and new record lists in
  GameState, so 5.0.0 ships without them.
- Apple FLiTo image-to-3D (owner decision 2026-12-18): roadmap item `flito-image-to-3d`, target 5.1.0. One-step
  image to 3D Gaussians and meshes (huggingface.co/apple/FLiTo, code github.com/apple-aiml-research/ml-flito).
  Before shipping: check the apple-amlr checkpoint license for commercial use, and do not bundle the demo's
  non-commercial background remover (BRIA RMBG-2.0).
- VIVID character editor after Humanoit (owner decision 2026-12-19): roadmap item `vivid-humanoit`, target 5.1.0.
  Take generation, sculpting, hair grooming, pattern clothing, texturing and export completely from
  github.com/azakhary/humanoit (MIT code; third-party components and assets keep their own terms in its LICENSES.md,
  check each before reuse). Port onto the existing VIVID owners and Human Creator, ECS and InputFlow; no Three.js
  runtime inside the engine.
