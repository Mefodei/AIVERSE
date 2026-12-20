# ECS replication wave one

Implementation 9be5d99608382df0c3ac67ad552d664f97caf3e6 on
`feature/aiv510_mp_replication` for 5.1.0.

- `engine/net/replica/EcsReplica.h` binds live ECS generations and Replica
  incarnations. Owner data uses a dedicated ordered channel with leases.
- `engine/net/replica/Replica.h` and `engine/net/replica/ReplicaServer.cpp`
  handle ownership changes, slot cleanup, visibility rechecks and reliable
  field repair on cancelled removal.
- `tests/replica/replica_ecs_tests.cpp` exercises two loopback clients,
  private projections, ownership transfer, reconnect, reuse of ECS and
  Replica ids, and visibility revoked between broadcasts.
- `docs/replica.md` and `skills/network/aiverse-replica/SKILL.md` explain
  host responsibilities. Rebuild bindings after world restore and
  reauthorize after reconnect. A lease is local to one server session.

Staged whitespace and private-path checks passed. Compilation and runtime
tests were not run in this branch. The wave integrator owns the shared
build, `aiverse_replica_tests`, `aiverse_place_tests`, host wiring and
manifest under `multiplayer-wave-one`. Next verify the integrated host
with the selected private channel, including client cache reset on exit.
