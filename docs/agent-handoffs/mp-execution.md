# Multiplayer wave one — simulation execution

Version 5.1.0, branch `feature/aiv510_mp_execution`, stage `4d14895b0696eea7b6372c85cb94664565e16ea3`.
Base `9005db33054a252fed2ce7c66bfc96f1254005b6`.

`engine/sim/Execution.h` and `engine/sim/Simulation.h`, `engine/sim/Simulation.cpp`
store host-selected world roles outside snapshots and checksums. Set
`SimConfig::role` before constructing the simulation. Unspecified legacy
worlds default to offline and can bind to a peer session once if local
physics was never enabled. Explicit roles cannot switch on attach.

| Role | Input | Simulation |
|---|---|---|
| Offline | Local | Owns the world |
| Authority | Host-validated commands | Owns the world |
| LockstepPeer | Session-controlled seats | Confirmed and predicted frames via rollback |
| ReplicaClient | Routed to the server | Presentation and host-owned prediction |
| Mirror | Routed to the city server | Presentation |
| Replay | Recorded commands | Playback, no player submission |

The trusted host must validate incoming commands and control access to
the world and its adapters. Role checks do not authenticate transport.
A disconnected peer cannot fall back to local input or local physics.
The LAN relay remains separate from the local lockstep simulation.
GPU-TWIN: exempt — command routing and admission are host control flow.

Entry points include `apps/client/GameClientMatch.cpp`, `apps/client/GameClient.cpp`,
`apps/client/Lobby.cpp`, `apps/server/GameData.cpp`, `engine/net/NetClient.cpp`,
`engine/net/Rollback.cpp`, `engine/net/city/CityMirror.cpp`,
`engine/net/city/CityNet.cpp` and `engine/net/authority/Session.cpp`.
Physics admission uses `engine/game/GameCore.cpp`,
`engine/physics/StaticBoxSimulation.h` and `engine/view/game/DeformationMesh.cpp`.

`git diff --check origin/5.1.0` and the staged private-path scan passed.
The wave integrator owns the shared build. No local runtime test executed here.
Next run `mp_execution` from `tests/mp_execution.cpp` and the new
`aiverse_mp_execution_tests` target in `CMakeLists.txt`. Run
`ecs_cow_rollback_session_test` from `tests/ecs_cow_rollback_session_test.cpp`
and `aiverse_net_tests` in a deterministic build. Check the client, server,
City and actor authority adapters on the integrated tree.

## Admission review

Follow-up `771287a474067b91ea4e4e693cb609f6c2b6a4ef` prevents
`engine/sim/Simulation.h` from adopting an implicit offline world with
queued commands. Explicit peers can still restore a pending buffer.
`engine/buildings/BuildingWorldRuntime.h` and `engine/world/ActorPersistentSession.h`
now require local authority. `engine/net/physis/PhysisRemoteServer.h` gates
journal admission and reconciliation before writing an intent.

Staged privacy scan and `git diff --check origin/5.1.0` passed. No local
build or runtime checks here. Integrator to run `mp_execution` and
`physis_remote_edit` using `tests/mp_execution.cpp` and
`tests/physis_remote_edit_test.cpp` along with the deterministic rollback tests.
