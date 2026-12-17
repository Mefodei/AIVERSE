# MARKUP — visual feedback for agents

Development-only, genre-independent tooling; not a gameplay system and not a second ECS store. Intended for Studio Game, Scene, and native client windows. Release builds exclude the host, overlay and transport, unless the project turns on "MARKUP in a Release build" (below) for testers; the standalone model is not yet linked to any target.

## MARKUP in a Release build (4.1.0, 2026-12-12)

User rule: a checkbox "MARKUP in Release build" with a red danger sign, so testers can mark a problem on the real Release build and send it to the agent.

- Where: Studio Build window, card "MARKUP in Release" (red warning sign, the risks listed under the checkbox); `game.json` `"markup": {"release": true}`; `aiversebuild --markup-release`; MCP `build_start {markupRelease: true}` (with `markup: true` and the bridge running it also has Send to Agent). Off by default.
- What it does: the Release build is compiled with `AIVERSE_MARKUP_RELEASE` (CMake option of the same name). Every MARKUP guard is `!defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)`, so the Release build carries the MARKUP host and overlay, LivePatch and, with the bridge identity, the Agent Bridge client; the engine itself stays optimised (asserts stay off). With the bridge CA, the Android release APK trusts the bridge certificate too (`src/release` network security config). Debug builds are unchanged.
- Risks (shown in Studio and printed in red by `aiversebuild`): anyone who runs the build can pause the game and change it live, and the build talks to the bridge computer and trusts its certificate. Never publish it or hand it to players.
- Never together with the protected build: Studio refuses to turn on either while the other is on, `aiversebuild` stops with an error, MCP `build_start` refuses, and CMake stops if `AIVERSE_MARKUP_RELEASE` meets any `AIVERSE_PROTECT*` variable.
- Not covered in Release: the Android image clipboard provider stays in the debug source set (Copy for agent on Android needs a Debug build; Send to Agent works).

## Owner rule: no rebuild (2026-12-12)

The point of MARKUP is to remove the rebuild from the edit loop. Every edit of an object or of the world that an agent proposes from MARKUP must apply in the running Debug build, at the pause, with preview, accept and exact rollback, on every platform, mobile included. "The agent edits C++ and rebuilds" (Stage 34 carry-over, Stage 36 relaunch) is the fallback for what no live owner covers yet, not the main path. When a kind of edit has no live owner on some platform, that is a gap to close (record it in docs/livepatch.md), not an accepted limitation. Objects are editable as a whole: any registered field, adding and removing components, per-object appearance (mesh, materials, scale), type and owner. The accepted change still reaches the project through the carry-over record, so the running build is never the source of truth.

## Stage 1A: native annotation contract

`engine/markup/MarkupSession.h` owns the bounded draft model on one UI owner thread. A frame is identified by runtime epoch, nonzero render serial and actual image dimensions. Coordinates are normalized with top-left origin and refer to the displayed captured image, not the entire window. Letterbox areas are rejected. Pen records at most 1024 points per stroke; rectangle, ellipse and arrow retain two endpoints. Up to 128 strokes and 8192 comment bytes. Undo removes the last completed stroke. An immutable-by-ownership snapshot copies the data; submission requires a comment and a nonempty completed stroke. New frame or epoch discards the old draft, and stale events are rejected.

## Stage 1B: mandatory gameplay pause

Entering MARKUP requests the existing authoritative pause before the frame capture. If the game was already paused, retain that pause. The overlay must not accept drawing until pause is confirmed and the matching genuine frame arrives. While annotating or writing the comment, block gameplay input, simulation step/resume and conflicting edits; clear held input on entry and exit. UI and render processing remain responsive. Submit, cancel, or capture failure releases only the pause acquired by MARKUP. Copy alone does not exit the mode. Stop/restart invalidates the old epoch without resuming the new game. An uncontrolled remote match cannot enter this strict mode; do not pretend a frozen local image pauses the server. An authorized server pause adapter may be added later. Reuse StudioGameSurface::control and existing pause authority; the PauseGate models the lifecycle but is not yet attached to the host.

## Stage 1C: clipboard handoff

The primary button "Copy for agent" prepares portable plain text with the developer's comment, frame epoch/serial/resolution, matching tick and Git SHA if available, numbered normalized region bounds and arrow direction. Missing fields are explicit. `agentClipboardText` validates the annotation and matching capture context; it does not fabricate ECS or camera data. The adapter must preview/redact private information before calling existing `platform::setClipboardText` on an explicit user action. Verify OS clipboard support (Linux currently has a process-local fallback in PlatformCommon). The annotated PNG is a separate Copy image / Save image operation; where supported offer a combined clipboard representation, but do not assume the receiving chat accepts both representations. Never report a successful copy without host confirmation where available. Keep a selectable text fallback for unsupported clipboard hosts. Copy does not dispatch an agent, upload a screenshot, or resume the game. Later extend the payload with matching ECS, camera, scene and diagnostics evidence. No embedded base64 image in the text.

## Stage 2A: standalone packaged Debug client

The regular `AiverseGame` entry point now installs `MarkupDebugHost` only when NDEBUG is absent. The native packager already accepts `--config Debug` and `--config Release`; no Studio process, editor connection, GitHub token or network dependency is required to use the local annotation UI.

- Desktop F9 enters/exits MARKUP. Touch devices display a small MARKUP activation button over the native game viewport; Escape or Close / resume exits. Normal Release configuration compiles out these callbacks and the adapter.
- Local pause uses existing GameClient::setHostPaused and hostCanControl. Hosted/network/city authority without local control is rejected. Capture is requested after an ordinary paused game frame; unsupported tagged readback, excessive dimensions (4096 per side), or timeout exits without accepting a fake frame. Screenshot test harnesses are excluded from activation.
- The captured RGBA8 image is uploaded once to an owned GPU texture and presented with the existing ImGui RHI layer. The game loop is not invoked while annotating; input routes to the overlay, and image coordinates exclude letterboxing. Pen/rectangle/ellipse/arrow, undo, comment, and text clipboard requests use the shared model. Existing pause is preserved. No repeated GPU readback while drawing.
- Clipboard copies the text only in this stage. Native image clipboard, annotated PNG attachment, scene/entity/camera metadata, build SHA injection, cross-host integration, capture-slot arbitration and Studio bridge are still pending. Linux clipboard may be process-local. Device retirement requires the existing pre-render resource-idle barrier; failed retirement retains the texture and blocks another capture until retirement succeeds.
- Actor, voxel, scene-only and hosted Studio entry points are not yet connected. The adapter is generic and is intended to be reused, with thin authority/frame adapters for those existing hosts; do not introduce genre-specific copies.

Package a local test project using the existing packager (replace target with the desired supported platform):

```sh
aiversebuild --target macos --project "$PROJECT_ROOT" --config Debug
```

Open the actual packaged application, enter a local game, press F9, draw, type, copy, paste into a chat, then close; confirm the simulation tick does not advance in MARKUP and prior pause is restored. Repeat with a packaged Release and verify absence of the tool. Android/iOS touch activation and actual clipboard require device acceptance. These steps have NOT been run at this stage.

## Stage 2B: marked image and local agent bundle

The Debug overlay offers Copy for agent (plain text), Copy image (annotated PNG), and Save bundle. Paste the text and image separately into the receiving chat; no automatic upload. The original captured RGBA bytes are retained only during the annotation session. Attachment rasterization copies the image, draws all completed strokes in normalized coordinates, and limits the longer side to 1600 pixels by default. The original gameplay capture is not altered; both PNG attachments have the same scaled dimensions. Reuse the LENS CameraPng encoder. The actual local map index is included in the text when available.

Save bundle writes task.txt, original.png and marked.png into a unique directory under the application's user-data markup folder, staging the directory before rename. This is local storage, not a transfer or a promise of externally accessible mobile files. The clipboard and filesystem writes happen only on explicit user action; no absolute private paths are inserted into the generated task. The comment and screenshot are user-authored/selected data and should be reviewed before sharing.

Native PNG clipboard source adapters exist for macOS, Windows (registered PNG format), and iOS. Android, Linux and web return unsupported for image clipboard and offer Save bundle instead; text clipboard retains existing platform behavior. Receiving chat support and actual OS clipboard operations are unverified. Copy does not resume the simulation.

No full application compile, CTest, hardware run or real screenshot performed. The existing session fixture includes raster bounds, source immutability, PNG signature, and map-index cases.

## Stage 2C: Android PNG clipboard and scene provenance

The packaged Android Debug variant includes a private, non-exported ContentProvider from app/src/debug and a Debug-only JNI bridge. The game passes only the generated PNG bytes; the provider writes a UUID-named file in the application cache, offers a content URI via ClipboardManager and accepts only read-only access to that exact token. Clipboard recipients depend on Android's URI grant and receiving-app image support. No broad storage permission, public gallery write or automatic upload. The provider attempts to bound retained cache files and their age on subsequent copies; failed cleanup is nonfatal. Release has neither the provider manifest nor its Java class through Gradle variant selection. Native NDEBUG exclusion remains. APK inspection and actual Android paste are not yet verified.

The regular standalone client requests a one-shot scene snapshot during the ordinary paused game render preceding capture. GameClient records the renderer camera eye, target, FOV/projection and projected ECS-backed scene object origins (generational packed ID, type index, normalized image coordinates and render-view position). The snapshot is discarded unless its device serial matches the returned tagged capture. The agent text and saved bundle include only the candidates whose projected origins lie inside each mark's bounding rectangle, with explicit caveats and caps (65536 source objects scanned, 8192 retained, 32 per region, 128 entries per export). This is not exact visible-pixel picking, mesh overlap, material ownership or a persistent document ID; occluded entities can be candidates and large geometry with origins outside the mark can be absent. Scene-only geometry without a matching scene-object reference is not included. Camera render-view coordinates may differ from absolute planet coordinates. Components, depth/ID picking, build SHA and additional diagnostics remain pending. No scene scans while the tool is idle; no ECS mutations.

New tests cover filtering, generation, camera context, stale serial and invalid projected points. No tests or APK/device verification run.

## Stage 3A: GPU pixel ownership contract and region consumer

`engine/markup/MarkupPixelPicking.h` defines a full-resolution, top-down linear RGBA8 token attachment with immutable owner table. Dense tokens map to world identity plus full generational ECS ID; zero denotes a renderer-proven non-ECS pixel, UINT32_MAX denotes unresolved coverage. Never encode a truncated entity ID or infer ownership from normal screenshot colors. Producer declares complete, opaque-only or partial coverage and must report unsupported geometry honestly. Optional hardware depth is device [0,1], not metres. The frame key must match epoch, serial and output dimensions exactly; no resampling of IDs or depth.

