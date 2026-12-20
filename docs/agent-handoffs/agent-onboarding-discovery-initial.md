# agent-onboarding-discovery — stage 1 handoff

Owner: agents. Branch `claude/project-thread-mm3bcr`. Roadmap `agents/agent-onboarding-discovery` (4.1.0).
Issues #483 (agents outside the engine repo), #482 (discoverability, effect reuse), #479 (close-up walls), #443 (search).

## Changes

- `docs/agents/using-aiverse.md`: entry for agents/people using AIVERSE from another project — first action without
  CLI/MCP/checkout (full pinned checkout, no sparse), consumer vs engine-change rules, intent search, an example routing
  of the factory request (RU/EN), renderer and build path, verification, what to keep between iterations.
- `docs/agents/templates/project-AGENTS.md`: project AGENTS.md template (engine location + pinned revision, no
  absolute paths, intent search before code).
- `tools/agents/consumer_check.py`: checks instruction files, SKILL.md completeness (sparse checkout), the catalog,
  pinned revision, sparse-checkout flag, toolchain (cmake, emcc + tested version, node / C++), each with a fix command.
- README (9 languages) and AGENTS.md link the entry near the top; README docs table row.
- `tools/skills/intents.json` + `catalog.py`: intent glossary (14 features, RU/EN stems); matching intents rank their
  owner skills first in `search`; new `intent` command; `--json` envelope; `check` validates intents (skills, docs).
- MCP (`apps/editor/core/PackageOps.cpp`): `skill_intent`, `skill_search` (via catalog.py) and `skill_read` (SKILL.md
  text by id, C++), so the Studio agent can reach the catalog.
- `skills/workflow/aiverse-orchestrator/SKILL.md`: intent first, search over all domains.
- `skills/visuals/aiverse-prisma/references/shadows-ao-webgl2.md` (linked from the PRISMA skill): sun shadows vs
  contact shadows vs SSAO, double application, inspection, effect minimum tiers, WebGL2 table.
- `docs/wall-authoring.md` (linked from building-gen and MACRO skills): layers, material bindings, normal vs MACRO vs
  geometry, worked examples for a brick pier with sill and corner and a partially collapsed wall.

## Evidence

- `python3 tests/skills/catalog_test.py`: passed, including the new intent block (14 RU/EN phrases reach their owner
  in the top 3, hyphenated words, 2-letter stems).
- `python3 tools/skills/catalog.py check`: 319 skills, 14 intents.
- Non-intent queries (`магазин чат`, `npc rumors trust`, `деформации пружина`, `boss phases`, `inventory grid`,
  `weekly leaderboard`): same top 3 as main.
- `python3 tools/agents/consumer_check.py --engine . --target web --rev HEAD`: all ok; on a non-engine folder it fails
  with the clone command.
- `python3 tools/readme/check.py`: 9 README files, 0 problems.
- Linux Release `aiversemcp` built from this tree; stdio JSON-RPC: `skill_intent "тени под предметами"` returns
  contact-shadows, `skill_search "golden hour"` ranks aiverse-physical-sky first, `skill_read aiverse-physical-sky`
  returns its SKILL.md, `skill_read nope` is an error (`isError`).

## Not done (next stages)

- #482: minimal WebAssembly starter (floor, mesh, sun, shadow, ECS camera, InputFlow movement) built in CI; compiled
  API snippets; browser verification report (renderer, active effects, fallback reasons, WebGL errors).
- #479: sample scene and reference captures for both wall examples.
- #484: edit loop (build/serve/watch, preserved pose), regression captures at named poses, asset safety, recipes.

## Short engine entry point

384f6c5e79854d6f6598734f98ef3f78c91ca774 reduced AGENTS.md from 1924
to 483 whitespace-delimited words. Kept the five mandatory workflow routes,
17 subsystem routes and both indexed headings. Removed stale release numbers
and duplicate explanations covered by the owner contracts. The privacy rule
applies to all output. docs/evidence/compact-agents-384f6c5e.json records
local link, routing, skill catalog and feature gate checks. Next verify the
combined Mac tree. No change to release acceptance or runtime behavior.
