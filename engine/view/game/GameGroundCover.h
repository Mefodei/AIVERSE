// Ground cover in the game view (docs/game-format.md § Ground cover): small plants, moss cushions, litter and pebbles
// scattered over heightfield terrain around the camera, by the cell's terrain layer. Presentation only: nothing here is
// simulation state, nothing is hashed, saved or read by the game; no entities (like TerraWeave grass, one instance per
// clump would be millions of entities on an 800 x 800 map). Placement is a pure function of (seed, cell, kind), so the
// same cell always shows the same plants; chunks of cells stream in and out around the camera.
//
// GPU-TWIN: exempt — streaming control path: a chunk's placements are computed once when it enters the radius
// (at most `chunk`^2 cells x kinds hashed candidates, bounded per frame by kMaxChunksPerFrame), then only drawn.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "GameGroundCoverConfig.h"
#include "../../render/Model.h"
#include "../../render/NativePresentationRetirement.h"
#include "../../render/Renderer3D.h"

namespace aiverse::game {

class GameGroundCover {
public:
    struct Cell { int layer = -1; float slope = 0; bool water = false; };   // the view's answer for one map cell
    using CellQuery = std::function<Cell(int cx, int cz)>;
    using HeightQuery = std::function<float(float x, float z)>;

    void init(gfx::Device& dev, const GroundCoverConfig& cfg, render::FileReader reader);
    void shutdown(gfx::Device& dev);
    bool collectRetired(gfx::Device& dev) { return retirement_.collect(dev); }
    size_t pendingGpuRetirements() const noexcept { return retirement_.pending(); }
    bool active() const { return cfg_.active() && dev_; }
    // Layer ids -> indices of the terrain look (call after the terrain look and on every reload of it).
    void setLayers(const std::vector<std::string>& layerIds);
    // Map size in cells; drops every chunk (a new map or edited terrain).
    void setMap(int w, int h);
    void invalidate() { chunks_.clear(); }
    // Streams the chunks around (focusX, focusZ) and draws them.
    void draw(render::Renderer3D& r, float focusX, float focusZ, const CellQuery& cell, const HeightQuery& height);
    const std::vector<std::string>& warnings() const { return warnings_; }
    size_t instances() const;   // drawn last frame (diagnostics)

    static constexpr int kMaxChunksPerFrame = 6;

private:
    struct Instance { int model = -1; render::mat4 xf; };
    struct Chunk { std::vector<Instance> items; uint32_t lastUsed = 0; };
    struct LoadedModel { std::string path; std::unique_ptr<render::Model> model; bool shadow = false; };
    int modelIndex(const std::string& path, bool shadow);
    void build(Chunk& c, int ix, int iz, const CellQuery& cell, const HeightQuery& height);

    GroundCoverConfig cfg_;
    gfx::Device* dev_ = nullptr;
    render::FileReader read_;
    std::vector<LoadedModel> models_;
    std::vector<std::vector<int>> kindModels_;          // per kind: indices into models_
    std::vector<std::vector<float>> perLayer_;          // per kind: expected count per terrain layer index
    std::unordered_map<int64_t, Chunk> chunks_;
    int w_ = 0, h_ = 0;
    uint32_t frame_ = 0;
    size_t drawn_ = 0;
    std::vector<std::string> warnings_;
    render::NativePresentationRetirement retirement_;
};

} // namespace aiverse::game
