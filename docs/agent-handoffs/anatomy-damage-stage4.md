# Handoff: anatomy-damage — Stage 4 (Interactive 3D SPAS-12 FPS Demo on VIVID + InputFlow)

- **Branch:** `feature/anatomy-damage-dec05`
- **Code Commit SHA:** `fc8f7172a`
- **Owner / Area:** Gameplay Mechanics Library (`anatomy-damage`) + Opt-in Demo (`demos/anatomy-fps-spas/`)

## What was implemented

1. **Interactive 3D SPAS-12 Anatomy Dismemberment FPS Demo (`demos/anatomy-fps-spas/`):**
   - `demos/anatomy-fps-spas/SpasInputController.h` — canonical `InputFlow` + `InputFlowAdapter` controller with isolated `fps.spas.system` (`Esc`) and `fps.spas.gameplay` (`WASD`, mouse look, `LMB` buckshot, `RMB` slug, `R` reload, `Tab` SoF/FLESH switch, `F5` respawn) contexts, plus focus-loss and UI pointer-capture cancellation (zero raw OS/platform input dispatch).
   - `demos/anatomy-fps-spas/VividEnemyActor.h` — wraps AIVERSE's native 3D VIVID human figure (`vivid::generateHumanFigure` + `vivid::humanWalkPreviewClip` + `Renderer3D::drawModel` overrides) driven by `AIVERSE::lib_anatomy_damage`. Hides severed VIVID joint subtrees, applies FLESH and bone trauma materials per exposed layer, renders stump caps, and spawns 3D flying severed limbs/gibs and blood bursts.
   - `demos/anatomy-fps-spas/SpasWeaponView.h` — procedural 3D first-person SPAS-12 shotgun viewmodel with vented heatshield, recoil kick, pump/reload animation, 8-shell magazine, and muzzle flash.
   - `demos/anatomy-fps-spas/main.cpp` — shooting-range arena with 5 VIVID enemies, LMB 9-pellet buckshot + close-range blast gib shockwave, RMB penetrating slug, ImGui reticle & live telemetry HUD (profile mode, shell count, per-enemy Active/Crawling/Dead state and locomotion/grip capability percentages), GPU idle sync before wave/profile reset, and `--smoke` automated verification flag.
   - `demos/anatomy-fps-spas/README.md` — build and control instructions using `$BUILD_ROOT` and repository-relative paths only.
2. **Opt-in CMake target (`CMakeLists.txt`):**
   - Added `option(AIVERSE_BUILD_ANATOMY_FPS_DEMO ... OFF)` and executable target `aiverse_demo_anatomy_fps_spas` linking `aiverse_runtime`, `AIVERSE::vivid_human`, `AIVERSE::InputFlow`, `AIVERSE::lib_anatomy_damage`, and `aiverse_zstd_dec` (no embedded absolute source path defines).

## Real Verification Evidence (Windows x64 MSVC 19.51)

- Configure & build in external `$BUILD_ROOT/root-msvc`:
  ```powershell
  cmake -B $BUILD_ROOT/root-msvc -DAIVERSE_BUILD_ANATOMY_FPS_DEMO=ON
  cmake --build $BUILD_ROOT/root-msvc --config Release --target aiverse_demo_anatomy_fps_spas --parallel 8
  ```
  Result: **PASS** — `aiverse_demo_anatomy_fps_spas.exe` compiled and linked with 0 errors and 0 warnings in `demos/anatomy-fps-spas/*`.
- End-to-end GPU + VIVID + InputFlow + AnatomyDamage smoke run:
  ```powershell
  $BUILD_ROOT/root-msvc/Release/aiverse_demo_anatomy_fps_spas.exe --smoke --presets examples/libraries/mechanics/anatomy
  ```
  Result: **PASS** (exit code `0`):
  `[anatomy-fps-spas] smoke PASS: enemies=5 hits=5 severCount=1 fragments=0 particles=84`
  (Verified real Vulkan GPU init, 5 VIVID 3D figures generated/uploaded, frame-2 aimed SPAS-12 slug headshot dismemberment `severCount=1`, frame-3 FLESH mode switch + buckshot hit spawning 84 blood particles, and clean resource shutdown.)

## Known Platform / Gate Status

- **Mac merged-tree quick gate / GCC / Clang / ASan / UBSan:** `NOT RUN` (Windows-only workstation).

## Next Step

1. Update `docs/features/anatomy-damage.json` with complete `changed_paths`, skill integration, and clean-checkout `evidence.py` logs.
2. Run dedicated QA Spec Verification, Archon Code Style Review, and Senior Architect Contract Audit subagents; fix any findings and re-verify.
3. Launch `aiverse_demo_anatomy_fps_spas.exe` live for interactive evaluation and run the C# Developer Theory & Code Walkthrough mentor subagent.
