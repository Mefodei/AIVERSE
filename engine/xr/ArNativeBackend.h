#pragma once
// AIVERSE XR · the phone's own AR backend (roadmap xr-ar, stage X8).
//
//   auto backend = xr::makeNativeArBackend(&why);   // ARCore on Android, ARKit on iOS, nullptr elsewhere
//   xr::ArSession session(std::move(backend));
//   if (session.start(config)) ...   // else: run the game without AR, show the reason
//
// Both backends are opt-in at build time: CMake AIVERSE_ARCORE (Android, needs ARCORE_SDK_DIR) and AIVERSE_ARKIT
// (iOS). Without them, and on every other platform, makeNativeArBackend returns nullptr with a reason, so a game
// that offers AR still starts. Web AR goes through the WebXR host (engine/xr/WebXrHost.h), desktop development and
// CI through recorded sessions (ArRecording). What the game sees is mapped by engine/xr/ArNativeMapping.h,
// identical on both phones. The camera image (background) and depth occlusion are render-stage work.
//
// GPU-TWIN: exempt — backend selection, no computation.
#include "engine/xr/ArSession.h"

#include <memory>
#include <string>

namespace aiverse::xr {

// The platform's AR backend, or nullptr (reason in `why`): not built with AR, AR runtime missing or the device is
// unsupported (for example ARCore not installed). start() can still fail later, for example on a denied camera.
std::unique_ptr<ArBackend> makeNativeArBackend(std::string* why = nullptr);

// The display's rotation (Android Surface.ROTATION_0..3; iOS reads its interface orientation itself) and the game
// view's size in pixels: ARCore orients the camera pose and image by it, and both size the camera background's crop.
// Call at start and on every resize or rotation.
void nativeArSetDisplay(ArBackend& backend, int rotation, int width, int height);

} // namespace aiverse::xr