Region queries aggregate actual pixel tokens by owner, deduplicate multiple draw tokens, rank by pixel count and report covered, non-ECS and unresolved pixels. Rectangle and ellipse query their interiors; closed freehand uses even-odd polygon coverage, open pen uses expanded bounds (explicitly labeled), arrows use a 5-pixel tip disk. Invalid owner tokens fail the affected region closed. Limits: 8388608 pixels, 65535 owner tokens, 64000000 estimated pixel/edge work per export; report capped at 32 owners per region / 128 total. Depth range and valid sample count are reported when present. Synthetic fixture checks token roundtrip, generation separation, duplicate tokens, depth, shape semantics, stale frame, malformed token and budget. No GPU execution is asserted.

`engine/markup/MarkupPixelReadback.h` is an asynchronous RHI adapter for already-written renderer-owned ID/depth textures. It checks active device serial, matching dimensions, RGBA8/Depth format, single-sample, stored depth; reuses existing readTextureAsync (readColorTextureAsync fallback) and readDepthTextureAsync. Missing support, failed callbacks, stale results and cancelled results do not publish evidence. Caller must retain resources until all accepted callbacks complete, or a separately proven device teardown barrier; cancellation does not release an in-flight read. No new rendering backend, no blocking readback or screenshot substitution. Readback adapter is not yet invoked by the regular game renderer.

`MarkupDebugHost::acceptPixelOwnership` accepts a matching map while drawing and appends the ownership report to Copy for agent and Save bundle text when present. Ownership bytes are dropped on close/shutdown. Current standalone game still supplies projected candidate metadata only, because the renderer producer is not connected. Do not represent Stage 3A as pixel-perfect runtime picking.

Renderer integration next: reuse actual encoded main-color command provenance and depth/visibility ownership, not ModelDraw persistentId (attachment IDs are not necessarily entity IDs). Existing VIVID SculptGpuIdPass is selected-mesh/triangle-specific, not complete scene coverage. Preserve depth and alpha semantics, STRATA selected LOD/ICB and instanced owner identity, terrain and vegetation, deformed streams, and custom draws; unsupported surfaces must remain unresolved rather than exposing hidden owners. For a first bounded opaque producer, require genuine same-view proof and report incomplete coverage. Validate native screenshot/ID/depth parity, post-process resolution mapping and readback on actual backends. 

## Stage 3B: renderer-owned native opaque replay

The standalone Debug host requests a one-shot renderer result for the same paused primary frame as its tagged screenshot. GameView model packets carry explicit optional generational ECS identity; Renderer3D copies it into the current ModelItem (including static packet cache hits). Do not use persistentId as an ECS ID. A local world scope ID (1, qualified by capture epoch) is currently supplied by GameClient; multi-world/native hosts must provide their actual world identity later. Other model producers without a certified entity identity remain unresolved.

Renderer3D reuses its sealed actual selected-opaque command inventory and native-centre metadata shader/binding from the MACRO replay architecture. It does not rerun GameView::draw or select another LOD. A bounded full-resolution offscreen pass with identity crop and independent depth replays the original selected commands, including supported ordinary model/mesh binders and compatible selected GPU arguments. Model owner tokens are dense, mesh/unbound tokens are unresolved. The original opaque color/depth pass resumes with LOAD; no ID data is composited into gameplay.

The first producer is deliberately opt-in/Debug-only, Metal/Vulkan, single-sample stored HDR opaque targets at the exact screenshot resolution, maximum 2,304,000 pixels and 8192 replay draws. It refuses incompatible MACRO/temporal/HiZ/GPU LOD fade routes rather than changing them, and requires complete command inventory and compatible binders for every opaque occluder. Custom terrain, unsupported deformation, material/instance-palette routes, mirrors, analytic displacement and other unsupported sources may cause the entire replay to be unavailable. No claim of support for all STRATA/ICB modes, foliage, skinned characters, terrain or GLES. Ordinary screenshot and projected origin candidates remain usable when the optional producer declines.

The native shader emits float32 depth and exact low/high token words. Asynchronous metadata and actual main opaque depth readback uses existing RHI; GPU targets retire through the renderer's existing fenced owner. CPU decoder assigns an owner only where depth agrees exactly and token/state is valid. Mismatches, background and unbound sources remain unresolved. Opaque-only results are explicitly not final presented-color ownership: transparency, HUD, postfx and equal-depth tie ownership are not certified. Full matching capture epoch, serial and dimensions are mandatory. The UI shows pending/available/unavailable; pending evidence is abandoned from UI after five seconds, without freeing callback-owned state. Copy and save append results if ready.

CTest target `aiverse_markup_session_tests` / `markup_session` now registers the portable model, image and synthetic metadata/depth fixtures. It does not execute a real renderer. Native compile, Metal/Vulkan validation, visual parity, Android APK and external clipboard checks are NOT RUN. The producer is source implementation only.

## Stage 4A: native Metal verification of the opaque replay

`tests/markup/markup_opaque_native.cpp` (CTest `markup_opaque_metal` on macOS; `markup_opaque_vulkan` where the Vulkan RHI target exists) drives the production Renderer3D and PRISMA headlessly with a real device. The producer is Debug-only, so a Release (NDEBUG) build exits 77 (skipped); verification needs a Debug tree with tests enabled. The fixture renders a known rigid scene at 96x96: two overlapping opaque PBR quads with explicit generational ECS identity (same index, different generations) and one identity-free quad, all edges on exact pixel boundaries, and checks:

- ID parity: exact visible pixel counts per owner (A 1728, B 1152), no hidden owner behind the nearer surface, background and the identity-free model unresolved, no fabricated non-ECS tokens; a rectangle mark inside B reports only B.
- Depth parity: the decoded depth equals the actual main opaque depth bit-for-bit at every owned pixel.
- Colour parity: every owned pixel has its owner's colour in the actual native HDR scene readback (same orientation as the screenshot).
- Main pass restore: the native HDR scene and depth are byte-identical to frames without a request. The PRISMA display output varies between stationary frames even without MARKUP (frame-indexed post-processing), so it is reported, not compared.
- Stale capture: a different serial or epoch and a second take never publish.
- Cached static packets refresh the explicit identity (recycled generation).
- Fallbacks: dimension mismatch, an uncertified custom opaque source and a scene without certified identity decline without changing the scene.
- Lifetime: the metadata and replay depth targets retire through the fenced owner (no pending, orphaned or failed retirements; renderer live textures unchanged).

Run on the Mac in a Debug tree: `ctest --test-dir "$BUILD_ROOT" -R '^(markup_session|markup_opaque_metal)$'`. Android/Vulkan device verification remains separate.

## Stage 5A/5B: on-device developer edits and history thread

Debug builds with the Agent Bridge identity (paired development session) show **Edit object (developer)** under the Agent Bridge panel while MARKUP is paused and no proposal is open.

- **Use marked object** selects the generational ECS owner under the last completed mark: certified GPU pixel ownership (Stage 3B) first, otherwise the first projected scene candidate inside the mark. **Spawn in world** targets the world.
- Fields come from the running simulation's registered LivePatch Object writers (`Simulation::liveEditFields`, the same source as `livepatch::objectPatchSchema`); spawn/delete appear only when the game registers those owners. The owner currently exposes writers only, so the inspector shows the values that will be written, not the current values (reader requested from the LivePatch owner).
- **Preview edit** builds one all-or-nothing Object payload with `markup::ObjectEditBuilder` (engine/markup/MarkupEdits.h; same limits and format as engine/livepatch/ObjectPatch.h) and stages it through the existing `livepatch::Session` and the game's Object adapter with a local verifier that authenticates exactly the envelope and bytes the UI built on that button press. The same paused preview -> refreshed frame -> Accept / Rollback flow applies; accept records the edit in the replay at the paused tick, rollback restores the exact snapshot. Hosted, network and playback sessions are refused by the owner. Developer edits are not sent to the bridge; agent proposals still report receipts.
- **Edit history** lists every developer and agent edit of this run: outcome, carry-over (live only -> project patch created -> C++ built and tested -> applied to project / in build id), and for logic edits the apply state (applied live module vN / hot relaunch required / next build only / failed, previous module kept), the offered forms (check in Lua now / rebuild and check from the same tick), the chosen one and the Lua-vs-C++ parity result. Logic edits are labelled "C++ takes effect in the next build". Gameplay Lua is preview-only and never persisted; UI Lua may persist. A module's Lua twin (LivePatch Stage 39, target `lua:<id>`) is that preview form for builds that cannot load code: the task text lists the game logic owners of the running match (`rules`, `native:<id>`, `lua:<id>` with "twin active", whether this build loads code, and twin runtime errors), and a `lua:` proposal is labelled "Logic edit through the module's Lua twin". Carry-over and logic states are modelled and tested (`markup_edits`) but not yet fed by the bridge store (API requested from the LivePatch owner).
- Status strings are kind-neutral (Object, Model, Sound and appearance proposals share the flow).

Not yet: current field values, asset replace from local files, logic editing entry points (open/replace a script, graph or rules file), bridge-fed carry-over states, history persistence across runs.

## Stage 6A: repro bundle

When MARKUP captures the paused frame it records the marked point (tick, authoritative checksum, executed-command count) BEFORE any edit at that tick. **Save bundle** offers **Include repro (replay to this frame)**, off by default (explicit consent). When checked, the bundle also contains:

- `repro.avreplay`: a replay slot in the existing client MatchFile format (map, match setup, content hash, seed and the executed command stream from match start up to the marked frame, including accepted LivePatch object edits recorded as player-0 system commands). `engine/markup/MarkupRepro.h` builds it from `Simulation::executedCommands()` with the existing `Replay` owner; no new serialization.
- `repro.json`: module, logical rules/map content paths, map index, seed, tick rate, tick, checksum (hex), command count and the frame epoch/serial/size.

Local authority only (no network, city or playback sessions). Paths are logical content paths (absolute, parent or drive paths refused). Bounded: 1,048,576 commands and 64 MiB encoded replay (MatchFiles also caps files at 256 MiB). To reproduce, copy `repro.avreplay` into the game's saved matches folder and open it as a replay in a Debug client: playback stops at the marked tick and fails with "Replay checksum mismatch" if the state differs. `markup_repro` proves the command stream reaches the marked tick and checksum on a fresh simulation, with edits authored by the MARKUP inspector and applied by the LivePatch Object owner. Headless reproduction (`aiverse_headless`) of client match setup is not yet supported.

