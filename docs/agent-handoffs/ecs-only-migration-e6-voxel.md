# E6.1 · Voxel authority

Branch `claude/taiga-engine-hooks` merged main d43151bdff in
`c146796db023405151f8dec246b605ca5231f154`. Retained seasonal evidence
and the main feed. No competing voxel worktree or open voxel PR found.
Audit row 4.3 predates the move to VoxelHost. State including VoxelWorld
is already installed by setup in the simulation's World. Client::mirror_
is a replication target. Next declare commands and tick access and test
rollback, persistence and isolation. No runtime test claimed at sync.

## Implementation and audit

Implementation `dfd59dc2b1da1e91fc708df6ec9212a6cd5af677` on top of
the planning handoff `c348fa3d35`. No competing E6 runtime edits identified.
For integration use the E6 delta after c146796db0. The earlier seasonal
desktop evidence is independent.

- `games/voxel-sandbox/native/VoxelGame.cpp` declares ordered writes to
  `voxelgame::State` for both commands and the voxel tick. GameCore exits
  early for HostSystems games, before its grid command declaration. The
  voxel host owns setup data. The World resource already owns chunks, block
  updates, players, mobs, spawn and time, including in the save and hash
  paths. A second VoxelWorld resource would split authority.
- `games/voxel-sandbox/tests/game_tests.cpp` checks resource identity, both
  declarations, active access audit, isolated snapshot blocks, checksum
  change and rollback. The loopback test edits a replicated glass block
  only in Client::mirror_ and checks server block and checksum stability.
  Prediction and lighting still consume the mirror. No network, save,
  simulation algorithm, GPU catalog or SIMD changes.
- Updated `docs/agents/ecs-only-audit.md` row 4.3, `docs/agents/ecs.md`,
  the existing ECS feature and roadmap, and removed exactly the obsolete
  VoxelGame undeclared-system allowance from `tools/ecs/ecs_debt.json`.

### Remaining E6 work, source audit only

1. Row 4.2. BuildingCirculationHost keeps lifts_ and riders_ and validates
   checkpoint maps. BuildingWorldRuntime owns scenes_ with circulation
   state. Move cabin progress and rider links together. Preserve scene
   identity, rider generations, atomic restore and lockstep checks.
2. Row 5.1. StaticBoxEcsBindings covers static geometry. Dynamic objects_
   and joints_ remain in engine/physics/World.h. RagdollPhysicsBridge owns
   another physics::World in libraries/include/aiverselib/animation/PhysicsRagdollBridge.h.
   Define body, collider and joint components before changing the ragdoll
   adapter. Verify deterministic restore and body-to-bone mapping.
3. Row 5.3. engine/cloth/Cloth.h owns current and previous points, velocity
   and sleep state. The batch API consumes a span. No gameplay component
   owner found. Preserve wake, sleep and CPU/GPU history across restores.
4. Row 4.4. engine/systems still contains reusable voxel and building
   libraries. Coordinate the rename with include consumers and exports
   separately from ECS storage. No folder moves in this stage.

### Verification

`docs/evidence/ecs-e6-voxel.json` records the successful repeat on the
implementation SHA. Four local translation units (the game, session,
registration and test) were compiled sequentially with the voxel_game
target flags and -O1, then linked with cached deterministic Mac Release
libraries. The cache revision 8929b3a192 matches d43151bdff throughout
engine, libraries and games/voxel-sandbox before this patch. The first
attempt with an older GameCore archive and newer Simulation headers
failed with "vector". A coherent 112732ecdb control passed, followed by
two passes using the matching engine cache.

voxel_game passed ownership, rollback, access, determinism, digging,
building, save/load, continued ticks, night mobs, mirror isolation and
mismatched content rejection. Loopback received 1104 chunks and sent
317 KiB. ECS audit reports 310 existing hits in 140 files, none new.
Local site check passed 310 entries. No full gate, CI, push or PR.
Next run voxel_game in the combined build and coordinate row 4.2.
