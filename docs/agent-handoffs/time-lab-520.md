# AIVERSE 5.2.0 · interactive time and space exhibits

Worktree branch feature/aiv520_time_lab from 3a6fcad160. Q3 and Q4.
Use the shared demos/mechanics520/Lab.h Canvas and host command callbacks.
The integration owner supplies InputFlow, the runtime and WebGPU renderer.
Verify two actions and repeat play in Fixed and Float. Browser acceptance
and capture belong to the combined build. Local Clang checks passed.

Host contract. The demos receive validated primary and secondary commands at
60 Hz with no additional command delay. Set the command access in setup.
Draw consumes the read-only ECS view. GPU-TWIN and SIMD exemptions are limited
to one button command, canvas drawing, and the per-entity presentation timer.
The demos reuse Chronos playback and motion, StructureDestruction, SpatialWorld,
navigation links, portal transfers and the exclusive host admission APIs.
No build targets or input bindings are introduced here.

## Interactive exhibits · 65cca9efb519835c8550004e566eafa560e1e5c0

Files in demos/mechanics520/ and visible outcomes after Simulation::submit:

- Chronos.cpp records the leftward action through captureChronosAction. An
  early second press waits for 120 frames, then addChronosPlayback drives the
  second runner through stepMotion. Both levers unlock the vault. Also passed
  after 1,830 ticks of recording and immediately repeated presses.
- Palimpsest.cpp damages a real deck through stepStructure. Returning the
  claimed debris restores the box, piece and route. Passed after 100 ticks of
  falling debris and after another collapse and immediate restore.
- Parallax.cpp runs preview and confirm against the live colliders. Moving
  from 4 to 8 m doubles length and changes the mass from 5 to 40 kg. Bringing
  it back reverses the placement. Five repeated round trips passed.
- Fold.cpp transforms a courier through a right-angle pair. Disabling hall B
  blocks the route and crossing. Enabling it again returns the courier to A.
  Residency is a controlled demo toggle, without live streaming.

The four manifests and docs/gameplay/mechanics-5.2.md record the same scope.
Initial Clang checks found an explicit SpatialWorld initializer and an invalid
unary vector operation. Both were fixed before testing all four scenes.

### Local evidence

Mac Clang C++20 with -DNDEBUG -Wall -Wextra -Werror -pedantic -fno-fast-math.
Build the repository-relative Fixed.cpp and FixedMath.cpp under engine/core,
engine/sim/Simulation.cpp, engine/data/Json.cpp, engine/world/SpatialWorld.cpp
and engine/world/TriangleCollision.cpp into each mode's own object folder.
Use the external build directory with the temporary Lab.h and Harness.cpp.

```bash
for mode in 0 1; do
  clang++ -std=c++20 -O0 -DNDEBUG -Wall -Wextra -Werror -pedantic -I. -Ilibraries/include \
    -I"$BUILD_ROOT" -DAIVERSE_NUMERIC_FLOAT="$mode" -ffile-prefix-map="$PWD"=. \
    -fno-fast-math "$BUILD_ROOT/Harness.cpp" -DALL_DEMOS \
    demos/mechanics520/{Palimpsest,Fold,Parallax,Chronos}.cpp "$BUILD_ROOT/$mode/"*.o \
    -o "$BUILD_ROOT/$mode/lab"
  "$BUILD_ROOT/$mode/lab"
done
```

Local test fixture SHA-256 6f265e90c5dd1950b6e76aa0891af108a18fcd31aad06a77c965bc0428b2696d.
Integration header SHA-256 6d9ea08bf96da681c4a4c4b15b7a2995b1c42c3b8e1679973945f8b5c6b697db.
The fixture uses 60 Hz with no input delay, a new simulation for each language,
command dispatch and enabled ECS access auditing. Canvas checks call count,
positive dimensions and label sizes of at least 24. It does not render pixels.
The same compiled binaries repeated on the clean commit with zero violations.
Four structural manifest checks and partial feature compliance passed.

```text
PASS palimpsest AIVERSE_NUMERIC_FLOAT=0
PASS fold AIVERSE_NUMERIC_FLOAT=0
PASS parallax AIVERSE_NUMERIC_FLOAT=0
PASS chronos AIVERSE_NUMERIC_FLOAT=0
PASS palimpsest AIVERSE_NUMERIC_FLOAT=1
PASS fold AIVERSE_NUMERIC_FLOAT=1
PASS parallax AIVERSE_NUMERIC_FLOAT=1
PASS chronos AIVERSE_NUMERIC_FLOAT=1
```

Return Q3/Q4 to the lab integrator. Merge with the shared Lab.h, then test
InputFlow, WebGPU, real frames and cold and repeat visits in the joint build.
The standalone branch deliberately omits the host and temporary test fixture.
No UI capture, full platform tests, merged-tree Mac gate or site release here.