### Investigate the last marked object

In a local match, pause, mark an unobstructed object, then use **Save bundle** with **Include repro**.
Open `repro.json` and look for `entityTrace`. The client uses the same last stroke as **Use marked object**.
Check `selection` first. An `opaquePixel` hit identifies a rendered owner, whereas `projectedCandidate`
is a spatial suggestion to verify against the marked image. A missing pick or possible UI overlap omits the trace.
No trace goes to the clipboard or Agent Bridge.

1. Match `entity` by index **and generation**. For example, `entity:12:3` is distinct from `entity:12:4`.
2. Read `commands` in replay order. Each row gives the zero-based replay command index, tick, numeric type,
   player slot and role (source, target or both). Recognized LivePatch object commands include their operation
   and scrubbed component and field names when present. A `setField` row for `Transform.pos` on tick 81
   points to an edit worth checking. Other systems can also write that field.
3. Inspect `captureEvents` for direct references in the event buffer frozen at capture. Each has a numeric
   module type, role (a, b or both) and, when available, a different participant in `other`.
   They describe the buffer at capture without assuming an emission tick. No messages or payloads are copied.
4. Replay the local slot as above and check the final checksum before testing a hypothesis. A reference can
   be an ignored order. `referencesOnly` makes this limitation explicit. The client slot wraps match setup
   and cannot be passed directly to the Time Travel raw replay reader.

The most recent 24 matches within the last 4,096 commands and matching events within the last 64 buffer
entries are eligible. `commandsSkipped` and `eventsSkipped` count unexamined prefix entries regardless
of relevance. Empty results cannot exclude older references or indirect system writes. The binary replay
remains unmodified and includes original inputs. Keep it private even when the trace labels are scrubbed.

Native API in `engine/markup/MarkupRepro.h` uses `reproPoint`, `reproReplay` and `reproEntityTrace`.
GPU-TWIN: exempt — bounded diagnostic export on explicit local save.

### Trace a field across local simulation ticks

1. Pause a local match in standalone MARKUP and mark one visible entity. In **…** open
   **Trace field changes** and choose **Use last mark**. Confirm the generational handle and
   whether the match came from a projected candidate or a pixel owner.
2. Select a registered readable field (for example `Transform.pos`). This arms one watch on
   that entity from now on. A field without a reader or absent on the entity cannot be watched.
   A failed request keeps the existing watch. Resume the match and pause again.
3. Expand a change to compare **Before** and **After** and see the named system or command.
   An instrumented handler includes the delivered event's tick and index, the producer and
   earlier callers that queued commands. Missing or expired evidence is labelled explicitly.
   The previous value is history only. A system can replace it without reading it.
4. To keep evidence, mark the watched entity again, describe it and save a local bundle with
   **Include repro**. The optional `causalTrace` inside `repro.json` is frozen before previews.
   The current watch may be stopped from the same menu. The current pause keeps its original
   snapshot even after stopping or arming a new watch. Restoring state, changing
   matches or attaching a network command sink invalidates live observation.

The watcher samples a field's existing LiveEdit reader at dispatch boundaries. It records net
changes per observed invocation, so transient writes inside an invocation and differences below
the reader's Q16 precision can disappear. Integer values are exact. Unobserved writes have no
writer. The local trace is diagnostic data outside ECS authority, RNG, replay encoding and hashes.
When ECS access discovery is on, the observer's own component and resource reads are excluded
from the command and event handler access lists. Real writes remain subject to the access audit.
A matching replay checksum verifies the recorded state. It cannot prove a particular gameplay rule
motivated a write. No debugger may infer a missing origin from matching ticks or entity names.

**Packed client test on macOS.** Use a dedicated test build with the Python SDK pinned
in `tools/agent_bridge/requirements.txt`. Prepare a disposable scripted fixture with
`python3 tests/markup/trace_host.py --prepare "$PACKAGER" "$T/skirmish" "$OUT/content.rpak"`.
Configure a Debug client with tests, a loopback Bridge identity,
`-DAIVERSE_CONTENT_PACK="$OUT/content.rpak"` and `-DAIVERSE_MARKUP_TRACE_TEST=ON`.
Build `aiverse_client` and run the `markup_trace_host` CTest. The driver uses a real captured
frame, arms a field, resumes the match and saves a second mark. The Python harness submits
the task and two PNGs over local MCP stdio using a disposable device session. It checks the
agent's readback against the bundle and keeps the replay and cause report local.
The separate Bridge gateway suite exercises HTTPS pairing.
On Metal the standalone client prepares a readable drawable before submitting
the paused frame, then restores the UI readback setting. A capture tagged with
a different serial cannot be used with the submitted scene or replay point.

**Native integration.** Call `sim.traceField(entity, "Meter", "value")` between ticks after setup.
Read `sim.executionTrace()` only during that simulation's lifetime, or copy a
`markup::CauseReport` at a pause. `sim.stopTracing()` preserves the history, and
`sim.clearTrace()` removes it. To identify a real event delivery inside a registered system,
wrap only the consumer of the exact entry at index `i` in the current event buffer.

```cpp
const auto incoming = sim.events();
for (std::size_t i = 0; i < incoming.size(); ++i)
    sim.deliverEvent(i, [&] { handle(sim, incoming[i]); });
```

The callback runs once even with tracing disabled. Both named and generic game Lua event
handlers use this hook. The execution order remains unchanged. A change points to its actual
invocation through `parent`. For a delivery, `context` identifies the calling system,
`parent` the exact event. Its parent is the emitter. A command links back to a recorded
submitter only through a unique tick, player and sequence key in the pending bucket.
`previousValue` is separate. The JSON omits unrelated branches and command payloads.
A missing ID signals a gap. System, component and field labels and values follow text scrubbing.
The included replay still contains the original inputs and must remain private.

One watch retains 512 nodes over at most 600 ticks. At most 256 event indices per tick,
128 pending keys and eight nested scopes are tracked. A dropped or ambiguous edge never
points to a guessed source. Field loss and reader failure stop the watch. The offscreen Metal
fixture `markup_causes_metal` captures the same history widget with a real simulation.
The game test `markup_causes_game` loads GameCore and the Skirmish rules, changes `Owner.player`
with a command and restores it in a Lua `captured` handler. It saves the actual client replay
slot and manifest. A fresh simulation with the same handler and watch replays the slot and
compares the complete recorded chain as well as the authoritative checksum.

GPU-TWIN: exempt — optional diagnostic control flow for a single field at a time.

## Stage 7A: redaction before sending

Everything that leaves the device (Copy for agent, Copy image, Save bundle, Send to Agent) passes through `engine/markup/MarkupRedact.h`:

- **Redact** mode: drag on the image to add paint-over rectangles (up to 32, shown opaque black in the overlay exactly as exported; **Undo redaction**). Every exported image (original and marked) gets those pixels replaced with opaque black, conservatively covering partially touched pixels. The capture in memory is unchanged.
- **Scrub words**: comma-separated names or project words (up to 16, 2..128 characters, case-insensitive) become `[redacted]`. Absolute local paths (POSIX home/volume/mount roots, Windows drive and UNC paths, `~/`) become `[path]`; e-mail addresses become `[email]`. Local `file://` URLs are scrubbed after the scheme (`file://[path]`), because they carry the same private path. Logical ids (`material:1:2:3`), project-relative content paths and web URLs (including a `user@host` authority) are kept. A path containing spaces is only scrubbed up to the first space; avoid pasting such paths into comments.

Text scrubbing is best effort and cannot recognise every secret; review the preview before sharing. Redactions reset with each MARKUP session.

## Stage 8A: performance frame

Each capture records a bounded performance snapshot of the same paused frame (`engine/markup/MarkupPerf.h`), appended to Copy for agent, Save bundle and Send to Agent:

- Renderer3D CPU render sections (merged by label, 64 most expensive) and draw calls of the frame just rendered.
- GPU: the device's opt-in pass timeline (`gfx::Device::enableGpuPassTimeline`/`takeGpuPassTimeline`, Metal stage-boundary timestamps) is switched on only for the captured frame and matched by device frame serial; per-label encoder time (overlap possible), frame span and encoder count. Other backends, or no result within 3 s: reported as unavailable.
- Region contributors: the GPU pixel ownership report now lists, per entity, pixels, depth range and `opaqueDraws` (replayed opaque draw commands of that entity in the same frame).
- Overdraw is not measured yet and is reported as such. The paused frame renders the same scene and view, not a gameplay-load sample.

## Send to Agent over the local network (bridge e2e)

With a paired Agent Bridge, **Send to Agent** is the primary MARKUP action: one full-width button sends the redacted original and marked PNGs, the comment and the scene/perf context; Copy text/image and Save bundle move under "More". The device then shows the send status ("Sent Ns ago. Waiting for the agent"), downloads a queued proposal by itself (download only; nothing is applied) and shows the agent's short note, the proposal and Preview / Accept / Rollback / Reject inline. Pairing uses an 8-character code typed on the device (QR not implemented); the bridge address is editable before pairing.

Where it runs: on the user's own computer on the same Wi-Fi/LAN as the device. Limits: Debug builds only (never Release); the computer stays on and awake; no mobile data, guest Wi-Fi, client isolation, VPN or corporate firewall between them; TCP port 8443 by default; a one-time certificate trust (automatic for Android Debug builds made with `--markup`). When the bridge cannot be reached, refuses the pairing or the certificate, MARKUP shows a short hint with these causes. Setup, wake-up and troubleshooting: docs/agent-bridge.md "Run it on your computer"; agent workflow: skill `aiverse-markup-bridge`.

Device acceptance driver: a Debug bridge build started with `AIVERSE_MARKUP_E2E=1` (and the pairing code in `AIVERSE_BRIDGE_PAIR_CODE`, removed from the environment on use and redacted in logcat) performs the same button actions in order and logs `[markup-e2e]` steps. It is off unless that variable is set.

## Stage 9A: short clip

A readback may arrive for a later drawable than the one active when recording
was requested. MARKUP matches the tagged image to the submitted frame.
If the backend has no in-frame serial or the sample has expired, the tick
is unknown. This is bookkeeping for one pending callback. The image filter
and simulation are unchanged.

