# Driving (the top-down hero at the wheel)

The hero of a top-down game (docs/direct-control.md) gets into vehicles and drives them. There is **one vehicle system**
for every host (AGENTS.md "no genre split"): `engine/vehicles/Vehicles.{h,cpp}` (target `AIVERSE::vehicles`) and the
race adapter `engine/vehicles/VehicleRace.{h,cpp}`. The vehicle dynamics are the controllers of the
vehicle-controllers library (`engine/mechanics/VehicleControllers.h`, docs/mechanics-packages.md
§ Vehicles). Tests: `aiverse_tests driving_`, `traffic_`; FPS `typedVehicles`, `raceMode`.

## The vehicle system (engine/vehicles)

- **Components.** A vehicle is an entity with `vehicles::VehicleDrive`: the controller state (metres, library yaw),
  `driver` / `player`, `doorUntil`, `locked`, `deck` (level), `autopilot` + `pilot` pedals, a seat list state
  (`seats`, for types with passengers / gunners) and the transient seat `requests`. Whoever drives carries
  `vehicles::VehicleOccupant` (the car and its last pose), so the driver is put out where the car was when the
  car entity disappears.
- **Types.** `vehicles::VehicleType` (`type` = the host's id, `length` / `width` in host units, controller def,
  optional seat list) in `vehicles::DriveRules`: the rules block `driving` (`parseDriving`, grid maps) or
  `actor.vehicleTypes` (metre maps: metres, seat lists, crash 8 m/s x 10) become the same list.
- **One step** (`vehicles::stepVehicles`, ascending entity index): pedals = race session > the driver's controls
  (shared mappings, mechanics/VehicleDrive.h) > a host bot (traffic) > autopilot > parked; empty resting vehicles
  sleep, step the controller and resolve ordered `VehicleDamage` events before the next sweep.
