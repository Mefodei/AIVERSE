# The AVX2 spatial query is 6 to 13 times faster in MSVC builds

Branch `fix/simd-avx2-msvc-zeroupper`, base `main` at 78c8b66094. Code commit f8e42b6857.

## Problem

`simd_bench` on Windows (MSVC 19.44, Release): `spatium_query_aabb` takes about 205 to 240 us scalar, 98 us SSE2 and
761 us AVX2. AVX2 is the default choice on such a CPU.

## Cause

MSVC compiles `step8Avx2` without `/arch:AVX2`. It puts `vzeroupper` before the end of the function and then loads
`ok` and `reject` into a ymm register again for the two final `movemask` calls. The upper halves stay dirty, and the
legacy `movaps` instructions that restore and save xmm6 to xmm15 pay the SSE/AVX transition penalty on every call.
With `/arch:AVX2` the same source takes 62 us. An explicit `_mm256_zeroupper()` at the end does not help: MSVC drops
it.

## Change

`step8Avx2` reads each mask into an integer where it is computed. The frustum loop collects the reject bits per plane.
No ymm value is live after the last `vzeroupper`.

## Evidence

Medians of 5 runs of `simd_bench`, 65,536 boxes, i9-14900HX: box query 761 to 58 us, frustum query 835 to 146 us.
Parity test `simd_spatial_query`: 53472 checks, 0 failures with MSVC; passes with MinGW, Linux GCC and Linux Clang
(fork run 50002631107). Linux GCC and Clang, one run each, show no slowdown (fork runs 50002608438 before, 50002618966
after; the bench returns 1 there on purpose, so that CI prints its output).

The other AVX2 kernels do not have the problem: the grid kernels store their results, and `cube8` in
`NeighborDistance.h` is faster than SSE2 with MSVC.

## Not run

macOS, the Mac quick gate, a game frame: no caller in the engine or the apps uses this query yet.

## Next step

Review; squash into main.
