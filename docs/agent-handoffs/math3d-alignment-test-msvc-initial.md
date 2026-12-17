# The Math3D alignment test builds on Windows

Branch `fix/math3d-alignment-msvc`, base `main` at 78c8b66094. Code commit e7dc4f28bf.

## Problem

The target `aiverse_math3d_alignment_tests` does not compile with MSVC: `__attribute__((noinline))` is a syntax error
(C2059) and `std::aligned_alloc` does not exist (C2039). The full Windows build ends with an error. The test came with
5e9f500248.

## Change

With MSVC the test uses `__declspec(noinline)`. The memory comes from `operator new` with `std::align_val_t{64}` on
every platform.

## Evidence

MSVC: compiles and passes. Fork CI, Release: passes with Linux GCC, Linux Clang and MinGW (run 49999488281). Fork CI,
Linux GCC, RelWithDebInfo (`-O2`): passes on this branch (run 50000333356). With the older `Math3D.h`, without the GCC
fix, it ends with SIGSEGV (run 50000329622), the same as the original test (run 50000325791).

In a Release build (`-O3`) both versions of the test pass with the older `Math3D.h` (runs 50000306426 and
49999495501), so only an `-O2` build guards against this crash.

## Not run

macOS, the Mac quick gate.

## Next step

Review; squash into main.
