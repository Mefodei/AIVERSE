# E7.4 · Renderer3D motion frame data

2026-12-17. On codex/renderer3d-selection after E7.3 cd91855d00 and
origin/main 08bcf4323d. Keep resources, view lifetimes, camera cuts, fences,
pass order, material validation, draw identity and color unchanged. Move
rigid, deformed and AO surface poses to detached frame components. Check
the skinned motion pass against the same source before migration. Keep
render/renderer3d-split in progress through integrated verification.

Use the same frame owner for GameView contact transforms. Preserve ground
id 1, missing surfaces, last writer for repeated keys, old frame lifetime
in callbacks and the null allocation path when no graph uses contacts.

## Delivery at 62c16eca72e22c6dde9c740258715c775a045318

Previous handoff cd91855d004785d8bc24ed40973e0724f2abf2f8. This branch
already contains 08bcf4323d. Integrate the cumulative changes, preserving
the combined ECS counter and regenerating the site from combined sources.

- engine/render/MotionFrame.h uses the existing detached Pool. Local handles
  are append-only and never leave the frame. An ordered lookup index keeps
  every bit of the source, node, mesh and primitive keys. Collect a candidate
  and replace the old snapshot at the original commit points.
- engine/render/Renderer3D.h, Renderer3DMotion.cpp and Renderer3DSurfaces.cpp
  now keep rigid transforms, primitive palettes and AO surface data in those
  components. Repeated rigid nodes keep their first transform. Deformation
  uses the last sample. Ambiguous AO surfaces still reject the frame.
  Resources stay with the view. Preserve camera cuts, depth checks, four-view
  AO eviction, retirement and fence rules. No simulation writes. No change
  in shader bodies or numerical algorithms. SIMD and GPU twin exemptions
  cover sparse identity and lifetime operations only.
- engine/view/game/GameView.h, GameView.cpp and GameAnimate.cpp share the
  same frame storage for contact surfaces. A callback owns the old snapshot.
  The ground sentinel, null path and last assignment semantics are unchanged.
  With tools/ecs/ecs_debt.json the cumulative count is 304, including three
  GameView.h declarations (the host input and two identity declarations)
  and one GameView.cpp scratch declaration. The checker counts declarations,
  not instances of templates. The contact source key is a surface hash.
- tests/render/selection_outline_metal.cpp checks full identities, duplicates,
  clear, transfer, 4096 primitive keys and the existing 12 color/depth frames.
  tests/render/selection_window_metal.cpp also requests object velocity with
  a static camera. Check seed-only first frame and camera cut, subsequent
  skinned draws and a real RGBA16F readback while the pose changes. The first
  control build exposed a broken string literal in the fixture. Fixed it
  before compiling the unchanged renderer control and the candidate.
- tests/deferred_loading.cpp checks snapshot lifetime after the caller
  releases the old frame. Rebuilt all six units in the E7.3 focused set
  serially with a new PCH and repeated the same native probes. The full
  linked deferred-loading application remains for the integrated build.

## Local verification

See docs/evidence/renderer3d-motion-history.json and its log. macOS arm64,
Apple Clang, one compiler at a time. Release renderer, fresh ten translation
units and both fixture objects. The control used the old header with the
new window test, rebuilt scheduler and submission, and eight cached objects
from the identical renderer sources before the migration. The existing
arm64 runtime archives provided unchanged dependencies. Rebuilt GfxMetal.mm
and PlatformCommon.cpp for both links after checking the cached revision.
Regenerated the local Release CTest registry from CMake. No shared cache
writes or parallel full builds.

- The 12 raw color/depth pairs and four real 960 × 640 drawable images match
  the control and prior accepted captures exactly. The velocity texture from
  this change matches the control byte for byte, including 28819 moving
  skinned pixels. The selected pose outlines have 4174 and 3580 pixels.
- Two runs of CTest -j1 passed all five selected cases, zero skips.
  selection_window_metal, selection_outline_metal, additive_blend_frame,
  lumaweave_hybrid_ao_gpu_layout and rt_scene_contract. The shared header
  comparison confirms the original public declarations. These tests cover
  compatibility, CPU RT contracts and AO layout. No new claim for hardware
  RT, AO image quality, Vulkan or a full graphics regression run.
- ECS, layers, registry and site passed. Updated the local RU/EN roadmap
  and feed. Existing window images remain accurate. No publication.

Outstanding for integration are a combined rebuild, the merged-tree Mac quick
gate and any cross-backend checks. No CI, push or PR. This step does not
close general E7, migrate animation graph internals, change the CPU render
queue or move per-camera GPU ownership. No performance claim. The wider
Renderer3D split remains in progress.

### RT material dependency

The strict check on b4ccbdf6a50558506f0087eee58cb268519d582e found
one inaccessible pre-existing evidence SHA in the rt-materials-gbuffer
dependency of rt-reflections. Repeated the actual CPU material table test
with freshly compiled tests/render/rt_material_tables.cpp and
engine/render/RtMaterials.cpp and the cached engine JSON and numeric
objects. PASS. Repeated rt_scene_contract, 144 checks and zero failures.
See docs/evidence/renderer3d-motion-material-tables.json. Retained the
prior report in docs/features/rt-materials-gbuffer.json as historical
evidence. No change to RT source, dependency rules or severity.
