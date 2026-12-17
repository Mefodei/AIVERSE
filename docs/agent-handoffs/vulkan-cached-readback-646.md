# Cached readback regression on ARM64 Linux

Fixture d2eef0e03de9b8382ea882d7c4cc70912d356f7e in
tests/render/vulkan_cached_readback.cpp uses a real Vulkan device.
The lavapipe device reported one type with flags 0xf. For deterministic
selection the test advertises a second alias of that type, removes
HOST_CACHED from the first and translates the alias back before the
driver call. All successful allocations, copies, maps and bindings are
real. The fixture overrides only process-local dispatch pointers and
injects one failure at a time. Compile only the test translation unit
with GCC -fno-access-control to reach the allocator's type table.
Use a dedicated process and a single-type lavapipe ICD.

The initial probe required an empty frame and idle wait before the first
read to submit pending device initialization. With this fixed, PR
0ec2ad59efc0c677881f1aac276cfc70cf3f7cb5 passed the first eight cases,
then failed on VK_ERROR_MEMORY_MAP_FAILED. The one MiB allocation was
freed, but the cached buffer was bound, read returned false and
gpuHealthy became false. On cfc9f0b0cf86a6af6c6ce4b71570d4969ef64763
all ten cases passed. The failed map was freed exactly once, ordinary
memory was bound, the data matched and the next cached read worked.
Both commits also passed 12 bit-identical twin bench rows, GCC 13.5,
Mesa llvmpipe 1.3.230. No physical GPU throughput claim.

Offline reproduction from the repository root with BUILD_ROOT on the
build volume and VK_ICD_FILENAMES set to the local lavapipe descriptor.
The actual run rebuilt all ten Vulkan backend sources in isolation from
each Git archive and reused the three matching shader compiler archives.
The following commands use the corresponding CMake targets.

```sh
cmake --build "$BUILD_ROOT" --target aiverse_twin_bench_vulkan -j2
"$BUILD_ROOT/aiverse_twin_bench_vulkan" --reps 1 --sizes 3
c++ -std=c++20 -DAIVERSE_WITH_VULKAN=1 -fno-access-control \
  -I. -Ithird_party/vulkan/include tests/render/vulkan_cached_readback.cpp \
  "$BUILD_ROOT/libaiverse_gfx_vulkan.a" \
  "$BUILD_ROOT/third_party/glslang/libaiverse_glslang.a" \
  "$BUILD_ROOT/third_party/spirv-tools/source/opt/libSPIRV-Tools-opt.a" \
  "$BUILD_ROOT/third_party/spirv-tools/source/libSPIRV-Tools.a" \
  -lrt -ldl -o "$BUILD_ROOT/vk_cached_probe"
"$BUILD_ROOT/vk_cached_probe"
```

Integration check on 3fc228ee33eaa852f16b66a40e6004dcb4102503

docs/evidence/vk-cached-abi3-50.json records a fresh compile of all ten
backend sources, the regression fixture and the twin benchmark with
matching shader compiler archives. All ten reads succeeded and twelve
comparisons were bit-identical. This covers the failure path on Linux
ARM64. Hardware throughput and remaining platforms still need validation.
