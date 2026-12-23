// Eleven game mechanics as 3D scenes. Each one is its own ECS Simulation; the engine's renderer draws the solids it lists.
#include "Runtime.h"
#include "demos/shared/ShapeView.h"

using namespace aiverse;
namespace {
demo::Stage stage;
demo::Meadow ground;
demo::ShapeView view;
lab::Runtime runtime;
bool russian = false, fresh = true;
double accumulator = 0;

struct Look { float height, distance, yaw, pitch; };
Look looks(const std::string& id) {
    if (id == "forensics") return {1.7f, 19, .0f, .20f};
    if (id == "parallax") return {1.0f, 18.5f, .5f, .36f};
    if (id == "umbra") return {2.4f, 20.5f, .26f, .28f};
    if (id == "fold") return {1.0f, 18, .10f, .55f};
    if (id == "palimpsest") return {2.2f, 20.5f, .3f, .24f};
    if (id == "chronos") return {1.6f, 18, .16f, .24f};
    return {2.0f, 19, .2f, .22f};
}
void describe() {
    const auto& item = runtime.current();
    const auto l = looks(item.id);
    stage.orbit = {{0, l.height, 0}, l.distance, l.yaw, l.pitch, 6, 45, .04f, 1.35f};
    accumulator = 0; fresh = true;
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module.describe($0, UTF8ToString($1), UTF8ToString($2), UTF8ToString($3), UTF8ToString($4), UTF8ToString($5)); },
        runtime.index(), item.id, item.title.get(russian), item.hint.get(russian), item.primary.get(russian), item.secondary.get(russian));
#endif
}
void init(gfx::Device& dev) {
    int selected = 0;
#ifdef __EMSCRIPTEN__
    russian = EM_ASM_INT({ return Module.russian ? 1 : 0; });
    for (int i = 0; i < int(lab::exhibits.size()); ++i)
        if (EM_ASM_INT({ return Module.addScene($0, UTF8ToString($1)) ? 1 : 0; }, i, lab::exhibits[size_t(i)]->id)) selected = i;
#endif
    demo::require(runtime.start(selected), "Scene unavailable");
    ground.hills = .45f; ground.sink = .14f;
    ground.init(dev, 14, "", .12f);
    view.init(dev, 9.5f);
    stage.setSun(42);
    stage.shadowsAround(11, 7);
    describe();
}
// The page names the device and the button. Runtime owns the trigger and the scene.
void command(int device, int widget, float) {
    const int before = runtime.index();
    runtime.pulse(device, widget);
    if (widget == 2 || runtime.index() != before) describe();
}
void frame(gfx::Device&, double dt) {
    accumulator += dt;
    while (accumulator >= 1. / 60) { runtime.step(); accumulator -= 1. / 60; }
    ground.draw(stage, {1.05f, .92f, 1.f, 1}, {0, 0, 0, 0}, {});
    view.draw(stage.renderer, runtime.picture());
#ifdef __EMSCRIPTEN__
    static std::string shown;
    const auto status = runtime.status(russian);
    if (fresh || shown != status) { fresh = false; shown = status; EM_ASM({ Module.present(UTF8ToString($0)); }, status.c_str()); }
#endif
}
}
DEMO_API void control(int device, int widget, float value) { command(device, widget, value); }
DEMO_API void cancelInput() { stage.cancelInput(); runtime.cancel(); }
int aiverseMain(int argc, char** argv) { return demo::run(stage, "AIVERSE · Mechanics", {init, frame, command}, argc, argv); }
