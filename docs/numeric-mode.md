# Numeric mode: optional fixed point

Owner rule (2026-12-12): fixed point is optional. It only makes sense where several machines re-run the same
simulation from inputs. Rule text: `docs/agents/contracts/architecture-common.md`, GPU twin section.

## Modes

| Mode | `Real` is | Use when | GPU twin check |
|---|---|---|---|
| `deterministic` | `Fixed` (Q47.16 in int64) | lockstep multiplayer, rollback over inputs (`engine/net/Rollback.h`), input replays / checksums shared between machines, server re-simulation of a player's input, worlds rebuilt from a seed or command log on another device | bit for bit (`engine/spatial/GpuFixedPoint.h`) |
| `float` (project default) | `FloatReal` (double) | single-player games, multiplayer with an authoritative server, everything else | stated tolerance |

The mode is a build-time choice for the whole build (engine, game, plugins): CMake
`-DAIVERSE_NUMERIC_MODE=deterministic|float` defines `AIVERSE_NUMERIC_FLOAT=0|1`. The project's choice lives in
`game.json` `simulation.numericMode`; the build skill asks for it (`skills/workflow/aiverse-release-build/SKILL.md`,
step 3e).

## Writing code for both modes

- Simulation code uses `Real`, `Vec2`, `Vec3` (`engine/core/Fixed.h`) and the `fx*` helpers (`fxSqrt`, `fxAbs`,
  `fxMin`, `fxMax`, `fxClamp`, `fxSinTurns`, `fxAtan2Turns`, `fxNormalize`, `fxCross`, `moveTowards`), which exist
  for both scalars.
- Constants and data: `Real::fromRatio`, `Real::fromInt`, `Real::parse`, `3_fx` (a `Real` literal in either mode);
  `Fixed` values convert into `Real` exactly. Floating-point data (render, import, authoring) enters through
  `realFromDouble(d)`.
- Hashing and checksums: `value.bits()`, never `.raw`.
- Integer algorithms (hash keys and vertex welding, centimetre grids, exact predicates, integer GPU-twin buffers,
  network quantization) read a `Real` as a Q16 integer with `q16(v)` and build one with `fromQ16(i)`, `kQ16One`,
  `kQ16FracBits`. In the deterministic mode these are exactly `raw` / `fromRaw`; in the float mode the value is
  rounded to 1/65536 (saturating) at that boundary only. Simulation maths uses `Real`, not the bridge.
- Never touch `Fixed::raw`, `fromRaw`, `Fixed::kFracBits`, `Fixed::kOne` outside `engine/core`. The CTest
  `numeric_mode_debt` (`tools/numeric/check_numeric_mode.py`, counts in `tools/numeric/numeric_mode_debt.json`)
  counts those and the Q16 bridge per file; both only shrink. A new integer algorithm that needs the bridge records it
  with `--write-baseline` and says why in its handoff.
- Bit-exact goldens (hashes of simulation results, recorded checksums) are checked only when
  `kDeterministicSimulation`; float builds check the same behaviour by tolerance or by invariants.
- `Fixed` by name, `FxVec2`, `FxVec3`: only for values that must stay deterministic in every mode (network input
  quantization, data hashes, exact geometric predicates that an area keeps on integers on purpose).
- `kNumericMode` / `kDeterministicSimulation` (`engine/core/NumericMode.h`) let protocols refuse the wrong mode
  (lockstep and rollback sessions, cross-machine replays).

## Migration status

Done in 4.1.0: the whole engine builds and passes its tests in both modes. Configure a float tree with
`cmake -DAIVERSE_NUMERIC_MODE=float`; `aiversebuild --numeric-mode deterministic|float` overrides the project's
`game.json` choice (default: the project's `simulation.numericMode`, else `float`; a lockstep project refuses `float`).
CMake's own default stays `deterministic` so existing engine trees and goldens keep their bytes.

| Area | Status |
|---|---|
| engine/core (Fixed, FixedMath, FixedMatrix, FixedQuaternion, FixedLinear, FixedQR, FixedNumerical, FixedCurves, FixedInterpolation) | both modes |
| every engine area, NAV and SPATIUM included (`Fixed` renamed to `Real` with `tools/numeric/migrate_to_real.py`; representation uses rewritten to the Q16 bridge) | both modes |
| protocols: Replay v3 mode + build id, network handshake, Rollback refusal | done in lockstep-module (`docs/lockstep.md`) |
| saves and hashes (Archive / Hasher codecs for FloatReal, save version 15 records the mode, deterministic builds refuse float saves) | done (4.0.0) |
| aiversebuild `--numeric-mode`; MCP `lockstep_project_get` / `lockstep_project_set` show and set `simulation.numericMode` | done |

Tests in the float build:

- Suites of lockstep, rollback over inputs, the lockstep match server and the voice relay that rides it
  (`aiverse_net_tests`, `aiverse_battle_tests`, `ecs_cow_rollback_session_test`, `building_native_world_lockstep`,
  `voice_net`, `voice_chat`, `aiverse_remote_tests`) are disabled in a float tree (`CMakeLists.txt`, block "Numeric mode"); the rollback
  cases inside `actor` return early.
- Bit-exact goldens (`tests/NumericCheck.h` `goldenEq`, the `lua_port_parity` baseline, recorded digests) are compared
  in the deterministic mode only; float checks use `realNear` / `vecNear` or invariants.
- Integer GPU twins (Q16 kernels) are checked against the double CPU reference by a stated tolerance in a float
  tree: ORCA velocities within 1e-3 for 99% of agents (`tests/render/nav_gpu_orca_fixture.h`, twin bench), the game
  ORCA switch within 5e-2 world units over 24 ticks (`tests/compute/GameOrcaGpuCheck.h`), cube-sphere cells equal or
  adjacent, at most 1% differing; sphere-route clearance walks equal except corner grazes (stop cells adjacent, at
  most 5%), other differences at most 1% (`tests/render/spatium_gpu48_fixture.h`). Twins with a float kernel
  (`engine/compute/GpuReal.h`, LIQUA) keep their own tolerance.
- Known float-only behaviour: timers that sum tick lengths treat a remainder under 1 ns as elapsed
  (`engine/mechanics/AttackTiming.h`); time-series recordings keep the exact Q16 text value of every sample
  (`engine/core/TimeSeries.h`).

Plan and audit: https://claude.ai/artifact/JkMuke1F8P2BnvbLkHkJed
