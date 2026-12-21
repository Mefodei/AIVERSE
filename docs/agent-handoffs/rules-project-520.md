# Native rule project settings · 5.2.0

Branch feature/aiv520_rules_project starts at
8739de38e571577b031f5e73f458592a30d03eaf. The [gameplay plan](../gameplay/mechanics-5.2.md)
defines the four scenarios. Consume only normalized NEXUS, OATH,
FORENSICS and GLYPH bindings in Simulation setup. Reuse ECS owners,
support multiple capabilities on one entity and preserve state across
byte restoration. The project integrator owns the common schema header,
CMake registration, Studio and MCP.

## Native stage 3d1ecde2c5c46801d510419ef850c42ffaa9f295

* `engine/mechanics/RulesFields.h` declares map fields for the four capabilities.
  `libraries/include/aiverselib/mechanics/project/RulesBindings.h` installs the
  configured subset on existing entities. GPU-TWIN and SIMD exemptions cover
  sparse setup and individual command dispatch to existing owners.
* NEXUS pairs exactly two entities on one explicit channel. A host invokes
  `deliverProjectNexus` for authorized original hits with a strictly increasing
  world event ID. The host declares `projectNexusAccess()` plus its terminal
  damage owner's access. Send each share once through ordinary mitigation.
  A rejected duplicate must not fall through to normal damage.
  The native test uses `game::applyDamage` and `game::Unit::hp`. There is no
  automatic interception of all GameCore damage sources in this installer.
* OATH accepts one project vow per unbound entity. The installer schedules
  expiry for a standalone project vow. The owner calls `settleOaths` with
  confirmed actions, applies the returned consequence and consumes reward
  tags. A host already managing OathState keeps responsibility for settlement.
* FORENSICS preserves existing SOCIETY disclosure limits. Install an optional
  WorldProcesses SOCIETY suite first. The host supplies contacts, IMPRINT
  cells and authorized custody events. GLYPH reserves signs 1 and 2 for a gate
  phrase. Use `projectGlyphWords` and continue after the book's last observation.
  The host retains final command authorization.

## Verification

Focused Apple Clang arm64 test in `tests/libraries/RulesBindings.cpp`.
Used the integrator's matching `engine/mechanics/MechanicFields.h` locally.
The shared header is supplied by the project integration branch. Reproduce
from that combined tree with a dedicated external build directory.

```sh
set -e
for mode in fixed float; do
  extra=""
  if [ "$mode" = float ]; then extra="-DAIVERSE_NUMERIC_FLOAT=1"; fi
  clang++ -std=c++20 -arch arm64 -O0 -ffp-contract=off -I. -Ilibraries/include \
    -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections \
    -fdata-sections -Wl,-dead_strip $extra tests/libraries/RulesBindings.cpp \
    engine/core/Fixed.cpp engine/core/FixedMath.cpp engine/data/Json.cpp \
    engine/data/JsonCompose.cpp engine/sim/Simulation.cpp engine/game/GameData.cpp \
    -o "$BUILD_ROOT/rules-$mode"
  "$BUILD_ROOT/rules-$mode"
done
```

Both modes passed twice with COW off and on, using cached support objects.
The test translation unit also used `-Wall -Wextra -Werror -pedantic`.
Reversed binding order produced matching checksums. A fresh Simulation
restored the save and rejected a truncated save without changing its checksum.
An audited pure hit split 20 into 15 and 5, rejected replay across restore
and kept the next full hit local after partner destruction. A breach emitted
effect 72 once and another vow expired. The authorized witness recovered
500 per mille support. A stricter witness was denied and an existing SOCIETY
setup kept its disclosure restrictions and single system. The private phrase
survived restore and rejected a wrong player. Access discovery covered
damage, expiry, knowledge propagation and IMPRINT.

The four manifests, numeric-mode policy, ECS-only and layer checks passed.
The isolated twin catalog check reported one missing entry for RulesBindings.h.
The project integrator owns that shared catalog entry and CMake test registration.
Next verify the complete GameCore project installer and Studio/MCP round trip
in the combined tree. No full Mac quick, platform matrix or release sign-off here.
