# agent-51-fix: 5.1.0 branch CI repair

Date: 2026-12-18
Branch: `5.1.0` (worked in local branch `agent-51-fix`, pushed straight to `origin/5.1.0` by owner decision)
Base: `1abbc769` (STRATA compact mesh pages, #650)
Trigger: CI of PR #650 head `be6241d8eb` failed in jobs whose errors are in files #650 did not touch.

## Failures found and fixes

| CI job | Cause | Fix commit |
| --- | --- | --- |
| Linux x64 gcc, Linux x64 clang, Linux arm64 gcc | `tests/render/object_deformation.cpp`: `argc`/`argv` used only under `__APPLE__`, `-Werror=unused-parameter` | `adc98b37` |
| web, Android APK + emulator, Plugins (Android SDKs), Plugins (Steam, Linux) | `engine/game/disabled/Rts2DView.cpp` (stub compiled when the `2d-view` module is off) kept the old `addObject` signature; the declaration gained an override-mesh parameter | `8473b95b` |
| Windows MinGW (cross, Wine) | `apps/editor/core/AuthorityPools.h` `start()` parameters unused in the non-POSIX branch, `-Werror` | `56e2f157` |
| Windows MSVC CTest `compute_twin_catalog` | 19 files gained `GPU-TWIN: exempt` markers in 5.1.0 without catalog rows | `0f5248e0` |
| Windows MSVC CTest `speech_mcp`, `video_clip_ops` | cp1252 default write of Cyrillic text; 60 s MCP timeout for two software GL clip runs. Main already had the fixes; same lines brought over (plus main's UTF-8 stdin read in `fake_tts_provider.py` and `workspace_stdio.py`) | `5ec7fde6` |
| Windows MSVC CTest `online_mcp` | `json.load(open(game.json))`: cp1252 decode and a leaked handle (WinError 32 on cleanup) | `a7f5b2e1` |
| Windows MSVC CTest `online_backend` | SQLite handles left open (WinError 32 on `parties.sqlite`). All test databases now close through one `ExitStack`; main's bounded drain after HTTP 415 in `tools/online/server.py` and its `rejected_body_checks` brought over | `f28c2195` |
| Windows MSVC CTest `ecs_only_engine` | Two new per-entity maps keyed by packed entity ids in `engine/view` (`DeformationMesh.cpp`, `ObjectDeformationCache.h`). Main's `engine/core/SceneRows.h` brought over unchanged; mesh instances use `OrderedSceneRows` (same key order as the old `std::map`), the GPU stream cache uses pinned move-only `SceneRows` entries (the `&sprite` pointer handed to the 2D view stays stable) | `d27a3272` |
| Windows MSVC CTest `building_native_world_lockstep` | Not Windows-specific (reproduced on Linux). Since `d665fbac` a simulation bound to a `RollbackSession` stays a `LockstepPeer` after the session ends, so the example's offline replay after the session could not step. The example now predicts on an identical peer world restored from the same checkpoint | `48e22e0b` |

Main CI run 50210631616 (main `4f8862a3`): only Windows MSVC failed, and its CTest step passed; the failure is the packaged standalone player window check in `apps/studio-native/tests/windows_project_launch.ps1`. None of the 5.1.0 failures above occur on main.

## Local verification (Linux x64, gcc 13 / clang)

- `object_deformation.cpp`, `Rts2DView.cpp`: `-fsyntax-only` with CI warning flags, gcc and clang, `-Werror`: clean.
- `AuthorityPools.h`: reproduced the 7 MinGW errors with `g++ -U__linux__ -Werror`; clean after the fix. `apps/actor/server.cpp` (also has a non-POSIX branch new in 5.1.0) is clean the same way.
- `aiverse_object_deformation_tests` built (Release, `-O1`) and run: all 7 PASS lines, including Box3D mesh collision and the per-instance vertex stream retirement that use the new SceneRows storage.
- `aiverse_building_world_example`: default mode PASS, `--lockstep` failed before the fix with the same CI message, PASS after.
- 69 CTest entries that are Python scripts over the source tree: 64 pass, including `compute_twin_catalog` and `ecs_only_engine`; the other 5 need unbuilt binaries (`aiverse_headless`, `aiverse_graphcheck`).
- `online_backend_test.py`: `rejected_body_checks`, `config_checks` and `room_checks` run in process: pass. The full test needs the server binaries and was not run.
- Not run locally: `speech_mcp`, `video_clip_ops`, `online_mcp` (need `aiversemcp` and templates), any Windows, MinGW, Emscripten, Android NDK or Metal build. The Mac quick gate was not run.

## What only CI can confirm

- Windows MSVC: all 7 CTest failures, with real cp1252 defaults and Windows file locking.
- MinGW, Web (Emscripten), Android APK, Plugins (Android, Steam): the builds stopped at the first error, so later translation units were never compiled in CI and may hold more 5.1.0-only errors.
- Linux x64/arm64: CTest never ran on 5.1.0 because the build stopped; other runtime test failures may appear.

## Recommendation for the integrator

5.1.0 branched before main's ECS-zero work. Main has no ECS debt file at all; main's `tools/ecs/check_ecs.py` reports 142 files on the 5.1.0 tree (undeclared systems, `virtual` in simulation code, entity maps). 5.1.0 also lacks many main catalog rows and Windows fixes. Merge `origin/main` into 5.1.0 rather than porting fixes one at a time, expecting large conflicts in `engine/view/game/GameView*`, `engine/compute/ComputeTwinCatalog.h`, `tools/online/server.py`, `tests/online/online_backend_test.py` and the 5.1.0 replica code. `engine/core/SceneRows.h` here is byte-identical to main's.
