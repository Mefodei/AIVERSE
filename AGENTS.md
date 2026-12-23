# AIVERSE

Using the engine externally? Start [here](docs/agents/using-aiverse.md).

**Privacy overrides examples.** Never expose local paths, drives, mounts, accounts or private layouts anywhere. Use repo paths, URLs or unexpanded variables. Before sharing, committing or publishing, scan diffs, captures, generated files, binaries and archives including metadata. Fix at source, regenerate and recheck. Never quote leaks.

Before edits read this file, then the binding [feature contract](docs/agents/feature-contract.md), [workflow skill](skills/workflow/aiverse-new-feature/SKILL.md), [architecture](docs/agents/contracts/architecture-common.md), [Git](docs/agents/contracts/workflow-parallel.md), [build](docs/agents/contracts/build-testing.md), [release](docs/agents/contracts/release-site.md), applicable rules below and latest handoff. Cross-system work starts with `skills/workflow/aiverse-orchestrator/SKILL.md` and catalog search.

- Own branch/worktree from synced target. Branch from `origin/X.Y.Z` for releases and target `X.Y.Z`. Only MAIN integrates versions, tags and publishes releases. Preserve others’ work, never force-push or prune others’ trees. Finish or hand back work before exceeding five active areas.
- Reuse shared owners. No genre splits or parallel solvers. ECS only, one authority, explicit dependencies, deterministic ticks. Every scene object is an entity. Follow architecture for GPU twins, SIMD, parity, benchmarks and exemptions.
- All physical controls use [InputFlow](docs/enhanced-input.md) and its [skill](skills/ui/aiverse-input/SKILL.md). Hosts only forward normalized input. Extend shared APIs first, migrate touched bypasses and regression-test.

## Area rules — read the file for your area before changing it

Read all matching contracts in full. Keep stage notes in area docs or handoffs.

- [New capabilities, libraries, meta, skills](docs/agents/contracts/reuse-skills.md) · [World/physics](docs/agents/contracts/world-ownership.md) · [Render/GPU/VFX](docs/agents/contracts/render-contract.md) · [Studio/editor UI](docs/agents/contracts/studio-contract.md) · Editor/MCP [operations](docs/agents/contracts/mcp-contract.md) and [coverage](docs/agents/mcp-coverage.md).
- Plugins including catalog packages require [branding](docs/plugins.md#writing-a-plugin), [guide pp. 6–7](site/brand/AIVERSE-EN.pdf), [templates](site/brand/AIVERSE.zip), both themes and [all README languages together](docs/plugins.md#plugin-readme-languages).

Under `docs/agents/` read each matching `<name>.md`:

- GI/sky/fog/LENS → lighting · particles/FX graphs → spectrafx · textures/uploads/batching/pools → render-resources · virtual geometry/LOD/culling → strata
- gameplay/persistence/authority → ecs · scene adapters/inspector → editor-unification · bindings → inputflow · CI → build-monitor
- water → nereid · weather/fire/quake → physis · caves/SDF → caverns · terrain/foliage/shore/ecology → terraweave · fluids → liqua
- animation/VIVID/View → motionweave · climbing/legs → surface-locomotion · fracture/debris → destruction · XR/AR → xr

New mechanics require `skills/workflow/aiverse-new-mechanic/SKILL.md`. World Processes (ECHO, FRACTURE, AETHER, MORPH, CROWD, IMPRINT, CIRCUIT, GRANULAR, EVOLVE, SOCIETY) use `skills/world/aiverse-<mechanic>/SKILL.md`, plus `aiverse-world-processes` across systems. Use generated `skills/catalog.json` only. Generate via `tools/skills/catalog.py`. No per-skill CMake targets. Keep PR #112 draft.

## Mandatory feature delivery gate

1. Before implementation update roadmap, delivery record and manifest. Cover applicable native API, skill, MCP, Studio, persistence, examples, tests, real frames and web demos. Demos are 3D scenes drawn by the engine’s renderer. Never write page WebGL/Canvas viewers or 2D schematics.
2. Reuse compatible builds on `$BUILD_VOLUME` on Mac. No fallback. Build smallest relevant targets and test. HTML5 defaults to fast startup. Check first interaction cold and warm.
3. Commit a separate handoff after each stage including failures, SHA, paths, actual results and next step. Never claim unrun checks.
4. Before main require `tools/agents/check_feature.py --ready` and merged-tree Mac quick per [exceptions](docs/agents/contracts/build-testing.md#documentation-and-site-metadata-only). Squash once per branch including handoffs. Preserve source history.
5. For visible main changes update devlog with frames, mark delivered roadmap items done, run `python3 tools/site/build.py feed`, verify Site publication and follow release recovery on failure.