Paused refresh also verifies a serialized state snapshot. On maps without
video components the client skips the match overlay lookup, which otherwise
creates an unregistered ECS pool and invalidates the snapshot. Client-owned
intro playback remains available. The packaged test closes a pending
capture, reopens from an existing pause and requires a newer verified
presentation with the same tick before leaving that pause intact.

Opt-in clip recording (F10 outside MARKUP, or **Record clip** in the panel; not in screenshot/exit-after-frames harnesses) keeps the last 4 seconds of presented frames in a ring (`engine/markup/MarkupClip.h`): sampled at most 15 fps through the existing tagged frame readback, box-downscaled on the CPU to at most 480 px on the longer side, each with its device frame serial and the simulation tick of that exact submission when available; at most 150 frames and 48 MiB, oldest evicted first. The clip readback never overlaps the MARKUP capture (single capture slot): MARKUP waits for an in-flight clip frame before requesting its own.

In the same disposable packed Debug test build used for field tracing, run
`python3 -B tests/markup/host_acceptance.py "$CLIENT"`. The two launches
use temporary homes and exercise default and rebound controls through
the host's InputFlow event boundary. The fixture selects tools through
the host and injects pointer samples. It avoids the system clipboard
and disables automatic pairing. Use `--capture "$BUILD_ROOT/overlay.png"`
for a real annotated frame or `--measure` for three pairs of 30-second
intervals. Frame time includes scheduling. Render CPU sections and the
last available backend GPU timing are sampled every ten frames. A negative
timing means unavailable. Sampled process RSS includes the whole client.
The retained image limit applies to the ring only. For the separate
native Studio workflow see [interactive acceptance](markup-interactive-acceptance.md).

Inside MARKUP the **Clip frame** slider shows any recorded frame (right end = live paused frame). Selecting a frame rebinds the annotation to that frame (marks on the previous frame are dropped) and exports carry its serial, tick and a "clip frame" note. Scene candidates, GPU ownership, repro and the performance frame belong to the live paused frame and are omitted for clip frames; LivePatch preview and paused refresh are only available on the live frame. Readback of every sampled frame costs GPU bandwidth; keep it off unless needed.

## Stage 10A: current object field values (source implementation)

The standalone Debug inspector takes a read-only snapshot of the registered LiveEdit field readers when selecting the marked entity. Both index and generation must still be alive; selecting a stale target clears the previous form. Scalar, integer and vector values prefill the editable form without selecting any writes. Missing, invalid or out-of-range values are labelled unavailable; the owner remains the only authority for validating and applying a replacement. Selection of the world spawn target does not read entity fields. Native compilation and interactive device acceptance are pending.

## Stage 10B: bridge history readback (source implementation)

The standalone Debug history shows the local proposal outcome separately from a user-requested **Refresh bridge status** lookup for that patch id. The existing authenticated DeviceClient serializes the /v1/patch-state request with proposals and receipts, verifies the returned id and clears the snapshot when disconnecting. The response is display-only, not authority to change local transactions. The history shows project carry-over, build/commit identifiers, offered/chosen options, Logic state and version, and reported relaunch parity only if restored and comparable with an explicit equal flag. Unknown states stay unknown. Direct desktop Logic proposals may have no mobile options; rejected proposals and relaunch requests remain in local history, and upload initiation is not acceptance. Snapshots are manual, one at a time; persistent history, cross-run recovery and automated polling remain future work. Native compile and real bridge acceptance pending.

## Stage 11A: conservative HUD overlap diagnostics (source implementation)

The existing RmlUi renderer collects bounded screen-space geometry bounds only during the requested paused Debug capture, from actual RenderGeometry submissions (no second layout/render pass). The frame epoch, serial and framebuffer dimensions must match the captured image. Geometry with transforms or invalid bounds, or a full 512-entry buffer, conservatively flags the whole frame. Bounds are expanded by one pixel and deliberately ignore clipping and alpha: they can overestimate coverage. Regions report possible RmlUi overlap separately from opaque depth/ID results; the developer inspector refuses automatic ECS selection on a possible UI overlap. Other HUD/canvas, transparent scene, water and post-processing are not certified. This is not exact element/pixel identification. No extra GPU readback or texture, no normal Release instrumentation. Native tests and real-client capture acceptance pending.

## Stage 11B: actual linear UI-layer alpha (source implementation)

For a paused Debug capture on Metal with the existing linear RmlUi blend path enabled and actual UI draws, request an asynchronous read of the already-rendered RGBA8_sRGB layer between its render pass and the existing composite. No new GPU draw or texture and no change to the game's colour/alpha path. The full native dimensions, frame serial and epoch are checked; the snapshot is capped at 2,304,000 pixels (9,216,000 source bytes, 2,304,000 retained alpha bytes). The RHI owns its submitted staging copy; the shared callback retains no GPU or UI pointers. The report counts zero, partial, fully opaque UNORM8 alpha texels and max/sum in each mark's bounding rectangle, with a 16 million texel budget across marks. Pending, failed, oversized and unsupported paths remain unavailable, not zero coverage. The conservative automatic selection guard remains unchanged until native parity is verified. Ordinary direct UI rendering, other backends, exact UI element IDs, other HUD/overlays and 3D transparent/post effects are not covered. The layer describes UI contribution before final composition, not final pixel ownership. Portable decoder/statistics fixture passed; native client and GPU acceptance remain pending.

## Stage 11C: existing PRISMA motion-reactive evidence (source implementation)

The primary paused Debug capture may observe the existing `Renderer3D::renderCurrentFrameReactiveMask` attachment after its pass and before PRISMA consumes it. It does not enable motion blur, force the reactive pass, change shaders or add draws/textures. The Metal RHI readback must match the captured epoch, serial and native dimensions, with RGBA8 single-sample format and a 2,304,000-pixel cap. Dynamic-resolution mismatch, disabled/unavailable mask, unsupported backend, rejected readback and failed completion remain unavailable; no synthetic zero mask. The game host consumes the request result before secondary-camera work. RHI owns submitted staging bytes; the completion captures only the shared CPU snapshot.

The red channel is a **conservative motion-reactive suppression weight**, not material alpha or exact colour contribution. For each marked bounding rectangle (arrow tip radius 5 px, pen bounds expanded 2 px, same shared policy as UI evidence) the report gives zero/intermediate/saturated texel counts and maximum/sum of the native UNORM8 weights, with a 16-million-texel shared report budget. Frame-wide encoded draw counters distinguish rigid models, animated models, immediate meshes, the water subset of mesh draws, and extension callback invocations (including eligible client particle geometry). Counters are not per-region source IDs or proof of visible contributors. A zero weight cannot certify absence of translucency. Opaque ownership and conservative UI selection guards are unchanged. This does not cover every SpectraFX path, NEREID surface, UI element or post effect. Native client/GPU parity and device acceptance remain pending.

## Stage 11D: primary-camera post-effect execution evidence (source implementation)

MARKUP copies the existing PRISMA ViewEffectReport after the primary resolve and before any secondary view, only for the requested paused Debug capture. The owner stamps the actual device frame serial, output dimensions and composite encoding state. The adapter requires the same camera ID, a changed nonzero resolve sequence, matching serial/output dimensions and the capture epoch; source resolution may differ from output. Missing/stale/unsupported reports stay unavailable. The bounded report lists authored, requested, pipeline-prepared, encoded and degraded effects, HDR, tone mapping, manual EV, authored compositor pass count, graph fallback and accepted motion inputs. It uses catalog IDs only (no free-form diagnostic strings or resource paths). FrameKey remains the same type in a small shared header. No new GPU work. These are frame-wide CPU encoding observations, not GPU completion, exact per-region attribution or colour contribution. Original frame data is never relabelled for another clip frame. Portable frame/report fixture passed; native client/GPU verification pending.

## Stage 12A: Studio Game native pause/capture API (source implementation)

StudioGameSurface exposes beginMarkupCapture / pollMarkupCapture / markupFrame / endMarkupCapture on its existing owner thread. It admits a loaded controllable local non-replay HostedClient match (not the actor adapter or game menu), acquires/acknowledges the existing editor pause, suspends game input, captures the actual tagged drawable after the paused frame and validates runtime epoch, unchanged tick, device serial, dimensions and exact RGBA byte count (4096 per side, 8,388,608 pixels). An existing editor pause is preserved; only a pause acquired by MARKUP is released on close or capture failure. Stop/restart discards the old authority. While active, Game input, speed/device changes, step/resume/checkpoint, runtime field edits and play-change review are blocked. A five-second acquisition watchdog cancels missing/malformed readback. The existing agent Game screenshot and MARKUP use one owner-thread capture slot; dropping a UI request does not free an in-flight callback lease, and late completion cannot release a newer slot. If a backend never completes a submitted capture, the slot remains busy until surface teardown; do not overwrite it. No browser endpoint, annotation UI, Scene adapter or native acceptance yet. Portable slot/readback fixture passed; integrated native Studio build and real pause/capture acceptance pending.

## Stage 12B: Studio Game HTML annotation and reviewed local export (source implementation)

On Metal, the Game surface temporarily requests a copyable drawable before
starting the capture frame. It restores the hosted UI's current linear blending
requirement on exit, including a refused redraw. This covers initial capture
and same-tick refresh. The screenshot and any independently available opaque
metadata still have to match the exact serial. A successful screenshot alone
does not authorize Inspect or an Object transaction.

The Game panel opens MARKUP through the typed `studio.gameMarkup` host RPC. Start is bound to the current project and runtime epoch; later status, frame, preview, copy and close operations require the exact native lease token. The host checks a 15-second heartbeat lease on owner ticks, also when the Game viewport is hidden; abandoned panels expire and release only their acquired pause. The five-second frame acquisition watchdog is unchanged. Panel cleanup attempts close; late start replies are closed, and stale tokens cannot close a new lease. Resume refusal remains explicit and blocks control until retry or Stop.

The web panel polls once per 600 ms, requests one genuine captured image on readiness and hides the native Game surface using its existing viewport rectangle/overlay mechanisms. It draws pen, rectangle, ellipse, arrow and redaction overlays in normalized actual image space, excluding letterboxing; pointer capture clamps dragging outside the frame. The image is a local PNG copy bounded to 1280 pixels on the longest side, not a second renderer or video stream. Browser mocks return unavailable. The native `StudioMarkupDraft` reconstructs and validates the shared Session, frame identity, stroke/point/comment caps and redaction terms. Preview rasterizes annotations, paints redactions over the image and scrubs text using the shared MARKUP utilities. Copy text and Copy image are separate explicit actions bound to the reviewed native preview ID; text write is requested rather than guaranteed, PNG clipboard uses the existing Debug platform API. Release Studio and unsupported platforms retain the visible preview but may refuse image clipboard. There is no automatic upload, agent dispatch, project write or resume on copy. Original image stays local to the Studio bridge; no saved history/issue export, native Game ECS picking, live edit UI or Scene integration yet.

