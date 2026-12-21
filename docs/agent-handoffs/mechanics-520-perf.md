# Workshop simulation measurements for 5.2.0

## Plan on 3c3272df40

The existing Workshop native action test checks admission of all 19 cards across the 11 mechanics and records a 160-tick GameCore replay. Compare it with the same six placed entities and all owners installed without commands. Use the same seed, tick rate and single-thread mode in both cases. Validate the trace first. Alternate warmed repetitions. Report the first 40 ticks covering the command burst as well as all 160. Sample elapsed step time separately from allocation counts, requested bytes and serialized state size.

Scope is the shared simulation cost of one small map. No per-mechanic attribution, rendering, GPU timing or platform extrapolation. The release has no agreed resource limits for these systems. Retain the open performance status pending criteria, target hardware and representative scale. This work adds only a manual test consumer under the existing eleven manifests.

## Focused check on 2c9843f3e1fb97462fec74ae6a0bcf31a2e133a2

CMakeLists.txt registers tests/libraries/mechanics520_bench.cpp as a normal CTest consumer. The mechanics520_actions fixture supplies a fresh replay with relative content paths. docs/gameplay/mechanics-5.2.md links the plan. The performance entry in docs/features for chronos-doubles, fold, forensics, glyph, nexus, oath, palimpsest, parallax, polaris, resonance and umbra stays open.

On macOS arm64, Apple Clang 17, Debug deterministic, I configured a separate build directory, compiled both consumers and linked them against existing Debug libraries and registration objects from the client build using its compile and link options. The client cache was read only. The new directory's CTest fixture ran both executables through the unified runner, 2/2 passed. The full build and merged-tree Mac quick gate were not run. The report [JSON](../evidence/mechanics-520-perf.json) and [log](../evidence/mechanics-520-perf.log.txt) include the subsequent direct measurement. The runner summary and logs remain under `$BUILD_ROOT/test-reports`.

For a fresh configured desktop test build, run these from the repository root.

```sh
cmake --build "$BUILD_ROOT" --config Debug --target aiverse_mechanics520_actions_tests aiverse_mechanics520_bench --parallel 2
./run-tests.sh --no-build --build-dir "$BUILD_ROOT" --filter '^mechanics520_bench$' --ctest-jobs 1
```

The test checks all 160 active replay checkpoints, 19 distinct admitted cards and the final world checksum on every repeated run. Each variant starts the same map with command recording enabled, COW snapshots off and the default offline stepping path. Startup, command submission, the access audit, explicit checksums and serialization are outside the timed interval. After the correctness and allocation passes, 20 alternating pairs give 3,200 elapsed step samples per variant. The first 40 ticks include all 27 commands. Process CPU time covers each 160-step loop including timer reads.

| Metric | No commands | Recorded actions |
|---|---:|---:|
| Mean process CPU per step, µs | 22.30 | 26.14 |
| First 40 steps, wall p50 / p95, µs | 20.75 / 31.04 | 29.13 / 69.38 |
| All steps, wall p50 / p95, µs | 20.63 / 30.04 | 21.33 / 48.58 |
| C++ allocation requests, first 40 steps | 709 | 971 |
| C++ allocation requests, 160 steps | 2,749 | 3,013 |
| Requested bytes, 160 steps | 790,040 | 835,426 |
| Largest single step by requested bytes | 8,237 | 34,093 |
| Serialized bytes at tick 160 | 22,604 | 30,886 |

The allocation pass counts ordinary scalar and array C++ new on the stepping thread during a single run. It excludes aligned new, C allocators and other threads. The values include GameCore and command recording. Requested bytes and serialized sizes cannot establish resident or peak live memory. The counter is disabled under ThreadSanitizer. Timing varies with concurrent builds. There is no pass threshold for elapsed time or memory. A 20 Hz simulation clock does not assign a budget to this group.

Next, agree CPU, hot allocation and memory targets per supported platform and scenario, then repeat in optimized builds with controlled load and representative entity counts. Profile individual owners before attributing cost to a mechanic. GPU work for compute-enabled mechanics, renderer cost, Float and physical mobile profiling remain unmeasured here.