- **Host systems** in `engine/vehicles/VehicleSystems.h` use a fresh `vehicles::VehicleFrames` pool each tick.
  A `VehicleFrame` component holds the chosen pedals and ground contacts for one full entity handle.
  Keep the pool local to this tick. After earlier impacts, sample contacts immediately before stepping each car.
  The static systems receive borrowed world and host references. Bind `active`, `driverPedals`, `botPedals`, `parked`, `controllable`,
  `ground` (height / normal), `sweep` (body against the host's static world and other bodies), `placed` (host pose,
  occupants), `damage`. Hosts today: the grid map (`engine/game/Driving.cpp`: cells <-> metres, three-circle sweep
  over grid / units / colliders / decks, the hero's stick, `kCmdDirectControlEnter`) and the metre map
  (`engine/actor/ActorVehicles.cpp`: `collision_` casts, `groundBelow`, seat-list glue). A new host implements this
  set of systems and uses the same controller step.
- **API for traffic and scripts**: `vehicles::setAutopilot` / `clearAutopilot` / `setLocked` / `isLocked` /
  `speedOf` / `vehicleOf(driver)` / `vehicleEntities` (the grid-map `Driving` wrappers call them).

## How it works

- **Vehicles** are ordinary units of the types listed in `driving.vehicles`, placed by the map or spawned later.
  Each gets a `VehicleState` (metres; `metersPerCell` converts) and `kUnitPossessed`, so RTS orders and the
  movement system leave it alone. A parked car holds its handbrake.
- **Getting in / out.** `kCmdDirectControlEnter` (no units, no parameters; Lua / MCP `topdown_enter`) toggles: on foot the
  hero gets into the nearest free vehicle whose body is within `enterRange`; at the wheel he gets out when the car is
  slower than `exitSpeed` and a spot next to it is passable (driver's door = left side first, then right, rear,
  front). While driving the hero is off the map (`kUnitInCargo`: not hit, not targeted) and follows the car.
  The vehicle keeps its owner. `doorUntil` (tick) tells the view how long the driver's door stays open (`doorTime`).
- **Pedals** come from the hero's sticky `kCmdDirectControl` input. `"controls": "tank"`: stick up the screen = throttle,
  down = brake, then reverse; sideways = steering (right on screen turns right). `"stick"`: the car turns toward the
  stick direction and accelerates (touch). The fire bit is the handbrake.
- **Collisions.** The body is three circles along the car (`length`, `width` in cells). Blocked cells push it out
  and take the speed into the wall (`crash.restitution`); impact speed above `crash.minSpeed` (m/s) damages the car
  by `crash.damage` per m/s. Car against car shares the push and exchanges the closing speed, both are damaged.
  Other ground units are run over above `runOver.minSpeed` (`runOver.damage` per m/s, credited to the driver);
  slower, they are pushed aside. Units that never move (`move.speed` 0: trees, posts) are solid like walls. Sub-steps of a quarter cell, so nothing tunnels.
- **Parked cars sleep.** A vehicle with nobody at the wheel (and no traffic driver) that stands still is not stepped
  or swept at all; a collision gives it a velocity and wakes it. A city with hundreds of parked cars costs the same
  as an empty one.
- **Wrecks.** A destroyed vehicle throws its driver out on the spot with `wreckDamage`.
- **State / determinism.** `VehicleDrive` / `VehicleOccupant` components (saved with the RTS pools; the RTS
  hash keeps the former layout: count, then per vehicle entity, driver, player, door, [deck], controller, flags,
  pilot), decks in the `DrivingDecks` resource, the race in the `RaceState` resource; all copied by rollback
  snapshots. Fixed maths only. Games without the block keep their checksums. Saves written before the vehicle
  system (stage B, 2026-11-21) do not load.

## Races

A map `"race"` block makes the map's cars race (the shared race capability, [races.md](races.md)): racer `i` is the
`i`-th car (entity order) of player `i + 1`, whose hero is seated in it at the start; players marked `"bot"` or
without a hero race with the race bot. Adapter: the shared `vehicles::VehicleRace` (engine/vehicles/VehicleRace.h);
the grid map only seats the racers (`Driving::Seats`); state: `vehicles::RaceState`, hashed and saved only on maps
with a race. Tests: `aiverse_tests driving_race_`.

## Computer drivers

`vehicles::setAutopilot(world, vehicle, VehicleInput)` (grid map: `Driving::setAutopilot`) gives a vehicle nobody drives its pedals (throttle, brake,
steer, handbrake); `clearAutopilot` parks it again. It is simulation state (hashed, saved): call it from a system or
a script effect, never from the view. A hero who gets in takes over, and the autopilot input applies again when he
gets out. A parked car at rest is skipped by the controller, a car on autopilot never is. Traffic and traffic lights
are built on this by their own module; the city planner's `"city"` block of the map has the road graph.

## Levels: bridges over roads and tunnels

The map grid is one floor. A second floor is described on the map as a list of decks:

```json
"decks": [
  {"id": "ring_over_avenue", "width": 2, "path": [[40.5, 60], [40.5, 63, 5], [40.5, 71, 5], [40.5, 74]]},
  {"id": "hill_tunnel", "width": 2, "path": [[80, 20.5], [83, 20.5, -4], [95, 20.5, -4], [98, 20.5]]}
]
```

`path` is the centre line in cells (`[x, z]` or `[x, z, height in metres]`), `width` is the room between the
walls in cells. Both ends are open mouths at ground height.

- A car gets on when any part of it enters a mouth (the last 1.5 cells at either end) and gets off when the whole
  body has left through an end.
- On a deck the car is held between the deck's walls (railings, tunnel walls) and the grid is ignored: a tunnel
  runs under blocked cells, a bridge over water or over another road.
- A car deep on a deck (further than 1.5 cells from both ends) does not touch cars, people and posts on the
  ground or on another deck, and they do not touch it. Near the mouths everybody collides as usual.
- The hero cannot get out deep on a deck and cannot take a car that stands there.
- `Driving::deckOf`, `deckIndex(id)`, `height` (metres above the ground, for the view) and `setDeck` (a traffic
  system spawning a car inside a tunnel) are the code API. The deck of every car is part of the checksum and of saves.

What the map has to respect: the ground at both mouths is passable, and no other road crosses a deck closer than
two cells to its ends (a car crossing a mouth sideways would be taken onto the deck).

Not done yet for levels: people on foot (they still walk on the one-floor grid, so a bridge over a river works for
them, a tunnel and a bridge over a road do not), and the view does not lift a car to the deck height yet.

## rules.json

```json
"driving": {
  "metersPerCell": 4, "enterRange": 1, "exitSpeed": 3, "controls": "tank", "wreckDamage": 30, "doorTime": 0.5,
  "crash": {"minSpeed": 4, "damage": 5, "restitution": 0.2},
  "runOver": {"minSpeed": 3, "damage": 20},
  "vehicles": {
    "sedan": {"length": 1.1, "width": 0.5,
              "wheeled": {"massMilli": 1200000, "maxSteerMilli": 100}}
  }
}
```

`wheeled` takes the library's keys (torque curve, gears, grip curves, wheels, `suspension`, ...); omitted ones keep its
defaults. `"surfaces": {"cobbles": {"gripMilli": 800, "rollingMilli": 1500}}` adds or overrides road surfaces; map
`"surfaces": [{"surface": "grass", "min": [x, z], "max": [x, z]}]` (cells, later zones win) puts them under the wheels
on the ground level (decks keep the default). Cars push each other apart through the shared pair rule
(`vehicleResolvePair`).

## Client and handling data

- **Camera.** At the wheel the hero is off the map, so the top-down camera follows his car (`ClientDirectControl.cpp`);
  speed zoom and velocity look-ahead are in docs/direct-control.md.
- **Wheels.** View `procedural` type `"steer"` turns a node about its `axis` (default y) by the vehicle's steering
  angle (`VehicleState::steer`, `SceneObject::steer`), clamped to `limit` degrees; list it before the node's `"wheel"`
  entry so the wheel rolls in its turned frame. Mirrored (left) wheel nodes need the opposite spin axis.
  Test: `driving_steer_procedural_turns_front_wheels`.
- **Suspension (V1 visuals).** A type with `wheeled.suspension` is drawn with its sprung body: the view reads the
  controller's body (`vehicleBody`: pitch, roll, heave) every tick, blends the last two ticks with the position's
  alpha (`SceneObject::vehicleBody`, `GameScene::vehicleBodyTracks`) and premultiplies the model by
  `view::vehicleBodyFrame` (engine/view/VehicleBodyPresentation.h): pitch and roll about the centre of gravity
  (`cgHeight`), the body lowered by heave minus the static sag (the model is authored at rest). Wheel nodes follow
  their springs with view `procedural` type `"suspension"`: `{"type": "suspension", "node": "wheel_front_right",
  "wheel": 1}` (the definition's wheel index; default wheels 0 front-left, 1 front-right, 2 rear-left, 3 rear-right)
  moves the node along `axis` (default y) by compression minus sag, converted to model units of the type's `scale`
  and the import fix; `amp` (default 1) corrects a node with its own parent scale. Without that entry the wheels stay
  fixed to the body. Planet placements and Studio-authored hierarchy children keep their frames (children follow the
  parent's body). No skid marks, dust or spray yet: the `vehicle-fx` library's `TyreTrails` exists but no host view
  draws it, and no ground-FX owner consumes the wheel telemetry (`locked`, `slipping`, `surface`).
  Tests: `vehicle_body_presentation`; capture fixture `aiverse_vehicle_body_capture`.
- **Per-vehicle handling.** `tools/citygen/vehicle_handling.py <project>` writes `wheeled` for every vehicle from a
  table (mass, torque, top speed, grip, steering, brakes, drive layout, reverse speed) and takes the wheel positions
  from the model's `wheel_<axle>_<side>` nodes, plus the `steer` / `wheel` procedurals. The library defaults are a
  road car: 20 degrees/s of turn at 100 km/h, 75 km/h in reverse, 0.6 s without drive per gear change at 20 ticks/s.
  Headless bots steer the player's hero too: measure handling with rules `"ai": {"controller": "scripted"}`.

## Not done yet

Client: an on-screen enter button, doors, reverse wheel spin (wheels roll forward when backing up). Sim: passengers, computer drivers, skid marks and crash events for
effects and sound (the step telemetry reports brakes, locked wheels and skids: `stepped`).
Computer drivers also use rules `traffic` (docs/traffic.md) for cars nobody sits in.