Portable geometry tests (three Node test groups) and isolated strict TypeScript geometry check passed; full frontend typecheck/build, native draft test, real Studio pause/viewport/clipboard and platform acceptance remain pending.

## Stage 12C: Studio Scene HTML annotation (source implementation)

The Scene toolbar opens the same annotation UI as Game using the typed `studio.sceneMarkup` route. The native host checks the graph document scope and keeps a copy of the complete StudioSceneDocument (project, map, history epoch, document epoch and revision). Native pointer, keyboard, touch and camera control admission is blocked during the lease; other document edits invalidate the snapshot. The renderer reuses its existing offscreen map output path at bounded viewport dimensions, with editor overlays enabled and no camera override. The actual submitted camera, nonzero device frame serial and texture extent are recorded before the existing RHI texture readback. This is a genuine newly rendered authoring snapshot, not readback of the last displayed drawable. No game pause or simulation tick is claimed. Map screenshot requests share a render-owner capture slot; an accepted readback retains it until its callback completes, while cancellation of an unsubmitted request releases only that request.

The host validates exact document identity again before publishing and on every operation. Five-second acquisition and 15-second heartbeat limits, cancellation on actual surface detach or renderer failure, and stale lease rejection prevent abandoned or cross-document captures. Scene uses the same native draft validation, redacted PNG/text preview, explicit preview ID and local clipboard actions as Game. The text includes document revision and actual camera eye/target/projection/near/far, but no runtime ECS identifiers or fabricated tick. Browser mock returns unavailable. No persistent history, external send, GitHub issue export, Scene ECS picking or LivePatch UI yet.

Portable Scene readback fixture compiled with GCC 14.2 and passed 18/18 checks in both ordinary and optimized builds; exact five Git source hashes verified. Integrated Studio native/HTML compilation, actual GPU capture, viewport and clipboard behavior and Mac quick gate remain unverified.

## Stage 12D: Studio authored selection context (source implementation)

Scene MARKUP retains a bounded snapshot of the editor selection at lease admission. Only stable `entity:@` identifiers that resolve in the current native map document are included (maximum 32, scan at most 128, 128 bytes per ID, restricted ASCII alphabet, duplicates omitted). The snapshot does not follow later selection changes and is exported through the existing scrubbed, reviewed text preview. This is authoring context at request time, not evidence that any selected entity occupies a marked pixel, and not a runtime ECS generation or a LivePatch target. The Game and Scene exports explicitly report unavailable ownership/LivePatch targeting rather than implying it from the annotation. No selection change, simulation edit or external dispatch. Native exact-frame picking and Studio LivePatch integration remain pending. Fixture expanded; execution and integrated acceptance pending.

## Stage 12E: Studio Game primary opaque ownership (source implementation)

The native Game owner requests the existing Debug renderer opaque metadata pass immediately before the single paused capture frame through HostedClient. The GameClient retains the primary result before secondary views, and Studio accepts it only against the exact tagged RGBA frame, current pause/tick/epoch and local world. Every owner must resolve with its captured index and generation; otherwise the diagnostic is unavailable. The optional readback is bounded by the existing renderer limits and capture deadline; missing evidence does not block the original image, and release builds retain the local annotation workflow without this diagnostic. The native reviewed export reuses the shared region report and redaction pipeline. This describes opaque depth agreement, not complete pixel ownership, HUD/transparency or equal-depth attribution. No automatic entity selection, simulation mutation or LivePatch targeting. Scene authored selection remains context only. Integrated native and GPU acceptance not run.

## Stage 12F: authored Scene opaque model ownership (source implementation)

The shared Debug opaque replay now distinguishes runtime ECS identity from capture-local authored Scene tokens. Only model submissions carrying a native map-validated stable entity ID receive a token; the bounded roster (8192 IDs) travels with the actual offscreen RGBA frame. Flat and planet model paths arm the existing replay once at the matching output size. The separate editor selection mask is composited after opaque replay and is explicitly excluded from the report; other existing renderer eligibility guards remain intact. The native Scene owner accepts the asynchronous result only for the authored domain, exact frame and document epoch with a fully resolvable roster. The reviewed export uses the shared region geometry to report stable document IDs and matched opaque pixel counts, never ECS indices or generations. The existing runtime API refuses authored maps by default. Untagged proxy meshes, terrain, other providers, UI, transparent draws, equal-depth ambiguity and unsupported capture paths remain unresolved or unavailable. No forced post-effect changes, automatic selection, LivePatch or mutation. Native/GPU acceptance and full builds are pending.

## Stage 12G: local read-only marked Game inspector (source implementation)

The existing Studio Game capture now retains the primary same-frame RmlUi conservative bounds from the existing MARKUP renderer path. An explicitly reviewed preview exposes up to 32 unique runtime entity references from valid opaque region reports only when same-frame RmlUi bounds prove no possible overlap. Unknown or possible overlap, invalid tokens, exceeded work budget and stale frame/world/generation refuse admission. Other HUD, transparency and equal-depth attribution are not certified. The native preview retains the frame-scoped allowlist; the typed inspect operation requires the same lease and preview ID, current paused tick and valid current ECS generations. It uses StudioRuntimeInspect and the existing StudioRuntimeEdit read-only field descriptions, without selecting an entity, starting traces, invoking writes or enabling LivePatch. The local display is capped at 256 KiB and is not appended to the redacted agent export. Browser mocks remain unavailable. Scene authored inspection and LivePatch transaction integration remain pending. Integrated native and web builds and actual GPU/UI behavior are unverified.

## Stage 12H-A: read-only LivePatch Object draft (source implementation)

Studio Game's marked inspector lists only readable, registered LiveEdit fields with valid current scalar/vector values, at most 128. An explicit local draft request is bound to the reviewed preview ID, lease, exact captured frame, paused tick and generational entity. It compares the exact previously displayed current value with the current owner reader, limits plain decimal precision to four fractional digits, uses the shared ObjectEditBuilder and passes the unsigned single-set payload through the existing pure parseObjectPatch reader. It returns the actual old value, canonical proposed value, target, tick and frame identity. No publish, signature, send, project edit, command, refresh or transaction state change. Draft inspection is local and not appended to the agent export. Stage 31 explicitly excludes HostedClient Object publication; Preview/Accept/Rollback and refreshed GPU comparison require an owner-reviewed hosted authority extension. No direct runtime-edit bypass. Native/HTML integration remains unverified.

## Stage 12H-B1: verified same-tick Game refresh (source implementation)

Debug Studio Game can explicitly request a new frame at the existing MARKUP paused tick and lease. The shared PauseGate retains the original pause ownership, invalidates the drawing phase and refuses stale/non-increasing serials. HostedClient invokes the existing GameClient serialized-state checked paused presentation, without resizing or executing a normal simulation frame while the refresh capture is pending. A failed redraw never publishes a replacement image. The browser restores the native viewport while awaiting the new capture, clears old marks/redactions/comment and local preview, and rejects late poll responses. Native preview and same-frame diagnostics are invalidated. Release and unsupported paused presentation paths refuse refresh. This is read-only prerequisite work: hosted Object publication, authenticated local transaction, Accept/Rollback and before/after comparison are still pending. No existing Object authority restriction was relaxed. Integrated validation pending.

## Stage 12H-B2-A: local Object transaction review barrier (source implementation)

The existing packaged Debug MARKUP local proposal verifier is shared through engine/livepatch/LocalProposal.h. It validates the exact locally authored envelope and payload digest with the existing SHA256, and is not a remote authentication path. StudioMarkupObjectTransaction uses the existing LivePatch Session, an explicitly trusted native barrier/scope, the reviewed generational entity allowlist and native single-set draft. It checks the original state receipt before Preview, requires exactly one new executed command and an actual newer verified presentation readback with matching state before Accept, binds the GPU submission receipt to patch ID and Session revision to reject late pre-rollback callbacks, delegates rollback to Session and its owner, and checks restored checksum/command count. Resume stays blocked through unresolved preview, rollback refresh and recovery. No new simulation writer or alternate owner. This is an isolated native integration prerequisite, not connected to HostedClient or WebView actions; real build scope, native adapter integration, actual Object mutation and GPU/UI acceptance remain pending. Stage 31 restriction unchanged.

## Stage 12H-B2-B: explicit local Studio owner lease (native source implementation)

Native StudioGameSurface connects its shared Object transaction to the actual GameClient ObjectPatchAdapter through a private, same-owner/same-tick HostedClient lease. The local caller must supply genuine trusted scope and a previously reviewed draft; no browser action accepts an envelope, payload, receipt or scope. The existing standalone entry refuses hosted context. During a transaction ordinary client frames and conflicting owner controls are blocked; only verified paused presentation may redraw. The transaction verifies an actual native tagged capture receipt before Accept, and requires restored state/receipt before releasing the pause after Rollback. Close/expiry requests rollback and do not resume while unresolved. Stop retires the old authority, invalidates the transaction, and never resumes it. A failed redraw retains the lock. Release and network/replay/non-authoritative contexts remain refused. Native source and an actual Simulation/ObjectPatchAdapter test have been authored; full build and runtime acceptance are pending. WebView controls and build-scope provenance creation remain unconnected, so the existing Studio UI still cannot publish Object patches.

## Next stages

1. Bind to the existing native frame capture APIs (`StudioGameSurface::captureNextFrame`, `gfx::Device::captureNextFrameTagged`). Acquire a genuine frame and its matching epoch/serial on the render owner, reject unsupported readback and resize races. Capture arbitration must not overwrite an existing capture request. Use PauseGate and require confirmed authoritative pause before capture and throughout annotation. Remote sessions without pause authority are rejected. Use Studio's native surface occlusion/reflow mechanism when showing the interactive overlay. Do not invent a rendered frame.
2. Add pointer/touch controls, undo, cancel and comment UI, use the actual image rectangle, and explicitly intercept gameplay input only while marking. Native client adapter uses the same model. Render the four stroke types and preserve the original capture.
3. Attach ECS references with world and generation, camera, depth/ID picking and diagnostics tagged to the exact frame. When unavailable, mark fields unknown; no cross-frame inference. Keep diagnostic data bounded and redact private paths and secrets.
4. Save versioned local feedback bundles with unique IDs, atomic persistence and explicit preview before external upload. Reuse existing agent assignment workflow; a task proposal is not an accepted agent assignment. Separate sending from local draft operations; no automatic execution of embedded text. Add typed Studio and MCP calls with native validation. No access tokens in the game client.
5. Link task status and PR evidence; restore reproducible view for before/after when possible. Capture replay and history only by opt-in. Measure GPU readback, idle cost, CPU/memory, and platform parity. Register skill, examples, real screenshots and web demo before delivery.

