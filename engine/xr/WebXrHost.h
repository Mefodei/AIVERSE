// AIVERSE XR · WebXR session host for the web platform (roadmap xr-ar, stage X9b).
//
// Games built with AIVERSE_WEB_XR=ON (aiversebuild sets it when game.json enables XR; off by default so other web
// games keep their startup size) can enter immersive-vr or immersive-ar from a user gesture. While a session runs,
// the window loop pauses and the XR frame loop calls the game's ordinary frame callback once per XR frame; inside
// it, views() gives the eye viewports, poses and frustum tangents (build CameraXrEye / makeXrCameraViews from them)
// and present() copies one finished RGBA8 target per view into the XR layer. Controller and hand input goes to the
// attached XrInput (so InputFlow bindings match OpenXR), AR frames to the attached ArBackend.
// Everywhere else (native platforms, web without AIVERSE_WEB_XR) the functions are inert stubs.
#pragma once

#include "engine/gfx/Gfx.h"
#include "engine/xr/WebXrProtocol.h"

#include <span>
#include <vector>

namespace aiverse::platform::webxr {

enum class Mode : std::uint8_t { Vr, Ar };

#if defined(__EMSCRIPTEN__) && defined(AIVERSE_WEB_XR)
bool available();                    // compiled in and navigator.xr present
bool supported(Mode mode);           // false until the browser answers isSessionSupported (asynchronous)
bool start(Mode mode);               // call from an input event handler (user activation); false if refused at once
void end();
bool active();
Mode mode();
void attachInput(lib::gameplay::enhanced::XrInput* input);   // nullptr detaches
void attachAr(xr::ArBackend* backend);                  // nullptr detaches
// Inside the frame callback of an XR frame only:
bool inXrFrame();
const std::vector<xr::WebXrView>& views();
const xr::WebXrDecoded& decoded();   // screen/gaze pointers of this frame
bool present(gfx::Device& device, std::span<const gfx::TextureHandle> targets);
#else
inline bool available() { return false; }
inline bool supported(Mode) { return false; }
inline bool start(Mode) { return false; }
inline void end() {}
inline bool active() { return false; }
inline Mode mode() { return Mode::Vr; }
inline void attachInput(lib::gameplay::enhanced::XrInput*) {}
inline void attachAr(xr::ArBackend*) {}
inline bool inXrFrame() { return false; }
inline const std::vector<xr::WebXrView>& views() { static const std::vector<xr::WebXrView> none; return none; }
inline const xr::WebXrDecoded& decoded() { static const xr::WebXrDecoded none; return none; }
inline bool present(gfx::Device&, std::span<const gfx::TextureHandle>) { return false; }
#endif

} // namespace aiverse::platform::webxr
