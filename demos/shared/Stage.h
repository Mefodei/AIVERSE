// The common part of the small web demos: the engine's renderer, sky and sun, a meadow, an orbit camera on InputFlow
// and, in a native build, frames of a scripted run. A demo adds only what it shows; its page holds buttons and text.
#pragma once
#include "engine/platform/Platform.h"
#include "engine/platform/input/InputFlowCore.h"
#include "engine/render/Prisma.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/TerraWeaveGrassRender.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <numbers>
#include <string>
#include <vector>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#define DEMO_API extern "C" EMSCRIPTEN_KEEPALIVE
#else
#define DEMO_API extern "C"
#endif

namespace aiverse::demo {
namespace flow = lib::gameplay::inputflow;
using render::float3;
using render::float4;

inline void require(bool ok, const char* message) {
    if (ok) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

struct Orbit {
    float3 target{0, 3, 0};
    float distance = 20, yaw = .7f, pitch = .18f;
    float nearest = 4, farthest = 80, lowest = .02f, highest = 1.35f;
};

class Stage {
public:
    render::Renderer3D renderer;
    render::Camera camera;
    Orbit orbit;
    double time = 0;
    std::function<void(float3 from, float3 direction)> tap; // a click or a touch on the picture that did not turn the view

    int economy = 0; // 0 full picture .. 3 for a weak or software GPU; a demo thins its grass by it

    // A slow device gets a cheaper picture. It never goes back, so the picture does not flicker.
    void adapt() {
        const auto now = std::chrono::steady_clock::now(); // the frame clock of the platform is clamped
        const double seconds = std::chrono::duration<double>(now - last_).count();
        last_ = now;
        if (++frames_ < 3 || economy == 3) return; // the first frames compile shaders
        slow_ = seconds > .045 ? slow_ + 1 : std::max(0, slow_ - 1);
        if (seconds > (frames_ < 9 ? 1.5 : .4)) economy = 3;
        else if (slow_ > 24) ++economy;
        else return;
        slow_ = 0;
        renderer.setShadowQuality(economy > 1 ? render::ShadowQuality::Low : render::ShadowQuality::Medium);
        renderer.setMaterialQuality(render::MaterialQuality::Medium);
        prisma_.setQuality(economy > 2 ? render::PrismaQuality::Off : render::PrismaQuality::Low);
    }
    void init(gfx::Device& dev) {
        device_ = &dev;
        require(renderer.init(dev), "Renderer unavailable");
        renderer.setShadowQuality(platform::isTouchDevice() ? render::ShadowQuality::Low : render::ShadowQuality::High);
        renderer.setMaterialQuality(platform::isTouchDevice() ? render::MaterialQuality::Medium : render::MaterialQuality::High);
        renderer.setModelLodFadeWidth(0);
        camera.fovY = .62f; camera.zNear = .1f; camera.zFar = 400;
        camera.minDistance = .5f; camera.maxDistance = 300;
        setSun(38);
        bindInput();
        require(prisma_.init(dev), "PRISMA unavailable");
        prisma_.setQuality(platform::isTouchDevice() ? render::PrismaQuality::Low : render::PrismaQuality::High);
        prisma_.setSettings(render::parsePrisma(Json::parse(R"({"effects":[{"type":"smaa"},
            {"type":"bloom","intensity":0.18,"threshold":0.9},{"type":"colorGrade","saturation":1.08,"contrast":1.06}]})"), {}));
    }
    // Degrees above the horizon. Low sun is warm.
    void setSun(float degrees) {
        const float s = degrees * std::numbers::pi_v<float> / 180, warm = 1 - std::clamp(degrees / 40.f, 0.f, 1.f);
        auto& l = renderer.lighting;
        l.sunDir = {std::cos(s) * .75f, std::sin(s), std::cos(s) * .66f};
        l.sunColor = {1.f, .95f - .22f * warm, .84f - .42f * warm};
        l.sunIntensity = 2.5f;
        l.skyColor = {.62f, .72f, .88f};
        l.groundColor = {.36f, .36f, .24f};
        l.skyDome = true;
        l.fogColor = {.74f, .82f - .05f * warm, .88f - .16f * warm};
        l.zenithColor = {.30f, .50f, .74f};
        l.fogDensity = .0012f;
        l.sunGlow = .35f + .5f * warm;
        l.shadowSoftness = .12f;
    }
    // One press of a page control. The page names the device, InputFlow owns the trigger.
    bool press(int device) {
        if (device < 0 || device >= int(std::size(kPress))) return false;
        input_.setControl(kPress[device], 1);
        bool pressed = false;
        for (const auto& e : input_.update(0)) if (e.action == "Press" && e.phase == flow::Phase::Triggered) pressed = true;
        input_.setControl(kPress[device], 0);
        input_.update(0);
        return pressed;
    }
    void cancelInput() { input_.cancelAll(); held_ = 0; touches_.clear(); }
    void event(const platform::Event& e) {
        using platform::EventType;
        const auto drag = [&](float dx, float dy) {
            input_.addDelta({flow::Device::MouseAxis, 0}, dx); input_.addDelta({flow::Device::MouseAxis, 1}, dy);
        };
        switch (e.type) {
        case EventType::MouseDown: if (e.button == 0) { held_ = 1; x_ = e.x; y_ = e.y; moved_ = 0; } break;
        case EventType::MouseUp: if (held_ && e.button == 0) point(0, e.x, e.y); held_ = 0; break;
        case EventType::MouseMove: if (held_) { moved_ += std::hypot(e.x - x_, e.y - y_); drag(e.x - x_, e.y - y_); x_ = e.x; y_ = e.y; } break;
        case EventType::MouseWheel: input_.addDelta({flow::Device::MouseWheel, 1}, e.wheelY); break;
        case EventType::TouchBegin: moved_ = touches_.empty() ? 0 : 1e3f; touches_.push_back({e.touchId, e.x, e.y}); break;
        case EventType::TouchMove: {
            const float before = spread();
            for (auto& t : touches_) if (t.id == e.touchId) {
                if (touches_.size() == 1) moved_ += std::hypot(e.x - t.x, e.y - t.y), drag(e.x - t.x, e.y - t.y);
                t.x = e.x; t.y = e.y;
            }
            if (before > 1 && spread() > 1) input_.addDelta({flow::Device::Touch, 1}, std::log(spread() / before));
            break;
        }
        case EventType::TouchEnd: if (touches_.size() == 1) point(1, touches_[0].x, touches_[0].y); [[fallthrough]];
        case EventType::TouchCancel: std::erase_if(touches_, [&](auto& t) { return t.id == e.touchId; }); break;
        case EventType::KeyDown: if (!e.repeat) input_.setControl({flow::Device::Keyboard, int(e.key)}, 1); break;
        case EventType::KeyUp: input_.setControl({flow::Device::Keyboard, int(e.key)}, 0); break;
        case EventType::FocusLost: cancelInput(); break;
        default: break;
        }
    }
    void begin(double dt) {
        time += dt;
        input_.update(float(dt));
        const auto value = [&](const char* name) { const auto* s = input_.state(name); return s ? s->value.x : 0.f; };
        orbit.yaw -= value("Turn") * .006f + value("TurnKeys") * float(dt) * 1.4f;
        orbit.pitch = std::clamp(orbit.pitch + value("Tilt") * .005f, orbit.lowest, orbit.highest);
        orbit.distance = std::clamp(orbit.distance * std::exp(-value("Zoom") * .11f - value("Pinch") - value("ZoomKeys") * float(dt) * 1.2f), orbit.nearest, orbit.farthest);
        const int w = std::max(1, platform::framebufferWidth()), h = std::max(1, platform::framebufferHeight());
        camera.target = orbit.target; camera.yaw = orbit.yaw; camera.pitch = orbit.pitch;
        // The page covers the left side with its panel, a narrow page the lower half. The scene stands in the free part
        // and moves away until its width fits there.
#ifdef __EMSCRIPTEN__
        const float window = std::max(1.f, float(platform::windowWidth())), covered = window > 700 ? std::min(350 / window, .5f) : 0;
        camera.lensShift = window > 700 ? render::float2{covered, 0} : render::float2{0, .34f};
#else
        const float covered = 0;
#endif
        camera.distance = orbit.distance * std::max(1.f, 1.28f * float(h) / (float(w) * (1 - covered)));
        renderer.setPresentationTime(float(time));
        renderer.beginScene(camera, w, h);
    }
    void finish() {
        gfx::PassDesc pass;
        const auto& sky = renderer.lighting.fogColor;
        pass.clearColor[0] = sky.x; pass.clearColor[1] = sky.y; pass.clearColor[2] = sky.z;
        renderer.render(pass, &prisma_);
        renderer.resolvePrisma();
    }
    // Sway of leaves and grass: tip offset in metres, phase, gust.
    float4 wind(float amount, float reach) const {return {amount * reach, amount * reach * .55f, float(std::fmod(time * 1.9, 628.0)), .3f + .5f * amount}; }
    void shadowsAround(float radius, float height) { renderer.setShadowBounds({-radius, -.5f, -radius}, {radius, height, radius}); }

private:
    void point(int device, float x, float y) {
        if (!tap || moved_ > 8 || !press(device)) return;
        const float w = std::max(1.f, float(platform::windowWidth())), h = std::max(1.f, float(platform::windowHeight()));
        const render::mat4 p = camera.proj(w / h, false), view = camera.view();
        const float vx = (2 * x / w - 1 + p.at(0, 2)) / p.at(0, 0), vy = (1 - 2 * y / h + p.at(1, 2)) / p.at(1, 1);
        float3 d;
        for (int i = 0; i < 3; ++i) (&d.x)[i] = view.at(0, i) * vx + view.at(1, i) * vy - view.at(2, i);
        tap(camera.eye(), render::normalize(d));
    }
    struct Touch { int64_t id; float x, y; };
    static constexpr flow::Control kPress[]{{flow::Device::MouseButton, 0}, {flow::Device::Touch, 0},
        {flow::Device::Keyboard, int(platform::Key::Enter)}, {flow::Device::Keyboard, int(platform::Key::Space)}};
    float spread() const {return touches_.size() < 2 ? 0 : std::hypot(touches_[0].x - touches_[1].x, touches_[0].y - touches_[1].y); }
    void bindInput() {
        flow::InputContext panel{"Demo.Panel"}, view{"Demo.View"};
        require(input_.defineAction({"Press", flow::ValueType::Boolean}), "Input");
        for (const auto& c : kPress) panel.bind("Press", c, {}, {flow::Trigger::pressed()});
        for (const char* name : {"Turn", "Tilt", "Zoom", "Pinch", "TurnKeys", "ZoomKeys"}) require(input_.defineAction({name, flow::ValueType::Axis1D}), "Input");
        view.bind("Turn", {flow::Device::MouseAxis, 0}); view.bind("Tilt", {flow::Device::MouseAxis, 1});
        view.bind("Zoom", {flow::Device::MouseWheel, 1}); view.bind("Pinch", {flow::Device::Touch, 1});
        const auto key = [](platform::Key k) { return flow::Control{flow::Device::Keyboard, int(k)}; };
        view.bind("TurnKeys", key(platform::Key::Right)); view.bind("TurnKeys", key(platform::Key::Left), {flow::Modifier::negate()});
        view.bind("ZoomKeys", key(platform::Key::Up)); view.bind("ZoomKeys", key(platform::Key::Down), {flow::Modifier::negate()});
        for (auto* c : {&panel, &view}) require(input_.registerContext(*c) && input_.activateContext(c->name), "Input");
    }
    gfx::Device* device_ = nullptr;
    render::Prisma prisma_;
    flow::InputFlow input_;
    int frames_ = 0, slow_ = 0;
    std::chrono::steady_clock::time_point last_{};
    int held_ = 0; float x_ = 0, y_ = 0, moved_ = 0;
    std::vector<Touch> touches_;
};

// Soil with grass on it. One grass patch is generated and drawn many times.
class Meadow {
public:
    float hills = 1, sink = 0; // height of the hills, and how far below zero the ground is drawn (a paved place lies on it)
    // `radius` in metres; an empty `preset` leaves the ground without grass; `dirt` 0..1 is the share of bare soil in the colour of the ground.
    void init(gfx::Device& dev, float radius, std::string_view preset, float dirt, int grassHeightCm = 0) {
        using namespace terraweave;
        radius_ = radius;
        render::MeshBuilder soil;
        constexpr int kRings = 200, kSectors = 360;
        for (int r = 0; r <= kRings; ++r) for (int s = 0; s <= kSectors; ++s) {
            const float t = float(r) / kRings, d = 220 * t * t * t + 14 * t, a = float(s) / kSectors * 2 * std::numbers::pi_v<float>;
            const float x = std::cos(a) * d, z = std::sin(a) * d;
            const float n = .55f * noise(x, z, 420, 1) + .30f * noise(x, z, 95, 2) + .15f * noise(x, z, 24, 3);
            const float bare = std::clamp(dirt + (n - .5f) * 1.3f, 0.f, 1.f), shade = .78f + .44f * noise(x, z, 38, 4);
            const float4 grass{.215f, .315f, .110f, 1}, earth{.330f, .290f, .165f, 1};
            const float e = .5f + d * .02f;
            soil.addVertex({x, height(x, z), z}, render::normalize({height(x - e, z) - height(x + e, z), 2 * e, height(x, z - e) - height(x, z + e)}), render::rgbaf({(grass.x + (earth.x - grass.x) * bare) * shade, (grass.y + (earth.y - grass.y) * bare) * shade,
                (grass.z + (earth.z - grass.z) * bare) * shade, 1}));
        }
        for (int r = 0; r < kRings; ++r) for (int s = 0; s < kSectors; ++s) {
            const auto a = uint32_t(r * (kSectors + 1) + s), b = a + 1, c = a + kSectors + 1, d = c + 1;
            if (r) soil.addTriangle(a, b, c);
            soil.addTriangle(b, d, c);
        }
        soil_ = soil.upload(dev);
        if (preset.empty()) return; // open ground, no blades
        GrassPatch patch; patch.key = 1; patch.seed = 0x6d656164; patch.bounds = {0, 0, 400, 400};
        auto meadow = *grassMeadowPreset(preset);
        if (grassHeightCm) for (auto& s : meadow.species) s.heightCm = std::max<uint32_t>(3, s.heightCm * uint32_t(grassHeightCm) / 40);
        auto quality = meadowGrassQuality(platform::isTouchDevice() ? GrassTier::Mobile : GrassTier::Medium, std::move(meadow));
        patch.maximumBlades = quality.maxBladesPerPatch;
        GrassPresentationOptions options; options.windSway = true;
        grass_ = makeGrassPatchLodModel(patch, [](int64_t, int64_t) { return int32_t(0); }, quality, {}, &options);
        require(grass_ && render::uploadModel(dev, *grass_), "Grass upload failed");
        const int n = int(std::ceil(radius / 4));
        for (int z = -n; z < n; ++z) for (int x = -n; x < n; ++x) {
            const float cx = float(x) * 4 + 2, cz = float(z) * 4 + 2;
            if (std::hypot(cx, cz) > radius) continue;
            const auto h = terraweave::detail::mix64(uint64_t(x + 64) * 131 + uint64_t(z + 64));
            reach_.push_back(std::hypot(cx, cz));
            places_.push_back(render::mat4::translate({cx, 0, cz}) * render::mat4::rotateY(float(h % 4) * std::numbers::pi_v<float> / 2) * render::mat4::translate({-2, 0, -2}));
        }
    }
    float height(float x, float z) const { // a flat plot with hills behind it
        const float far = std::clamp((std::hypot(x, z) - radius_ * 1.1f) / 90, 0.f, 1.f);
        return hills * far * far * (3 - 2 * far) * (4 + 26 * noise(x, z, 7800, 9) + 5 * noise(x, z, 2600, 10));
    }
    // Alpha 0 of the blades: bare soil.
    void draw(Stage& stage, float4 soil, float4 blades, float4 wind, float height = 1) const {
        auto& renderer = stage.renderer;
        const float reach = radius_ * (stage.economy > 2 ? .3f : 1 - .2f * float(stage.economy));
        renderer.drawMesh(soil_, render::mat4::translate({0, -sink, 0}), soil, render::kDrawNoCastShadow, .02f);
        if (blades.w <= 0) return;
        for (size_t i = 0; i < places_.size(); ++i) {
            if (reach_[i] > reach) continue;
            const float low = std::clamp((reach - reach_[i]) / (reach * .6f), .05f, 1.f); // no border: the grass gets lower towards it
            render::ModelDraw d; d.model = grass_.get(); d.world = places_[i] * render::mat4::scale({1, height * low, 1}); d.tint = blades;
            d.flags = render::kDrawNoCastShadow; d.useVertexParameters = true; d.vertexParameters = wind; d.maxVertexOffsetMetres = .25f;
            renderer.drawModel(d);
        }
    }

private:
    static float noise(float x, float z, int64_t period, uint64_t salt) {
        return float(terraweave::grassdetail::valueNoise(7, int64_t(std::floor(x * 100)), int64_t(std::floor(z * 100)), period, salt)) * .001f;
    }
    float radius_ = 30;
    render::Mesh soil_;
    std::unique_ptr<render::Model> grass_;
    std::vector<render::mat4> places_;
    std::vector<float> reach_;
};

struct Hooks {
    std::function<void(gfx::Device&)> init;
    std::function<void(gfx::Device&, double)> frame;            // between Stage::begin and Stage::finish
    std::function<void(int device, int widget, float value)> control;
};

// Browser: runs for ever. Native: `demo PREFIX command...`, where a command is `widget=value`, `shot:name` or `wait:frames`.
inline int run(Stage& stage, const char* title, Hooks hooks, int argc, char** argv) {
    static Hooks h; h = std::move(hooks);
    static std::vector<std::string> script; static size_t at = 0; static int wait = 0; static bool busy = false;
    platform::AppConfig cfg; cfg.title = title; cfg.width = 1280; cfg.height = 720;
#ifndef __EMSCRIPTEN__
    cfg.highDpi = false; cfg.width = 1280; cfg.height = 720;
    if (argc < 2) { std::fprintf(stderr, "Usage: %s PREFIX [widget=value | shot:name | wait:frames]...\n", argv[0]); return 2; }
    for (int i = 1; i < argc; ++i) script.push_back(argv[i]);
    at = 1; wait = 2;
#else
    (void)argc; (void)argv;
#endif
    platform::AppCallbacks cb;
    cb.init = [&stage](gfx::Device& dev) { stage.init(dev); h.init(dev); };
    cb.event = [&stage](const platform::Event& e) { stage.event(e); };
    cb.frame = [&stage](gfx::Device& dev, double dt) {
        if (!script.empty()) {
            dt = .1;
            if (wait > 0) --wait;
            else if (!busy && at == script.size()) platform::requestQuit();
            while (wait <= 0 && !busy && at < script.size()) {
                const std::string c = script[at++];
                if (c.starts_with("shot:")) {
                    busy = true;
                    dev.captureNextFrame([name = script[0] + c.substr(5) + ".ppm"](int w, int hh, std::vector<uint8_t> px) {
                        std::ofstream f(name, std::ios::binary); f << "P6\n" << w << " " << hh << "\n255\n";
                        for (size_t i = 0; i + 3 < px.size(); i += 4) f.write(reinterpret_cast<const char*>(&px[i]), 3);
                        require(f.good(), "Cannot save a frame"); busy = false;
                    });
                } else if (c.starts_with("wait:")) wait = std::atoi(c.c_str() + 5);
                else { h.control(0, std::atoi(c.c_str()), float(std::atof(c.c_str() + c.find('=') + 1))); }
            }
        }
        stage.begin(std::min(dt, .1));
        h.frame(dev, std::min(dt, .1));
        stage.finish();
#ifdef __EMSCRIPTEN__
        stage.adapt();
        static int frames = 0;
        if (++frames == 2) EM_ASM({ window.stageReady && window.stageReady(); });
#endif
        dev.endPass();
    };
    return platform::run(cfg, cb);
}
} // namespace aiverse::demo
