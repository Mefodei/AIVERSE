// 2D view adapter for packaged clients built without the "2d-view" engine module
// (packaging.engineModules, CMake AIVERSE_GAME_WITH_2D_VIEW=OFF). No type is a sprite and no map has
// tiles: games without "sprite" blocks or a map "tiles" layer draw unchanged; data that has them reports
// a readable error and is drawn without its 2D presentation. The simulation (map tiles, terrain) is unchanged.
#include "../../view/game/Game2DView.h"
#include <cstdio>

namespace aiverse::game {
namespace {
void missingModule(const char* what) {
    std::fprintf(stderr, "[2d-view] %s: this client was built without the 2d-view module; "
                         "add \"2d-view\" (or \"auto\") to packaging.engineModules in game.json\n", what);
}
} // namespace

bool Rts2DView::init(gfx::Device&, const Rules& rules, const std::string&, const SpriteDefaults&, bool) {
    for (const auto& t : rules.types)
        if (!t.view["sprite"].isNull()) { missingModule("rules type sprite"); break; }
    return true;
}
void Rts2DView::loadType(uint16_t) {}
void Rts2DView::shutdown(gfx::Device&) {}
bool Rts2DView::shutdownAfterGpuIdle(gfx::Device&) { return true; }
std::shared_ptr<Rts2DView::PreparedFrame> Rts2DView::beginFramePreparation() { return {}; }
void Rts2DView::commitFramePreparation(const std::shared_ptr<PreparedFrame>&) noexcept {}
void Rts2DView::beginFrame(const render::Camera&, double, const render::Renderer3D&, const MapGrid*, float) {}
void Rts2DView::addObject(const SceneObject&, float, const EntityFxValues*, const std::shared_ptr<const render::SpriteDeformation>*) {}
void Rts2DView::endFrame(const MapGrid&) {}
void Rts2DView::submit(render::Renderer3D&, const MapGrid&, float) {}
void Rts2DView::submitPrepared(render::Renderer3D&) {}
render::float3 Rts2DView::barPoint(const SceneObject&, float) const { return {}; }
bool Rts2DView::hit(const render::Camera&, const SceneObject&, float, float, float, float, float) const { return false; }
void Rts2DView::setTiles(const Json& tiles) {
    if (tiles.isObject()) missingModule("map tiles");
}
void Rts2DView::buildTiles(gfx::Device&, const MapGrid&, float) {}
void Rts2DView::refreshTiles(gfx::Device&, const MapGrid&, float) {}

} // namespace aiverse::game
