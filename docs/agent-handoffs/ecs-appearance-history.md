# E7 · Presentation history in GameView

2026-12-16. Branch `codex/renderer3d-selection`. The roadmap items
`ecs/ecs-only-migration` and `render/renderer3d-split` remain in progress.
Owner handoff 0098372f80 already covers facing and suspended vehicles.
This stage moves the remaining model reload clocks, streamed variant choices
and planet placements to detached presentation components. Retain the exact
source identities, anonymous keys, lifetime limits, source reimport ordering
and prepared-frame rollback. No GameCore, scripts or simulation authority.

## E7.2 · Cosmetic appearance lifetime · 2026-12-16

Implementation `945ee8f3a8020da1fc2b69005faea2847756846b`, then sync
`fb184255447b3bd560c4d70d00b131baf2e514cd` with
`d43151bdffd221e29178d9a7059c2a99e1f1d7a2` on
`codex/renderer3d-selection`. The branch previously merged `482ab96959`
at `7529774ab72c99a59c276f69f2c95c91a98981d8`. Main already includes
the previous Renderer3D passes and E7.1. Preserve the integrated composite
mesh changes, the integrator's handoff, both policy records and the combined
site feed. Integrate the delta from d43151bdff, including the ECS debt file.
The pre-sync debt change alone would miss the cumulative reduction.

### Storage and compatibility

- `engine/view/game/GameView.h` adds a presentation-only World containing
  ReloadPlayback, StreamingChoice and PlanetPlace. A single source lookup
  maps the exact 64-bit key to a local Entity. An old generation can still be
  visible during a fade while a replacement is already streaming. Anonymous
  high-bit keys and packed zero retain their old meanings. This lookup holds
  no poses, model pointers or animation clocks. It is counted as debt.
- `GameLook.cpp` writes named, pointer-free playback snapshots before
  reimport and removes just the affected choices. `GameAnimate.cpp` reads
  choices, applies the same precedence and consumes a snapshot once after
  setup. Inclusive 120-frame validity, 8192-snapshot limit and type checks
  are unchanged. `GamePlanetView.cpp` stores the last surface placement
  until retirement. Removing one component retains its siblings.
- `GameView.cpp` copies and swaps the history together for prepared frames.
  Failed frames now also restore planet placements. Session boundaries clear
  all three components, including previously retained planet placements.
  No change to E7.1 sample pools, MotionWeave evaluation, animation assets,
  shader code, public GameView methods, Simulation, GameCore, scripts or saves.
  GameView layout changed. Rebuild consumers of GameView before linking.
- Host-side source invalidation iterates sparse identities and performs
  structural swaps. SIMD and GPU twin exclusions cover this lifetime control.
  No new bulk math, compute dispatch, backend or speedup claim. Capacity
  applies to pending snapshots. Variant choices and placements follow their
  existing independent lifetimes. One entity is shared by all three types.
- Delivery records in `docs/agents/feature-policy.json` and
  `docs/features/ecs-appearance-history.json`. Internal migration only.
  No additional site publication or visible behavior claim.

### Verification

The initial compilation on the old layout was stopped when E7.1 landed.
An isolated pre-merge overlay could not resolve a relative header. A retry
detected the intervening main update. The tests below use the integrated
headers directly, without a substitute E7.1 implementation.
`python3.12 tools/ecs/check_ecs.py --lower` followed by the normal check
reduced `tools/ecs/ecs_debt.json` for GameView.h from 9 to 7, total 311 to
309. The two independent branches both previously reduced 11 to 9.

Compiled with Apple Clang arm64 C++20, -O0 -DNDEBUG, reusing the
aiverse_game_view compile database and a fresh precompiled header containing
the integrated GameView.h. Compiled GameAnimate.cpp, GameLook.cpp,
GamePlanetView.cpp, GameView.cpp and tests/deferred_loading.cpp individually.
The independent syntax check used the same flags plus -fsyntax-only.
No previously built GameView object was linked against the new class layout.

Ran `python3.12 tools/agents/evidence.py --id ecs-appearance-history-mac -- bash -c …`
at fb18425544. The command and output are in
`docs/evidence/ecs-appearance-history-mac.json` and its companion log.
The small executable uses the exact checkAppearanceHistory and check functions
from `tests/deferred_loading.cpp` plus an E7.1 sample that replaces generation
1 by 2 at index 4 in GameScene and checks a single surviving row.
It validates lifetime boundaries, session clear, rollback by copy/swap,
interleaved generations and synthetic keys. A separate deterministic control
compared 20000 mixed operations across 320 keys with three independent maps.
The report includes the control source. Both executables passed, as did
engine layers, ECS debt and the genre registry.