## Focused test

From repository root, with an existing writable build directory:

```sh
c++ -std=c++20 -Wall -Wextra -Werror -I. tests/markup/markup_session.cpp -o "$BUILD_ROOT/markup_session"
"$BUILD_ROOT/markup_session"
```

The portable fixture is registered in CMake/CTest as markup_session. No compilation or hardware test has been performed for Stage 3B.

### Studio native transaction provenance (Debug)

Stage 12H-B2-C1: native one-shot reviewed draft storage and read-only transaction status. Stage 12H-B2-C2: exact manifest-byte SHA-256, native entropy nonce and clean Git build identity are wired into the local Studio capture; no mutation RPC, scope disclosure or runtime publication. Portable and integrated verification pending. A missing or dirty Git source tree produces an empty build identity rather than a guessed SHA. A local manifest exceeding 16 MiB or missing entropy leaves draft-only operation. No session nonce is returned to the WebView.

### Studio local Object review (experimental, Debug)

Stage 12H-B2-C3 source: experimental Debug-only native-confirmed Object Preview/Accept/Rollback, one-shot reviewed draft and trusted view/lease/frame-delivery binding, native scope revalidation after confirmation, local before/after comparison and frame-null recovery controls. Enabled by default via AIVERSE_STUDIO_MARKUP_LOCAL_OBJECT in new Debug build configurations; Release remains excluded by NDEBUG guards. No remote or Release mutation; real owner, native/HTML build and GPU acceptance remain unverified.

The native host consumes the reviewed canonical request, verifies the exact frame delivered to the same trusted WebView, rechecks project hash and scope after a native confirmation, and calls the existing StudioGameSurface owner. Accept requires a fresh verified delivered frame and a second native confirmation. Rollback remains possible without a frame. The raw before/after images are held only in the local panel, not the clipboard/export. The delivery receipt is not evidence that a human actually looked at the image. The owner requested default enablement for Debug before integrated acceptance. This does not constitute runtime acceptance. Explicitly disable with -DAIVERSE_STUDIO_MARKUP_LOCAL_OBJECT=OFF; existing CMake caches retain their configured value.

## Stage 12I-A: persistent reviewed feedback (local Studio)

Stage 12I-A: explicit local project-scoped reviewed-feedback history for Game and Scene MARKUP. Versioned immutable text/redacted PNG records with SHA-256 integrity/deduplication, staged writes, capped storage, read-only reopening and explicit deletion. No raw image, replay, object transaction outcome, before/after persistence or remote upload. Browser and native integration remain unverified.

Use Review export, then Save local feedback. Local history lists records across Game and Scene for the current project; Open displays the saved text and redacted annotated PNG without restoring the runtime or active marks. Delete local record explicitly removes that archive. The native host accepts only the current reviewed preview ID, not arbitrary supplied text, image or filesystem path. The private project namespace is derived from its canonical local directory, so manifest edits do not reset history; moving the project creates a different namespace. The native archive reuses stagedWrite and SHA-256. It stores at most 32 records / 64 MiB per namespace in the normal single-host workflow, refuses new unique records when full, never auto-evicts, and deduplicates identical records. No cross-process quota locking or power-loss directory-fsync guarantee; PNG header/extent checks are not a full decoder. The bounded list verifies archived bytes on demand; no polling or background writes. Native and browser UI acceptance remain pending. History access currently requires an active MARKUP capture. Archive export and verified Object outcomes are future work.

## Stage 12I-B1: verified local Object outcomes

Stage 12I-B1 source: terminal Object outcome receipt issued only by the existing transaction coordinator on accepted verified frame or verified rollback readback; fixed-size evidence includes patch ID, before/final frame keys, tick, checksums and command counts. Studio surface exposes the receipt only after owner release. Explicit local outcome save reuses reviewed redacted feedback PNG and scrubbed metadata, binds lease/project/runtime and links the source feedback content ID. No final image persistence, automatic history or external export yet. Integrated acceptance pending.

After Accept or a fully verified Rollback, use Save verified Object outcome while the same MARKUP lease is active. The archive uses the previous reviewed redacted annotation image and a scrubbed report; the source feedback content ID identifies the original record if it was saved. No source path, nonce, raw frame or user-provided outcome is persisted. The latest terminal receipt is transient, cleared on lease retirement, restart or new transaction; automatic rollback during close is not automatically archived. The before/after checksum and command-count fields are evidence, not a replay or authored project mutation. Final comparison image redaction and explicit export remain future work.

## Stage 12I-B2: reviewed comparison archive

Stage 12I-B2 source: versioned paired-image local outcome archive, byte-compatible single-image legacy records, separately reviewed final-frame redaction bound to terminal receipt and trusted WebView delivery, explicit before-only or reviewed-comparison save, paired history reopening. Existing aggregate quota unchanged. Isolated history fixture 38/38 default and optimized; integrated native/HTML/GPU acceptance pending. Standalone history and external agent export remain pending.

After a verified Accept or restored Rollback, keep the current final frame active. Draw independent privacy masks with Redact, choose Review Before / Final, inspect both native-produced PNGs, then Save reviewed comparison. The native host checks the same project/lease/view, terminal frame key and tick, and delivery receipt; a fresh review invalidates the previous cached review. Save requires the current native review ID and unchanged terminal frame. No raw image or arbitrary browser-supplied image is saved. The before image is the previously reviewed annotated PNG, not a fresh raw screenshot. The final image is the independently redacted accepted or restored frame. A before-only archive remains explicitly available. Existing AIVMARK1 records retain byte encoding and SHA-256 IDs; AIVMARK2 adds a second PNG with its own length. Both count against the existing 32-record / 64-MiB archive quota; each PNG is capped at 8 MiB. The native header validation is not full PNG decode. History reopens the two images side by side, read-only. No automatic upload, replay or new owner mutation. Standalone browsing and agent export are separate subsequent work.

## Stage 12I-B3: standalone history and local agent bundle export

Stage 12I-B3 source: standalone dockable MARKUP History in the Scene workspace and window menu; typed project-bound archive list/open/delete/copy/export without an active game or capture, summary/ID search and Game/Scene/comparison/damaged filters, read-only paired-frame display, native confirmed deletion and explicit local JSON feedback bundle export. No agent dispatch, task assignment or world mutation. New filter fixture 4/4 and isolated strict TypeScript check passed; full native/HTML integration and export dialog acceptance not run.

Open MARKUP History from the Scene workspace or window menu, including while no simulation is running. The panel loads the current project's bounded archive on mount or explicit Refresh; search matches the displayed summary and content ID, not arbitrary full record text. Filters distinguish Game, Scene, paired comparisons and damaged records. Opening an entry only reads archived reviewed text and one or two redacted PNGs. Delete requires native confirmation and rechecks the project. Copy text requests the local clipboard; Export feedback bundle uses a native save dialog and reopens the verified content ID after the dialog, writes a new JSON file exclusively (refuses overwrite), including schema, kind, recordId, surface, archived text, imagePngBase64 and optional finalImagePngBase64. The export contains no native file path or runtime handle. It is not a replay, import or agent command, and no data is sent automatically. User-selected file creation is flushed but not claimed atomic on power loss; the original archive is untouched. Browser mocks refuse native history. External task links and results remain pending. No new archive format or quota changes.

## Stage 12I-C1: reviewed text handoff to the Studio agent

Stage 12I-C1 source: standalone MARKUP History prepares a bounded native text request carrying the archived feedback content ID. A focused trusted WebView receives an exact preview and one-use native review; explicit native confirmation rechecks project and immutable archive before delegating to the existing studio.agentStart/AgentRun (Codex or Claude Code). Only reviewed archived text is included; PNGs require separate explicit bundle export. Existing Agent panel shows live output; submission is not verified completion. Durable issue/PR/run links, automatic image attachment, external task status and repeat visual acceptance remain pending.

Open an archived record, choose Prepare agent request, inspect the exact generated text, select Codex or Claude Code, then Send reviewed request and approve the native dialog. The request includes the full record ID, source surface and archived text, within the existing 20,000-byte agent request limit. Oversized records are refused rather than silently shortened; use the existing export instead. The native review binds the view, project, content ID, exact text and one-use review ID. Navigation/destruction retires the view's review. A new review replaces the previous one; failed or cancelled submission does not automatically retry. The native host rereads the archive and checks the active project after confirmation, then passes the reviewed text to the existing Studio agent runner. No new runner, remote approval, automatic image transmission, automatic GitHub issue creation or claim of a completed fix. The user can open the existing Agent panel after submission. This is a text-only source integration, not end-to-end CLI acceptance.

## Stage 12I-C2A: persistent native agent run correlation

Stage 12I-C2A source: bounded persistent per-project MARKUP run journal with local 128-bit run ID, original feedback ID, client, prepared/submitted/refused/exited transitions and native exit code. Journal admission precedes existing AgentRun launch. StudioSession binds the observed launch serial and records terminal exit only for that launch; unfinished persisted records remain explicitly unresolved after restart. History exposes read-only runs with explicit refresh and live running state from the active native owner. No result or visual acceptance is inferred from exit zero. External issue/commit/PR associations and independent visual recheck remain pending.

For each explicitly confirmed MARKUP launch, the native host allocates a local run identity and writes a prepared record before dispatch. The existing AgentRun remains the only execution owner. StudioSession increments a launch serial only after AgentRun::start succeeds and records submitted or refused accordingly. A process exit is recorded from AgentRun::finished/exitCode on the same launch serial before another start or project replacement, or during native polling. The journal stores no prompt, transcript, credentials, raw image, provider session ID or absolute path. It uses the existing local staged writer, bounded to 128 run records per project (256 bytes each); there is no automatic eviction, cross-process quota lock, authentication of locally modified journal files or guaranteed power-loss directory durability. Journal admission failure prevents a new MARKUP launch; a write failure after an actual launch does not retry the launch. A prepared/submitted record without terminal evidence is unresolved, not a running process on a later Studio session. Read-only run history appears when a record is opened; Refresh runs reads current native status. An exit code of zero is not defect resolution or visual acceptance. Deleting a feedback image/text record does not delete its separate minimal run metadata; if the same content ID is saved again its prior associations remain. Run metadata deletion/retention UI, external GitHub issue/commit/PR links, verified repeat captures and full host acceptance remain pending.

