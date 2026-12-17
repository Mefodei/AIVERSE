# Release 5.0.0 · presentation ECS for effects and client collectors

Branch `codex/ecs-fx-client-strict`, roadmap `ecs-only-migration`.
Base c177411a5c, planning ba85519a82. Merge 6e9f3c250c includes the View
dependency cbae2f8399 (code e8efeab40b). Apply View first and take the
delta from cbae2f8399 to this branch if View is already integrated.
Tested code c70a40bd1d05d94d51bdc5e25375ea3fed2a3a3c.

- engine/core/SceneRows.h shares the existing View ECS join with engine/fx.
  Optional full-width source/slot pairs retain sorted iteration and generations.
  engine/view/SceneHistory.h and docs/agents/ecs.md describe the same
  render.scene_history control-path exemption. The first catalog check flagged
  a duplicated exemption marker after extraction. The existing catalog owner
  now documents the shared join at its include. No catalog or audit changes.
- engine/fx and engine/view/game/GameFx.cpp use presentation components for
  FX lifetimes. Scheduler and live parameters are data. Dedicated emitters
  own device resources outside ECS, referenced by lease. Collision callbacks
  and renderer slots retain bounded host lifetimes. No archive changes.
- apps/client/ClientFx.cpp removes the redundant packed selector cache.
  Script emitters use rows. ClientVideo.cpp uses generation-checked scratch.
  ClientFxEvents.h, NoticeEvents.h and both SpectraFX collectors declare
  ordered presentation.collect effects. Only entity FX reads game::Unit.
  Other collectors consume the simulation event stream only.
- tools/ecs/ecs_debt.json compared against cbae2f8399. Corrected initial
  estimate of 15 maps to 16. All 16 entity_map and 5 undeclared_system
  findings in these two directories are gone. All other entries identical.
  269 to 248 globally. Keep independent decreases on integration.
  docs/agents/ecs-only-audit.md keeps the broader 6.3 question open.

## Verification

docs/evidence/ecs-fx-client.json and its log record ten serial executions
on the code SHA. Apple Clang x86_64 C++20 with cached libraries and local
Simulation, ParticleSystem and cue scheduler objects. Focused output 39460 KiB.

- tests/spectrafx_contract_test.cpp checks five real registrations with
  Simulation access audit, mirrored events, expired owners, compound keys
  and collision provider limits. tests/spectrafx_entity_effects_test.cpp
  exercises overlapping generations, swap removal and reset.
- spectrafx_retirement_test (fake device, 1024 frames, 2049 retires,
  zero live and zero errors), vfx_ecs_presentation_test, vfx_gpu_backend_test,
  vfx_cue_scheduler_test and tests/livepatch/effect_patch.cpp passed.
- Small drivers called sparseLifetime from tests/game/scene_history.cpp,
  mixedPresentationContracts from tests/spectrafx_functional_mixed_presentation_test.h,
  and checkViewCollectors plus checkAppearanceHistory from tests/deferred_loading.cpp.
  Standalone linking of scene_history initially failed without the application
  harness. Only the named functions were run for these three drivers.
- Syntax-only checks passed for ClientFx.cpp, ClientVideo.cpp, GameFx.cpp,
  SpectraGpuPoolWorld.cpp and tests/spectrafx_compile_smoke.cpp.
  ECS, compute catalog (243), layer and genre checks passed.

Next step for integration is a rebuild of affected consumers and merged Mac
quick gate. No full build, physical device, CI or publication in this stage.
