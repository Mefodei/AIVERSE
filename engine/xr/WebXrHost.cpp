// AIVERSE XR · WebXR session host, Emscripten implementation (roadmap xr-ar, stage X9b). See WebXrHost.h.
// The JS side (engine/platform/web/webxr.js, linked with --pre-js) owns the XRSession and packs frames; this file
// only copies them into the heap, decodes them and runs the platform frame. No action logic here: InputFlow
// resolves bindings from the XrInput this host feeds.
#if defined(__EMSCRIPTEN__) && defined(AIVERSE_WEB_XR)
#include "WebXrHost.h"

#include "engine/gfx/gl/GlExternalBlit.h"
#include "engine/platform/input/XrInput.h"

#include <emscripten.h>
#include <emscripten/html5.h>

namespace aiverse::platform::detail { void runWebFrame(); }

namespace {
struct HostState {
    bool initialized = false, available = false, supportedVr = false, supportedAr = false;
    bool active = false, inFrame = false;
    aiverse::platform::webxr::Mode mode = aiverse::platform::webxr::Mode::Vr;
    aiverse::lib::gameplay::enhanced::XrInput* input = nullptr;
    aiverse::xr::ArBackend* ar = nullptr;
    std::vector<aiverse::xr::WebXrView> views;
    aiverse::xr::WebXrDecoded decoded;
    unsigned framebuffer = 0;
};
HostState& host() { static HostState s; return s; }
} // namespace

EM_JS(int, aiverse_webxr_install, (), {
    if (typeof aiverseWebXr === 'undefined' || typeof navigator === 'undefined' || !navigator.xr) return 0;
    var gl = GL.currentContext ? GL.currentContext.GLctx : null;
    if (!gl) return 0;
    var heap = { fp: 0, fcap: 0, vp: 0, vcap: 0 };
    function copy(src, n, which) {
        var cap = which === 'f' ? heap.fcap : heap.vcap;
        if (cap < n) {
            if (which === 'f') { if (heap.fp) _free(heap.fp); heap.fcap = n * 2; heap.fp = _malloc(heap.fcap * 4); }
            else { if (heap.vp) _free(heap.vp); heap.vcap = n * 2; heap.vp = _malloc(heap.vcap * 4); }
        }
        var ptr = which === 'f' ? heap.fp : heap.vp;
        HEAPF32.set(src.subarray(0, n), ptr >> 2);
        return ptr;
    }
    Module.aiverseXrHost = aiverseWebXr.createHost(gl, {
        frame: function (f, fn, v, vn, fb) {
            var id = 0;
            if (fb) {
                if (!fb.name) { fb.name = GL.getNewId(GL.framebuffers); GL.framebuffers[fb.name] = fb; }
                id = fb.name;
            }
            _aiverse_webxr_frame(copy(f, fn, 'f'), fn, copy(v, Math.max(vn, 1), 'v'), vn, id);
        },
        started: function (mode) { _aiverse_webxr_started(mode === 'immersive-ar' ? 1 : 0); },
        ended: function () { _aiverse_webxr_ended(); }
    });
    Module.aiverseXrHost.query().then(function (s) {
        _aiverse_webxr_supported(s['immersive-vr'] ? 1 : 0, s['immersive-ar'] ? 1 : 0);
    });
    return 1;
});
EM_JS(void, aiverse_webxr_request, (int ar), {
    if (!Module.aiverseXrHost) return;
    Module.aiverseXrHost.start(ar ? 'immersive-ar' : 'immersive-vr').catch(function (e) { console.warn('AIVERSE WebXR: ' + e); });
});
EM_JS(void, aiverse_webxr_stop, (), { if (Module.aiverseXrHost) Module.aiverseXrHost.end(); });

namespace aiverse::platform::webxr {
namespace {
void ensureInstalled() {
    auto& h = host();
    if (h.initialized) return;
    h.initialized = true;
    h.available = aiverse_webxr_install() != 0;
}
} // namespace

bool available() { ensureInstalled(); return host().available; }
bool supported(Mode m) { ensureInstalled(); return m == Mode::Ar ? host().supportedAr : host().supportedVr; }
bool start(Mode m) {
    if (!supported(m) || host().active) return false;
    aiverse_webxr_request(m == Mode::Ar ? 1 : 0);
    return true;
}
void end() { if (host().active) aiverse_webxr_stop(); }
bool active() { return host().active; }
Mode mode() { return host().mode; }
void attachInput(lib::gameplay::enhanced::XrInput* input) { host().input = input; }
void attachAr(xr::ArBackend* backend) { host().ar = backend; }
bool inXrFrame() { return host().inFrame; }
const std::vector<xr::WebXrView>& views() { return host().views; }
const xr::WebXrDecoded& decoded() { return host().decoded; }
bool present(gfx::Device& device, std::span<const gfx::TextureHandle> targets) {
    auto& h = host();
    if (!h.inFrame || targets.size() != h.views.size()) return false;
    bool ok = true;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto& v = h.views[i];
        ok = gfx::blitGlColorToFramebuffer(device, targets[i], h.framebuffer, v.x, v.y, v.width, v.height) && ok;
    }
    return ok;
}
} // namespace aiverse::platform::webxr

extern "C" {
EMSCRIPTEN_KEEPALIVE void aiverse_webxr_supported(int vr, int ar) {
    host().supportedVr = vr != 0;
    host().supportedAr = ar != 0;
}
EMSCRIPTEN_KEEPALIVE void aiverse_webxr_started(int ar) {
    auto& h = host();
    h.active = true;
    h.mode = ar ? aiverse::platform::webxr::Mode::Ar : aiverse::platform::webxr::Mode::Vr;
    emscripten_pause_main_loop();  // the XR session's frame loop drives frames now
}
EMSCRIPTEN_KEEPALIVE void aiverse_webxr_ended() {
    auto& h = host();
    h.active = false;
    h.views.clear();
    h.decoded = {};
    if (h.input) h.input->focusLost();
    emscripten_resume_main_loop();
}
EMSCRIPTEN_KEEPALIVE void aiverse_webxr_frame(const float* frame, int frameLength, const float* views, int viewLength, unsigned framebuffer) {
    auto& h = host();
    if (!h.active || frameLength <= 0) return;
    aiverse::lib::gameplay::enhanced::XrFrame xrFrame;
    aiverse::xr::ArFrame arFrame;
    aiverse::xr::WebXrDecoded decoded;
    if (!aiverse::xr::decodeWebXrFrame(std::span<const float>(frame, std::size_t(frameLength)), xrFrame, &arFrame, &decoded)) return;
    if (h.input) h.input->submit(xrFrame);
    if (h.ar && decoded.hasAr) h.ar->pending = std::move(arFrame);
    h.views = aiverse::xr::decodeWebXrViews(std::span<const float>(views, std::size_t(viewLength > 0 ? viewLength : 0)));
    h.decoded = std::move(decoded);
    h.framebuffer = framebuffer;
    h.inFrame = true;
    aiverse::platform::detail::runWebFrame();
    h.inFrame = false;
}
}
#endif
