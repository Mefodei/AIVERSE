#pragma once
#include "BakeScene.h"
#include <map>

namespace aiverse::bake {
// Everything a bake needs, copied on the main thread (the job never touches the editor).
struct CapturedBake {
    struct Draw {
        std::string path;
        std::vector<mat4> nodeWorld;
        std::vector<render::Material> materials;
        std::vector<uint8_t> still;
        bool receive = true;   // false: occluder only (casts baked shadow and bounce, lit by probes at runtime)
    };
    std::vector<Draw> draws;
    // Pure CPU factory. Do not capture a live editor, device or model pointers.
    using Generated = std::vector<std::pair<std::string,std::unique_ptr<render::Model>>>;
    std::function<Generated()> buildShapes;
    std::map<std::string,std::shared_ptr<const struct StaticSurface>> surfaces;
    struct Layer { std::string texture; float scale; float3 tint; };
    std::vector<Layer> layers;
    std::vector<uint8_t> weights; // RGBA8 at each captured terrain sample
    float splatStrength = 1;
    std::vector<float> heights;   // terrain samples, (nx x nz) at `step`
    int nx = 0, nz = 0;
    float step = 0.5f, ex = 0, ez = 0;
    BakeScene::Sun sun;
    BakeScene::Sky sky;
    std::vector<BakeLight> lights;
    BakeSettings settings;
    std::string folder;   // folder relative to the project
    uint64_t oldHash = 0;
    bool force = false;
};

// Mask animated nodes using the preceding frame. Omit shapes only if no CPU provider exists.
void markStaticNodes(CapturedBake& input, std::vector<CapturedBake::Draw>& previous);

struct CapturedBakeResult {
    BakeStats stats;
    uint64_t hash = 0;
    bool unchanged = false, generatedUvs = false;
    std::string error, warnings;
};

CapturedBakeResult runCapturedBake(const CapturedBake& input, const ReadFn& read,
                                   const WriteFn& write, const ProgressFn& progress);
} // namespace aiverse::bake
