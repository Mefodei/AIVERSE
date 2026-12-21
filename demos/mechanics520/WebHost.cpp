#include "Runtime.h"
#include "engine/gfx/webgpu/WebGPU.h"
#include "engine/platform/PlatformCommon.h"
#include "engine/render/ImGuiLayer.h"
#include <emscripten/emscripten.h>
#include <algorithm>

using namespace aiverse;
namespace {
std::unique_ptr<gfx::Device> device;
render::ImGuiLayer layer;
lab::Runtime runtime;
bool russian = false, running = false;
std::string clipboard, lastStatus;
double accumulator = 0;
}

// The embedded RHI surface has a fixed logical size and 2x backing store.
// CSS scales it to fit the available space. No browser storage access.
namespace aiverse::platform {
float windowWidth() { return 800; }
float windowHeight() { return 400; }
float dpiScale() { return 2; }
bool isTouchDevice() { return false; }
bool readContentFile(const std::string& path, std::string& out) {
    return path == "engine/assets/fonts/ui.ttf" && detail::readFileStd(path,out);
}
std::string clipboardText() { return clipboard; }
void setClipboardText(const std::string& value) { clipboard = value; }
}

namespace {
void describe() {
    const auto& item = runtime.current();
    EM_ASM({
        Module.describe($0, UTF8ToString($1), UTF8ToString($2), UTF8ToString($3),
                        UTF8ToString($4), UTF8ToString($5));
    }, runtime.index(), item.id, item.title.get(russian), item.hint.get(russian),
       item.primary.get(russian), item.secondary.get(russian));
    lastStatus.clear();
    accumulator = 0;
}
void fail() {
    running = false;
    runtime.cancel();
    EM_ASM({ Module.reportUnavailable(); });
}
void frame() {
    if (gfx::webGPUDeviceLost(*device) || gfx::webGPUWantsWebGL2(*device)) {
        emscripten_cancel_main_loop();
        fail();
        return;
    }
    const double now = emscripten_get_now();
    static double previous = now;
    const double dt = std::clamp((now-previous)/1000.,0.,.1);
    previous = now;
    accumulator += dt;
    while (accumulator >= 1./60) { runtime.step(); accumulator -= 1./60; }
    device->beginFrame(1600,800);
    layer.newFrame(dt);
    runtime.draw(russian);
    device->beginPass(gfx::PassDesc{});
    layer.render();
    device->endPass();
    device->endFrame();
    const auto status = runtime.status(russian);
    if (!running || lastStatus != status) {
        running = true;
        lastStatus = status;
        EM_ASM({ Module.present(UTF8ToString($0)); }, status.c_str());
    }
}
}

extern "C" EMSCRIPTEN_KEEPALIVE void cancelInput() { runtime.cancel(); }
extern "C" EMSCRIPTEN_KEEPALIVE void pulse(int deviceFamily,int widget) {
    if (!running) return;
    runtime.pulse(deviceFamily,widget);
    if (widget >= 2 && widget < 3 + int(lab::exhibits.size())) describe();
}
int main() {
    russian = EM_ASM_INT({ return Module.russian ? 1 : 0; });
    int selected = 0;
    for (int i=0; i<int(lab::exhibits.size()); ++i) {
        if (EM_ASM_INT({ return Module.addScene($0,UTF8ToString($1)) ? 1 : 0; },
                       i,lab::exhibits[i]->id)) selected = i;
    }
    if (!runtime.start(selected)) { fail(); return 1; }
    describe();
    EM_ASM({ Module.attachLab(); });
    if (!gfx::requestWebGPUDevice("#canvas",[](std::unique_ptr<gfx::Device> dev,const std::string&) {
        if (!dev || !layer.init(*dev,"engine/assets/fonts/ui.ttf",22)) { fail(); return; }
        device=std::move(dev);
        emscripten_set_main_loop(frame,0,false);
    })) fail();
}
