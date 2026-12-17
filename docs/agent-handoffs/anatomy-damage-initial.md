# anatomy-damage — Stage 0 initial handoff

- **Owner:** gameplay (`AIVERSE::lib_anatomy_damage`)
- **Branch:** `feature/anatomy-damage-dec05` (branched from `main` at `7a3c5ac2f`)
- **Scope:** Layered data-driven anatomical damage, fractures, cascading limb dismemberment, overkill gibbing, capability loss, `CombatShape` hit-zone geometry (ray penetration, radial blast, cut-angle check), `wounds-disease` bridge, `heal`/`repair`/`reattach`, optional ECS adapter, agent skill `aiverse-anatomy-damage`, 3 JSON presets (`humanoid_sof`, `humanoid_flesh`, `combat_mech`), headless `AnatomyExample`, and opt-in interactive 3D SPAS-12 FPS demo on the native VIVID character foundation (`vivid::generateHumanFigure`) + `InputFlow`.
- **Architecture & Style:** Follows Archon patterns (`engine/systems/archon/`): small, human-readable classes, Strategy/Policy interfaces, Pipeline passes, Context, and Builder. Deterministic Q47.16 `Fixed` + integer simulation; no genre split; single-owner boundaries preserved (`HitPointsComponent`, `WoundsDisease`, `CombatActions`, `VIVID`, `InputFlow` remain authoritative in their own domains).
- **Save Record Kinds:** Reserve `136..143` in `docs/mechanics-packages.md`.
- **Changed paths (Stage 0):**
  - `docs/devlog/systems.json`
  - `docs/agents/feature-policy.json`
  - `docs/features/anatomy-damage.json`
  - `docs/agent-handoffs/anatomy-damage-initial.md`
- **Tests:** NOT RUN (Stage 0 setup only; manifest structural check executed).
- **Next step:** Stage 1 — implement `libraries/include/aiverselib/mechanics/anatomy/` core headers, JSON presets, `AnatomyExample.cpp`, and `tests/libraries/anatomy_tests.cpp`, build and test on Windows MSVC in `$BUILD_ROOT`.

### Integration with main 25a0faacfc, 2026-12-16

Sync c240e125f3d5debe06d90214a6145b65aaebff4c preserves both sets of
roadmap records in `docs/devlog/systems.json` and regenerates the feed.
Site validation passed with 298 entries. No new runtime changes during
conflict resolution. At 0b2935a45d the [Windows job](https://github.com/chromealex/AIVERSE/actions/runs/49802419507/job/153437786612)
passed the previously failing serial benchmark. Four unrelated tests
failed, tracked in #622. The combined partial audit passed, strict
audit reported 50 diagnostics including stale reports and outstanding
platform and publication work. Recheck those before Mac acceptance.
