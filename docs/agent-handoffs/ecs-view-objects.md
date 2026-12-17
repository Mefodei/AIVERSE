# E7 · Presentation entities for the GameScene adapter

Continue the ECS presentation roadmap on 5b6b5111eeec08c684dec2c782ee802b403f9020.
Use one detached Pool for the ordered scene components. Preserve the simulation
handle separately. Verify real native hooks, preview rows, stable iteration,
generation changes, copy and move, rollback and repeated-frame throughput.

## Delivery

Implementation f73c53c3db8b47c564cfa1c1e56bd959ee77d0c0 on
5b6b5111eeec08c684dec2c782ee802b403f9020. Evidence d47dd9acce92ccd6ea0bde78e1fd2baab1e6e9b0
in docs/evidence/ecs-view-objects-645.json and .log.txt. The affected
manifests are ecs-appearance-history and structure-upgrade-appearance.

engine/view/SceneHistory.h keeps the ordered presentation rows in one
detached Pool<T>. Every append installs an Entity, even when the source
is anonymous or duplicated. Borrow from objects only until the next
structural change. entityAt returns a presentation handle for that frame,
find checks the generation, clear retires the frame. Copies are independent
snapshots with the same local handles. Moves transfer the snapshot and
retire the source handles. Never pass local handles to the simulation.
No second copy of the object vector exists.

engine/view/game/GameView.h preserves SceneObject.entity as the exact
simulation reference, including dead fog records and null previews or native
bodies. The internal GameScene layout changed. Rebuild all C++ consumers.
External NativeModule and its Body layout are unchanged. apps/client/ClientFx.cpp
and apps/editor/Editor.cpp borrow the contiguous component column for FX.
The one editor vector reserve hint was removed. Pool clear retains capacity.
The first Editor.cpp syntax check exposed stale GameState.vision and players
reads. The editor now uses the same side vision and economy owners as the
client. See docs/editor-unification-handoff.md.

engine/core/ECS.h adds only a nonvirtual sequential append operation.
It checks the next contiguous slot and rolls back incomplete column growth.
The existing Pool layout and other methods are unchanged. These lifetime and
membership operations fall under the existing render.scene_history exemption.
No arithmetic kernel, scheduler, simulation state, module ABI, shader or
wire format changed.

## Verification

The report uses B for the read-only Mac 1a28b0babf cache, S for the
renderer3d-model-passes-mac renderer objects and U for the isolated adapter
outputs on the designated volume. The intervening cache checkout update was
documentation only. Rebuilt nine GameScene view units against the new
headers. Linked the current tests/game/scene_history.cpp with those objects
ahead of the existing archive and the seven separated model files and
submission unit. The original fixture plus the following checks passed.

- Real GameCore with two kHookScene bodies and a simulation unit. Exact
  source generations, invalid sources, duplicate IDs and order, borrowed
  addresses, editor-style persistent keys, deep copies, moves, reuse and
  stale handles after clear. Deep and COW rollback, checksum and archive parity.
- Dense append rejected paged, invalid, nonsequential and repeated slots.
  Throwing copy left membership intact. Aliased input survived reallocation.
- All six assertions extracted from the production upgrade appearance test
  in tests/tests_world.cpp passed against the rebuilt adapter.
- Separate syntax checks passed for ClientFx.cpp and GameClient.cpp using
  hosted-client flags and Gallery.cpp and Editor.cpp using modelview flags.
  No editor process, interactive preview or physical device was run.
- ECS reported 69 known hits in 5 files and none new. Layers, compute twin
  catalog and genre checks passed.

## Measured cost

Each comparison refills and scans 8192 objects 64 times after warm-up.
Nine alternating pairs checked equal sums and stable backing storage. The
first generic Pool::emplace probe on arm64 -O3 took 18095 us versus
11231 us for the vector. A compiler-specific inline experiment still took
14374 versus 9275 us and was discarded. Four isolated sequential append
probes took 9936–10213 us versus 8904–9039 us. Final measurements below.

- Mac arm64 -O3, 9432 us vector and 11002 us components. Difference
  +24.5 us per refill and scan, +16.6 percent.
- Mac x86_64 Debug under Rosetta, 82201 us vector and 134816 us components.
  Difference +822 us per refill and scan, +64 percent.

This costs more than the vector. It measures component storage and iteration
only, with no GPU time or FPS claim. The combined quick gate, full C++ rebuild
and platform verification remain with the integrator.
