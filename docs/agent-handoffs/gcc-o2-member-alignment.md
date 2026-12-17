# GCC -O2 aligned-SSE crash in mat4::operator* (2026-12-16)

Owner: SIMD thread (no render owner at the time; coordinator asked this thread to fix it).

## Symptom

Linux GCC builds (RelWithDebInfo / Release, GCC 13.3) crash with SIGSEGV on the first model draw:
`Renderer3D::sunCasterVisible` (engine/render/Renderer3DModels.cpp) -> `mat4::operator*`. `aiverse_tests` crashed in
`lens_late_overlay_failure_rolls_back_animation_frame_and_clears_packets` the same way. The faulting instruction is
`mulps -0x10(%rax),%xmm0` reading `lightViewProj_` at this+0x2678 (8 mod 16) with `this` 16-aligned.

## Cause

Not an ODR / layout mismatch: `-fdump-lang-class` and a probe built with the runtime and client flag sets agree
(Renderer3D size 44272, align 16; mat4 size 64, align 4). It is a GCC loop-vectoriser miscompile: at `-O2` GCC 13 and
14 vectorise the row loop of the 4x4 product nest and use an aligned memory operand on a member that is only
4-aligned. `-O3`, Clang and `-fno-tree-loop-vectorize` give correct code; `-fno-tree-slp-vectorize`, cost model and
peeling flags do not matter. It needs `operator*` inlined at a known member offset in a type with external linkage.

## Fix

`mat4::operator*` copies both operands into local float arrays before the nest (same products, same order: results
unchanged); `mul` in engine/ui/UiRender.cpp (same nest on raw pointers that can inline onto members) likewise.
docs/simd.md "Compiler pitfall" tells agents to write such nests this way.

## Tests

- New `tests/render/math3d_alignment_test.cpp`, CTest `math3d_alignment` (labels SIMD;RENDER): member at offsets
  20/24/28/32 of 16-aligned holders, left/right products and the inlined "used" shape, bit-equal to a scalar
  reference. Old Math3D.h: SIGSEGV with GCC 13 -O2. New: failures=0 with g++-13 and g++-14 at -O2/-O3 and clang++.
- Engine build results: see the handoff section below (filled after the rebuild).

## Engine results (Linux, GCC 13.3, RelWithDebInfo, merged on main e281cf2f)

- AiverseGame skirmish --spectate under Xvfb + lavapipe: before SIGSEGV in sunCasterVisible on the first model draw;
  after, first map frame reached with --gfx vulkan and --gfx gl (AIVERSE_EXIT_AFTER_FRAMES run, exit 0).
- aiverse_tests full run: no crash; 280127 checks, 1 failed: world_tree_describes_every_component_pool
  (tests/tests_editor.cpp:141, ECS pool count). Not touched by this change; on main the suite never reached it
  (crash first), so it is unverified there. Left for the ECS owner.
- math3d_alignment and spatium_migration pass; CTest SIMD|SPATIUM|NAV|RENDER: all built tests pass (5 RENDER GLSL
  tests not built in this tree: Not Run).
