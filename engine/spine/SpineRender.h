// Spine rendering through the RHI (gfx::Device): draws a Skeleton's DrawList with premultiplied
// alpha, one pipeline per blend family, GLSL + MSL (SpineShaders.h). Presentation only.
//
// Blend modes (premultiplied, as the Spine runtimes): normal = ONE, 1-srcA; additive = the same
// pipeline with alpha written as 0; multiply = dst * (src + 1 - srcA) through BlendMode::Multiply;
// screen = ONE, 1-srcColor through BlendMode::Screen (exactly the Spine runtimes' screen blend).
//
// SpinePlayback is the presentation component of one animated skeleton (pose, tracks, draw list, page
// textures); systems step it with the free functions of SpineSkeleton.h and draw it with drawSkeleton.
// Content (skeleton JSON + atlas + page images) is read through platform::readContentFile, so packs,
// Android assets and the web preload work.
#pragma once
#include <memory>
#include <string>
#include <vector>
#include "../gfx/Gfx.h"
#include "SpineSkeleton.h"

namespace aiverse::render { class TextureCache; }

namespace aiverse::spine {

class SpineRenderer {
public:
    bool init(gfx::Device& dev);
    void shutdown();
    // Inside an open pass. `mvp` (column-major) maps skeleton space (x right, y up) to clip space.
    // pages[i]: texture of atlas page i; pma[i]: the page is premultiplied (atlas "pma: true").
    void draw(gfx::Device& dev, const DrawList& list, const std::vector<gfx::TextureHandle>& pages,
              const std::vector<uint8_t>& pma, const float mvp[16], bool depthTest = false, float alpha = 1);
    uint32_t drawCalls() const { return drawCalls_; }

private:
    gfx::Device* dev_ = nullptr;
    gfx::ShaderHandle shader_;
    gfx::PipelineHandle pipes_[2][3];   // [depthTest][premultiplied / multiply / screen]
    gfx::BufferHandle vb_, ib_;
    size_t vbSize_ = 0, ibSize_ = 0;
    uint32_t drawCalls_ = 0;
};

struct SpineAsset {
    std::shared_ptr<SkeletonData> data;
    std::vector<std::string> pagePaths;    // content paths of the page images
};

// Loads `skeleton` (.json, content path) with `atlas` (default: the same name with .atlas, then
// .atlas.txt). Throws std::runtime_error with a readable message.
SpineAsset loadSpineAsset(const std::string& skeleton, const std::string& atlas = "", float scale = 1);

// Presentation component of one animated skeleton. Copyable; never part of a simulation World.
struct SpinePlayback {
    SkeletonPose pose;
    AnimationTracks tracks;
    DrawList list;
    std::vector<std::string> pagePaths;
    std::vector<gfx::TextureHandle> pages;   // resolved from pagePaths by the first drawSkeleton
    std::vector<uint8_t> pma;                // per page: premultiplied alpha
};

// A playback of `asset` in its setup pose with empty tracks.
SpinePlayback makePlayback(const SpineAsset& asset);
// Advances the playback one frame (SpineSkeleton.h stepSkeleton).
inline void stepPlayback(SpinePlayback& p, float dt, const TrackListener& listener = {}) {
    stepSkeleton(p.pose, p.tracks, p.list, dt, listener);
}
// Draws the playback's draw list inside an open pass; resolves the page textures once (TextureCache keeps them).
void drawSkeleton(gfx::Device& dev, SpineRenderer& r, render::TextureCache& textures, SpinePlayback& p,
                  const float mvp[16], bool depthTest = false, float alpha = 1);

// Column-major orthographic mvp that puts skeleton-space `bounds` (minX, minY, maxX, maxY; with
// `pad` pixels) into a width x height viewport, keeping the aspect (UI portraits, previews).
// flipY: draw upside down (GL render targets shown by the UI).
void fitMatrix(const float bounds[4], int width, int height, float pad, bool flipY, float out[16]);

} // namespace aiverse::spine
