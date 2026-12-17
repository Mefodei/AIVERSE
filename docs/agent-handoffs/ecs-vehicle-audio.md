# E7 · Vehicle systems and audio presentation

Local branch feature/aiv50_vehicle_audio_ecs. Base c177411a5c6a232fa1705fdf85b8d1bdf0be2d57
includes main 78c8b66094 and the combined review tree. Initial check_ecs.py
reported 288 hits. Scope covers both vehicle headers (20 virtual hits),
both audio headers (4 maps), and the ordered audio.collect registration.
The aggregate actor scheduler belongs to the host systems workstream.
The grid movement system already declares the vehicle and race writes.

Keep input and contact components transient, consume impacts before the
next collision pass, keep race state in the World and audio state outside
saved simulation. Test generation reuse, order, access audit and restore.
No solver, save schema, numeric mode or device changes are planned.

## 2026-12-17 · Local verification

* `9feeb52d3d05cdafd4650bc200905b83c9c4efad` contains only the shared
  `engine/view/CollectEvents.h`, its GameAudio binding and one debt row
  extracted from E7.7 `e8efeab40b9e539cc0b0143d6dce47a955070b78`. Skip
  this prerequisite if integrating on top of `codex/ecs-view-strict`.
  Preserve the collector's ordered flag and presentation.collect stage.
  The event stream is outside World pools. The initial local collector
  was replaced before committing. The shared implementation passed the
  same tests. The restore hook discards queued events before replay.
* `203d0fcee23e9568ef6e794ed672309348b39e95` covers the assigned four
  files and their consumers. Relative to the prerequisite, --lower removed
  exactly 13+7 virtual_sim and 2+2 entity_map hits. The other limits
  were compared as JSON. Base 288, prerequisite 287, result 263.
  Resolve overlapping debt edits by retaining reductions from both
  branches. The view and audio sources combined without textual conflicts
  in git merge-tree against cbae2f8399. Keep both sets of manifest entries.

### Ownership and compatibility

`engine/vehicles/VehicleSystems.h` binds static systems to borrowed inputs
in `engine/actor/ActorVehicles.cpp` and `engine/game/Driving.cpp`. Clients
of the former VehicleHost, RaceHost and VehicleImpacts API must migrate
and recompile. No replacement behaviour instances, stored callbacks or
parallel drive state. VehicleRace remains immutable configuration. Race
pedals and ground contacts use a fresh detached VehicleFrame column.
Earlier collision damage is applied before the next car samples contacts.
The controller, race solver, save and hash layouts are unchanged. The
actor telemetry column in ActorModule.h also checks full handles.
See docs/driving.md, docs/races.md and the driving and racing skills.

`engine/audio/AudioEmitter.h`, GameAudio and its view adapter use detached
component columns with source generation checks. Retire a replaced or
unseen voice and invalidate loop and last-cue state on rewind. SpeechPlayer
stores speaker queues on private presentation entities. An ordered handle
index preserves full 64-bit IDs, including simultaneous generations.
The former second uint64_t lookup was a synthesis asset cache, not a
speaker key. A single sorted cache now stores the asset and recency stamp.
Lookup is logarithmic, insertion and eviction linear at most 4096 entries.
This tradeoff was tested for correctness only. No audio state enters saves.

### Evidence and follow-up

`docs/evidence/ecs-vehicle-audio-mac.json` records the run at 203d0fcee2.
AppleClang, arm64, C++20, -O0, -ffp-contract=off, one compiler at a time
in an isolated build directory. Direct object builds with dead stripping
used the sources registered in CMake. No shared build tree was modified.

- tests/ecs_vehicle_systems_test.cpp passed in deterministic and float
  modes. Each runs deep and COW rewind, generation replacement, contact
  order, race input and hash replay for 12 ticks with access audit enabled.
  tests/world/race_region_respawn_gate_test.cpp passed. Initial direct link
  missed FixedMath.cpp. Relinking with the engine implementation fixed it.
- tests/ecs_audio_collect_test.cpp passed with ordered access inspection,
  rewind, fresh tick events, detach, generation replacement, stable movement
  voice and retirement. tests/speech/speech_audio_test.cpp passed 67 checks,
  including LRU eviction and high-word speaker IDs. Mixer openDevice=false.
- Both map integrations compiled in syntax-only checks in both numeric
  modes. ActorModule.cpp passed syntax checking in deterministic mode.
  The actual aggregate actor and grid games were not run. Their existing
  scheduler registrations are outside this patch. The focused host uses
  explicit writes to VehicleDrive, VehicleOccupant, Trace and RaceState.
- ECS audit, layers, catalog of skills and structural feature check passed.
  The separate compute catalog check found three new host-control markers
  missing from its registry. Next register only these new entries, record
  their reasons and rerun checks. No change to existing GPU exceptions.
  No new bulk controller, synthesis, mixer or GPU kernel. No full build,
  Mac quick gate, device, CI or publication.

## Catalog correction and final checks

Commit 8cdb25bf0a2e7154c7eacdd95f49056cb7e90052 adds only three new
rows to engine/compute/ComputeTwinCatalog.h and docs/agents/ecs.md.
The previous catalog failure is resolved. No existing policy was changed.

- game.vehicle_dispatch covers ordered host input and collision dispatch.
  Earlier cars change contacts for later cars.
- audio.emitter_lifetime covers individual mixer handles and host commands.
- audio.speech_queue covers speaker queue ordering and serial asset
  recency updates. The existing speech render twin is unchanged.

Final evidence in docs/evidence/ecs-vehicle-audio-final-mac.json supersedes
the first local report for manifest freshness. All five focused binaries
passed again. The sixth check, compute_profile, used the repository's
device double. The compute catalog passed at 246 entries, alongside the
ECS audit (263), engine layers (zero inversions), skills (342) and
structural feature validation. The isolated test directory used 35800 KiB.
No active build, physical device, microphone or camera was used.

The shared --ready check on a clean checkout after the first handoff
reported platforms not_run and older ECS reports with differing source
trees, including E8 and physics. Keep the cross-platform gate and the
existing reports. The integrator must rerun the common suite on the final
tree. No claim of release readiness from this local verification.

Integration on E7.7 uses 203d0fcee2, a18a2103cb, 8cdb25bf0a and this
record in order, skipping 9feeb52d3d. Otherwise include the prerequisite.
Retain existing actor host access declarations from their owner and the
grid movement writes to VehicleDrive, VehicleOccupant and RaceState.
