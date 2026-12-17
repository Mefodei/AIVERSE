---
name: aiverse-xr
description: Add VR headset or phone AR play to any AIVERSE game - XR controllers and tracked hands through InputFlow, the XR rig (move, snap/smooth turn), grab and throw, teleport, in-world UI panels, AR planes/anchors/hit tests, recorded AR sessions for desktop testing, OpenXR and WebXR hosts.
---

# XR and AR (headsets, phones)

Read `docs/agents/xr.md` (owner rules, exemptions, stage log) and the XR section of `docs/enhanced-input.md` first.
Everything here is shared engine code: no genre, no game-specific logic in `engine/xr/`. Device input always goes
through InputFlow; poses and AR tracking are presentation and never enter the authoritative tick except as
validated commands.

## Pieces and where they live

| Need | API | Header |
|---|---|---|
| Controllers and hands as input | `Device::XrButton` / `Device::XrAxis`, `XrInput`, `inputflow_presets::xrReference()` | `engine/platform/input/XrInput.h`, `engine/platform/EnhancedInputPresets.h` |
| Tests without a headset | `XrSimulator`, `syntheticHand()` | `engine/platform/XrSimulator.h` |
| OpenXR runtime (Windows GL; Monado in CI) | `OpenXrStereo::attachInput(&xrInput)` | `engine/render/OpenXrStereo.h`, `engine/xr/OpenXrInput.h` |
| Player origin, move, turn, vignette | `XrRig` + `applyXrRigCommands()`, `XrRigDriver` | `engine/xr/XrRig.h` |
| Grab and throw | `XrGrabbable`, `applyXrGrabCommands()`, `XrGrabDriver`, `driveHeldBodies()` | `engine/xr/XrGrab.h` |
| Teleport | `XrTeleporter`, `applyXrTeleportCommands()`, `XrTeleportDriver`, `physicsArcRay()` | `engine/xr/XrTeleport.h` |
| UI panels in the world | `XrWorldPanel`, `XrWorldUiDriver` (events for the panel's `UiLayer`) | `engine/xr/XrWorldUi.h` |
| Drawing a panel, laser, cursor | `XrPanelView` (UiLayer into a target, quad in Renderer3D), `xrLaser()` | `engine/xr/XrPanelView.h` |
| Controller vibration | `XrHapticsBridge` (XR controllers as gamepads in `haptics::system()`, `pulse(hand, ...)`) | `engine/xr/XrHaptics.h` |
| Phone AR | `ArSession`, `ArSceneSync`, `ArAttached`, `recordedAr`, `ArRecorder` | `engine/xr/ArSession.h` |
| Phone AR on the device (ARCore / ARKit, opt-in builds) | `makeNativeArBackend(&why)`, `nativeArSetDisplay()` | `engine/xr/ArNativeBackend.h`, `engine/xr/ArNativeMapping.h` |
| Checking AR on a phone | `ArProbe` (log of tracking/planes/anchors); `aiversebuild --ar-probe` | `engine/xr/ArProbe.h` |
| Camera picture behind the scene (phone AR) | `ArSession::cameraImage()`, `ArCameraBackground` (`upload`, `draw` after `beginScene`) | `engine/xr/ArCameraBackground.h` |
| Real objects hide virtual ones (depth occlusion, LiDAR iPhone / ARCore Depth API) | `ArSessionConfig::depth`, `ArSession::depthImage()`, `ArCameraBackground::uploadDepth` + `setOcclusion(true, zNear, zFar, clipDepthZeroToOne)`; scene camera from `arCameraView(session, cam)` (pose + `ArSession::fov()`) | `engine/xr/ArCameraBackground.h`, `engine/xr/ArNativeMapping.h` |
| Browser XR | `webxr.js` packer, `decodeWebXrFrame()`, `ArBackend` | `engine/platform/web/webxr.js`, `engine/xr/WebXrProtocol.h` |
| Saves | `registerXrRigPersistence(sim)` (rig, grabbable, held, teleporter, panel) | `engine/xr/XrRigPersistence.h` |

## VR game recipe

1. Install `xrReference()` (or your own asset with `xrButton`/`xrAxis` controls; keep action names if you reuse
   the drivers). Contexts: `XR.Locomotion`, `XR.Interaction`, `XR.UI` (activated by the UI driver).
2. Create the rig entity: `Transform` + `XrRig` (+ `XrTeleporter`). Register persistence.
3. Per frame on the client, after `InputFlow::update()`: `XrRigDriver::update` → `XrRigCommand`;
   `XrWorldUiDriver::update` first, then skip grab/teleport for a hand where `pointing(hand)` is true;
   `XrGrabDriver::update` → `XrGrabCommand`s; `XrTeleportDriver::update` → optional `XrTeleportCommand`.
   Send commands to the simulation; apply them in the tick with the matching `applyXr*Commands`.
4. Physics owner: `driveHeldBodies()` each tick, `applyXrThrows()` with the throws `applyXrGrabCommands` returned.
5. Comfort: feed `XrRigDriver::vignette()` and `XrTeleportDriver::fade()` to the post stack; offer snap and
   smooth turn (`XrRig::turnMode`).
6. Haptics: pulse on `XrGrabDriver::grabbedThisFrame()` and `XrWorldUiDriver::hoverEntered()` through
   `engine/platform/Haptics.h` (see the `aiverse-haptics` skill).
7. Focus loss: `XrGrabDriver::releaseAll()`, `XrTeleportDriver::cancel()`, `XrWorldUiDriver::cancel()`.

## Phone AR recipe

1. Create an ArSession with recordedAr(json) on desktop, std::make_unique<ArBackend>() for WebXR
   or makeNativeArBackend(&why) on a supported platform. Call session.start(config).
   For WebXR pass session.backend() to attachAr and detach before destroying the session.
2. Each frame use session.update(time) and apply its changes with ArSceneSync::apply.
   arSceneSyncAccess() declares read-only ArAttached, writes to Transform, ArPlane and ArAnchor
   and structural changes in the presentation World. Use takeAnchorRequests and pushAnchorPose
   on the WebXR host to refine anchors.
3. Placing: `session.hitTest(rayOrigin, rayDir)` → `session.createAnchor(hit)`. Screen taps come from InputFlow
   touch (native) or `WebXrDecoded::screen` (web).
4. Record a session on a device with `ArRecorder` and commit it next to the game's tests to reproduce bugs.

## Do not

- Do not read OpenXR/WebXR/ARCore/ARKit input outside these hosts or bind devices to gameplay directly.
- Do not put poses, AR planes or anchors into simulation state; send validated commands.
- Do not add a second UI system for VR: panels forward ordinary pointer events to `UiLayer`.
- Several live panels: one `UiLayer` + `XrPanelView` per panel. The first `UiLayer` initialises RmlUi; further ones get their own context and renderer and share its fonts and files (`init(dev)` without font/reader). Shut further layers down before the first.
- Do not claim headset or phone behaviour from Linux tests; report hardware checks as NOT RUN.

## Tests

`ctest -R "^xr_"` in a root build with tests (rig, grab, teleport, world UI, AR session, WebXR protocol and packer,
OpenXR input against Monado when installed). Node is needed for `xr_webxr_pack`.
