// The two experiments of main.cpp as one 3D scene drawn by the engine's renderer.
#include "demos/shared/ShapeView.h"

extern "C" {
int initialize();
void tick();
void pulse(int device, int widget);
double readLab(int field);
}
using namespace aiverse;
using demo::Paint;
using render::float3;
namespace {
enum Field { Coin, Weight, Pressed, Floor, Spring, Height, Peak, Left };
constexpr uint32_t mint = 0x65efc3, amber = 0xffc468, steel = 0x96aec9, slate = 0x4c5f78, ink = 0x1a2638, gold = 0xf0b040, iron = 0x5d6674, white = 0xf2f6ff;
demo::Stage stage;
demo::Meadow ground;
demo::ShapeView view;
double accumulator = 0;
float swapped = 0, pressed = 0, lent = 0; // eased 0..1, for the picture only

float read(Field f) { return float(readLab(f)); }
void ease(float& value, float goal, double dt, float speed) { value += (goal - value) * std::min(1.f, float(dt) * speed); }

// Ten kilograms circle the two bodies as beads: nine and one. The exchange sends them across.
void mass(demo::Shapes& s) {
    const float3 weight{-6.4f, 1.5f, 1.2f}, coin{-3.2f, .52f - .14f * pressed, 1.2f};
    s.box({-6.4f, .4f, 1.2f}, {1.8f, .8f, 1.6f}, slate, 0, .08f);
    s.rod({-6.4f, .8f, 1.2f}, {-6.4f, 1.7f, 1.2f}, .6f, {iron, 0, 1, .7f});
    s.ring({-6.4f, 1.98f, 1.2f}, {0, 0, 1}, .34f, .1f, {iron, 0, 1, .7f});
    const Paint signal{pressed > .5f ? mint : amber, .5f};
    s.box({-3.2f, .12f, 1.2f}, {2.2f, .24f, 2.f}, ink, 0, .06f);
    s.box({-3.2f, .30f - .14f * pressed, 1.2f}, {1.8f, .16f, 1.6f}, signal, 0, .05f);
    s.rod(coin + float3{0, -.14f, 0}, coin + float3{0, .06f, 0}, .6f, {gold, .05f, 1, .9f});
    s.ring(coin + float3{0, .06f, 0}, {0, 1, 0}, .53f, .05f, {0xffe08a, .1f, 1, .9f});
    for (int i = 0; i < 10; ++i) {
        const bool single = i == 9;
        const float k = single ? 1 - swapped : swapped, a = float(i) * .698f + float(stage.time) * .7f;
        const float3 middle = weight * (1 - k) + coin * k + float3{0, .28f + 5.f * k * (1 - k), 0};
        s.ball(middle + float3{std::cos(a) * 1.f, .08f * std::sin(a * 2), std::sin(a) * 1.f}, .12f, {single ? gold : white, .5f, 1, .8f});
    }
    // The plate is wired to a gate that lifts at five kilograms.
    s.rod({-3.2f, .06f, .2f}, {-3.2f, .06f, -2.4f}, .05f, signal);
    for (float side : {-1.f, 1.f}) {
        s.box({-4.2f + side * 1.7f, 1.7f, -2.8f}, {.6f, 3.4f, .8f}, slate, 0, .07f);
        s.ball({-4.2f + side * 1.7f, 3.65f, -2.8f}, .22f, signal);
    }
    s.box({-4.2f, 3.2f, -2.8f}, {2.9f, .5f, .7f}, slate, 0, .07f);
    const float lift = 2.35f * pressed;
    for (int i = 0; i < 7; ++i) s.rod({-5.3f + .37f * float(i), .1f + lift, -2.8f}, {-5.3f + .37f * float(i), 2.95f + lift, -2.8f}, .055f, {steel, 0, 1, .8f});
    for (float y : {.5f, 1.4f, 2.3f}) s.rod({-5.5f, y + lift, -2.8f}, {-2.9f, y + lift, -2.8f}, .045f, {steel, 0, 1, .8f});
}
// The glow marks what is elastic now: the spring, or the floor for six seconds.
void bounce(demo::Shapes& s) {
    constexpr float x = 5.f, z = .4f, spring = 1.6f;
    const auto glow = [](float k) { return Paint{k > .5f ? mint : amber, .15f + .55f * k}; };
    s.rod({x, 0, z}, {x, .12f, z}, 1.75f, ink);
    s.rod({x, .02f, z}, {x, .18f, z}, 1.6f, glow(lent));
    const float ball = std::max(0.f, read(Height));
    const float squash = ball < .06f ? .88f : 1;
    s.ellipsoid({x, .18f + .32f * squash + ball, z}, {.32f, .32f * squash, .32f}, {0xff816f, .05f, 1, .8f});
    // A ruler of three metres and the mark of the best rebound.
    s.rod({x + 1.9f, 0, z - .9f}, {x + 1.9f, 3.9f, z - .9f}, .05f, {steel, 0, 1, .7f});
    for (int i = 0; i <= 6; ++i) s.rod({x + 1.9f, .18f + .5f * float(i), z - .9f}, {x + (i % 2 ? 1.6f : 1.35f), .18f + .5f * float(i), z - .9f}, .03f, i % 2 ? steel : white);
    if (const float peak = read(Peak); peak > .01f) s.ring({x, .5f + peak, z}, {0, 1, 0}, .62f, .025f, {mint, .9f});
    // The coil that owns the elasticity.
    s.rod({spring, 0, z}, {spring, .2f, z}, .8f, slate);
    const auto coil = [&](float u) { return float3{spring + .5f * std::cos(u * 31.4f), .25f + 1.5f * u, z + .5f * std::sin(u * 31.4f)}; };
    for (int i = 0; i < 80; ++i) s.rod(coil(float(i) / 80), coil(float(i + 1) / 80), .065f, glow(1 - lent));
    s.rod({spring, 1.78f, z}, {spring, 1.92f, z}, .68f, {steel, 0, 1, .7f});
    // Twelve lamps count down the six seconds.
    const int lamps = int(std::ceil(read(Left) * 2));
    for (int i = 0; i < 12; ++i) {
        const float a = demo::kPi * (1.5f - float(i) / 6);
        s.ball({x + 1.95f * std::cos(a), .08f, z + 1.95f * std::sin(a)}, .09f, {i < lamps ? mint : ink, i < lamps ? .9f : 0});
    }
}
void init(gfx::Device& dev) {
    demo::require(initialize(), "Simulation unavailable");
    ground.hills = .45f; ground.sink = .14f;
    ground.init(dev, 14, "", .12f);
    view.init(dev, 9.5f);
    stage.setSun(42);
    stage.shadowsAround(11, 7);
    stage.orbit = {{-.3f, 1.7f, 0}, 19, .16f, .24f, 6, 45, .04f, 1.35f};
}
void command(int device, int widget, float) { pulse(device, widget); }
void frame(gfx::Device&, double dt) {
    accumulator += dt;
    while (accumulator >= 1. / 60) { tick(); accumulator -= 1. / 60; }
    ease(swapped, read(Coin) > read(Weight) ? 1.f : 0.f, dt, 3);
    ease(pressed, read(Pressed), dt, 5);
    ease(lent, read(Left) > 0 ? 1.f : 0.f, dt, 6);
    ground.draw(stage, {1.05f, .92f, 1.f, 1}, {0, 0, 0, 0}, {});
    demo::Shapes shapes;
    mass(shapes);
    bounce(shapes);
    view.draw(stage.renderer, shapes);
#ifdef __EMSCRIPTEN__
    EM_ASM({ window.labStatus && window.labStatus($0, $1, $2, $3, $4); }, readLab(Coin), readLab(Pressed), readLab(Floor), readLab(Peak), readLab(Left));
#endif
}
}
DEMO_API void control(int device, int widget, float value) { command(device, widget, value); }
int aiverseMain(int argc, char** argv) { return demo::run(stage, "AIVERSE · TRANSMUTE", {init, frame, command}, argc, argv); }
