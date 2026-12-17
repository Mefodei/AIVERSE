# E3 world systems

Base fef2585a98. Extract the fields, capture and creep ticks from GameCore.
Read immutable RulesConfig through the World and declare the access. Keep
the existing queries for player team and region behind the public methods.
The algorithms, initial creep pass, ordering, RNG calls and codecs stay
unchanged. Exercise declared access, COW and normal restores in ecs_derived
and compare headless Lua logs. Other GameCore systems remain under review.

a3dc426487. docs/evidence/ecs-free-world-50.json compiled four game units
and the derived fixture. The simulation tests passed. The first Lua log
comparison failed because the time-limited headless run also emitted
the final checksum at tick 160, already emitted on the interval. All
nine expected lines matched. Compare with an identically limited control
and verify the final row separately against the uninterrupted match.

f9b85007ea. docs/evidence/ecs-free-world-verified-50.json rebuilt the same
four game units and derived test. The COW and normal world checks passed.
All three eight-second logs matched the previous executable byte for byte
and also matched the full controls including the repeated terminal value.
Strict ECS and layers passed. The full combined gate is still pending.

Next stage on 0d8aec42ef moves transit and match statistics to registered
functions. The stats system must declare the optional point component
creation, read its policy once at setup and preserve the last event pass.
Flow field refresh still runs inside movement before the first path step.
Check both audited map types, component declarations and headless controls.

9431f0beb3, docs/evidence/ecs-world-stats-50.json. Rebuilt seven simulation
translation units and the derived test, then relinked headless. Both map
fixtures passed. The flat map also enables match statistics and asserts
the declared rules, modes, per-point writes and structural access.
Three eight-second Lua control logs were identical. ECS and layer audits
reported zero findings. No change to path search, match clocks or codecs.
Final combined checks and remaining GameCore services are still open.

Stage on c922327e33. Register construction, neutral units, orders,
effects and lanes as functions. Keep the route substep inside lanes,
retain the same typed host services for actions, and declare immutable
rules access. No change to scheduling, algorithms or wire data.
Include the related E2, E5 and E7 source files in the release inventory.

5fc2360df4. Mac syntax passed on all eight game units for construction,
neutrals, orders, routes, lanes and effects. The new ecs_derived access
assertions await linked verification. No merged-tree result yet.
Next separate economy, production, garrisons, send groups, settlers and
dungeon updates, preserving setup and shared action services.

ccf928ed32. The six economy and settlement translation units passed
Mac syntax and the numeric-mode audit passed without new allowances.
Next separate movement, mech, fidelity, originals, modes and combat.
Keep every tick in place and preserve shared action APIs, current
projectile algorithms, configuration reads and schedule dependencies.
Linked simulation, replay and platform tests are pending.

Movement, mech, fidelity, originals and modes follow ccf928ed32.
The first syntax run found genericSeparation was still unqualified.
Explicitly read this test switch from the host. The seven source files
and tests/game/ecs_derived.cpp now pass the Mac compiler. Next check
the combat stages and run the complete linked build.
c344e47789de0d1835a996637038474e2fd88abc

376782c92b. Compilation checks passed on Combat.cpp, ProjectilePrograms.cpp,
GameCore.cpp and GameCoreAccess.cpp. Numeric debt, layers and strict ECS
passed. Verify the complete simulation with the final vision integration
and the versioned candidate before acceptance.

f234ce4e5316f502de81a1b043c1a84b7db0bcef, ecs-50-core-order-42a1.
All 30 previous sys methods have one free definition and the 43 named
registrations keep their order. The combined check stopped at the twin
catalog because it lacked the three declared bookkeeping exemptions for
cast identity, handler setup and flash lifetime. Register them before
the next check. No new bulk compute or GPU algorithm is involved.

10323e40b640f12507bc72ac90ef9c3f4ef7a9db. The repeated structural run
docs/evidence/ecs-50-core-order-verified.json verified all 43 names in
order and all 30 free definitions, numeric debt, ECS, layers, script
bindings, catalog, skills and site. This does not certify performance
or cross-platform behavior. The first 1032-test run predates this stage.