### Remaining work

Run the complete `aiverse_deferred_loading_tests` after rebuilding the
GameView-dependent targets in the combined project. The integrated fixture
is registered there. The standalone run above covers only its history
regression. Full linked deferred-loading suite, new pixel captures, GPU
backends, non-Mac targets, CI and full Mac quick NOT RUN for E7.2.
The earlier Metal captures apply to the Renderer3D stage only.
No push, PR or publication. The integrator owns the combined build.

The next presentation work includes the live pose map, per-entity look and
material overrides, screen bindings and the identity bridge. Preserve the
stable addresses borrowed by queued draws until their retirement. Handle
simultaneous generations during fades and asset reimport before replacing
any source identity. The simulation owner retains GameCore and scripts.
Neither E7 nor renderer3d-split is complete.

### Local roadmap and evidence refresh

At `8db33f304ec1c6c6d416ac1198e8bb9f0542e131` strict verification rejected
a duplicate policy link to the umbrella ECS roadmap item. Commit
`d2bceb898921229593ddae7ed6145c6af0f2ba19` gives this bounded step its own
in-progress RU/EN item in `docs/devlog/systems.json`, with the corresponding
policy link and regenerated `docs/devlog/live/site.json`. The umbrella item
and adjacent site entries are unchanged. `python3.12 tools/site/build.py feed`
and `python3.12 tools/site/build.py check` passed (310 entries, zero errors).
The first evidence invocation saw a stale index entry after regeneration.
Verified the unchanged generated day file, refreshed the index, then recorded
`docs/evidence/ecs-appearance-history-site.json` and its log on d2bceb8989.
Repeated both native history checks, site, ECS debt, registry and layers.
The five compiled objects were unchanged from fb18425544. Local only.

### Final main sync · 2026-12-16

The final integration base is `08bcf4323df35bcc79960bf6eb946b77d1edd8e0`.
Use the branch delta against this revision. After local evidence commit
`83ee06737d7ce2606b657cfe4d3a45131f308e54`, merged that documentation update
as `9efcac311ba452fbe33a1665a11363d1df6a3e54`. Regenerated the conflicting
live feed from the combined source with `python3.12 tools/site/build.py feed`.
Removing the single new appearance item in memory reproduced the entire
main roadmap. Checked both titles in the feed. Repeated the site check,
native cases and structural checks in `docs/evidence/ecs-appearance-history-integrated.json`.
No change to the tested C++ sources. Mac quick NOT RUN here, reserved for
the integrator on the final combined tree. No publication.

### Shared header compatibility

At `9937c7b9c516f94f833e1198233704a0aa1a135b` the E7.2 gate passed but
the overall audit required an update to the existing GameView.h API owner
`docs/features/structure-upgrade-appearance.json`. Used the exact body of
`structure_upgrade_appearance_projects_only_active_production` from
`tests/tests_world.cpp` with an always-on assertion counter. Compiled the
small driver against the same integrated header and linked the fresh
GameView.o with -Wl,-dead_strip and the cached arm64 engine archive
(unchanged JSON and fixed-point implementation). Initial link could not
locate libc++. Specified the macOS SDK explicitly and the six assertions
passed. Repeated the test, both history probes and the ECS check in
`docs/evidence/ecs-appearance-upgrade.json`. No change to production
queue projection, game logic or scripting. All full-suite and screenshot
claims in the older feature record are historical.

## E7.3 · Published presentation data · 2026-12-17

Start from 9976274683 with origin/main 08bcf4323d. Keep the existing E7.1
scene samples and E7.2 reload history. Move current animation and visual
overrides to components with stable addresses for borrowed draw data.
Animation preparation still requires deep copies. Screen and look ownership
must remain independent of model cache invalidation and pose rollback.
No gameplay, script, camera, shader or input change. Keep the roadmap open.

### E7.3 delivery

Code e51c36dc926f156942548245b565df6615a21c69. Under engine/view/game,
GameView.h and GameView.cpp own the live poses and their preparation lease.
GameAnimate.cpp, GameViewDraw.cpp, GameLook.cpp and GamePlanetView.cpp use
typed rows. Poses are private to a preparation candidate. Copying that
store is prohibited and each graph is still cloned explicitly. Separate
bindings share an identity for appearance, screen and material cache.
One stable allocation per published row keeps borrowed vector objects
valid across pool growth and unrelated swap removal. The private World
does not escape or share a mutable pose with another frame. No save data,
simulation, shader or input change. SIMD and GPU exemptions apply to host
ownership and sparse identity lookup only.

