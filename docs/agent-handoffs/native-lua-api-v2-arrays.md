# E4.5 · structured strategy and workshop state · 2026-12-17

Local codex/50-e44-adapters. Source fbe5d12ecd5b42f0369e90a626e62bda95b854b8 after
c632ff07527e28bbf5e294c252e6a84bf7194a64. The integration tree at d53ed77c5b already
contains c632ff0752 through 1cf1918d6f. Take only the delta after c632ff0752 there.
Keep the integrating tree's other stage notes, reports, GPU catalog entries and roadmap items.
Regenerate the merged feed from source. This work did not modify the integration branch.

## State and wire contract

* engine/game/NativeSystem.h and Native.cpp. encoded<Logic> reads into a typed candidate,
  projects it back into the original fields and rejects mismatches before installation.
  hashEncoded may stream that same projection. Keep the existing module version and outer
  layout. No new persistent registry entry for the same payload.
* examples/native/strategy/{Definitions.h,Strategy.cpp,Probe.cpp}. Typed data for all ten
  library state machines. Preserve v4 scalar keys, optional presence, NativeBytes records
  and lexicographic order. Use the existing library validation on read. The strategy probe
  reads the current resource and reacquires it after simulation changes.
* examples/native/libraries/{LibraryDemo.cpp,Workshop.h,SystemsConsumer.cpp}. Typed workshop
  reservations, sequence, loot, stock capacity, ability, tutorial and phase. A shared, immutable
  v8 compatibility record holds startup-only outputs of the other library examples. Only
  the archive and checksum paths borrow it. Live progress has no second mutable copy.
* tests/game/native_system.cpp. Compare a typed array to the previous map representation.
  Reject an unknown array and a decoder failure and recheck the original bytes.
* docs/{ru/,}native-modules.md, docs/agents/ecs.md, skills/workflow/aiverse-lua-gameplay/SKILL.md,
  local RU/EN roadmap and feed, docs/features/{native-lua-api-v2,ecs-only-migration,gameplay-lua-to-cpp}.json.
  No edits to SDKs, renderer, E7, network, Studio, NativeAbi.h, outer save/replay code or goldens.
  Keep game.seat_dispatch and game.native_archive from the integrator's catalog.

## Verification

Focused deterministic Mac arm64 AppleClang C++20 with -DNDEBUG, -O0 -g0 and cached archives
as in ecs-only-migration-e4-4-5.md. One compiler at a time. Rebuilt affected NativeSystem
consumers and relinked test hosts. Separate -Werror -fsyntax-only without a PCH passed for
Strategy.cpp, Probe.cpp, LibraryDemo.cpp and SystemsConsumer.cpp. No full CMake build.
For the strategy probe use the skirmish template and the strategy_demo command 32768
fixture in tests/libraries/strategy_native.py. The first helper failed at its shell delimiter
and the next one tried a plain JSON parser on commented rules. Used the project's read_json
and actual NativeRegistrar, Probe.cpp and AdmissionConsumer.cpp. No change to source fixtures.

See docs/evidence/ecs-e45-structured-mac.json and its companion log for the clean SHA.
The local wire executable links both previous factories from c632ff0752 renamed only for
comparison. Use a two-pawn map, seed 3, 20 Hz and the strategy probe's command order.
Run both modules for 320 ticks in both deep and COW modes. Alternate the first writer,
compare each checksum and compare bytes at setup and after ticks 9, 29 and 242.
Load each other's files and continue. Rewind from tick 14 and compare final bytes.
Reject a damaged machine or workshop.sequence array and an extra scalar, then load the
initial save. The committed native_system test and strategy probe also passed.

Median microseconds over three alternating 320-tick runs. Combined is the median of
the paired sums and includes one checksum per tick. Unoptimized local data under varying
load. Timings are observations, not a release benchmark.

| Module | COW | Step old / typed | Checksum old / typed | Combined old / typed |
|---|---|---|---|---|
| v4 | 0 | 93235 / 75916 | 15267 / 26349 | 108502 / 102044 |
| v4 | 1 | 93167 / 75651 | 15246 / 25311 | 108413 / 100962 |
| v8 | 0 | 91060 / 64144 | 59988 / 64887 | 151048 / 129031 |
| v8 | 1 | 93475 / 64974 | 58969 / 64153 | 152444 / 129127 |

Typed ticks avoid repeated decoding. Checksums remain more expensive because the former
binary records have to be reproduced. Initial projections built both full maps per hash.
Streaming the ten strategy records and merging the sorted workshop progress with immutable
startup data reduced the overhead in the pre-commit trials. Recheck optimized builds before
setting a performance budget.

The final focused rerun includes both Lua VMs, typed and mixed v19/v20 saves, seat sidecar
versions 1–4, typed Bunker Wars rewind, Waypoints, Gather and encounter tests, 33 sample
outcomes, eight v1 cross-load pairs and three trials for both structured modules.
All 2629 lua_lab checkpoints match the pre-E4.3a controls. Seed 1 passed snapshot, disk
and fresh disk continuation for 100 ticks each, plus 9221 replay ticks, 396 commands and
461 checkpoints. Registry, layers, skills, ECS debt and local site validation passed.
Full Bunker Wars coverage from the preceding source is detailed in ecs-only-migration-e4-4-5.md.

No release sign-off. The existing income module exercises legacy hot code reload. World
Processes host adapters and SDKs belong to their owners. No external Bunker Wars game run,
relocated SDK export, session probe, float build, GPU/device, Windows, CI, full Mac quick,
push, PR or site publication. The release integrator owns the final combined build.
