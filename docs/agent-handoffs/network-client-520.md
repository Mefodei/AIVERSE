# Workshop network client · 5.2.0

Branch feature/aiv520_net_client starts at 3ee970e7961915f8d09af0f502026dc990da0c17.
Continue the [native action checks](mechanics-520-actions.md) with an
in-process GameCore reference and a predicting RollbackSession client.
Submit all nineteen Workshop cards, delay and duplicate authoritative
batches, check overlapping actions, compare every confirmed tick and the
match result under full and incremental snapshots. The version integrator
owns CMake, the shared project and the other seven feature manifests.

## 2026-12-20 · a6965e1d3e456bf263fc3468bd7a909728b673cc

`tests/libraries/mechanics520_network_tests.cpp` uses the shipped Workshop
rules and map without changing their victory condition. One local GameCore
simulation is the reference. The other submits kCmdScript through the
RollbackSession sink and predicts the player’s commands. The loopback
connection carries InputFrame with 50 ms one-way latency. The fixture
models the server carrying late input to the next tick. Authoritative
TickBatch messages are delayed through prediction windows of up to eight
ticks, delivered twice and decoded from the real wire representation.

The test compares every confirmed checksum with the reference and across
both snapshot modes. It checks access violations, command receipts, duplicate
delivery, checkpoint availability and rejection of incorrect hashes. The
result must remain pending until its tick is confirmed. Active checks cover
magnet motion, a shadow pin during resonance, and rollback of a predicted
panel restoration while an echo and the enlarged object remain live.
No change to the runtime, wire protocol, save format or public API.

### Local evidence

On Mac arm64 deterministic Debug, read the cached compile and link lines
with `ninja -t commands aiverse_mechanics520_actions_tests`. Compiled only
the new source with the same options plus `-Werror` into a separate external
build directory. Substituted that object and the output path on the link
line, retaining the generated registry and libaiverse_net. Ran
`"$B/network" examples/native/mechanics520` before and after the commit.
An initial assertion expected a resonance rise one tick too early.
Tick 13 now checks active excitation and tick 14 checks the threshold.

| Snapshot mode | Accepted cards | Denied requests | Duplicate batches | Rollbacks | Ticks replayed | Confirmed ticks | Result | Final hash |
|---|---:|---:|---:|---:|---:|---:|---|---|
| Full | 19 | 5 | 755 | 9 | 34 | 6001 | Draw | 6100ea97512df271 |
| COW | 19 | 5 | 755 | 9 | 34 | 6001 | Draw | 6100ea97512df271 |

The four partial manifests, numeric mode, ECS-only, twin catalog and
privacy checks passed. See the [gameplay plan](../gameplay/mechanics-5.2.md).
Next register a deterministic CTest linking AIVERSE::gameplay_native,
aiverse_game and aiverse_net with `examples/native/mechanics520` as its
only argument. Float returns skip code 77 because lockstep requires
deterministic arithmetic. Float, full Mac quick, remote CI and a hosted
server session were NOT RUN. The fixture models late-input admission
in process and does not cover transport reconnect or server matchmaking.
