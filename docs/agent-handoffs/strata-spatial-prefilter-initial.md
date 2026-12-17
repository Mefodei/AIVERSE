# STRATA · SPATIUM prefilter (#545)

Plan, 2026-12-16. Branch feature/aiv545_strata_prefilter starts at
affc2c4b13399ef2a48d1397e686e646b932b2d8. Compare ordinary GPU cluster
selection with the existing SpatialSnapshotGpu path on a fixed scene.
Separate rebuild and reuse, CPU encoding and GPU scope time. Check every
selection against the CPU oracle. Use physical devices only. Keep the
production renderer and its fallback unchanged pending evidence.
No new engine algorithm, draw path, API or persisted data. Tests pending.

## Physical measurements, 2026-12-16

Plan `30c12feb7723479aa29f1ee551de672e835daf73`. Tested
`700805412eb796c683d49e99e7b5d0d3ef3819fa`. The opt-in target in
`CMakeLists.txt` builds `tests/render/strata_spatial_benchmark.cpp`
and on Mac `tests/render/strata_spatial_benchmark_metal.mm`.
Initial standalone Mac linking exposed the Json and Fixed dependencies
of Geometry. The corrected AppleClang arm64 Release build passed the
strata_spatial_benchmark CTest (1/1). Rebuilt both targets on the clean
commit and recorded both executions via `tools/agents/evidence.py`.
See [report](../evidence/strata-spatial-gpus-545.json) and
[all 48 median pairs](../evidence/strata-spatial-gpus-545.log.txt).
BENCH_DIR names the Mac target directory, ADB the platform tool and PROBE
a temporary executable on the Android device, removed after testing.

A fixed interleaved roster of 256 or 1,024 instances shares one resident
triangle and a single cluster. Fractions outside the identity frustum
are 0%, 50%, 87.5% and 100%. Each scenario rotates three routes over six
warmups and 15 measured rounds. Forced invalidation measures rebuild.
Stable epochs measure reuse. Each route checks the selected clusters
against the CPU reference and the expected count on every dispatch,
including warmups (504 checks per device). Transfers for readback, waits
and reference comparisons are outside the timed section. CPU is wall
time inside dispatch. GPU is the scoped device timeline interval. Vulkan
uses scopeTiming independently of the optional whole-frame gpuTiming flag.

Median microseconds at 1,024 instances, shown as CPU / GPU.

| Device | Visible | Plain | Rebuild | Reuse |
| --- | ---: | ---: | ---: | ---: |
| M3 Ultra, Metal | 1,024 | 27.38 / 26.33 | 503.58 / 814.38 | 611.54 / 762.62 |
| M3 Ultra, Metal | 0 | 24.38 / 28.54 | 572.12 / 122.83 | 349.88 / 39.25 |
| Galaxy A05s, Vulkan | 1,024 | 284.32 / 314.37 | 2388.59 / 4851.46 | 2507.14 / 4418.70 |
| Galaxy A05s, Vulkan | 0 | 155.99 / 254.27 | 2120.94 / 682.14 | 1729.22 / 240.00 |

Ordinary selection had the lowest CPU median in all 16 cases and the
lowest GPU median in 15. The single GPU improvement did not cover the
extra encoding cost. CPU and GPU can overlap. No draw, FPS or moving-scene
result is implied. Other builds ran during sampling, so repeat before
tuning thresholds. Keep the existing renderer and fallback. Revisit when
a production STRATA draw owner can provide representative workloads.
The merged-tree quick gate remains pending.

### Main sync, 2026-12-16

Commit be8c9f7dd6d604a5e4e9ce12d0c53ad2d1932d90 brings main cec3f65ba5 into
eb28089459bd6659ab50df0000bdb56c217a23a7. Verified that docs/agents/feature-policy.json
and docs/devlog/systems.json preserve the PR records and add the PhysicalSky
entry unchanged. Regenerated docs/devlog/live with python3 tools/site/build.py
feed. The site check passed 294 entries with no errors. The partial compliance
audit against origin/main passed. No runtime edits were made to resolve conflicts.

No benchmark, selection algorithm or production path changed in this sync. Keep the prefilter opt-in. The earlier GPU measurements are scoped to 700805412e.

Before integration, verify strict readiness, CI and the Mac quick gate against
the current merged tree.

### Integration with main 25a0faacfc, 2026-12-16

Sync 0426f2e8098ad481372f96f07770c54de49b9e59 regenerates the feed
and preserves the separate roadmap acceptance stages. Site check passed
for 298 entries. CMakeLists.txt changed on main, so both Release targets
were rebuilt. Commit 6f583bbc2a55ee9c437fa6cf0f2d895cf5c40344 updates
`docs/features/strata-spatial-prefilter.json` with
`docs/evidence/strata-gpus-main-618.json` and the log. The second run on
M3 Ultra Metal and Galaxy A05s Vulkan completed all 48 median pairs,
including the reference and count checks. The CPU winner was plain in
16/16, and the GPU winner was plain in 15/16. For 1024 offscreen on
Vulkan, plain took 160.47 / 262.81 microseconds CPU / GPU and reuse took
1655.52 / 249.90. No production dispatch is enabled. Both readiness and
strict audit passed. Verify current CI and merged Mac gate before squash.

### Integration with main 08bcf4323d, 2026-12-17

At e73b49d6a9ac423d0f53edbb76fdb22f6c6f6511 rebuilt the Release benchmark targets in the existing Mac and Android build trees after the changes to CMakeLists.txt. Repeated the physical M3 Ultra Metal and Galaxy A05s Vulkan runs. All 1,008 selections matched the CPU oracle and count checks. 2f0eea739697675cacede5cb6dd6af47ed933103 records 48 median pairs in docs/evidence/strata-gpus-50-618.json and its companion log. Plain selection won CPU 16/16 and GPU 15/16. With 1,024 offscreen on Vulkan, plain took 158.33 / 260.83 microseconds CPU / GPU. Reuse took 1657.50 / 247.29. The savings of 13.54 microseconds on the GPU cost 1499.17 microseconds of additional CPU encoding. Keep diagnostic selection opt-in. Feature readiness and strict audit passed. Combined Mac quick and CI pending.
