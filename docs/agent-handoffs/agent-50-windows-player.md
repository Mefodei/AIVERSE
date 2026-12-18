# Windows packaged standalone player check (agent-50-windows-player)

Roadmap item ci-windows-5, manifest docs/features/ci-windows-5.json. Branch agent-50-windows-player from main 4f8862a3. Local commits only: per the owner rule of December 18, this branch is not pushed and triggers no CI. MAIN integrates it, and CI runs once on main after all fixes.

## December 18. Root cause of "The packaged standalone player did not open a window"

Failed job: Windows MSVC 154853962925 in run 50210631616 on main 4f8862a3. The job passed all 1035 CTest cases and the startup state test. The packaged Studio showed project 'Watchtower orders' and expanded and restored the Scene dock. apps/studio-native/tests/windows_project_launch.ps1 line 95 then threw after its full 20 second wait. The log shows no player diagnostics.

Cause, from the code and the job log. It is a harness fixture error, not a player window bug.

- stage_windows_launch.ps1 copied demos/order-upgrade. Its rules.json declares the native module `courtyard` (demos/order-upgrade/native/CourtyardRules.cpp).
- Compiled native modules come only from `<content>/native` of the build's content directory (engine/game/native/Build.cmake). The CI build uses the skirmish template. The job log builds no `aiverse_native_<id>` target. CourtyardRules.cpp is compiled only into the lua_port_parity test and the compile-only source check. So the packaged AiverseStudio.exe and AiverseGame.exe have no `courtyard`.
- The Standalone player button calls `studio.standalonePlay`. StudioHost.cpp calls `studioGameLaunch`, which throws "This Studio build lacks project native module: courtyard" (StudioGameLaunch.h) before `launchGamePlayer` and CreateProcessW. The Game panel shows this in its alert. No AiverseGame.exe child ever exists, so the CIM query never matched.
- This is the correct product behavior: the packaged player would also lack the module. The standalone check had not run before, because earlier main runs stopped at the dock or at the build.

## Stage 02627cfb

Paths:
- apps/studio-native/tests/stage_windows_launch.ps1: the launch fixture is now demos/construction-preview. It is self-contained, has no native modules and has no `format` field. It is still format 4, so migration review, Later, the game.json digest, the dock and the player checks all run as before. demos/client-command-controls was rejected because its game.json references an image outside the project folder.
- apps/studio-native/tests/windows_project_launch.ps1:
  - `Get-RequiredNativeModules` fails fast when a fixture needs a native module.
  - `Test-StandalonePlayer` keeps the process handle and stops waiting when the player exits.
  - `Get-StandaloneFailure` names the failed stage: Studio did not start the player (with the Game panel error text found by UI Automation), the player exited with its code, or it ran without a window.
  - The pass condition is unchanged: an AiverseGame.exe child of Studio, at the staged path, with the expected --project and a main window.
- apps/studio-native/tests/windows_project_launch_test.ps1:
  - It loads the three functions from the script AST.
  - It checks that order-upgrade reports `courtyard`.
  - It checks that the fixture copied by the stage script needs no native module and has no format field.
  - It checks the three failure messages. This test runs first in stage_windows_launch.ps1.

Verification in this stage:
- Python checks of the same data passed. The stage script fixture regex matches demos/construction-preview. Its rules.json has no nativeModules and its game.json has no format. order-upgrade's nativeModules ids are ['courtyard'].
- Static review against tests/studio_plugins/project_compatibility.py found no conflict. The later stage steps use valid argument combinations. windows_batch_one/two/three/camera.py exist. road_race and topdown_arena are installed in the failed job.
- Not run: pwsh is not installed in this container and is not in its package sources. Downloading it needs the user's approval. windows_project_launch_test.ps1 has not been executed after this change. Its syntax was only reviewed by hand.
- Not run: no Windows build, no UI Automation run, no CI (owner rule). The Mac quick gate cannot run on this Linux container.

## Only the next main CI run can verify

- Studio opens demos/construction-preview, shows migration review with Later, and exposes the Scene dock. The startup logic is the same, but this fixture has not run on hosted Windows.
- The Standalone player opens an AiverseGame window from the staged package with software GL (Mesa opengl32.dll beside it, GALLIUM_DRIVER=llvmpipe). AiverseGame uses GL unless AIVERSE_GFX or the project's game.json graphics asks for Vulkan. construction-preview sets neither.
- None of the remaining stage steps has run on a hosted Windows main build so far: the WebView2 acceptance cases, the three panel batches, the physical camera batch, Vulkan Play and FX. Earlier main runs failed at the build, the dock or this check.

Next step: MAIN squashes this branch with the other 5.0.0 fixes and runs main CI once. If the player check fails again, the exception now says whether Studio refused the launch (and why), the player exited (with its code), or no window appeared.
