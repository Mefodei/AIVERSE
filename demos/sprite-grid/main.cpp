#include "engine/platform/input/InputFlowCore.h"
#include "engine/platform/Platform.h"
#include "engine/render/SpriteDeformation.h"
#include <emscripten/emscripten.h>

using namespace aiverse;
namespace flow = aiverse::lib::gameplay::inputflow;
namespace {
flow::InputFlow ui;
const flow::Control channels[]{{flow::Device::MouseButton, 0}, {flow::Device::Touch, 0},
    {flow::Device::Keyboard, int(platform::Key::Enter)}, {flow::Device::Keyboard, int(platform::Key::Space)}};
std::vector<float> vertices;
}

extern "C" {
EMSCRIPTEN_KEEPALIVE int initialize() {
    flow::InputContext panel{"SpriteGrid.Panel"};
    if (!ui.defineAction({"Activate", flow::ValueType::Boolean})) return 0;
    for (auto key : channels)
        panel.bind("Activate", key, {}, {flow::Trigger::pressed()});
    return ui.registerContext(panel) && ui.activateContext("SpriteGrid.Panel");
}
EMSCRIPTEN_KEEPALIVE void cancelInput() { ui.cancelAll(); }
EMSCRIPTEN_KEEPALIVE int activate(int device) {
    if (device < 0 || device > 3) return 0;
    ui.setControl(channels[device], 1);
    bool active = false;
    for (const auto& event : ui.update(0.f))
        if (event.action == "Activate" && event.phase == flow::Phase::Triggered) active = true;
    ui.setControl(channels[device], 0);
    ui.update(0.f);
    return active;
}

// Pack the engine's triangle stream for drawing. No second deformation solver.
EMSCRIPTEN_KEEPALIVE const float* bake(const char* recipe) {
    auto mesh = render::makeSpriteDeformation(Json::parse(recipe));
    vertices.clear();
    mesh.triangles([&](int a, int b, int c) {
        for (int i : {a, b, c}) {
            const auto& p = mesh.points[i];
            vertices.insert(vertices.end(), {p.uv.x+p.offset.x, p.uv.y+p.offset.y, p.uv.x, p.uv.y});
        }
    });
    return vertices.data();
}
}
