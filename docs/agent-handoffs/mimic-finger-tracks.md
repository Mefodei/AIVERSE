# MIMIC finger tracks, 2026-12-19

MotionWeave, A3, video-mocap. Local review branch feature/aiv20261219_mocap_fingers.
Base dd994f3cd2b8b9bdf48829e5821663d29a3d6c42. Scope is the existing WholeBody capture path.
Keep the body solver and the shared finger solver. Preserve per-side observations across
save, reopen and processing. Verify that changing only finger tips changes only finger
curves. Existing projects and captures without hand observations keep body-only results.

## Windows verification

Tested commit `598f451a782aed409fe4f2c8a6aaea637624dd05` against base
`dd994f3cd2b8b9bdf48829e5821663d29a3d6c42`.

- `engine/animation/capture/{CaptureSkeleton,LandmarkJson,LiveCapture}.h` store
  two 21-point observations per sample alongside the existing 26 joints.
  The optional extension keeps the observation space through body lifting.
- `engine/animation/capture/{PoseSolver,FingerSolver}.h` apply the existing finger
  solver after solving the body, using the same binding and sample indices.
  `apps/editor/core/MocapOps.cpp` routes import, estimation, readback and solve.
- `CMakeLists.txt` registers `tests/animation/video_mocap_hands.py`.
  `tests/animation/video_mocap_{estimate.cpp,ops.py}` cover a generated ONNX
  estimator, a generated video and a file replay through the camera interface.
- The guide is in `docs/video-mocap.md` and the workflow in
  `skills/gameplay/aiverse-motionweave/SKILL.md`. The roadmap and feature record
  remain in progress in `docs/devlog/systems.json` and `docs/features/video-mocap.json`.

A control run on the earlier body-only MCP produced identical clips for two takes
with different distal hand points. An intermediate build failed the new collapsed
segment case. The final implementation skips the affected side when a segment
has no usable direction. The opposite side still animates.

Built the Release targets for Windows x64 with LLVM-MinGW. With the test targets,
`aiversemcp`, `aiverse_modeling_cli`, `aiverse_video_core_test` and `aiverse_studio`
built, run `ctest --test-dir <build> -R "^animation_video_mocap_" --output-on-failure`.
The [record](../evidence/mimic-fingers-windows-1219.json) and
[log](../evidence/mimic-fingers-windows-1219.log.txt) cover all nine passing tests.
The MCP registry audit found all declared operations. The layer, area registry and
strict skill checks passed.

For the live Studio check, start a disposable project and authenticate MCP with
the editor. Confirm `studio_history_capabilities`, then use `rig()`, `capture(0)`
and `capture(.65)` from the new test. Import both documents, request
`includeHands` on frame 2, compare dry runs, commit the curled take at model
revision 1 and read it with `animation_get`. Observed both hands, exactly 30
different finger rotations, no other channel differences, revision 2 and a
readback matching the preview. No project assets are required.

| Subsystem | Status | Remaining work |
| --- | --- | --- |
| Capture, persistence, solve and MCP | Implemented in source, tested on Windows | Review optional v1 fields and the default for rigs with fingers |
| Studio connection | Tested on Windows with generated data | Inspect real takes in the viewport |
| Camera and 2D finger quality | Partial, file replay only | Check a physical device, occlusion, confidence dropouts and depth ambiguity |
| Grasp constraints and collision handling | Not implemented | Evaluate separately with labelled contact poses |
| Cross-platform release checks | Not tested for this change | Run the Mac quick suite, merged-tree checks and GPU parity before sign-off |
