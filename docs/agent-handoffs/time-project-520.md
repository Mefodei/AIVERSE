# AIVERSE 5.2.0 · project bindings for time and space

Base 8739de38e5 on feature/aiv520_time_project. Q3 and Q4.
Install only bindings on matching live entities. Register the owners once
per simulation and test fresh-world byte restore. Exercise player rights,
bounded history, placement limits and a pair of local portal surfaces.
The shared authoring ABI, project module and editor are integration work.
Verify Fixed and Float using the shared header and a small native consumer.

## Host contract

Use engine/mechanics/TimeFields.h for the shared authoring descriptors.
During setup call authoring::installTime from
libraries/include/aiverselib/mechanics/project/TimeBindings.h after allocating
the map entities. It filters live entities by spec ID and supports batches.
Multiple mechanics can share an entity. Repeated entries keep its first owner.

- Chronos player selects one slot from 1 through 8. maxDoubles bounds concurrent
  actors per source at 1 through 8. beginProjectChronos and confirmProjectChronos
  require the seat to exist, be alive, be controlled and pass the supplied game
  permission. The map alone never starts a recording. The game host still
  admits input, supplies idle frames and authorizes playback actions. Install
  addChronosPlayback before installTime when using automatic playback so the
  existing chronos.clip registration is reused.
- Palimpsest creates one anchored local unit piece, with health, armor and a
  historyTicks snapshot window up to 3,600. Existing structural owners are
  left untouched. Record later samples when the host changes the piece.
- ParallaxPolicy binds maxDepthM, maxScalePercent and keepDensity. Use
  confirmProjectParallax with actual CarryableDef and CarryObjectPose instance
  components. The game supplies its existing free object, current link and
  spatial generation. Rebuild transient placement requests after loading.
- FoldPair stores a local pair of perpendicular Portal surfaces, sized with
  halfWidthCm and halfHeightCm. exitOffsetM places the local exit along X.
  open sets the initial gate state. Both live gates and the traveller's
  FoldBudget can be saved. Supply world placement and residency at runtime.

GPU-TWIN and SIMD exemptions cover only map decoding, ECS registration and
one-command authorization. Movement, collision, structure, replay and
transformation remain with their existing owners.

## Project binding checks · 6f6c643f43d288ace6fcd2fae8f5c910107b3bd4

tests/libraries/TimeBindings.cpp and the two headers above cover all four
map sections of docs/gameplay/mechanics-5.2.md. Updated their four manifests.
The test ignored foreign, null and stale bindings, loaded three entities each
with four mechanics, and registered eight schemas across separate batches.
It checked minimum, maximum and selected authored values. Refused missing,
empty and dead seats, a denied owner and an extra double. Resumed the second
action of a live double after restore. A hit reduced the armored piece to
100 health. The two-tick history evicted the old sample. A placement at
9 m failed and one at 8 m doubled size but preserved mass. The rotated seam
mapped the ray to X=14. The closed exit and used crossing budget survived
loading. A newly constructed host using different defaults read the save and
returned identical bytes and checksum in each numeric mode.

Mac Clang C++20 with -DNDEBUG, -ffile-prefix-map and -fno-fast-math. Compile
the six engine sources and test using the same numeric mode. Add the common
MechanicFields.h from the project integration branch under the temporary
include root. Its SHA-256 is e61656ec43efc0c89341be57c15127ea3441d531aef3e3cd29997ba8916d1ab7.

```bash
for mode in 0 1; do
  flags=(-std=c++20 -O0 -DNDEBUG -I. -Ilibraries/include -DAIVERSE_NUMERIC_FLOAT="$mode"
         -ffile-prefix-map="$PWD"=. -fno-fast-math)
  mkdir -p "$BUILD_ROOT/$mode"
  for src in engine/core/{Fixed,FixedMath}.cpp engine/sim/Simulation.cpp engine/data/Json.cpp \
             engine/world/{SpatialWorld,TriangleCollision}.cpp; do
    clang++ "${flags[@]}" -c "$src" -o "$BUILD_ROOT/$mode/$(basename "$src" .cpp).o"
  done
  clang++ "${flags[@]}" -I"$BUILD_ROOT/include" -Wall -Wextra -Werror -pedantic \
    tests/libraries/TimeBindings.cpp "$BUILD_ROOT/$mode/"*.o -o "$BUILD_ROOT/$mode/TimeBindings"
  "$BUILD_ROOT/$mode/TimeBindings"
done
```

Both modes passed. Both binaries repeated on the clean code commit. A fresh
build using -fsanitize=address,undefined -fno-sanitize-recover=all for all
sources and linking also passed both modes. Four structural manifest checks,
partial feature compliance and the patch privacy scan passed.

Next, integrate with GameCore, the common descriptor ABI, Studio and MCP.
No shared build files, project module, live UI, platform matrix, remote
session or merged-tree Mac gate were tested here. The standalone feature
branch requires the integration header. Return Q3/Q4 to the integrator.
