# Physical mechanics in project maps · 5.2.0

## Delivery record

Branch `feature/aiv520_physics_project` from `8739de38e571577b031f5e73f458592a30d03eaf`. The [roadmap](../gameplay/mechanics-5.2.md) and [POLARIS](../features/polaris.json), [RESONANCE](../features/resonance.json) and [UMBRA](../features/umbra.json) manifests cover this shared authoring stage.

Map integer fields to the native Magnet, Resonator and Projection components. Install persistence only for the selected schemas. Reuse the single Simulation save format and the established force, response and shadow policies. No Box3D dependency for authoring. Test multiple owners per entity, repeated component types across entities, absent and unrelated entries, field extrema and recovery into a new Simulation in both numeric modes. GameCore assembly, the common descriptor ABI, Studio, MCP, CMake and integrated evidence belong to the combined project stage.

## Project binding stage · cb18c801c533d86b415522de1d4c91a0d8249a00

Changed `engine/mechanics/PhysicsFields.h`, `libraries/include/aiverselib/mechanics/project/PhysicsBindings.h`, `tests/libraries/PhysicsBindings.cpp`, the three manifests and roadmap linked above, and this record. The common `engine/mechanics/MechanicFields.h` came from the integrator as a temporary test include. It is intentionally supplied by the combined project branch.

During setup, call `authoring::installPhysics(sim, bindings)` once with normalized project components. The installer skips unrelated bindings and dead handles. It does not replace existing owner values. Empty selections create no pools or schemas. Each component persists in the native archive with an explicit field order and read validation.

- `polaris.magnet` v1 supports passive, north and south, susceptibility in percent, radius in centimetres and force in newtons. The radius and force caps match the owner's 10000 m and 1000000 N limits.
- `resonance.resonator` v1 maps natural frequency and half width in Hz, damping and activation threshold in percent. Both frequency fields allow 1 through 20000 Hz.
- `umbra.projection` v1 stores a local point light, a triangular plate and a floor at zero. The light is at least 2 m high and the plate at most 1.5 m high, limiting magnification to four. The assembly can call `project` without render resources.

### Verification

Apple Clang C++20 with warnings as errors, ASan and UBSan passed in both numeric modes. Run this command for each `mode` in 0 and 1, using the common header in the include tree. The actual build cached the four engine objects separately with the same flags.

```sh
clang++ -std=c++20 -ffile-prefix-map="$PWD"=. -I. -Ilibraries/include -I"$BUILD_ROOT" -O0 -ffp-contract=off -Wall -Wextra -Werror -DAIVERSE_SIM_PHYSIS=0 -fsanitize=undefined,address -fno-sanitize-recover=all -DAIVERSE_NUMERIC_FLOAT=$mode tests/libraries/PhysicsBindings.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp engine/sim/Simulation.cpp engine/data/Json.cpp -Wl,-dead_strip -o "$BUILD_ROOT/binding-$mode"
"$BUILD_ROOT/binding-$mode"
```

The first probe passed a child object instead of its parent to the selection test because Json::set returns the inserted value. Corrected the fixture and reran both modes. Each exercised independent schema registration, repeat setup, missing and malformed fields, 16 low/high combinations per mechanic on shared entities, actual force, advance and project calls before and after transfer, rejection of malformed component payloads and rollback of a truncated save. Loading into a freshly initialized Simulation reproduced the exact bytes and checksum within each mode. No cross-mode or cross-device claim.

`python3.12 -B tools/layers/check_layers.py`, `python3.12 -B tools/ecs/check_ecs.py .`, `python3.12 -B tools/compute/check_twin_catalog.py` and partial manifest validation passed. Next integrate the shared ABI, GameCore setup, CMake test registration, authoring surfaces and fresh evidence. Box3D handles, live threshold output and pin state are outside this configuration schema. Studio, MCP, CTest, merged-tree Mac quick, non-Mac targets and publication NOT RUN on this branch.