## Stage 12I-C2B: explicit local GitHub references

MARKUP History can associate an exact GitHub issue, pull request or full 40-character lowercase commit URL with a submitted or exited local agent run. Choose Associate GitHub reference on the intended run, enter the URL without query/fragment, then review the native confirmation. Native storage checks the current project, archived feedback ID and exact run ID, validates the HTTPS GitHub object URL, and admits at most eight unique references per run. Duplicate references differing only in ASCII case are idempotent. Local journal v2 retains the same run state and native exit code and stores the literal user-confirmed provenance with each URL. v1 entries remain readable and unlinked entries still encode as v1. The reference is an explicit user assertion, not a provider response or evidence that the object exists, the agent changed it, or the defect is fixed. No remote request, automatic link extraction, external creation or automatic navigation. No new runner, world mutation or project file write. Existing journal cross-process and retention limitations remain; older binaries cannot read v2. Full native/HTML integration and independent visual recheck remain pending.

## Stage 12I-C3A: independent archived visual recheck

After the agent exits, reproduce the problem yourself in Game or Scene and save a separate reviewed single-image MARKUP record. Refresh History, open the original defect and choose Review another capture on the exited run. Select a distinct archived record from the same surface; Load comparison shows the original annotation beside the candidate, including the candidate text. Choose pass (defect not observed), fail (defect persists) or unresolved, then approve the native confirmation. Native loads both content-addressed records before preview and again before publication, binds a one-use review to the view, project, original feedback ID, run and candidate, and persists the explicit user verdict in journal v3. Up to eight distinct capture IDs per run, same verdict idempotent and conflicting verdict for the same capture refused; save a different reviewed record to repeat. References and exit code remain independent. Old v1/v2 records still load. Prior binaries cannot open v3. No new image storage, automatic closure, capture chronology proof, same-camera/tick/build guarantee or automatic reproduction. Deleting a capture can leave an orphaned evidence ID; retention controls and native fresh-capture correlation are pending. Full Studio acceptance is pending.

## Stage 12I-C3B: native post-exit capture receipt

From an exited run in History choose Arm fresh native capture, confirm natively, and reproduce the defect. Start a new Game or Scene MARKUP capture of the original surface, prepare a reviewed redacted preview and use Save local feedback within two minutes. The native intent is scoped to the current project, original content ID, run, surface and initiating view. The next matching successful capture start binds a focused capture view and native lease; preview/save must match that view, lease, exact FrameKey and preview ID. A successful reviewed archive save consumes the intent once and records its candidate content ID and native frame stamp in journal v4. A receipt failure leaves the ordinary archive intact and warns; no auto retry. Pending intents are in-memory only, replaced explicitly, retired on view retirement/project switch, cancelled on capture close or expiry, or by the History cancel action for the initiating view. No new capture owner, raw image persistence or remote upload. Refresh History to see receipts awaiting a verdict; review the exact two archived images and confirm Pass, Fail or Unresolved separately. Existing manual verdicts are never upgraded; a native verdict requires its receipt. v1/v2/v3 stay readable with unchanged encodings when no v4 receipts exist. Up to eight receipts and eight verdicts per run, no silent eviction. This proves native local capture correlation after recorded process exit, not the same build, camera, tick, world scenario, chronology of the original defect, actual GPU acceptance or a fix. Cross-process races, local tampering, retention and integrated native/HTML verification remain pending.

## Stage 12I-C4: explicit local retention

In MARKUP History remove individual GitHub associations, visual verdicts, or native capture receipts; a receipt with a dependent verdict cannot be removed until that verdict is removed. Remove local run and metadata explicitly removes that run and all its local associations, not its archived images or external GitHub objects. Native confirmation describes the exact target and the run snapshot is rechecked before applying; a currently tracked native run or a run with a pending fresh capture intent cannot be removed or edited through retention. Unresolved old process metadata may be removed explicitly only when not tracked in this Studio; confirm other instances are not running it. Find orphaned runs lists metadata with missing/damaged source archives for explicit removal. All archive deletion (including Game/Scene UI) goes through the focused native History confirmation path; an archive referenced as original feedback, manual verdict capture or native receipt by any run in the bounded project journal is refused until dependencies are removed. A damaged journal fails closed for archive deletion. No automatic eviction, cascade across files, remote deletion or filesystem path input. A successful removal reclaims the corresponding quota; existing staged write and codec versions remain unchanged, and the final extension removal can return to an earlier encoding. Cross-process races, local tampering, journal repair, cross-file atomicity and integrated acceptance remain pending.

## Stage 12I-C6A: standalone Debug shortcut InputFlow ownership

The standalone native MARKUP host resolves open/toggle, clip toggle and close as InputFlow Pressed actions rather than comparing physical keys in its dispatch. Defaults are still F9, F10 and Escape. Clip and modal close have separate active contexts; a held control before eligibility is not a new press. Touch entry is a normal hit-tested widget; its admitted finger is resolved through the canonical platform InputFlow adapter and retained until release/cancel. Focus loss clears owner controls, captured keys/finger and unfinished redaction/stroke. The existing native pause, capture and LivePatch transaction owners are unchanged. The optional local user-data file `markup-input-profile.json` uses the existing InputFlow profile schema (version 1), with keyboard mapping IDs `Markup.Shortcuts/1`, `Markup.Clip/2` and `Markup.Modal/3`; invalid or conflicting mappings keep defaults. No project binding changes or new input file format. No in-app shortcut editor yet. Packaged Debug compilation, actual rebind/focus/touch and drawing gesture migration are pending. The HTML5 and native annotation pointer paths are not certified by this stage.

## Stage 12I-C6B1: native annotation drawing InputFlow

The standalone Debug host receives frozen-image drawing gestures from the canonical platform InputFlow adapter with a dedicated Markup.Drawing context. Pressed admits an image-relative stroke, motion samples extend it, Completed finishes it, and Canceled discards it. Image geometry is supplied by the actual ImGui layout, not a second renderer. Frame or layout replacement, focus loss, resize, keyboard-layout change, preview switching and touch interruption cancel an unfinished gesture. Physical held levels are retained across context changes so a held pointer cannot accidentally begin a stroke on the next image. Native Session and Redactions remain the owners of the draft; the input context cannot pause, mutate or publish the game. HTML5 gesture migration and native runtime acceptance remain pending.

## Stage 12I-C6B2: HTML5 annotation InputFlow

Game/Scene markup SVG forwards normalized samples through the existing shared PanelInput transport, using the capture's typed native drawingInput operation. A private per-surface owner reuses StudioPanelInput with precise drawing admission (no selection travel threshold), the existing keyboard profile, a neutral handshake and native capture view/lease/FrameKey/focus checks. Semantic dragStart/drag/dragEnd/dragCancel drive annotation geometry; DOM does not select a physical draw action. Late responses, focus/capture loss, overflow, transport failure, image resize, frame replacement and owner retirement cancel the draft. Pending input blocks conflicting export/refresh/transaction actions. No browser-side write to game state; reviewed export still uses the existing native draft validator. Full Studio integration, real pointer/device behavior and catalog checks remain pending.

## Stage 12I-D: standalone overlay redesign and per-mark notes

The standalone Debug overlay (`apps/client/MarkupDebugHost.h`) shows the frozen frame full-bleed with an accent border and floating translucent controls: a status pill (mode, pause, tick and an evidence chip whose tooltip lists every evidence source), frame actions (refresh, before/after, Agent panel in bridge builds, Close & resume), a tool bar with vector icons (pen, box, oval, arrow, redact, undo, clip), and a composer with the overall comment, a "..." menu (scrub words, copy text, copy image, repro, save bundle, clip statistics) and the primary action. Marks are numbered and drawn with a soft glow; exported images keep the shared rasterizer. Status messages appear as a toast for five seconds.

Phones: portrait stacks the frame, a fixed three-row list of mark notes (newest first, scrolls), the tool bar and a two-row composer; landscape uses a right tool rail and a compact composer. Safe-area insets and the soft keyboard height are respected. Presses that land on a floating control never start a stroke (`MarkupDrawingInput::setOccluders`); a stroke already in progress may pass beneath them.

Every mark has its own text field (`Stroke::note`, `Session::setNote`): one printable line, at most 512 bytes, removed with its mark. The agent text prints it as `  note: ...` directly under the region line. A submission needs either a non-blank overall comment or at least one non-blank note; with notes only, the comment section reads "(none; see region notes)". Notes pass through the same text scrubbing as the comment. Studio Game/Scene HTML annotation edits notes since Stage 12I-E.

Verified on Linux (Debug, software Vulkan, Xvfb): desktop 1280x760, phone portrait 430x900 and landscape 900x420 with `AIVERSE_TOUCH_EMULATE=1`; notes reached task.txt in a saved bundle. Linux OpenGL capture still fails and leaves MARKUP without a message (pre-existing). Mac/Metal, real devices and Studio were not run.

## Stage 12I-E: Studio mark notes and frozen-frame zoom

Studio Game/Scene HTML annotation numbers every mark on the image and lists one note field per mark (`apps/studio-web/src/panels/markupNotes.ts` mirrors the native limits for UI state only). The draft sends `note` on a stroke only when it has text; `studioMarkupDraft` (`apps/studio-native/StudioMarkupDraft.h`) applies it through `Session::setNote`, so the shared model validates it, and a draft with notes and a blank comment is accepted. Non-string, control-character, over-512-byte and whitespace-only-without-comment notes are refused.

The standalone overlay can zoom and pan the frozen image: mouse wheel zooms around the cursor, middle or right drag pans, a two-finger pinch zooms around the fingers and a two-finger drag pans (up to 800%). The gestures are InputFlow actions in the existing `Markup.Drawing` context (`Markup.ViewWheel`, `Markup.ViewDrag`, `Markup.ViewPinch`, `Markup.ViewTouchPan`) and use the shared adapter's pinch/centroid codes. `MarkupView` (`apps/client/MarkupView.h`) keeps the magnified image covering the same frame box; drawing and floating note tags are clipped to it, and marks stay in normalized image coordinates, so zoom never changes an export. A second finger cancels a stroke in progress; a zoom chip in the status pill shows the level and resets to fit. This is presentation only: the game camera, the paused tick and the authoritative state are untouched, and the zoom resets for each new frame and on leaving MARKUP. Stage 12I-F adds a live camera mode.

