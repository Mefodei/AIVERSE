#include "aiverselib/world/EvolvePlanetForestEcology.h"
#include "engine/platform/Platform.h"
#include "engine/platform/input/InputFlowCore.h"
#include <cstdio>
#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define API extern "C" EMSCRIPTEN_KEEPALIVE
#else
#define API extern "C"
#endif

using namespace aiverse;
using namespace aiverse::terraweave;
namespace flow = lib::gameplay::inputflow;
namespace {
flow::InputFlow panel;
const flow::Control channels[]{
    {flow::Device::MouseButton,0}, {flow::Device::Touch,0},
    {flow::Device::Keyboard,int(platform::Key::Enter)},
    {flow::Device::Keyboard,int(platform::Key::Space)}
};
game::Surface surface;
std::unique_ptr<World> world;
ForestEcologySpecies species;
ForestEcologySettings settings;
uint32_t tick, released;
bool grass, wet;
Vec3 center;

void reset(bool meadow) {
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
}

API const char* snapshot() {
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
API void cancelInput() { panel.cancelAll(); }
API void pulse(int device,int widget) {
    if (device<0 || device>=int(std::size(channels)) || widget<0 || widget>4) return;
    panel.setControl(channels[device],1);
    bool pressed = false;
    for (const auto& e : panel.update(0.f))
        if (e.action=="Activate" && e.phase==flow::Phase::Triggered) pressed=true;
    panel.setControl(channels[device],0);
    panel.update(0.f);
    if (!pressed) return;
    if (widget<=2) {
        reset(widget==2 ? grass : widget==1);
        step();
        step();
    } else if (widget==3) {
        wet = !wet;
        step();
    } else {
        for (int i=0;i<6;++i) step();
    }
}
API void start() {
    flow::InputContext widgets{"Ecology.Panel"};
    panel.defineAction({"Activate",flow::ValueType::Boolean});
    for (auto channel : channels)
        widgets.bind("Activate",channel,{}, {flow::Trigger::pressed()});
    panel.registerContext(widgets);
    panel.activateContext("Ecology.Panel");
    game::BodyDef body;
    body.id="terra"; body.radius=256_fx; body.faceSize=16;
    surface.bodies.push_back(body);
    surface.build();
    center=surface.cellCenter(surface.gridCell(0,0,8,8));
    reset(false);
    step();
    step();
}
#ifndef __EMSCRIPTEN__
int main() {
    start();
    for (int m=0;m<2;++m) {
        pulse(0,m);
        for (int i=0;i<13;++i) { puts(snapshot()); pulse(0,4); }
    }
}
#endif
