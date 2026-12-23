// TerraWeave grown trees, drawn by the engine: growth, three levels, pictures, sun shadows, wind and grass are engine code.
#include "demos/shared/Stage.h"
#include "engine/render/TerraWeaveGrownTreeModel.h"
#include "engine/render/TerraWeaveVertexWind.h"

using namespace aiverse;
using namespace aiverse::terraweave;
using demo::require;
using render::float3;
using render::float4;
namespace {
enum Widget { Species, Season, Level, Height, Crown, Wind, Sun, Next, Reset };
enum Seasons { Spring, Summer, Autumn, Winter };
struct State {
    int species = 0, season = Summer, level = -1, seed = 1;
    float height = 100, crown = 100, wind = 30, sun = 38;
};
demo::Stage stage;
demo::Meadow meadow;
State state;
gfx::Device* device = nullptr;
std::unique_ptr<render::Model> leafy, bare;
std::vector<render::ModelLod> levels;
std::vector<render::Material> materials;
int grown = 0;
bool stale = true, bareStale = true;

const ArborSpecies& species() { return arborSpecies()[size_t(state.species)]; }
bool evergreen() { return leafForm(species().leaf).kind == LeafKind::Needle; }
TreeProfile profile() {
    const auto& f = species().form;
    TreeProfile p; p.speciesId = uint32_t(state.species + 1);
    p.minHeightCm = p.maxHeightCm = int32_t(float(f.heightCm) * state.height / 100);
    p.crownRadiusCm = int32_t(float(f.crownRadiusCm) * state.crown / 100);
    p.trunkRadiusCm = f.trunkRadiusCm; p.grownForm = uint32_t(state.species + 1);
    return p;
}
// Linear colours of the leaf in spring, summer and autumn.
float4 leafColour() {
    using C = std::array<float3, 3>;
    static const std::map<std::string_view, C> all{
        {"oak", {{{.20f, .30f, .05f}, {.085f, .165f, .030f}, {.42f, .17f, .035f}}}}, {"birch", {{{.24f, .34f, .06f}, {.13f, .22f, .040f}, {.62f, .38f, .04f}}}},
        {"shrub", {{{.20f, .30f, .06f}, {.10f, .18f, .035f}, {.45f, .12f, .05f}}}}, {"spruce", {{{.07f, .14f, .045f}, {.040f, .095f, .036f}, {.040f, .095f, .036f}}}},
        {"pine", {{{.09f, .17f, .055f}, {.065f, .13f, .048f}, {.065f, .13f, .048f}}}}, {"acacia", {{{.17f, .25f, .06f}, {.115f, .18f, .045f}, {.24f, .21f, .06f}}}}};
    const auto c = all.at(species().leaf)[size_t(std::min(state.season, int(Autumn)))];
    const auto part = [](float v) { return std::min(1.f, v / .36f); }; // the pictures have a mean linear brightness of 0.36
    return {part(c.x), part(c.y), part(c.z), 1};
}
void frameTree() {
    const auto p = profile();
    const float height = float(p.maxHeightCm) * .01f, crown = float(p.crownRadiusCm) * .01f, size = std::max(height * .62f, crown * 1.15f);
    auto& o = stage.orbit; const float ratio = o.farthest > 0 && grown ? o.distance / (o.farthest / 4) : 1;
    const float natural = size / std::tan(stage.camera.fovY / 2) * 1.12f;
    o.target = {0, height * .47f, 0}; o.distance = natural * ratio; o.nearest = natural * .2f; o.farthest = natural * 4;
    stage.shadowsAround(std::max(crown * 1.7f, height * .75f) + 2, height * 1.05f);
}
void replace(std::unique_ptr<render::Model>& model, std::unique_ptr<render::Model> next) {
    if (model) { require(device->waitForResourceIdle(), "GPU busy"); render::releaseModel(*device, *model); }
    model = std::move(next);
    require(render::uploadModel(*device, *model), "Tree upload failed");
}
bool leafless() { return state.season == Winter && !evergreen(); }
void grow() {
    const uint64_t seed = terraweave::detail::mix64(uint64_t(state.seed) * 1000003 + species().name.size() * 104729);
    if (leafless() ? !bareStale : !stale) return;
    if (leafless()) { replace(bare, makeBareGrownTreeModel(profile(), seed)); bareStale = false; }
    else { replace(leafy, makeGrownTreeModel(profile(), seed)); stale = false; }
    frameTree();
    ++grown;
}
void paint() {
    if (!leafy) return;
    materials = leafy->materials;
    materials[1].baseColor = leafColour();
    materials[1].shaderGraph = canopyWindGraph();
}
render::Model& shown() { return leafless() ? *bare : *leafy; }
uint32_t triangles(const render::Model& m, int level) {
    uint32_t n = 0;
    for (const auto& p : m.meshes[size_t(level)].primitives) n += p.indexCount / 3;
    return n;
}
void command(int device_, int widget, float value) {
    if (!stage.press(device_)) return;
    switch (widget) {
    case Species: if (value < 0 || value >= float(arborSpecies().size())) return; state.species = int(value); state.height = state.crown = 100; stale = bareStale = true; break;
    case Season: state.season = std::clamp(int(value), 0, 3); break;
    case Level: state.level = std::clamp(int(value), -1, 2); break;
    case Height: state.height = std::clamp(value, 60.f, 130.f); stale = bareStale = true; break;
    case Crown: state.crown = std::clamp(value, 60.f, 140.f); stale = bareStale = true; break;
    case Wind: state.wind = std::clamp(value, 0.f, 100.f); return;
    case Sun: state.sun = std::clamp(value, 8.f, 75.f); stage.setSun(state.sun); return;
    case Next: state.seed = state.seed % 999 + 1; stale = bareStale = true; break;
    case Reset: state = {}; stage.orbit = {}; grown = 0; stage.setSun(state.sun); stale = bareStale = true; break;
    default: return;
    }
    grow();
    paint();
}
void init(gfx::Device& dev) {
    device = &dev;
    meadow.init(dev, platform::isTouchDevice() ? 24 : 46, "meadow", .18f);
    grow();
    paint();
}
void frame(gfx::Device&, double) {
    auto& model = shown();
    if (levels.empty()) levels = model.meshes[0].lods;
    // -1: the renderer chooses by the size on the screen, as in a game.
    model.nodes[0].mesh = std::max(0, state.level);
    model.meshes[0].lods = state.level < 0 ? levels : decltype(levels){};
    const float4 soil[]{{.95f, 1.12f, .80f, 1}, {.86f, .98f, .80f, 1}, {1.30f, 1.02f, .85f, 1}, {1.20f, 1.05f, 1.15f, 1}};
    const float4 blades[]{{.95f, 1.12f, .85f, 1}, {.86f, .95f, .80f, 1}, {1.60f, .95f, .75f, 1}, {1.75f, 1.02f, 1.30f, 1}};
    const float wind = state.wind / 100;
    meadow.draw(stage, soil[state.season], blades[state.season], stage.wind(wind, .12f));
    render::ModelDraw d; d.model = &model; d.persistentId = 1;
    if (!leafless()) { d.materials = &materials; d.useVertexParameters = true; d.vertexParameters = stage.wind(wind, .5f); d.maxVertexOffsetMetres = 1; }
    stage.renderer.drawModel(d);
    // The same tree far away: the size on the screen selects its cheap levels.
    for (int i = 0; i < (stage.economy > 2 ? 0 : 46); ++i) {
        const auto h = terraweave::detail::mix64(uint64_t(i) + 77);
        const float a = (float(i) + float(h % 100) * .01f) * 2.3999f, r = 62 + 70 * float(i) / 46 + float(h >> 20 & 15);
        d.persistentId = uint64_t(i) + 2; d.flags = render::kDrawNoCastShadow;
        const float x = std::cos(a) * r, z = std::sin(a) * r;
        d.world = render::mat4::translate({x, meadow.height(x, z), z}) * render::mat4::rotateY(float(h >> 8 & 63) * .1f) * render::mat4::scale({1, .8f + .006f * float(h >> 16 & 63), 1});
        stage.renderer.drawModel(d);
    }
#ifdef __EMSCRIPTEN__
    // The level that the size on the screen selects, for the text of the page.
    const float pixels = float(profile().maxHeightCm) * .01f / stage.camera.distance / std::tan(stage.camera.fovY / 2) * float(platform::framebufferHeight()) / 2;
    const int level = state.level >= 0 ? state.level : pixels > levels[0].maxPixels ? 0 : pixels > levels[1].maxPixels ? 1 : 2;
    EM_ASM({ window.treeStatus && window.treeStatus($0, $1, $2, $3, $4, $5, $6, $7, $8, $9); }, grown, state.species, state.season, state.level, level,
        triangles(model, level), double(profile().maxHeightCm) * .01, double(profile().crownRadiusCm) * .02, double(state.wind), double(state.sun));
#endif
}
}
DEMO_API void control(int device, int widget, float value) { command(device, widget, value); }
DEMO_API void cancelInput() { stage.cancelInput(); }
DEMO_API const char* speciesName(int i) { static std::string s; s = i >= 0 && size_t(i) < arborSpecies().size() ? std::string(arborSpecies()[size_t(i)].name) : ""; return s.c_str(); }
int aiverseMain(int argc, char** argv) { return demo::run(stage, "AIVERSE · Grown trees", {init, frame, command}, argc, argv); }
