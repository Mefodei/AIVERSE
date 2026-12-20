# TRANSMUTE property exchange

To open a gate, put enough weight on its pressure plate. If a 1 kg coin is already there, swap its mass with a 9 kg weight. In the [demo](https://chromealex.github.io/AIVERSE/demos/transmute/) you can also lend the floor a spring’s bounce for six seconds and compare the rebound heights.

Both scenes run the same AIVERSE C++ code on desktop and in the browser. The browser requires WebGPU. You can also run the desktop sample on machines without browser WebGPU support.

## Setup in Studio

On a saved map, choose two objects owned by the same player. For each one open Inspector → Add Component → Gameplay → TRANSMUTE. GameCore requires two living entities for this command. Static colliders do not qualify.

1. Set mass between 0.001 and 10,000 kg and restitution between 0 and 1. Keep initial values inside the bounds you choose.
2. Allow the source to send and the target to receive. Enable both permissions on each endpoint for exchanges in either direction. Copying restitution also requires allowCopy at both ends. Mass can only be exchanged or transferred.
3. Set starting credits and cost. With 5 credits and a cost of 2 the sender has 1 credit left after two actions. A rejected request costs nothing.
4. Set maxDurationTicks. With caps of 10 and 4, valid durations are 1 to 4 ticks. When both caps are zero, duration 0 means a permanent change. Save the map and start a fresh simulation.

## Transfer 3 kg for two ticks

Include engine/game/TransmuteMap.h and engine/mechanics/EcsTransmuteHost.h. This example uses the entities at map indices 2 and 3. Their masses become 6 and 4 kg. Both mass fields lock until the transfer expires. Restitution remains available. Start the sequence at 1 and increment it on each success for that source and field. To cancel early, submit BodyAction::Cancel with the original pair and sequence, zero amount and zero duration. A replacement entity never inherits a deleted participant’s lease.

```cpp
using namespace aiverse;
namespace tx = aiverse::lib::mechanics::transmute;
const auto& live = aiverse::game::mapPlaced(sim.world());
sim.submit(tx::bodyCommand(aiverse::game::kCmdTransmute, 1, tx::BodyField::Mass,
    tx::BodyAction::Transfer, {live.at(2), live.at(3), 3_fx, 1}, 2));
```

## Delayed commands

For deterministic multiplayer, submit actions through sim.submit. Each source tracks mass and restitution separately. Start at one and reuse the next number if the action is rejected. To cancel, send the original pair and sequence number with zero amount and duration.

RollbackSession replays the affected tick when input arrives late. Repeated confirmed history costs no additional credits. The browser demo runs locally. The ecs_transmute_gamecore_test case exercises the network path.

## MCP / AI Graph

For automation, call transmute_get for the map, revision and current settings. Pass entityId, map, revision and patch to transmute_set. Refresh the revision after every change. The example AI Graph at examples/native/transmute/ai/transmute.json tests whether the plate needs more mass and proposes action 1. The binding in TransmuteIntent.h builds an ordinary command. The simulation enforces permissions and charges the sender.
