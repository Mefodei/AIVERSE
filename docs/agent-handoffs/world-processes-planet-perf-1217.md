# World Processes • planet forest diagnostics, 2026-12-17

Evidence commit `4a39b44a349fe4f014b0890ccd1ca3699a1121c0` on clean `436bba4ec1f43c7f6c31c78a6a895fb5c1e35a43`. The branch was current with origin/main. No other active branch or checkout was handling this measurement. No engine, sample, test, gate or publication changes.

## Reproduce

Use the Mac GameCore native test build from `4412f941cb7e3615a29ba7c3eb36533d44fe319f` in `$B` and an empty disposable directory `$W` on the build volume, both exported. From the evidence commit run

```sh
python3 -B -c 'import json,subprocess; subprocess.run(json.loads(subprocess.check_output(["git","show","4a39b44a34:docs/evidence/world-processes-planet-perf-1217.json"]))["argv"],check=True)'
```

The report and its sibling `.log.txt` contain the full probe, compilation, link, checks and raw series. The script checks the shared checkout SHA and source paths, the documentation-only delta, object/library dates against the linked test and the existing quick log digest. It builds one temporary x86_64 C++20 translation unit at -O0 with the GameCore test flags and links against its existing libraries. Temporary probe files occupied 98,428 KiB at completion. The existing `release50-mac-quick-4412` log confirms five passing World Processes tests for inspector, authoring, map hydration, linking and GameCore. The November PR124 report remains historical. This stage did not run a full build, Studio, CI or a device test.

## Measured workload

The probe starts a fresh process for each size. It uses the real planet demo map, rules, module registration and scheduled GameCore pipeline from `tests/world_processes_gamecore_native_test.cpp`. A generated forest assigns unique species/key identities at distinct Terra face cell centres, one PHYSIS anchor and a heightfield. Setup and the first tick are timed separately. At 4,096 plants they used 299.446 and 199.799 ms of process CPU. This is a one-tick fixture. It does not establish sustained simulation throughput.

After the first successful tick the probe runs the uncached data path inside `StudioGameSurface::planetForestState` with a 1440 × 900 camera, weather mapping and compact JSON serialization. Five warmups precede 50 sequential samples. Every sample checks the completed tick, active weather and camera ranking, exact global and focus totals, zero rejected rows, unique returned keys, correct truncation, stable payload and the single-layer compact byte bound. The tick and simulation checksum match before and after the batch. The output cap is 128 rows, the authoring maximum is 4,096 plants. The largest payload used 66,781 bytes of the 782,336-byte single-layer allowance. Multi-layer shares are separate.

| Plants | Rows | Process CPU median / p95, ms | Wall median / p95, ms | RSS before / after 50, KiB | Calls to new | Bytes requested |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 1 | 0.124 / 0.136 | 0.124 / 0.135 | 37,264 / 37,280 | 75 | 27,248 |
| 128 | 128 | 8.218 / 8.775 | 8.298 / 9.167 | 41,200 / 51,644 | 3,651 | 1,666,552 |
| 129 | 128 | 8.218 / 8.698 | 8.265 / 9.092 | 41,072 / 50,240 | 3,661 | 1,689,384 |
| 1,024 | 128 | 28.823 / 29.316 | 29.171 / 29.831 | 53,076 / 70,800 | 11,718 | 3,917,304 |
| 4,096 | 128 | 102.333 / 105.462 | 103.700 / 108.264 | 72,852 / 92,964 | 39,368 | 11,634,168 |

CPU uses process user + system time via getrusage. An exploratory thread clock read was inconsistent with elapsed time and is excluded. Wall time uses steady_clock. Medians average the central pair and p95 is rank 48. Timing ends at serialization before validation and destruction. A separate extra request counts ordinary C++ new and new[] on the calling thread, excluding aligned and direct C allocations. Requested bytes include short-lived storage. RSS uses task_info, with the after-50 reading in `after_50_kib`. Process peak through the extra request was 95,096 KiB at 4,096 plants. RSS rose 20,112 KiB across 50 requests there. The run cannot distinguish retained allocator pages from a persistent leak.

## GPU scope and remaining risk

`apps/studio-native/StudioHost.cpp` routes `studio_planet_forest_live` through `planetForestLiveRequest`. It reuses a current snapshot or obtains a CPU camera value from `StudioScene::planetForestCamera` and calls `StudioGameSurface::planetForestState`. `StudioPlanetForestWeather.h`, `StudioForestCameraFocus.h` and `StudioPlanetForestSnapshot.h` read ECS, rank candidates, sample weather and build JSON. The measured query issues no GPU commands. GPU time is inapplicable to this operation.

The Scene overlay has separate work. `sampleWorldProcessLive` calls `ecologyState` with a render snapshot, including a separate 2,048-plant limit. `StudioScene.cpp` uploads models and calls `drawLivePlanetForestMeshes`. This stage gives no GPU duration for that render pass or full-frame guarantee. The historical 17.07/23.27 ms one-plant authenticated round trip includes IPC and polling, outside this probe.

Full candidate ranking and copying still cost CPU and memory despite the row cap. At maximum density one diagnostic query alone can occupy over 100 ms. The host checks for live refresh every 250 ms, which is not a frame-time budget. No new latency threshold was introduced. Next profile configuration copies, ranking and allocator retention in an optimized Studio build, then measure Scene draw time separately before extrapolating to interactive frame rates.
