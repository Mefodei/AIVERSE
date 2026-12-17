# SPATIUM and SIMD after toolkit relocation

## SIMD

Tested revision `3290f5c27620fc3c10fea9e8ba72ee8a3c4e67ee`.
Evidence revision `2ec6e4c5bafcfd198ed4d8df78d76eb199a7d9e9`.
The original simd-abi3-1747 commands ran with only the two expected HEAD
values updated. An initial environment lookup failed before compilation.
Setting S to the normalized scratch directory resolved the Emscripten SDK.

`docs/evidence/toolkit-simd-1217.json` and its log cover the runtime flag,
layer, skill, site and isolated header checks, MinGW Session and windows.h
probes, native and WebAssembly script compilation, navigation, grid, neighbor
and spatial parity. ARM64 NEON, translated x86_64 SSE2, Wasm SIMD128 and
their scalar controls passed 458,752 cases and 6,881,280 lanes each.
The translated AVX2 comparison ran both implementations in alternating order.
Apple Clang and MinGW emitted no YMM operations or branches between
vzeroupper and return. MinGW is a cross-compiler check only.
`docs/features/simd-hot-loops.json` passed the structural and strict gates.
The separate SPATIUM manifest still needs the CPU and GPU reports.

## SPATIUM Mac and Android build

Tested revision `3290f5c27620fc3c10fea9e8ba72ee8a3c4e67ee`.
Evidence revision `b5d14daa19aea78f3e1e9cd697702e49a6de08ef`.
`docs/evidence/toolkit-spatium-mac-1217.json` records the nine CPU
fixtures, archive copy, rollback and truncation checks, and 32 passes over
65,536 bounds with checksum 794624 and zero warmed new/new[] calls.
Each contraction mode passed View, 2,025 integer, 51,005 plane and 40,104
NEON checks. A freshly built Metal backend passed all seven stage 47–49
comparisons bit for bit without skips. The 48 historical timing rows remain
historical.

`docs/evidence/toolkit-spatium-ndk-1217.json` records fresh Android arm64
API 26 C++20 builds of the GLES and Vulkan fixture executables. Both linked,
including the current Vulkan sources and isolated vendored glslang build.
The first archive check correctly rejected an unexpected revision. The
available binaries belong to 2a6189b520. The repeat used the matching
spatium-acceptance-50-1217 report and verified its log digest, binary hashes,
all 14 result rows and unchanged direct stage kernels and fixtures.
VkCompute, VkDevice and VkResources changed since then. No new Android
runtime result, connected device, shared build cache, CI or external publication.

Both manifests passed structural validation. Linux ARM64 GCC is pending
while the local Docker VM is occupied. No Docker restart. The previous
spatium-acceptance-50-916 report is still required by test_reports.
The strict SPATIUM check therefore has one stale report with 16 changed
paths. Repeat the six GCC 13.5.0 checks under both contraction modes when
the VM is available. The integrator owns the full merged build.

## Linux repeat and final verification

After the other local workload stopped, the existing Docker VM ran the
six tests sequentially without network access, image pull or daemon restart.
The container used one CPU, at most 1152 MiB of memory and the original
image digest. Tested revision `ac5d0688c703dea8f955c27a75e45e6b579fb59f`.
Evidence revision `bce1618e99188923fec0fd63080e23684502eaa0`.
`docs/evidence/toolkit-spatium-linux-1217.json` and its log show Linux
ARM64 GCC 13.5.0 passes for View frustum, migration and spatial SIMD
with contraction on and off. Both modes retained the historical libstdc++
array-bounds diagnostic under the repository GNU warning policy.
Both `spatium-adaptive-queries` and `simd-hot-loops` passed
`tools/agents/check_feature.py --ready` together with zero errors.
This completes the pending local Linux work. Hosted CI and a new Android
device measurement were outside the assignment. Recheck freshness after
the full candidate is integrated.
