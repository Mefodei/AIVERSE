# Difficulty curve editor verification for 5.0

Branch codex/50-world-processes-planet-perf advanced to 916f0a4f8a709392cf7fe2cefed1b0fe0e56fd9a. Native Mac sources match the read-only eeff66fedca2fd179990a94db143e2b19449a345 build. The delta contains documents, Studio web and the Python Studio compatibility test. This stage added reports and changed only their manifest references and notes. No runtime, test or build system changes.

## Reproduction and coverage

Each stem refers to docs/evidence with .json and .log.txt siblings. Run the recorded argv in order with the matching native build in B, isolated output directory in T, prepared T/tmp and T/collab-check, TMPDIR set to T/tmp and the skirmish template installed. Temporary test and build outputs used 140128 KiB.

| Report | Tested commit | Evidence commit |
| --- | --- | --- |
| tuning-main-mac-645 | 916f0a4f8a709392cf7fe2cefed1b0fe0e56fd9a | 0bfb27d20cd931bee04a86ad276c9c687d88a78b |
| tuning-pulse-mac-645 | 0bfb27d20cd931bee04a86ad276c9c687d88a78b | 5c20a06610e85b10f73be68a59e1d04f218a557e |
| tuning-ctest-mac-645 | 5c20a06610e85b10f73be68a59e1d04f218a557e | 5b92a4a0dadc0583a7990c2e864a558c20fbedcb |

The Workspace registry audit passed. Both full and default difficulty runs passed with a locally compiled native Meta fixture for 400 synthetic players on four stages. The 1024-level preview, forecast, study validation, mirrored games, save, undo/redo, conflicts and rollbacks passed. The full run took 120 seconds. Meta, five COLLAB runs, policies, 14 curve checks, 76 PULSE Python tests, recorder, three pipeline tests, eight Studio difficulty and nine Studio PULSE cases passed.

Isolated CTest ran all 18 requested cases in 75.22 seconds without skips. The record includes the build steps for an empty output directory and checksums for the binaries prepared in this run. Nine tests used native x86_64 Debug cache executables, two used Python, four used freshly built Release cloth targets and three used fresh Release Metal objects linked against the matching Debug cache libraries. The separate ORCA repeat matched CPU, GPU and alternating checksums at 4c77c6609c5ac623. This is a mixed build. No clean full Release build, shared Mac quick, GUI acceptance, site, CI or other platforms were run by this stage.

Commit df724dd4b1e924093b74ca0590a8de212e4cd43a updated docs/features/difficulty-curve-editor.json. The first strict check still failed on its dependency docs/features/difficulty-curve.json. Commit e5b3d66c85ce154eeea2450f27b7af6c82131e26 refreshed that dependency. Both structural checks passed and check_feature.py --ready reported two manifests with zero errors. Preserve the tested SHAs in the integration message and rerun strict checks on the combined candidate.
