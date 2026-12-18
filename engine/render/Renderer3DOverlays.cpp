// Overlays of the main view after the transparent models (section main.overlays): light halos, custom
// sprite renderers, immediate triangles and lines, the selection outline, the ray tracing debug view and the
// final RT reflection light refresh. render() schedules it last; order and state are unchanged.
#include "Renderer3D.h"
#include "Renderer3DDrawUniforms.h"
#include "RtScene.h"
#include <cstdint>

namespace aiverse::render {

void Renderer3D::renderOverlays(const gfx::PassDesc& mainPass, int sw, int sh, bool rtPublished) {
    lights.drawHalos(viewProj_);   // additive glows, depth-tested against the scene
    // custom renderers (sprites) after translucent meshes: they don't write depth, so water drawn
    // later would tint them; overlays (fog of war, markers) still come on top
    for (auto& fn : custom_) fn(*dev_);
    if (!tris_.empty()) {
        dev_->updateBuffer(triVB_, tris_.data(), tris_.size() * sizeof(ColorVertex));
        dev_->setPipeline(triPipe_);
        uploadFrameUniforms(false);
        dev_->setVertexBuffer(triVB_);
        dev_->draw(uint32_t(tris_.size()));
        ++drawCalls_;
        profile_.cameraOverlayTriangles += uint64_t(tris_.size()) / 3;
    }
    if (!lines_.empty()) {
        dev_->updateBuffer(lineVB_, lines_.data(), lines_.size() * sizeof(ColorVertex));
        dev_->setPipeline(linePipe_);
        uploadFrameUniforms(false);
        dev_->setVertexBuffer(lineVB_);
        dev_->draw(uint32_t(lines_.size()));
        ++drawCalls_;
    }
    if (sceneSelectionOutline_) renderSelectionOutline(mainPass, sw, sh);
    // Ray tracing debug view: over the display image (after PRISMA), else over the scene.
    if (rtScene_ && rtDebugView_ != RtDebugView::Off) {
        if (post_) displayDraws_.push_back([this](gfx::Device& d, gfx::TextureHandle, int w, int h) { drawRayTracingDebug(d, w, h); });
        else drawRayTracingDebug(*dev_, sw, sh);
    }
    // RT reflections: the hit lighting is the frame's final raster light data (selected lights, light map
    // rendered this frame, dynamic GI overlay); republish before the post chain resolves.
    if (rtPublished && post_) refreshRayTracedReflectionLights(post_);
}

} // namespace aiverse::render
