# Vulkan: large GPU readbacks are several times faster

Branch `fix/vulkan-cached-readback`, base `main` at 78c8b66094.

## Problem

Reading a large buffer back on Vulkan is slow on a desktop NVIDIA card: about 330 MB/s.

## Cause

`createBufferObject` asks for `HOST_VISIBLE | HOST_COHERENT` and takes the first matching memory type. On this card
that type is not cached by the CPU.

## Change

Host buffers with the usage `TRANSFER_DST` only and more than 64 KiB go through
`MemoryAllocator::allocateCachedReadback`. It asks for `HOST_CACHED` in addition. It returns false, and the previous
path runs, when the device has no such type or when the usual choice already is that type. The allocation is
dedicated: a pool block of this type would be empty between reads, so it would be allocated and freed on every read.

## Evidence

`aiverse_twin_bench_vulkan`, RTX 4080 Laptop, medians of 3 runs: the tables are in the pull request. All results are
bit-identical to the CPU reference.

The bench times `readBuffer` only. Frame captures create their buffers through the same function; their time was not
measured.

## Known failures without this change

`rt_deform_visibility_vulkan` aborts (issue #643). `sun_vsm_renderer_casters_vulkan` exceeds its 180 s limit on
software Vulkan; plain main does the same (fork run 50018429744).

## Not run

macOS, the Mac quick gate, AMD and Intel cards.

## Next step

Review; squash into main.
