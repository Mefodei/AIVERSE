# Replica field deltas in 5.1.0

Implementation a40dfd427b0836329b186a1e9065e7e3428bf2d2 on
`codex/aiv510-wave2-deltas` based on `ed349ad757`.

- `engine/net/replica/Replica.h`, `ReplicaSchema.cpp`, `ReplicaWire.h`.
  Opt into `FieldDef::delta` only for reliable String or Bytes fields.
  Schema hashes change only for opt-in classes. The ordered FieldDelta
  payload contains the field identity, an FNV-1a64 base checksum,
  prefix, suffix and replacement lengths as u16, then replacement bytes.
  The checksum detects stale baselines. Transport handles authentication.
- `engine/net/replica/ReplicaServer.cpp`, `ReplicaClient.cpp`. One old
  value per changed field covers continuous recipients until broadcast.
  New tracks and missed changes use full values. Hidden clients receive
  neither changed values nor checksums. Private data retains its own
  projection and dedicated channel. On a malformed patch the receiver
  preserves the previous value until a full refresh or reconnect.
- `engine/net/replica/EcsEntities.h` enables the shared fields projection.
  The integrator enables the equivalent field in `apps/place/PlaceProtocol.cpp`.
- `tests/replica/replica_ecs_delta_tests.cpp` includes bounded decoding,
  wire compatibility, real typed ECS projections, two loopback clients,
  late join, hidden edits, batched writes and a 100-edit byte comparison.

Clang C++20 syntax checks with -Wall -Wextra passed on the three changed
Replica translation units and the new test. Staged whitespace and local
path checks passed. No runtime results claimed here. The integrator owns
the common build, Replica and Place runs, traffic capture and manifest.
