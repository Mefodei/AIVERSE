# Rule exhibits · 5.2.0

Branch feature/aiv520_rules_lab from 3a6fcad1607661c1fc0476952de7a6cc9f80df3a.
[Gameplay plan](../gameplay/mechanics-5.2.md). Native lab adapters for NEXUS,
OATH, GLYPH and FORENSICS use the shared Lab.h interface, ECS state and
two validated host actions. The lab integrator owns that interface,
InputFlow, graphics, reset, browser build and visual acceptance.
Check real Simulation transitions and both languages through a headless
Canvas consumer on Mac before handing these files back.

## Native interactive rehearsal

Stage a2000df3ebb910f653847f2835dec35bb01906ef. Four files under
demos/mechanics520, four partial manifests and the matching gameplay
plan entries. The branch requires the integrator's shared Lab.h. A
temporary identical copy was used during local verification only.

- Nexus.cpp uses routeNexusDamage, DamageQueue and addDamageResolutionSystem.
  A 20-point strike produced 90 and 90 HP, then 70 and 90 after disconnect.
  Relinking produced 60 and 80. The next shot starts a fresh trial when
  the target lacks enough HP to demonstrate a complete split.
- Oath.cpp uses inventory equipment receipts and settleOathUses. An arrow
  was blocked, drawing a sword broke the oath, the next arrow hit and
  sheathing renewed protection. The last shot counted as a second block.
- Glyph.cpp uses observeGlyph, glyphCommand and applyGateLockCommand.
  A single known sign could not open the door. After both observations,
  speaking the phrase opened, closed and reopened the gate. The host
  tracks one occupied cell without a separate navigation dependency.
- Forensics.cpp stages a unique item through transferEvidence and IMPRINT.
  Six independent SOCIETY contact topics expose only investigation counts.
  Alternating testimony and alibis yielded 50, 33, 50, 40, 50 and 42 percent
  support. Repeating the first witness or alibi left 42 percent unchanged.

A temporary headless C++ probe on Apple Silicon used the real Simulation
at 60 Hz with a validated command adapter and a bounds-checking Canvas
stub. Clang C++20 with -O0 -ffp-contract=off -Wall -Wextra -Werror
-pedantic, ASan and UBSan exercised Fixed and AIVERSE_NUMERIC_FLOAT=1.
Linked engine/core/{Fixed,FixedMath}.cpp, engine/data/{Json,JsonCompose}.cpp
and engine/sim/Simulation.cpp. No extra map, physics or renderer symbols.
A preliminary separate-source run checked the action sequences. The
final probe included all four adapters together and required non-null
commandAccess. With setAccessAudit and setAccessDiscovery enabled it checked
declared reads, writes, resources and structural changes for commands and
tick systems. All four passed with ordinary and COW worlds in each mode,
including a repeat on the stage commit. Both language variants drew after
each tick, labels were at least 24 units, metadata passed length limits
and tested actions changed status on the first tick. Text hitboxes and
glyph coverage need real frame inspection.

Next integrate the shared host, run InputFlow and WebGPU checks in a
browser and capture cold and repeat visits. Web layout, screenshots,
browser compatibility, CI and merged-tree Mac quick were not run here.
No site publication or release readiness change.
