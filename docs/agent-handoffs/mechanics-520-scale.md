# Workshop action scaling for 5.2.0

## Plan from 6693d65b73

Extend the existing mechanics520_bench CTest with 1, 8 and 32 sets of six placed entities on a constant grid. Leave all owners installed. Compare an idle world at each size with one native skill group at a time. Verify effects on each source and target through GameCore, access audit and repeated checksums. Measure actual step latency and ordinary C++ allocation traffic in separate runs. Use the same 20 Hz replay, report the full 50 ms tick interval for context and keep budgets without agreed thresholds open. This test adds no engine API, input path, simulation owner or runtime kernel.

These checks cover the CPU action workload. The adapter exemptions and GPU parity fixtures for POLARIS, RESONANCE and UMBRA are documented in [compute-gpu](../compute-gpu.md). GPU shader accuracy does not establish a performance budget.

## Measured at e47d3d0f2654978025fc6e544107ebbc557fee31

The roadmap section in `docs/gameplay/mechanics-5.2.md` and 11 manifests under `docs/features/` cover the cases below. `tests/libraries/mechanics520_bench.cpp` calls `tests/libraries/mechanics520_scale.h` after the original 19-card regression. The six-object fixture runs every command through GameCore. Scaling selects one or two representative cards per mechanic, with all owners still installed. Each copy gets a distinct NEXUS channel. Maps hold 6, 48 or 192 placed entities on the same 192 × 64 grid.

Each sample run restores the tick-one snapshot and schedules one burst per group, with a second burst two ticks later for CHRONOS, PALIMPSEST, PARALLAX and GLYPH. An untimed audit checks the effects in every group, executed command count, persistence payloads and checksum after deserialization. Twenty repetitions rotate through idle and active rows. Each collects four consecutive elapsed step times and verifies the final checksum. Process CPU includes timer reads. Loading, submission, checksums and serialization are outside both timers. Command recording is on and COW is off. Allocation counting runs separately for four steps on the stepping thread and excludes aligned allocation, direct malloc and other threads.

The [report](../evidence/mechanics-520-scale.json) and [raw samples by row](../evidence/mechanics-520-scale.log.txt) include the original 160-tick workload and 36 scaling cases per build. Both baseline runs passed all effects, access audits and checksums. Across 5,760 timed steps including idle, none exceeded the 50 ms interval of this 20 Hz project. FOLD had the highest measured latency at 32 groups in both modes. The largest saved world was 132,402 bytes. The largest individual schema payload was 8,900 bytes against the 32 MiB limit in `engine/sim/PersistentEcs.h`.

At 32 groups the paired values are Fixed arm64 then Float x86_64. CPU deltas include the effects of command recording, targets and downstream systems. Each latency distribution has 80 samples.

| Row | Commands | Mean CPU µs/step | CPU over idle µs/step | Elapsed p95 µs | Elapsed max µs | Requested bytes/4 steps |
|---|---:|---:|---:|---:|---:|---:|
| idle | 0 | 286.3 / 503.2 | 0.0 / 0.0 | 363.8 / 636.8 | 475.2 / 824.2 | 150116 / 150116 |
| chronos | 64 | 540.9 / 937.3 | 254.6 / 434.1 | 779.2 / 1321.5 | 1012.9 / 1747.9 | 1125800 / 1125800 |
| nexus | 32 | 322.4 / 575.1 | 36.1 / 71.9 | 503.8 / 894.4 | 565.3 / 1214.0 | 150924 / 150924 |
| polaris | 32 | 467.9 / 840.8 | 181.7 / 337.6 | 619.3 / 1174.0 | 768.0 / 1727.5 | 154572 / 154572 |
| palimpsest | 64 | 420.2 / 724.1 | 133.9 / 221.0 | 640.8 / 1084.1 | 734.8 / 1822.0 | 206972 / 206972 |
| oath | 32 | 342.6 / 609.7 | 56.3 / 106.5 | 551.5 / 1030.0 | 700.7 / 1580.4 | 191948 / 192012 |
| resonance | 32 | 314.3 / 565.1 | 28.0 / 61.9 | 407.2 / 751.5 | 468.6 / 956.5 | 151436 / 151436 |
| parallax | 64 | 613.5 / 1097.1 | 327.2 / 594.0 | 1044.5 / 2186.9 | 1171.0 / 2558.5 | 246452 / 246452 |
| forensics | 32 | 311.2 / 548.6 | 24.9 / 45.4 | 468.5 / 783.3 | 602.2 / 869.1 | 153200 / 153200 |
| umbra | 32 | 431.1 / 778.5 | 144.9 / 275.4 | 634.4 / 1181.4 | 1094.4 / 1433.1 | 151436 / 151436 |
| glyph | 64 | 377.4 / 623.5 | 91.1 / 120.3 | 608.7 / 913.3 | 839.9 / 1481.0 | 153012 / 153012 |
| fold | 32 | 473.5 / 887.4 | 187.2 / 384.2 | 1215.1 / 2126.0 | 1345.0 / 3005.8 | 161676 / 161676 |

PARALLAX added the most CPU time above idle and made the most ordinary C++ allocation requests (2,422 per four steps). CHRONOS requested the most bytes. The per-row measurements establish observed CPU cadence for this specific workload. The project gives no individual allocation or peak resident memory threshold. Allocator traffic and save sizes cannot establish either live memory or thermal behavior. Timing is descriptive and can vary with concurrent builds. There is no elapsed-time assertion in CI.

## Reproduction and limits

For a configured desktop Debug test build, run the following from the source root. Repeat with a separate build directory for each numeric mode. The action test produces the replay for the benchmark fixture.

```sh
cmake --build "$BUILD_ROOT" --config Debug --target aiverse_mechanics520_actions_tests aiverse_mechanics520_bench --parallel 2
./run-tests.sh --no-build --build-dir "$BUILD_ROOT" --filter '^mechanics520_bench$' --ctest-jobs 1
"$BUILD_ROOT/aiverse_mechanics520_actions_tests" examples/native/mechanics520 "$BUILD_ROOT/workshop.replay"
"$BUILD_ROOT/aiverse_mechanics520_bench" "$BUILD_ROOT/workshop.replay"
```

On macOS, the arm64 Debug deterministic run reused the client archive and registration objects read-only. Compiled both test consumers in a separate directory and ran the two CTest cases through the unified runner, 2/2 passed. The Float Debug x86_64 check used direct executables on the same Mac. The first Float link lacked `scriptCommandPoint` in the older archive. Compiling `engine/game/ScriptCommands.cpp` from this revision and linking that object ahead of the archive resolved the mismatch. Compare each mode only to its own idle baseline.

A separate arm64 compatibility run used the mechanics headers and action checks from `9f30767a7c4bd19f6c08249024a54f1099ffa71c` with this benchmark. Both consumers received the updated PALIMPSEST guard. The direct GameCore fixture passed all 36 rows including break and restore. The optional compiled project registration check explicitly skipped because the compatibility binaries omitted cached Workshop and registry objects to avoid mixing header versions. This probe does not replace the combined host test.

The [compute policy](../compute-gpu.md) exempts sparse action dispatch. POLARIS, RESONANCE and UMBRA have separate parity fixtures in `tests/render/` run on Metal and Vulkan through MoltenVK. GLES compilation was offline. This workload neither dispatches shaders nor measures GPU throughput. No renderer, network, physical mobile, merged-tree Mac quick or full release check ran here.

Next, rerun both CTest cases on the integrated revision with the compiled Workshop host. For optimization, profile PARALLAX CPU and CHRONOS allocation lifetimes on the target hardware under sustained load.
