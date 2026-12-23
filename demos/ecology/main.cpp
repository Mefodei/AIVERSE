// TerraWeave ecology in 3D: EVOLVE decides who lives, sprouts and dies on an ECS World, the engine's renderer draws the plot.
#include "aiverselib/world/EvolvePlanetForestEcology.h"
#include "demos/shared/Stage.h"
#include "engine/render/TerraWeaveGrownTreeModel.h"
#include "engine/render/TerraWeaveVertexWind.h"
#include "engine/world/TerraWeaveGrassTuft.h"
#include <cinttypes>

using namespace aiverse;
using namespace aiverse::terraweave;
using demo::require;
using render::float3;
using render::float4;
namespace {
enum Widget { Trees, Grass, Reset, Water, Advance };
game::Surface surface;
std::unique_ptr<World> world;
ForestEcologySpecies species;
ForestEcologySettings settings;
uint32_t tick, released;
bool grass, wet;
Vec3 center;

void restart(bool meadow) {
    tick = released = 0;
    grass = meadow;
    wet = true;
    world = std::make_unique<World>();
    world->setResource<evolve::PlanetRootDeliveryResource>();
    world->setResource<TerraWeaveAuthorityResource>();
    species.speciesId = 1;
    species.matureTicks = 48;
    species.lifespanTicks = grass ? 220 : 650;
    species.seedIntervalTicks = 48;
    species.seedSpreadCm = grass ? 420 : 760;
    species.inheritancePermille = 800;
    species.variationPermille = 180;
    species.minSoilWaterPermille = 400;
    species.droughtDeathTicks = 96;
    settings.intervalTicks = 4;
    settings.maxTrackedPlants = 20;
    AnchoredPlant p;
    p.anchor.plantKey = 1;
    p.anchor.speciesId = 1;
    p.anchor.roots = defaultRootProfile(grass ? PlantHabit::Grass : PlantHabit::Tree);
    p.environment.matureTicks = species.matureTicks;
    p.environment.lifespanTicks = species.lifespanTicks;
    world->resource<TerraWeaveAuthorityResource>()->rooted.push_back(p);
    std::vector<evolve::PlanetRootBinding> bindings{{{1,1},"terra",center}};
    if (!evolve::setPlanetRootBindings(*world,surface,bindings)) std::abort();
}
void step() {
    for (auto& plant : world->resource<TerraWeaveAuthorityResource>()->rooted)
        plant.environment.waterPermille = wet ? 900 : 100;
    const auto out = evolve::advancePlanetForestEcology(*world,surface,tick,{species},settings);
    if (!out) std::abort();
    if (grass) released += out->ecology.died.size();
    tick += settings.intervalTicks;
}
// ---- presentation
struct Sprout { float size = 0, foliage = 1, seen = 0; float3 at; bool dead = false; };
demo::Stage stage;
demo::Meadow meadow;
constexpr int kForms = 3;
std::array<std::unique_ptr<render::Model>, kForms> leafy, bare;
std::unique_ptr<render::Model> clump;
std::array<std::vector<render::Material>, kForms> materials;
render::Mesh ring, drop;
std::map<uint64_t, Sprout> sprouts; // eases growth between ticks; never read by the ecology
float moisture = 1;

// One tussock with leaves and seed heads: TerraWeaveGrassTuft paints open places, straw and sway into the vertices.
std::unique_ptr<render::Model> tussock(std::string_view form) {
    const ArborMesh mesh = buildGrassTuft(*findGrassTuft(form), 5, grassTuftTier(-1));
    auto model = std::make_unique<render::Model>(); model->path = "demo/tussock"; model->batching.autoLod = false;
    render::Material m; m.name = "Tussock"; m.roughness = .85f; m.doubleSided = true; m.shaderGraph = canopyWindGraph();
    m.subsurface = render::subsurfacePreset("foliage");
    model->materials = {m};
    render::Primitive p; p.material = 0; p.vertexCount = uint32_t(mesh.vertices.size()); p.indexCount = uint32_t(mesh.indices.size());
    for (const auto& v : mesh.vertices) {
        const float open = .45f + .55f * float(v.color & 255) / 255, dry = float(v.color >> 8 & 255) / 255;
        render::ModelVertex out; out.pos = {v.x * .01f, v.y * .01f, v.z * .01f}; out.nrm = {v.nx, v.ny, v.nz};
        out.color = render::rgbaf({(.13f + .50f * dry) * open, (.33f + .16f * dry) * open, (.05f + .16f * dry) * open, float(v.color >> 24) / 255});
        model->vertices.push_back(out);
    }
    model->indices = mesh.indices;
    render::MeshDef def; def.name = "Tussock"; def.primitives = {p}; model->meshes = {def};
    render::Node node; node.mesh = 0; model->nodes = {node};
    model->finalize();
    return model;
}
float3 focus() { return grass ? float3{0, .3f, 0} : float3{0, 2.6f, 0}; }
void look() {
    stage.orbit = grass ? demo::Orbit{focus(), 10, .5f, .24f, 2, 40} : demo::Orbit{focus(), 30, .5f, .20f, 8, 90};
    stage.shadowsAround(grass ? 9.f : 26.f, grass ? 2.f : 8.f);
}
// The parent and the offspring that the table of the page compares.
void marked(uint64_t& first, uint64_t& second) {
    const auto& list = world->resourceConst<ForestEcologyResource>()->plants;
    first = second = 0;
    for (const auto& p : list) if (!p.dead && p.id.key == 1) first = 1;
    for (const auto& p : list) if (!first && !p.dead && std::any_of(list.begin(), list.end(), [&](const auto& q) { return !q.dead && q.lineage.parentKey == p.id.key; })) first = p.id.key;
    for (const auto& p : list) if (!first && !p.dead) first = p.id.key;
    for (const auto& p : list) if (!second && first && !p.dead && p.lineage.parentKey == first) second = p.id.key;
}
void build(gfx::Device& dev) {
    TreeProfile p; p.minHeightCm = p.maxHeightCm = 620; p.trunkRadiusCm = 11; p.crownRadiusCm = 210;
    setGrownForm(p, "oak");
    for (int i = 0; i < kForms; ++i) {
        p.speciesId = uint32_t(i + 1);
        GrownTreeModelSettings settings; settings.sprigPixels = 256;
        leafy[size_t(i)] = makeGrownTreeModel(p, 11 + uint64_t(i), settings); bare[size_t(i)] = makeBareGrownTreeModel(p, 11 + uint64_t(i), settings);
        require(render::uploadModel(dev, *leafy[size_t(i)]) && render::uploadModel(dev, *bare[size_t(i)]), "Tree upload failed");
        materials[size_t(i)] = leafy[size_t(i)]->materials;
        materials[size_t(i)][1].shaderGraph = canopyWindGraph();
    }
    clump = tussock("timothy");
    require(render::uploadModel(dev, *clump), "Grass upload failed");
    render::MeshBuilder hoop; // flat ring under a marked plant
    constexpr int n = 48;
    for (int i = 0; i <= n; ++i) for (float r : {.86f, 1.f}) {
        const float a = float(i) / n * 2 * std::numbers::pi_v<float>;
        hoop.addVertex({std::cos(a) * r, 0, std::sin(a) * r}, {0, 1, 0}, 0xffffffffu);
    }
    for (uint32_t i = 0; i < uint32_t(n) * 2; i += 2) { hoop.addTriangle(i, i + 1, i + 2); hoop.addTriangle(i + 1, i + 3, i + 2); hoop.addTriangle(i, i + 2, i + 1); hoop.addTriangle(i + 1, i + 2, i + 3); }
    ring = hoop.upload(dev);
    render::MeshBuilder pin; pin.cone({0, 0, 0}, .27f, .7f, 20); pin.sphere({0, -.06f, 0}, .29f, 12, 20);
    drop = pin.upload(dev);
}
void init(gfx::Device& dev) {
    game::BodyDef body;
    body.id="terra"; body.radius=256_fx; body.faceSize=16;
    surface.bodies.push_back(body);
    surface.build();
    center=surface.cellCenter(surface.gridCell(0,0,8,8));
    restart(false);
    step();
    step();
    meadow.init(dev, platform::isTouchDevice() ? 20 : 34, "meadow", .22f, 26);
    build(dev);
    stage.setSun(34);
    look();
}
void command(int device, int widget, float) {
    if (!stage.press(device)) return;
    switch (widget) {
    case Trees: case Grass: case Reset: {
        const bool other = widget != Reset && (widget == Grass) != grass;
        restart(widget == Reset ? grass : widget == Grass);
        step();
        step();
        sprouts.clear();
        if (other) look();
        break;
    }
    case Water: wet = !wet; step(); break;
    case Advance: for (int i = 0; i < 6; ++i) step(); break;
    default: break;
    }
}
void frame(gfx::Device&, double dt) {
    auto& r = stage.renderer;
    moisture += ((wet ? 1.f : 0.f) - moisture) * std::min(1.f, float(dt) * 2.5f);
    const auto between = [](float4 dry, float4 fresh) { const float k = moisture; return float4{dry.x + (fresh.x - dry.x) * k, dry.y + (fresh.y - dry.y) * k, dry.z + (fresh.z - dry.z) * k, 1}; };
    const float4 wind = stage.wind(.35f, .10f);
    const auto blades = between({1.9f, 1.15f, .9f, 1}, {.95f, 1.05f, .85f, 1});
    meadow.draw(stage, between({1.55f, 1.05f, .85f, 1}, grass ? float4{.95f, .92f, .85f, 1} : float4{.9f, 1.f, .85f, 1}), blades, wind, grass ? .3f : 1.f); // tussocks stand on a mown lawn

    const auto axes = lib::worldprocess::surfaceFrame(&surface, center);
    const auto& records = world->resourceConst<ForestEcologyResource>()->plants;
    const auto& homes = world->resourceConst<evolve::PlanetRootDeliveryResource>()->bindings;
    const auto& rooted = world->resourceConst<TerraWeaveAuthorityResource>()->rooted;
    const auto of = [](const auto& list, uint64_t key) { return std::find_if(list.begin(), list.end(), [key](const auto& x) { return x.id.key == key; }); };
    for (auto& [key, s] : sprouts) s.seen -= float(dt);
    for (const auto& p : rooted) {
        const uint64_t key = p.anchor.plantKey;
        const auto delta = of(homes, key)->plantedPosition - center;
        const auto shape = plantAppearance(p.environment);
        auto [it, fresh] = sprouts.try_emplace(key);
        Sprout& s = it->second;
        const float ease = std::min(1.f, float(dt) * 3);
        s.at = {float(delta.dot(axes->east).toDouble()), 0, float(delta.dot(axes->south).toDouble())};
        s.size += (float(shape.sizePermille) * .001f - s.size) * ease;
        const float leaves = float(shape.foliagePermille) * .001f * (p.environment.waterPermille < species.minSoilWaterPermille ? .35f : 1.f);
        s.foliage += (leaves - s.foliage) * ease;
        s.dead = of(records, key)->dead; s.seen = 1.5f;
    }
    // A plant that left the population withers for a moment, then its place is free.
    std::erase_if(sprouts, [](const auto& e) { return e.second.seen <= 0; });
    uint64_t first = 0, second = 0;
    marked(first, second);
    for (const auto& [key, s] : sprouts) {
        const auto h = terraweave::detail::mix64(key);
        const float gone = std::clamp(s.seen / 1.5f, 0.f, 1.f), size = std::max(.02f, s.size) * gone;
        render::ModelDraw d; d.persistentId = key + 1; d.useVertexParameters = true; d.vertexParameters = wind; d.maxVertexOffsetMetres = .6f;
        const auto place = render::mat4::translate(s.at) * render::mat4::rotateY(float(h & 1023) * .00614f);
        if (grass) {
            d.model = clump.get();
            d.tint = float4{1.55f - .55f * s.foliage, .80f + .20f * s.foliage, .75f + .25f * s.foliage, 1};
            for (int i = 0; i < 9; ++i) { // a clump widens as it grows
                const float a = float(i) * 2.4f, reach = .5f * size * std::sqrt(float(i) / 9), tall = size * (2.3f - .7f * float(i) / 9);
                d.persistentId = (key + 1) * 16 + uint64_t(i);
                d.world = place * render::mat4::translate({std::cos(a) * reach, 0, std::sin(a) * reach}) * render::mat4::rotateY(a * 1.7f) * render::mat4::scale({tall, tall, tall});
                r.drawModel(d);
            }
        } else {
            const auto form = size_t(h >> 12) % kForms;
            d.world = place * render::mat4::scale({size, size, size});
            if (s.dead || s.foliage < .06f) { d.model = bare[form].get(); d.useVertexParameters = false; }
            else {
                static std::map<uint64_t, std::vector<render::Material>> own;
                auto& m = own[key]; m = materials[form];
                const float k = std::clamp(s.foliage * 1.1f, 0.f, 1.f);
                m[1].baseColor = {.62f + (.27f - .62f) * k, .36f + (.50f - .36f) * k, .10f, 1};
                d.model = leafy[form].get(); d.materials = &m;
            }
        }
        if (!grass) r.drawModel(d);
        const bool isFirst = key == first;
        if (!isFirst && key != second) continue;
        const float4 colour = isFirst ? float4{1.f, .72f, .25f, 1} : float4{.35f, .95f, .95f, 1};
        const float wide = grass ? .25f + .8f * size : .55f + 1.1f * size, top = grass ? 1.5f * size + .2f : 6.3f * size + .5f;
        r.drawMesh(ring, render::mat4::translate({s.at.x, .05f, s.at.z}) * render::mat4::scale({wide, 1, wide}), colour, render::kDrawNoCastShadow, 0, .9f);
        const float bob = .08f * std::sin(float(stage.time) * 2.2f), scale = grass ? .3f : .7f;
        r.drawMesh(drop, render::mat4::translate({s.at.x, top + bob + 1.f * scale, s.at.z}) * render::mat4::scale({scale, -scale, scale}), colour, render::kDrawNoCastShadow, .2f, .6f);
    }
#ifdef __EMSCRIPTEN__
    static uint32_t shown = ~0u; static const World* of_ = nullptr;
    if (shown != tick || of_ != world.get()) { shown = tick; of_ = world.get(); EM_ASM({ window.ecologyStatus && window.ecologyStatus(); }); }
#endif
}
}
DEMO_API const char* snapshot() {
    // GPU-TWIN: exempt — bounded read-only presentation of ECS records.
    static std::string json;
    char line[384];
    std::snprintf(line,sizeof line,"[%u,%d,%d,%u",tick-settings.intervalTicks,grass,wet,released);
    json = line;
    const auto frame = lib::worldprocess::surfaceFrame(&surface,center);
    const auto& records = world->resourceConst<ForestEcologyResource>()->plants;
    const auto& locations = world->resourceConst<evolve::PlanetRootDeliveryResource>()->bindings;
    for (const auto& p : world->resourceConst<TerraWeaveAuthorityResource>()->rooted) {
        const auto key = p.anchor.plantKey;
        const auto& h = *std::find_if(records.begin(),records.end(),[key](auto& r){return r.id.key==key;});
        const auto& b = *std::find_if(locations.begin(),locations.end(),[key](auto& r){return r.id.key==key;});
        const auto delta = b.plantedPosition-center;
        const auto look = plantAppearance(p.environment);
        const auto& g = h.lineage;
        std::snprintf(line,sizeof line,",[\"%llu\",\"%llu\",%u,%u,%u,%u,%u,%u,%u,%d,%.3f,%.3f]",
            (unsigned long long)key,(unsigned long long)g.parentKey,g.generation,
            g.maturityFactor,g.waterFactor,unsigned(p.environment.ageTicks),unsigned(p.environment.matureTicks),
            look.sizePermille,look.foliagePermille,h.dead,delta.dot(frame->east).toDouble(),delta.dot(frame->south).toDouble());
        json += line;
    }
    json += "]";
    return json.c_str();
}
DEMO_API void control(int device, int widget, float value) { command(device, widget, value); }
DEMO_API void cancelInput() { stage.cancelInput(); }
int aiverseMain(int argc, char** argv) { return demo::run(stage, "AIVERSE · Ecology", {init, frame, command}, argc, argv); }
