// AIVERSE XR stage X9b: the WebXR host glue end to end in a real browser (headless Chromium) with a mocked
// navigator.xr — EM_JS install, isSessionSupported, session start pausing the window loop, XR frames copied into
// the heap, decoded into XrInput / InputFlow and ArBackend, views and the layer framebuffer name, present(),
// session end resuming the window loop. Built with Emscripten by tests/xr/web/build.sh; driven by run.mjs.
#include "engine/xr/WebXrHost.h"
#include "engine/platform/InputFlow.h"

#include <emscripten.h>
#include <emscripten/html5.h>

namespace ei = aiverse::lib::gameplay::inputflow;
namespace wx = aiverse::platform::webxr;

namespace {
ei::InputFlow g_input;
ei::XrInput* g_xr = nullptr;
aiverse::xr::ArBackend g_ar;
int g_windowFrames = 0, g_xrFrames = 0, g_views = 0, g_framebuffer = -1, g_presentOk = 0, g_useRight = 0, g_screen = 0, g_planes = 0;
int g_blits = 0;
}

namespace aiverse::gfx {
// The test has no gfx device: count blits and keep the destination the host asked for.
bool blitGlColorToFramebuffer(Device&, TextureHandle, unsigned framebuffer, int, int, int w, int h) {
    g_framebuffer = int(framebuffer);
    ++g_blits;
    return w > 0 && h > 0;
}
}

namespace aiverse::platform::detail {
void runWebFrame() {
    ++g_xrFrames;
    g_input.update(1.0f / 72);
    const auto* s = g_input.state("UseRightAmount");
    g_useRight = s ? int(s->value.x * 100 + 0.5f) : -1;
    g_views = int(wx::views().size());
    g_screen = int(wx::decoded().screen.size());
    aiverse::xr::ArFrame f;
    if (aiverse::xr::pollAr(g_ar, 0, f)) g_planes = int(f.planes.size());
    std::vector<aiverse::gfx::TextureHandle> targets(wx::views().size());
    g_presentOk = wx::present(*reinterpret_cast<aiverse::gfx::Device*>(&g_input), targets) ? 1 : 0;  // device unused by the stub
}
}

extern "C" {
EMSCRIPTEN_KEEPALIVE int test_available() { return wx::available() ? 1 : 0; }
EMSCRIPTEN_KEEPALIVE int test_supported(int ar) { return wx::supported(ar ? wx::Mode::Ar : wx::Mode::Vr) ? 1 : 0; }
EMSCRIPTEN_KEEPALIVE int test_start(int ar) { return wx::start(ar ? wx::Mode::Ar : wx::Mode::Vr) ? 1 : 0; }
EMSCRIPTEN_KEEPALIVE void test_end() { wx::end(); }
EMSCRIPTEN_KEEPALIVE int test_value(int i) {
    switch (i) {
    case 0: return g_windowFrames;
    case 1: return g_xrFrames;
    case 2: return g_views;
    case 3: return g_framebuffer;
    case 4: return g_presentOk;
    case 5: return g_useRight;
    case 6: return g_screen;
    case 7: return g_planes;
    case 8: return wx::active() ? 1 : 0;
    case 9: return int(wx::mode());
    case 10: return g_blits;
    }
    return -1;
}
}

static void windowFrame() { ++g_windowFrames; }

int main() {
    EmscriptenWebGLContextAttributes a;
    emscripten_webgl_init_context_attributes(&a);
    a.majorVersion = 2;
    const auto ctx = emscripten_webgl_create_context("#canvas", &a);
    if (ctx <= 0) { emscripten_log(EM_LOG_ERROR, "no WebGL2"); return 1; }
    emscripten_webgl_make_context_current(ctx);
    std::string err;
    aiverse::platform::inputflow_config::installAsset(g_input, aiverse::platform::inputflow_presets::xrReference(), &err);
    g_xr = new ei::XrInput(g_input);
    wx::attachInput(g_xr);
    wx::attachAr(&g_ar);
    wx::available();  // installs the JS host and queries support
    emscripten_set_main_loop(windowFrame, 0, false);
    return 0;
}