Two live identity indexes use a single template declaration. One more
belongs to the reload history. The scanner counts declarations. Four
payload maps removed, one new index declaration. tools/ecs/ecs_debt.json
drops GameView.h from seven to four and the tree from 309 to 306. Remaining
declarations include the public entityFrames input and contact transforms.
Ordered hierarchy scratch data remains in GameView.cpp. This is a private
layout change. Rebuild consumers together.

First regression compile found a repeated variable name in the new test.
Renamed it and repeated the build. Apple Clang arm64 -O0 -DNDEBUG, one
translation unit at a time, fresh GameView PCH. All five changed C++ files
and tests/deferred_loading.cpp compiled. Ran that file's checkAppearanceHistory
body with E7.1 generation reuse, 4096 additions and removals, material
address stability and pose rollback. Also ran 20000 control operations and
the six structure upgrade assertions with the fresh GameView.o as in E7.2.
See docs/evidence/ecs-appearance-published.json and its log. ECS, layers,
genre registry and local site checks passed. Updated the RU/EN roadmap and
regenerated docs/devlog/live/site.json. No publication.

No full deferred loading runtime, merged-tree Mac quick, frame capture or
cross-platform run for E7.3. Integrator owns the combined build. Next
stage covers Renderer3D motion frame identities and lifetimes. GameCore
and script migrations remain with their assigned owner.

## E7.5 · Frame projections and ordered sprite history

2026-12-17. Continue after 7bb8b32fd5 on 08bcf4323d. The combined
branch already contains cd91855d00. Reuse E7.4 frame pools for attachment
projection and gathered amounts. Preserve the native hierarchy map API,
recursive order and failure behavior. Keep the ordered source identity
index for sprite expiry and transfer the sprite samples to components.
The simulation and script adapters are outside this change.

### E7.5 delivery at 559a253a41e6059013d6b09205874eb04184e823

- engine/view/game/EntityHierarchy.h and GameView.cpp use a single parent
  traversal for native maps and detached input and output components. The
  parent order, matrix products, depth bound, missing parents and cycle
  handling are unchanged. The native host can still supply entityFrames.
- Game2DView.h and GameSprites.cpp store samples in a view World. Preserve
  the sorted source index for expiry order and the corpse cap. The prepared
  frame copies and swaps the entire history. GameOverlays.h and
  GameOverlays.cpp store last positive carried quantities by full identity.
  The event still supplies the resource id. No change to actions or drawing.
  SIMD and GPU exemptions apply to sparse source operations, dependent
  traversal, cycle checks and host lifetime. No new bulk math or SIMD claim.
- tests/deferred_loading.cpp adds sprite order and rollback, old quantities
  and attachment checks. tools/ecs/ecs_debt.json falls from 304 to 302 on
  this branch, without exemptions in the scanner. GameView.cpp and the
  overlay header lose their last entity maps. The sprite declaration now
  indexes identities and still counts. Public native containers, authored
  parent links, remaining identity indexes and event-local scratch remain.
- Apple Clang arm64 -O0 -DNDEBUG, one compiler at a time. Rebuilt GameAnimate,
  GameLook, GamePlanetView, GameView, GameViewDraw and deferred_loading with
  a fresh header and compiled GameSprites, GameOverlays and GameOverlaysDraw
  independently. Repeated the E7.3 probes and six production upgrade checks.
  Ran the exact view_entity_parent_frames test body in a small driver, 128
  checks. Compared the previous EntityHierarchy from 7bb8b32fd5 in another
  namespace with both current paths over 200 frames of 320 identities,
  including missing bases, cycles and deep chains. All 64000 lookups and
  41753 resulting matrices matched exactly. No script or GameCore edits.
- docs/evidence/ecs-frame-projections.json and log repeat the five E7.4
  Release tests, the real drawable, color, depth and velocity comparisons
  using unchanged E7.4 renderer binaries. These scenes exercise Renderer3D.
  No claim of whole-GameView pixel coverage. ECS, layers, registry and site
  checks passed. Updated the local bilingual roadmap and regenerated feed.

ENDcat >> docs/agent-handoffs/ecs-appearance-history.md <<'END'
### Integration

The local combined branch at 6a473adbeb contains cd91855d00. Take the
subsequent commits including the RT evidence refresh and this handoff.
Applied git merge-file -p only to temporary snapshots of the six shared
source and status files with cd91855d00 as base. Clean on GameAnimate.cpp,
GameOverlays.cpp, GameView.cpp, GameView.h, docs/devlog/systems.json and
tools/ecs/ecs_debt.json. The projected combined counter totals 301 at that
revision. Verify it from the actual integrated sources. Regenerate
docs/devlog/live/site.json with python3.12 tools/site/build.py feed after
merging the roadmap. Preserve the map-zone, animation and ground cover
changes. No edits to the combined branch or main.

