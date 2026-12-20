// Embedded host for two panels on one AIVERSE surface. The page supplies
// layout and accessible widget activations. ECS and drawing stay in C++.
#include "Scene.h"
#include "engine/gfx/webgpu/WebGPU.h"
#include "engine/platform/PlatformCommon.h"
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#include <cmath>

using namespace aiverse;
namespace {
std::unique_ptr<gfx::Device> device;
transmute_demo::Scene scene;
platform::HostedView surface;
transmute_demo::Panel left{}, right{};
bool russian = false;
std::string clipboard;
}

// This embedded target does not own the browser's window, storage or clipboard.
// These are the platform callbacks needed by ImGuiLayer in this host.
namespace aiverse::platform {
float windowWidth() { return surface.width; }
float windowHeight() { return surface.height; }
float dpiScale() { return surface.scale; }
bool isTouchDevice() { return surface.touch; }
bool readContentFile(const std::string& path, std::string& out) {
    return path == "engine/assets/fonts/ui.ttf" && detail::readFileStd(path,out);
}
std::string clipboardText() { return clipboard; }
void setClipboardText(const std::string& value) { clipboard = value; }
}

extern "C" EMSCRIPTEN_KEEPALIVE void layoutLab(float width,float height,float scale,
    float x1,float y1,float w1,float x2,float y2,float w2,int ru) {
    if (!(width>0 && height>0 && width<=4096 && height<=4096 && scale>=1 && scale<=2)) return;
    surface.width=width;
    surface.height=height;
    surface.scale=scale;
    surface.fbWidth=std::lround(width*scale);
    surface.fbHeight=std::lround(height*scale);
    left={x1,y1,w1};
    right={x2,y2,w2};
    russian=ru!=0;
    emscripten_set_canvas_element_size("#canvas",surface.fbWidth,surface.fbHeight);
}

namespace {
void fail() { EM_ASM({ Module.reportUnavailable(); }); }
void frame() {
    if (gfx::webGPUDeviceLost(*device) || gfx::webGPUWantsWebGL2(*device)) {
        emscripten_cancel_main_loop();
        cancelInput();
        fail();
        return;
    }
    if (!surface.fbWidth || !surface.fbHeight) return;
    const double now=emscripten_get_now();
    static double previous=now;
    device->beginFrame(surface.fbWidth,surface.fbHeight);
    scene.frame(*device,(now-previous)/1000.,left,right,russian,false);
    device->endFrame();
    previous=now;
    EM_ASM({ Module.presentStats($0,$1,$2,$3,$4); },readLab(0),readLab(2),readLab(3),readLab(6),readLab(7));
}
}

int main() {
    EM_ASM({ Module.attachLab(); });
    if (!gfx::requestWebGPUDevice("#canvas",[](std::unique_ptr<gfx::Device> dev,const std::string&) {
        if (!dev || !scene.init(*dev)) { fail(); return; }
        device=std::move(dev);
        emscripten_set_main_loop(frame,0,false);
    })) fail();
}