## Stage 12I-F: live camera inside MARKUP

The standalone overlay has a **Camera** action (a move icon on narrow screens). In camera mode the paused match renders live frames: left or one-finger drag pans the top-down camera, the wheel or a pinch zooms, middle/right or two-finger drag pans. The gestures are the same InputFlow actions of `Markup.Drawing`; the host forwards them to `Authority::cameraNavigate`, which the client implements with the ordinary ground-anchored drag and distance zoom (`GameClient::markupCameraNavigate`). Gameplay input stays isolated and the tick never advances. A bar offers **Capture frame** (a new frozen frame through `PauseGate::requestRefresh`, replacing the old frame, its marks and redactions; the comment and scrub words stay), **Back** (camera returns to where this visit started, the old frame and marks stay) and **Resume**.

`Authority::cameraSnapshot` returns a restorer. The first camera visit stores the camera from before MARKUP; leaving MARKUP restores it before the match resumes, so after Resume the camera is exactly where it was. Camera mode is offered only for the flat top-down camera (not planet, direct control or campaign camera), outside clip browsing and refresh, and in bridge builds only with no LivePatch session or local proposal.

Verified on Linux (Debug, software Vulkan, Xvfb): desktop 1280x760 drag and wheel zoom, capture at the unchanged tick, a mark on the new frame, camera identical after Close & resume; Back keeps the frame and marks; phone portrait 430x900 one-finger drag and capture. Bridge-enabled `main.cpp` passes `-fsyntax-only`. Pinch on a real device, Mac/Metal and Android were not run.

## Touch entry button

On touch devices a Debug build shows a translucent round glass button with a pencil on the right edge, a little above the middle of the screen (clear of top HUD buttons, inside safe-area insets). Tapping it pauses the game and opens MARKUP; F9 does the same on desktop. Release builds never show it.

## Deleting one mark (2026-12-12)

Every mark's note field has a × button: it deletes that mark and its note; the other marks keep their order and are renumbered. Undo still removes the last mark. Works the same with mouse and touch (`markup::Session::removeStroke`, tested in `tests/markup/markup_session.cpp`).

## 4.1.0 scope (user, 2026-12-12)

- **Change everything on pause.** Meshes, textures, materials and shaders are uploaded, and game logic is rewritten arbitrarily, with no rebuild, on every platform. In principle a whole new game can be written in this mode.
- **Lua to C++.** After the agent fixes logic in the Lua twin, it ports the same change to the C++ module; the per-tick parity test must pass.
- **Multiplayer.** When any client enters MARKUP, every client pauses and shows a notice naming who paused. Only that client can resume (and leave MARKUP). If the pausing client disconnects, the pause becomes orphaned and any remaining player takes it over by opening MARKUP (landed in Stage 47, see "Multiplayer" below).

Landed toward it in 4.0: look, entity look, type and owner (#457), any persistent component add/set/remove (#465), .gltf upload (#467), custom shader code (#468), Lua twins (#440). Then: per-object material (#471, Stage 43), PRISMA stack add/enable/disable/remove (`prisma-stack:`, Stage 44; order stays the physical pipeline order, a custom order is a frame compositor through `prisma-graph:`). Lua to C++: an accepted `lua:<id>` edit owes a C++ port that carries the accepted twin and is carried only with a passing `--lua-twin-parity` report (Stage 45). New types from scratch: Kind Logic `types` adds types (with their view) and spawns them; the match reopens at the same paused tick (Stage 46). Multiplayer pause owned by the MARKUP client (Stage 47); LivePatch edits in a network match reach every client at the stop tick (Stage 50). Several edits on one pause ("Next edit (stay paused)") and the "new game from an empty project" end-to-end check (Stage 48).

Order for the remaining work: (1) per-object material, (2) PRISMA stack enable/disable/reorder, (3) Lua to C++ porting step in the agent loop with the parity gate, (4) new types, meshes and components from scratch on pause (new rules type + view + model in one patch), (5) multiplayer pause owned by the MARKUP client, (6) a "new game" end-to-end check that builds a small game from an empty project on pause.

## Multiplayer (Stage 47, 2026-12-12)

In a network match MARKUP pauses the match for every player:

- Open MARKUP (F9 or the round pencil button) on any player's client. The client asks the server (`Msg::MarkupPause`); the server picks one stop tick, and every client runs on to exactly that tick and stops there, with the same state (the per-tick checksum matches). MARKUP waits for this asynchronous pause (up to 10 s) before it captures the frame; until then the game keeps rendering.
- Every client shows "<name> opened MARKUP: the game is paused for everyone" (`net.markup.paused`, en and ru) until the match resumes, then "<name> resumed the game".
- Only the pausing client resumes: closing its MARKUP sends the resume. Another player may open MARKUP on the paused frame to mark it up, but closing it does not resume the match.
- If the pausing client disconnects or leaves, every client shows `net.markup.paused_orphaned`; any remaining player opens MARKUP to take the pause over, and closing it resumes. A client that reconnects gets the current pause state.
- While MARKUP holds the frame the client keeps its network session alive (pings and pause messages), so a long MARKUP session does not drop the player.
- LivePatch edits work in a network match (Stage 50, see "Edits in a network match" below): the pausing player's accepted simulation edits reach every client at the stop tick and apply there identically.
- Spectators never pause.

Code: `engine/net/Protocol.h` (`MarkupPauseMsg`, `MatchPauseMsg`), `engine/net/server/ServerMatch.cpp` (`onMarkupPause`, stop tick, frozen clock), `engine/net/Rollback.h` (`setStopTick`, `atStop`), `engine/net/NetClient.h` (`requestMarkupPause`, `matchPause`, `pauseReached`), `apps/client/Lobby.cpp` (`markupPaused`, `setMarkupPaused`, the notice), `apps/client/MarkupDebugHost.h` (asynchronous pause).

Tests: `aiverse_net_tests` `net_markup_pause_stops_everyone_at_one_tick` (two clients on the in-process server: both stop at the same tick with equal checksums, the other player cannot resume, the pauser resumes, the pauser's link dies and the other player takes the orphaned pause over and resumes, the match finishes without desync and the server replay re-simulates). Live check on Linux (Vulkan, lavapipe): `aiverse_server` and two `AiverseGame` clients matched in the 1v1 queue; Anna opened MARKUP, both stopped at tick 513 with the Russian notice on both screens, held for 15 s without a disconnect, Boris opened and closed MARKUP and the match stayed paused, Anna closed MARKUP and both continued. Not run: Mac, phones, web.

## Edits in a network match (Stage 50, 2026-12-12)

The player who paused the match edits it in MARKUP as in a local game; every other player gets the same change at the same tick:

- Only the pausing player's MARKUP may preview and accept LivePatch edits, and only once every client is at the stop tick. The other players mark up and send to the agent, but their previews are refused.
- Accept records the edit as system live commands at the stop tick (as in a local game). The client sends the ones not sent yet to the server (`Msg::LivePatchCommit`). The server checks the sender holds the pause at that tick and nothing of it is confirmed, keeps them as the first input of the stop tick and relays them (`Msg::LivePatchApply`) to the other players. Every client applies them at the stop tick before the match runs on (`Simulation::applyAgreedLiveCommands`), so the checksum stays equal, rollback re-simulation runs them again and the server's replay, arbiter and records contain them.
- The other players see "<name> changed the game in MARKUP" (`net.markup.patch_applied`); a refusal there says the game will desync (`net.markup.patch_refused`), and the desync report follows.
- Resume waits until the server has acknowledged the edits. After a reconnect the pausing client resends them and the server keeps them once; a player who reconnects during the pause gets them with the pause state. If the server never acknowledges them (15 s on a live link), the client resumes and says the edit was not sent (`net.markup.patch_unsent`).
- What travels: everything that changes the simulation through live commands: Kind Object (fields, spawn, remove, components, type and owner), Kind Logic live data (`rules`, `native:<id>`, `lua:<id>`). Checked so far: Object field edits (network test) and an Object spawn (live run); Logic live data uses the same commands but was not run in a network match. Presentation edits (Material, `look:`, `entity-look:`, PRISMA, Ui, shaders, models) change only the pausing player's screen. Refused in a network match: `code:<id>` (a native library reload is not in the input) and the `types` patch (it reopens the match).

Code: `engine/net/Protocol.h` (`LivePatchMsg`), `engine/net/server/ServerMatch.cpp` (`onLivePatchCommit`, the first input of the stop tick in `confirmNextTick`), `engine/net/NetClient.h` (`commitLivePatch`, acknowledgement and resend, the stop held until the edits ran), `engine/sim/Simulation.h` (`setNetworkLiveEdits`, `setLiveEditHold`, `applyAgreedLiveCommands`, `boundaryLiveCommands`), `apps/client/Lobby.cpp` (`commitNetLivePatch`).

Tests: `aiverse_net_tests` `net_markup_live_edit_reaches_everyone_at_the_stop_tick` (no edit without the pause, the other player cannot edit or commit, the pauser moves and heals a unit, both links drop while it commits and asks to resume, the pauser resends after its reconnect, the resume waits for the acknowledgement, the other player applies the edits at the stop tick after its own reconnect, the match ends without desync with equal result hashes and the server replay re-simulates with the edits). Live check on Linux (Vulkan, lavapipe): `aiverse_server` and two `AiverseGame` clients in the 1v1 queue; Anna's MARKUP paused both at tick 740 and sent the frame to the agent through the bridge; the agent proposed a Kind Object spawn of five of Anna's mushrooms; Anna previewed and accepted; the server logged the live patch at tick 740 with 5 commands; Boris's screen showed Anna's count go from 20 to 25 while still paused; after Resume the new mushrooms walked on both screens and the match ran without desync. Not run: Mac, phones, web.

## Several edits on one pause (Stage 48, 2026-12-12)

After a patch is resolved (accepted, rolled back, rejected or failed), press **Next edit (stay paused)**: MARKUP captures the paused frame again with the accepted edits on it, clears the marks and the comment, and you mark, write and Send to Agent again. The match never advances between edits, so a game can be built up step by step on one pause. Resume runs everything that was accepted. Checked end to end by building a small game from the Studio empty project in four edits (new types and spawns, rules, the HQ look, the HUD goal) on one pause; see docs/livepatch.md Stage 48.