Rebuild all consumers of the changed private view layouts together. Repeat
the full linked deferred-loading application, the sprite and overlay
integration cases and the merged-tree Mac quick gate there. No CI, push,
publication or mobile hardware run here. Further ECS areas include the
animation players, light, audio and VFX services in the ECS audit. This
handoff covers presentation history and frame projections only.

## E7.6 · Presentation sources · 2026-12-17

Base d53ed77c5b includes E7.5 and the integrator's GPU catalog on top of 08bcf4323d.
Scope covers animation overrides and notify history, FX, parent links, native frames,
rollback positions, animation and light event sources and ordered reward rows.
Keep full source IDs, first and last duplicate policies, original script call sites
and native hierarchy resolution. Verify against the pre-change owner and the ECS guard.
The simulation, script layer, renderer passes and public site remain with their owners.

### E7.6 delivery at b48f925badf1482d8fa0711701042113f4053dae

Local branch codex/renderer3d-selection. Integrate the E7.6 implementation and
this record together on the release candidate descended from d53ed77c5b.
The original main sync was 08bcf4323d. The later SIMD navigation change
e281cf2f4e appeared during verification and is outside this tested SHA.

- engine/view/SceneHistory.h provides SceneRows. Each index maps full source
  keys to local Entities. Dense component data is private to the view. Lifetime,
  lookup and deletion use the existing World. Reacquire borrowed references after
  structural changes. Rebuild consumers of the changed C++ layouts. Existing
  ordered map input is accepted for frame and position snapshots. The bridge
  supports the operations used by native callers and Lua, not the entire STL API.
- engine/view/game/EntityFx.h, EntityHierarchy.h, GameView.h, GameView.cpp
  and DirectControlPrediction.h use components for graph controls and notifies,
  FX curves, links, supplied transforms and rollback snapshots. The ordered
  hierarchy resolve map remains a native input/output boundary. Scene event
  rows borrow only for the lifetime of an immutable scene.
- engine/view/game/GameAnimate.cpp retains lazy first-match event lookup.
  GameLights.cpp keeps last-match lookup. Both ignore projectiles.
  GameOverlays.cpp keeps one component per subject with resource order preserved.
- tools/ecs/ecs_debt.json fell from 296 to 291 findings (41 to 36 entity_map).
  The unchanged checker counts declarations. Locally 15 became 10. Six declarations
  still index local Entities (DirectControlPrediction, EntityFx, EntityHierarchy,
  Game2DView and two in GameView). These indexes can have several instances.
  Four hits are the resolve return type, two arguments and its native result.
  No debt exemptions were added. The existing render.scene_history GPU entry
  covers scalar identity management as recorded in docs/agents/ecs.md.
- Tests and logs are in tests/deferred_loading.cpp and
  docs/evidence/ecs-presentation-six.{json,log.txt}. Six current arm64 objects
  compiled serially using cached flags, with a refreshed GameView precompiled
  header for the applicable units. ClientDirectControl passed syntax checking.
  Focused drivers ran the fixture, production appearance (6), correction (7),
  parent frames (128), 20000 mixed history operations, and compared 64000
  hierarchy lookups with 41753 byte-identical matrices against d53ed77c5b.
  Extracted original expiry loops and the notify body ran with a local World
  and Lua state. Ordered reads, drain, retention at 10 seconds, expiry after
  that threshold and generation reuse passed. Original and current overlay
  blocks matched on 51200 events including 8197 grouped rewards. This covers
  those handler bodies only. Full script VM setup and in-game drawing remain
  outside the focused drivers. ECS, 243 GPU entries, layers, genre and site passed.

The internal RU/EN roadmap stays in progress. Preserve concurrent roadmap and
ECS notes when integrating and regenerate the local feed from combined sources.
Run the merged Mac gate and full animation_notifies_lua_drain with the combined
runtime. No new frame captures, full builds, push, publication or CI in E7.6.

### Windows presentation rollback, 5.0

Main CI 50075251269, Windows MSVC job 154381087510, failed at GameView.cpp lines 1346 and 1348 on 8d99dcb7f6. PreparedAnimationLease::swapOwners requires a nonthrowing exchange for both PublishedRows and AppearanceHistory. MSVC rejects the generic swap trait. Keep the compile-time checks and exchange the complete owner state without constructing an intermediate collection. Check identity, generation reuse and rollback. Recheck the combined client on Windows before closing this roadmap item.
