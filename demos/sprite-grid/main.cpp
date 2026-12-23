// The sprite deformation of the engine on a painted metal plate that stands in a 3D scene. A click on the plate hits it.
#include "demos/shared/ShapeView.h"
#include "engine/render/SpriteDeformation.h"

using namespace aiverse;
using render::float2;
using render::float3;
using render::float4;
namespace {
enum Widget { Preset, Grid, Undo, Reset, Columns, Strength, Radius, Hit };
constexpr float kWide = 7.2f, kTall = 2.88f, kMiddle = 2.5f, kThick = .09f;
demo::Stage stage;
demo::Meadow ground;
demo::ShapeView view;
gfx::Device* device = nullptr;
std::unique_ptr<render::Model> plate;
render::Image paint;
render::Mesh lines;
std::vector<float2> hits;
int columns = 18, strength = 95, radius = 42, rows = 7, blows = 0;
bool grid = false, dirty = true;

// ---- the picture of the sprite: rounded boxes and strokes with smooth edges
render::Image painted() {
    constexpr int w = 1280, h = 512;
    render::Image out; out.name = "AX-07"; out.repeat = false; out.width = w; out.height = h; out.rgba.resize(size_t(w) * h * 4);
    std::vector<float3> px(size_t(w) * h, float3{.06f, .08f, .10f});
    const auto cover = [&](float x0, float y0, float x1, float y1, float3 colour, auto distance) {
        for (int y = std::max(0, int(y0) - 2); y < std::min(h, int(y1) + 3); ++y) for (int x = std::max(0, int(x0) - 2); x < std::min(w, int(x1) + 3); ++x) {
            const float a = std::clamp(.5f - distance(float(x) + .5f, float(y) + .5f), 0.f, 1.f);
            auto& p = px[size_t(y) * w + size_t(x)]; p = p * (1 - a) + colour * a;
        }
    };
    const auto rgb = [](uint32_t c) { return float3{float(c >> 16 & 255) / 255, float(c >> 8 & 255) / 255, float(c & 255) / 255}; };
    const auto rect = [&](float x, float y, float rw, float rh, float r, uint32_t c) {
        cover(x, y, x + rw, y + rh, rgb(c), [=](float px_, float py) {
            const float dx = std::abs(px_ - x - rw / 2) - rw / 2 + r, dy = std::abs(py - y - rh / 2) - rh / 2 + r;
            return std::hypot(std::max(dx, 0.f), std::max(dy, 0.f)) + std::min(std::max(dx, dy), 0.f) - r;
        });
    };
    const auto stroke = [&](float ax, float ay, float bx, float by, float r, uint32_t c) {
        cover(std::min(ax, bx) - r, std::min(ay, by) - r, std::max(ax, bx) + r, std::max(ay, by) + r, rgb(c), [=](float x, float y) {
            const float ux = bx - ax, uy = by - ay, k = std::clamp(((x - ax) * ux + (y - ay) * uy) / std::max(1e-3f, ux * ux + uy * uy), 0.f, 1.f);
            return std::hypot(x - ax - ux * k, y - ay - uy * k) - r;
        });
    };
    rect(4, 4, w - 8, h - 8, 34, 0x8d9aa2); rect(10, 12, w - 20, h - 22, 32, 0x4e5e68); rect(38, 38, w - 76, h - 76, 26, 0x1c252c);
    for (int i = 0; i < 24; ++i) rect(46, 46 + float(i) * 17.5f, w - 92, 18.5f, i == 0 || i == 23 ? 9.f : 0.f, (0xf2u - uint32_t(i) * 2) << 16 | (0x9cu - uint32_t(i) * 2) << 8 | 0x2au);
    rect(78, 80, w - 156, 7, 3, 0xffd68a); rect(78, 424, w - 156, 7, 3, 0x7b2f18);
    constexpr uint32_t dark = 0x20262b;
    for (int i = 0; i < 9; ++i) for (int k = 0; k < 10; ++k) stroke(100 + 38.f * float(i) + 2.4f * float(k), 392, 124 + 38.f * float(i) + 2.4f * float(k), 342, 2.6f, dark);
    // AX-07 in strokes
    const float t = 118, b = 296, m = 13;
    stroke(110, b, 165, t, m, dark); stroke(165, t, 220, b, m, dark); stroke(130, 240, 200, 240, m, dark);
    stroke(268, t, 372, b, m, dark); stroke(372, t, 268, b, m, dark);
    stroke(424, 208, 486, 208, m, dark);
    stroke(560, t, 616, t, m, dark); stroke(560, b, 616, b, m, dark); stroke(536, t + 26, 536, b - 26, m, dark); stroke(640, t + 26, 640, b - 26, m, dark);
    for (auto [x, y, u, v] : {std::array{536.f, t + 26, 560.f, t}, {616.f, t, 640.f, t + 26}, {536.f, b - 26, 560.f, b}, {616.f, b, 640.f, b - 26}}) stroke(x, y, u, v, m, dark);
    stroke(692, t, 800, t, m, dark); stroke(800, t, 730, b, m, dark);
    for (int i = 0; i < 4; ++i) { rect(872, 136 + 64.f * float(i), 316, 30, 13, 0x632e1f); rect(872, 141 + 64.f * float(i), 316, 22, 10, dark); }
    for (int i = 0; i < 6; ++i) for (float y : {24.f, float(h) - 24}) {
        const float x = 44 + 238.4f * float(i);
        rect(x - 13, y - 13, 26, 26, 13, 0x18232b); rect(x - 10, y - 10, 20, 20, 10, 0xb1bcc1); rect(x - 7, y - 2, 14, 4, 2, 0x27353e);
    }
    for (size_t i = 0; i < px.size(); ++i) for (int k = 0; k < 4; ++k) out.rgba[i * 4 + size_t(k)] = k == 3 ? 255 : uint8_t(std::clamp((&px[i].x)[k], 0.f, 1.f) * 255 + .5f);
    return out;
}
// ---- the deformed sprite as a sheet of metal. It gives way backwards by half of the push that the recipe makes in its plane.
void rebuild() {
    dirty = false;
    rows = std::max(2, int(std::lround(float(columns) * .4f)));
    char text[160];
    std::snprintf(text, sizeof text, R"({"columns":%d,"rows":%d,"strength":0)", columns, rows);
    std::string recipe = text;
    for (size_t i = 0; i < hits.size(); ++i) {
        std::snprintf(text, sizeof text, R"(%s{"x":%.4f,"y":%.4f,"dy":%d,"strength":%.2f,"radius":%.2f})", i ? "," : ",\"points\":[",
            hits[i].x, hits[i].y, hits[i].y < .5f ? 1 : -1, strength * .01, radius * .01);
        recipe += text;
    }
    const auto mesh = render::makeSpriteDeformation(Json::parse(recipe + (hits.empty() ? "}" : "]}")));
    const auto at = [&](int i) {
        const auto& p = mesh.points[size_t(i)];
        const float x = p.offset.x * kWide, y = p.offset.y * kTall;
        return float3{(p.uv.x + p.offset.x - .5f) * kWide, kMiddle - (p.uv.y + p.offset.y - .5f) * kTall, -.5f * std::hypot(x, y)};
    };
    auto model = std::make_unique<render::Model>(); model->path = "demo/plate"; model->batching.autoLod = false;
    render::Material front; front.name = "Paint"; front.roughness = .38f; front.metallic = .1f; front.baseTex = 0;
    render::Material metal; metal.name = "Steel"; metal.roughness = .45f; metal.metallic = .6f; metal.baseColor = {.30f, .34f, .38f, 1}; metal.doubleSided = true;
    model->materials = {front, metal};
    model->images = {paint};
    const int n = columns + 1, count = n * (rows + 1);
    std::vector<float3> normals(size_t(count), float3{0, 0, 0});
    mesh.triangles([&](int a, int b, int c) {
        for (int i : {a, c, b}) model->indices.push_back(uint32_t(i));
        const float3 face = render::cross(at(c) - at(a), at(b) - at(a));
        for (int i : {a, b, c}) normals[size_t(i)] = normals[size_t(i)] + face;
    });
    const uint32_t faces = uint32_t(model->indices.size());
    for (int i = 0; i < count; ++i) {
        render::ModelVertex v; v.pos = at(i); v.nrm = render::normalize(normals[size_t(i)]); v.uv = mesh.points[size_t(i)].uv;
        model->vertices.push_back(v);
    }
    for (uint32_t i = 0; i < faces; i += 3) for (uint32_t k : {0u, 2u, 1u}) model->indices.push_back(model->indices[i + k] + uint32_t(count));
    for (int i = 0; i < count; ++i) { auto v = model->vertices[size_t(i)]; v.pos.z -= kThick; v.nrm = v.nrm * -1.f; model->vertices.push_back(v); }
    const auto rim = [&](int a, int b) {
        const float3 p = at(a), q = at(b), back{0, 0, -kThick}, normal = render::normalize(render::cross(q - p, back));
        const auto first = uint32_t(model->vertices.size());
        for (float3 c : {p, q, q + back, p + back}) { render::ModelVertex v; v.pos = c; v.nrm = normal; model->vertices.push_back(v); }
        for (uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) model->indices.push_back(first + k);
    };
    for (int x = 0; x < columns; ++x) { rim(x, x + 1); rim(rows * n + x + 1, rows * n + x); }
    for (int y = 0; y < rows; ++y) { rim((y + 1) * n, y * n); rim(y * n + columns, (y + 1) * n + columns); }
    render::MeshDef def; def.name = "Plate";
    render::Primitive a; a.material = 0; a.vertexCount = uint32_t(model->vertices.size()); a.indexCount = faces;
    render::Primitive b = a; b.material = 1; b.firstIndex = faces; b.indexCount = uint32_t(model->indices.size()) - faces;
    def.primitives = {a, b}; model->meshes = {def};
    render::Node node; node.mesh = 0; model->nodes = {node};
    model->finalize();
    demo::require(render::uploadModel(*device, *model), "Plate upload failed");
    if (plate) render::releaseModel(*device, *plate);
    plate = std::move(model);
    // The mesh of the sprite, a little in front of the paint.
    render::MeshBuilder wire;
    const auto line = [&](int i, int j) {
        const float3 p = at(i), q = at(j), normal = render::normalize(normals[size_t(i)] + normals[size_t(j)]);
        const float3 side = render::normalize(render::cross(normal, q - p)) * .009f, up = normal * .012f;
        const uint32_t v = wire.addVertex(p + up - side, normal, ~0u); wire.addVertex(p + up + side, normal, ~0u); wire.addVertex(q + up + side, normal, ~0u); wire.addVertex(q + up - side, normal, ~0u);
        wire.addTriangle(v, v + 2, v + 1); wire.addTriangle(v, v + 3, v + 2); wire.addTriangle(v, v + 1, v + 2); wire.addTriangle(v, v + 2, v + 3);
    };
    mesh.triangles([&](int i, int j, int k) { line(i, j); line(j, k); line(k, i); });
    if (lines.indexCount) { device->destroyBuffer(lines.vb); device->destroyBuffer(lines.ib); }
    lines = wire.upload(*device);
#ifdef __EMSCRIPTEN__
    EM_ASM({ window.plateStatus && window.plateStatus($0, $1, $2, $3, $4, $5); }, int(hits.size()), columns, rows, columns * rows * 2, strength, radius);
#endif
}
void hit(float2 uv) {
    if (hits.size() == 24) hits.erase(hits.begin());
    hits.push_back(uv); dirty = true;
}
void command(int device, int widget, float value) {
    const auto set = [&](int& field, int low, int high) { field = std::clamp(int(std::lround(value)), low, high); dirty = true; };
    switch (widget) { // sliders of the page
    case Columns: set(columns, 2, 48); return;
    case Strength: set(strength, 0, 100); return;
    case Radius: set(radius, 15, 100); return;
    default: break;
    }
    if (!stage.press(device)) return;
    switch (widget) {
    case Preset: hits = {{.18f, .03f}, {.77f, .97f}}; dirty = true; break;
    case Grid: grid = !grid; break;
    case Undo: if (!hits.empty()) { hits.pop_back(); dirty = true; } break;
    case Reset: hits.clear(); grid = false; columns = 18; strength = 95; radius = 42; blows = 0; dirty = true; break;
    case Hit: { // the same as a click, for the keyboard
        static constexpr float2 at[]{{.5f, .06f}, {.24f, .92f}, {.84f, .1f}, {.62f, .95f}, {.1f, .2f}};
        hit(at[blows++ % 5]); break;
    }
    default: break;
    }
}
void init(gfx::Device& dev) {
    device = &dev;
    paint = painted();
    ground.hills = .45f; ground.sink = .14f;
    ground.init(dev, 14, "", .12f);
    view.init(dev, 7.5f);
    stage.setSun(40);
    stage.shadowsAround(8, 5);
    stage.orbit = {{0, 2.1f, 0}, 12.5f, .28f, .12f, 4, 40, .02f, 1.3f};
    stage.tap = [](float3 from, float3 direction) {
        if (direction.z >= -.01f) return; // the plate faces +z
        const float3 p = from + direction * (from.z / -direction.z);
        const float2 uv{p.x / kWide + .5f, .5f - (p.y - kMiddle) / kTall};
        if (uv.x >= 0 && uv.x <= 1 && uv.y >= 0 && uv.y <= 1) hit(uv);
    };
}
void frame(gfx::Device&, double) {
    if (dirty) rebuild();
    ground.draw(stage, {1.05f, .92f, 1.f, 1}, {0, 0, 0, 0}, {});
    render::ModelDraw d; d.model = plate.get();
    stage.renderer.drawModel(d);
    if (grid) stage.renderer.drawMesh(lines, {}, {.45f, 1, .85f, 1}, render::kDrawNoCastShadow | render::kDrawNoReceiveShadow, 0, .7f);
    demo::Shapes s;
    constexpr uint32_t slate = 0x4c5f78, steel = 0x96aec9;
    for (float x : {-2.5f, 2.5f}) { // the stand holds the plate by its middle
        s.box({x, .12f, -.75f}, {.9f, .24f, 1.7f}, slate, 0, .06f);
        s.rod({x, .2f, -.75f}, {x, kMiddle, -.75f}, .12f, {steel, 0, 1, .7f});
        s.rod({x, kMiddle, -.75f}, {x, kMiddle, -.1f}, .09f, {steel, 0, 1, .7f});
        s.rod({x, .5f, -1.45f}, {x, kMiddle - .5f, -.75f}, .06f, slate);
    }
    view.draw(stage.renderer, s);
}
}
DEMO_API void control(int device, int widget, float value) { command(device, widget, value); }
DEMO_API void cancelInput() { stage.cancelInput(); }
int aiverseMain(int argc, char** argv) { return demo::run(stage, "AIVERSE · Sprite grid", {init, frame, command}, argc, argv); }
