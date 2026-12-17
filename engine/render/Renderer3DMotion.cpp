#include "Renderer3D.h"
#include "SunShadowReceiverFeedback.h"
#include "VirtualShadowLocalFeedback.h"
#include "Renderer3DMotionShaders.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace aiverse::render {

Renderer3D::MotionRetirementStats Renderer3D::motionRetirementStats() const {
    MotionRetirementStats stats;
    stats.liveViews = objectMotionViews_.size();
    stats.fencedTextures = motionRetired_.pendingCount();
    stats.unfencedTextures = motionUnfenced_.size();
    stats.lastGpuCompletedFence = dev_ ? dev_->gpuCompletedFence() : 0;
    auto bytesOf = [this](gfx::TextureHandle handle) -> uint64_t {
        if (!dev_ || !handle.valid()) return 0;
        gfx::TextureInfo t{};
        if (!dev_->textureInfo(handle,t) || t.width <= 0 || t.height <= 0)
            return 0;
        const uint64_t bpp =
            t.format == gfx::PixelFormat::RGBA16F ? 8 :
            t.format == gfx::PixelFormat::RGBA32F ? 16 :
            t.format == gfx::PixelFormat::R8 ? 1 : 4;
        return uint64_t(t.width) * uint64_t(t.height) * bpp;
    };
    for (const auto& p : motionRetired_.pending())
        stats.knownPendingBytes += bytesOf(p.handle);
    for (const auto& h : motionUnfenced_)
        stats.knownPendingBytes += bytesOf(h);
    return stats; // lower bound when RHI cannot describe an allocation
}

void Renderer3D::queueObjectMotionTexture(
    gfx::TextureHandle& texture, uint64_t lastSubmittedFence) {
    if (!texture.valid()) return;
    // Prefer a token from the live backend's own CURRENT GPU submission.
    // This frame's fence covers all previous submissions on its graphics
    // queue, including work referencing the stale texture.
    const uint64_t currentGpuFence = dev_ ? dev_->gpuSubmissionFence() : 0;
    if (currentGpuFence) lastSubmittedFence = currentGpuFence;
    if (lastSubmittedFence)
        motionRetired_.retire(texture,lastSubmittedFence);
    else
        motionUnfenced_.push_back(texture); // not safe to release yet
    texture = {};
}

void Renderer3D::retireObjectMotionView(
    uint64_t viewId, uint64_t lastSubmittedFence) {
    auto it = objectMotionViews_.find(viewId);
    if (it == objectMotionViews_.end()) return;
    // The caller must provide a backend-submitted fence token that covers
    // ALL work referencing this view. A zero token quarantines until GPU idle.
    queueObjectMotionTexture(it->second.target,lastSubmittedFence);
    queueObjectMotionTexture(it->second.depth,lastSubmittedFence);
    queueObjectMotionTexture(it->second.reactive,lastSubmittedFence);
    objectMotionViews_.erase(it);
    if (objectMotionStats_.viewId == viewId) objectMotionStats_ = {};
}

size_t Renderer3D::retireUnregisteredObjectMotionViews(
    const std::vector<uint64_t>& liveViewIds) {
    // Explicit per-host roster; do not infer view liveness from dimensions
    // or a CPU frame timestamp. Copy IDs before erasing map entries.
    const std::set<uint64_t> live(liveViewIds.begin(), liveViewIds.end());
    std::vector<uint64_t> orphanIds;
    orphanIds.reserve(objectMotionViews_.size());
    for (const auto& [id, history] : objectMotionViews_) {
        (void)history;
        if (!live.contains(id)) orphanIds.push_back(id);
    }
    const uint64_t submission = dev_ ? dev_->gpuSubmissionFence() : 0;
    for (const uint64_t id : orphanIds)
        retireObjectMotionView(id, submission);
    return orphanIds.size();
}

size_t Renderer3D::collectCompletedObjectMotion(
    uint64_t completedGpuFence) {
    if (!dev_ || !completedGpuFence) return 0;
    // completedGpuFence MUST come from an actual signaled backend fence.
    return motionRetired_.collect(completedGpuFence,
        [this](gfx::TextureHandle h) { dev_->destroyTexture(h); });
}

size_t Renderer3D::drainObjectMotionAfterGpuIdle() {
    if (!dev_) return 0;
    size_t removed = motionRetired_.drainAfterGpuIdle(
        [this](gfx::TextureHandle h) { dev_->destroyTexture(h); });
    for (auto h : motionUnfenced_)
        if (h.valid()) { dev_->destroyTexture(h); ++removed; }
    motionUnfenced_.clear();
    return removed;
}

void Renderer3D::resetObjectMotionHistory(uint64_t viewId) {
    auto it = objectMotionViews_.find(viewId);
    if (it == objectMotionViews_.end()) return;
    it->second.previous.clear();
    it->second.previousDeformed.clear();
    it->second.valid = false;
}
void Renderer3D::resetAllObjectMotionHistory() {
    for (auto& [id, view] : objectMotionViews_) {
        view.previous.clear();
        view.previousDeformed.clear();
        view.valid = false;
    }
}

void Renderer3D::releaseObjectMotionViewAfterGpuIdle(uint64_t viewId) {
    // The caller must have waited for all submissions referencing the view.
    // We cannot infer this from CPU frameSerial() or viewport close events.
    auto it = objectMotionViews_.find(viewId);
    if (it == objectMotionViews_.end()) return;
    if (dev_) {
        if (it->second.target.valid()) dev_->destroyTexture(it->second.target);
        if (it->second.depth.valid()) dev_->destroyTexture(it->second.depth);
        if (it->second.reactive.valid()) dev_->destroyTexture(it->second.reactive);
    }
    objectMotionViews_.erase(it);
    if (objectMotionStats_.viewId == viewId) objectMotionStats_ = {};
}

void Renderer3D::renderObjectMotionVectors(PostProcess& post) {
    objectMotionStats_ = {};
    if (!post.wantsObjectMotionVectors() || !dev_) {
        objectMotionStats_.reactiveCallbacksDropped =
            static_cast<uint32_t>(motionReactiveDraws_.size());
        return;
    }
    uint64_t viewId = 0;
    mat4 previousCamera;
    const bool previousCameraValid =
        post.objectMotionContext(viewId, previousCamera);
    auto& history = objectMotionViews_[viewId];
    objectMotionStats_.viewId = viewId;
    const uint64_t epoch = post.objectMotionEpoch(viewId);
    if (history.epoch != epoch) {
        history.previous.clear();
        history.previousDeformed.clear();
        history.valid = false;
        history.epoch = epoch;
    }

    // Collect current rigid-node transforms once, before any optional GPU pass.
    // Stable (entity,node) pairs are the identity: repeated primitives and
    // instancing batches cannot accidentally advance history multiple times.
    using Key = std::pair<uint64_t, int>;
    decltype(history.previous) current;
    auto eligible = [](const ModelItem& it) {
        return it.motionPersistentId != 0 && it.motionNodeIndex >= 0 &&
            it.rigid && it.inView && it.tint.w >= 0.99f &&
            it.dissolve <= 0.0f && it.joints < 0 && !it.baked &&
            it.morph < 0 && (!it.prim || it.prim->morphTargets == 0 ||
            !it.model || !it.model->morphTex.valid()) &&
            it.materialRole != 1 && it.shadowRole != 2 &&
            it.lodThreshold >= 1.0f && !it.lodInvert &&
            it.mat && (it.mat->alpha == AlphaMode::Opaque ||
             it.mat->alpha == AlphaMode::Mask) && !it.mat->shaderGraph &&
            it.mat->team == TeamMode::None && !it.mat->transparent && !(it.flags & kDrawTransparent) &&
            it.model && !it.model->geometry && it.model->vb.valid() &&
            it.model->ib.valid() && it.indexCount > 0;
    };
    for (const auto& it : modelItems_)
        if (eligible(it))
            current.insert(Key{it.motionPersistentId,it.motionNodeIndex},
                                MotionRigidPose{it.model,it.world});

    using DeformKey = std::tuple<uint64_t,int,size_t>;
    decltype(history.previousDeformed) currentDeformed;
    auto deformEligible = [&](const ModelItem& it) {
        if (!it.motionPersistentId || it.motionNodeIndex < 0 ||
            !it.inView || !it.model || !it.prim || !it.mat ||
            !it.model->vb.valid() || !it.model->ib.valid() ||
            it.model->geometry || it.indexCount == 0 ||
            it.mat->shaderGraph)
            return false;
        const bool hasMorph = it.prim->morphTargets > 0 &&
                              it.model->morphTex.valid();
        const bool hasSkin = it.joints >= 0;
        // Mixed baked-clip + morph uses the dedicated Stage 29 shader:
        // morph deltas are applied before texture-atlas skinning.
        const bool bakedEligible = it.baked && it.model->baked.tex.valid() &&
            it.prim->jointPalette.size() <= 80 &&
            (!hasMorph || it.prim->morphTargets <= kMaxMorphTargets);
        return (hasSkin || hasMorph || bakedEligible) &&
            !(it.baked && !bakedEligible) && it.tint.w >= 0.99f &&
            it.dissolve <= 0.0f && it.materialRole != 1 &&
            it.shadowRole != 2 && it.lodThreshold >= 1.0f &&
            !it.lodInvert && it.mat->alpha == AlphaMode::Opaque &&
            !it.mat->transparent && !(it.flags & kDrawTransparent);
    };
    for (const auto& it : modelItems_) {
        if (!deformEligible(it)) continue;
        MotionDeformPose pose;
        pose.world = it.world;
        pose.sourceModel = it.model;
        pose.hasSkin = it.joints >= 0;
        pose.baked = it.baked;
        pose.animation = it.anim;
        if (pose.hasSkin &&
            size_t(it.joints) + pose.joints.size() <= jointData_.size())
            std::memcpy(pose.joints.data(), jointData_.data() + it.joints,
                        pose.joints.size()*sizeof(float));
        else if (pose.hasSkin) continue;
        if (it.morph >= 0 &&
            size_t(it.morph) + pose.weights.size() <= morphData_.size())
            std::memcpy(pose.weights.data(),morphData_.data()+it.morph,
                        pose.weights.size()*sizeof(float));
        currentDeformed.replace({it.motionPersistentId,it.motionNodeIndex,
                                 it.geometryPrimitive}, std::move(pose));
    }

    // Velocity requires a previously admitted camera and transform epoch;
    // current-frame reactive coverage does not. Never submit a fake zero
    // velocity buffer on an initial frame/cut/resize.
    const int w = std::max(sceneW_,1), h = std::max(sceneH_,1);
    const bool resize = (history.width != 0 && history.height != 0) &&
                        (history.width != w || history.height != h);
    const bool velocityHistoryReady =
        previousCameraValid && history.valid && !resize;
    objectMotionStats_.velocitySeedOnly = !velocityHistoryReady;
    if (resize) {
        queueObjectMotionTexture(history.target,motionLastSubmittedFence_);
        queueObjectMotionTexture(history.depth,motionLastSubmittedFence_);
        queueObjectMotionTexture(history.reactive,motionLastSubmittedFence_);
    }
    history.width = w; history.height = h;
    history.valid = true;
    const auto sceneDepth = post.objectMotionSceneDepth();
    if (!sceneDepth.valid()) {
        objectMotionStats_.reactiveCallbacksDropped =
            static_cast<uint32_t>(motionReactiveDraws_.size());
        history.previous = std::move(current);
        history.previousDeformed = std::move(currentDeformed);
        return; // neither velocity nor the reactive mask can sample depth
    }

    // Only the velocity producer needs signed RGBA16F and previous poses.
    // The RGBA8 reactive producer below remains available without either.
    if (velocityHistoryReady && dev_->supports(gfx::PixelFormat::RGBA16F)) {
    if (!history.target.valid()) {
        gfx::TextureDesc desc;
        desc.width = w; desc.height = h;
        desc.renderTarget = true;
        desc.format = gfx::PixelFormat::RGBA16F;
        desc.filter = gfx::Filter::Nearest;
        desc.label = "prisma rigid motion velocity";
        history.target = dev_->createTexture(desc);
    }
    if (!history.depth.valid()) {
        gfx::TextureDesc desc;
        desc.width = w; desc.height = h;
        desc.renderTarget = true;
        desc.format = gfx::PixelFormat::Depth;
        desc.filter = gfx::Filter::Nearest;
        desc.label = "prisma rigid motion scratch depth";
        history.depth = dev_->createTexture(desc);
    }
    if (!objectMotionPipeline_.valid() && !objectMotionShader_.valid()) {
        gfx::ShaderDesc shader;
        shader.glslVertex = motion_shaders::kVS;
        shader.glslFragment = motion_shaders::kFS;
        shader.msl = motion_shaders::kMSL;
        shader.textureSlots = 1; shader.uniformSlots = 1;
        shader.label = "prisma rigid motion overlay";
        objectMotionShader_ = dev_->createShader(shader);
        if (objectMotionShader_.valid()) {
            gfx::PipelineDesc pipeline;
            pipeline.shader = objectMotionShader_;
            pipeline.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            pipeline.attrCount = 1;
            pipeline.stride = sizeof(ModelVertex);
            pipeline.indexType = gfx::IndexType::UInt32;
            pipeline.cull = gfx::CullMode::Back;
            pipeline.depthTest = false;
            pipeline.depthWrite = false;
            pipeline.colorFormat = gfx::PixelFormat::RGBA16F;
            pipeline.label = "prisma rigid motion overlay";
            objectMotionPipeline_ = dev_->createPipeline(pipeline);
        }
    }
    if (!objectMotionInstancedShader_.valid()) {
        gfx::ShaderDesc shader;
        shader.glslVertex = motion_shaders::kInstancedVS;
        shader.glslFragment = motion_shaders::kInstancedFS;
        shader.msl = motion_shaders::kInstancedMSL;
        shader.textureSlots = 1;
        shader.uniformSlots = 1;
        shader.label = "prisma batched rigid velocity";
        objectMotionInstancedShader_ = dev_->createShader(shader);
        if (objectMotionInstancedShader_.valid()) {
            gfx::PipelineDesc pipeline;
            pipeline.shader = objectMotionInstancedShader_;
            pipeline.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            pipeline.attrCount = 1;
            pipeline.stride = sizeof(ModelVertex);
            pipeline.indexType = gfx::IndexType::UInt32;
            pipeline.cull = gfx::CullMode::Back;
            pipeline.depthTest = false;
            pipeline.depthWrite = false;
            pipeline.colorFormat = gfx::PixelFormat::RGBA16F;
            pipeline.label = "prisma batched rigid velocity";
            objectMotionInstancedPipeline_ = dev_->createPipeline(pipeline);
        }
    }
    if (!objectMotionDeformedShader_.valid()) {
        gfx::ShaderDesc shader;
        shader.glslVertex = motion_shaders::kDeformedVS;
        shader.glslFragment = motion_shaders::kFS;
        shader.msl = motion_shaders::kDeformedMSL;
        shader.textureSlots = 9; // original morph delta texture at slot 8
        shader.uniformSlots = 6; // U0 plus current/previous palette U3/U4 and morph U5
        shader.label = "prisma skinned morph velocity";
        objectMotionDeformedShader_ = dev_->createShader(shader);
        if (objectMotionDeformedShader_.valid()) {
            gfx::PipelineDesc pipeline;
            pipeline.shader = objectMotionDeformedShader_;
            pipeline.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            pipeline.attrs[1] = {5, gfx::VertexFormat::UByte4,
                                 uint32_t(offsetof(ModelVertex,joints))};
            pipeline.attrs[2] = {6, gfx::VertexFormat::UByte4N,
                                 uint32_t(offsetof(ModelVertex,weights))};
            pipeline.attrCount = 3;
            pipeline.stride = sizeof(ModelVertex);
            pipeline.indexType = gfx::IndexType::UInt32;
            pipeline.cull = gfx::CullMode::Back;
            pipeline.depthTest = false;
            pipeline.depthWrite = false;
            pipeline.colorFormat = gfx::PixelFormat::RGBA16F;
            pipeline.label = "prisma skinned morph velocity";
            objectMotionDeformedPipeline_ = dev_->createPipeline(pipeline);
        }
    }
    if (!objectMotionBakedShader_.valid()) {
        gfx::ShaderDesc shader;
        shader.glslVertex = motion_shaders::kBakedVS;
        shader.glslFragment = motion_shaders::kFS;
        shader.msl = motion_shaders::kBakedMSL;
        shader.textureSlots = 9; // texture 0 scene depth, 7 baked atlas, 8 morph deltas
        shader.uniformSlots = 6; // U0, U3 palette, U4 animation, U5 prior/current morph
        shader.label = "prisma baked animation velocity";
        objectMotionBakedShader_ = dev_->createShader(shader);
        if (objectMotionBakedShader_.valid()) {
            gfx::PipelineDesc pipeline;
            pipeline.shader = objectMotionBakedShader_;
            pipeline.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            pipeline.attrs[1] = {5, gfx::VertexFormat::UByte4,
                                 uint32_t(offsetof(ModelVertex,joints))};
            pipeline.attrs[2] = {6, gfx::VertexFormat::UByte4N,
                                 uint32_t(offsetof(ModelVertex,weights))};
            pipeline.attrCount = 3;
            pipeline.stride = sizeof(ModelVertex);
            pipeline.indexType = gfx::IndexType::UInt32;
            pipeline.cull = gfx::CullMode::Back;
            pipeline.depthTest = false;
            pipeline.depthWrite = false;
            pipeline.colorFormat = gfx::PixelFormat::RGBA16F;
            pipeline.label = "prisma baked animation velocity";
            objectMotionBakedPipeline_ = dev_->createPipeline(pipeline);
        }
    }
    if (!objectMotionMaskedShader_.valid()) {
        gfx::ShaderDesc shader;
        shader.glslVertex = motion_shaders::kMaskedVS;
        shader.glslFragment = motion_shaders::kMaskedFS;
        shader.msl = motion_shaders::kMaskedMSL;
        shader.textureSlots = 2; // sampled scene depth + alpha base texture
        shader.uniformSlots = 1;
        shader.label = "prisma alpha-cutout velocity";
        objectMotionMaskedShader_ = dev_->createShader(shader);
        if (objectMotionMaskedShader_.valid()) {
            gfx::PipelineDesc pipeline;
            pipeline.shader = objectMotionMaskedShader_;
            pipeline.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            pipeline.attrs[1] = {2, gfx::VertexFormat::Float2,
                                 uint32_t(offsetof(ModelVertex,uv))};
            pipeline.attrs[2] = {4, gfx::VertexFormat::UByte4N,
                                 uint32_t(offsetof(ModelVertex,color))};
            pipeline.attrCount = 3;
            pipeline.stride = sizeof(ModelVertex);
            pipeline.indexType = gfx::IndexType::UInt32;
            pipeline.cull = gfx::CullMode::Back;
            pipeline.depthTest = false;
            pipeline.depthWrite = false;
            pipeline.colorFormat = gfx::PixelFormat::RGBA16F;
            pipeline.label = "prisma alpha-cutout velocity";
            objectMotionMaskedPipeline_ = dev_->createPipeline(pipeline);
        }
    }
    if (history.target.valid() && history.depth.valid()) {
        struct MotionU {
            float current[16], previous[16], params[4];
        };
        // The reactive pass is independent from object-velocity shaders:
        // transparent water/particles providers must still run if a rigid
        // motion pipeline is unavailable on a particular backend.
        if (objectMotionPipeline_.valid()) {
        gfx::PassDesc pass;
        pass.colorTarget = history.target;
        pass.depthTarget = history.depth; // NEVER sample and attach scene depth
        pass.clearColor[0] = pass.clearColor[1] = 0.0f;
        pass.clearColor[2] = pass.clearColor[3] = 0.0f; // B=0: no object
        pass.clearColorEnabled = true;
        pass.clearDepthEnabled = true;
        dev_->beginPass(pass);
        dev_->setViewport({0,0,w,h});
        dev_->setPipeline(objectMotionPipeline_);
        dev_->setTexture(0, sceneDepth);
        // Geometry-equivalent rigid draws can share one instanced velocity
        // submission even when their ordinary material states differ.
        // The source Model pointer is part of the key: model buffer IDs,
        // index offsets and base vertex must be identical in one batch.
        using BatchKey = std::tuple<const Model*, uint32_t, uint32_t>;
        std::map<BatchKey, std::vector<const ModelItem*>> batches;
        for (const auto& it : modelItems_) {
            if (!eligible(it) || it.mat->alpha == AlphaMode::Mask ||
                it.macroTemporalDepthEncoded) continue;
            batches[{it.model,it.firstIndex,it.indexCount}].push_back(&it);
        }
        struct BatchU {
            float current[16][16];
            float previous[16][16];
            float params[4];
        };
        static_assert(sizeof(BatchU) <= 4096);
        const auto lastModel = [&](const ModelItem& it) {
            const Key key{it.motionPersistentId,it.motionNodeIndex};
            const auto previous = history.previous.find(key);
            return !previous ||
                   previous->sourceModel != it.model
                ? it.world : previous->world;
        };
        for (const auto& [key, items] : batches) {
            for (size_t first = 0; first < items.size();) {
                const size_t n = objectMotionInstancedPipeline_.valid()
                    ? std::min<size_t>(16,items.size()-first) : 1;
                const ModelItem& sample = *items[first];
                if (n > 1) {
                    BatchU uniforms{};
                    uniforms.params[0] = float(w);
                    uniforms.params[1] = float(h);
                    uniforms.params[2] = dev_->info().renderTargetFlipY ? 1.0f : 0.0f;
                    for (size_t i=0; i<n; ++i) {
                        const ModelItem& it = *items[first+i];
                        const mat4 currentMvp = viewProj_ * it.world;
                        const mat4 previousMvp = previousCamera * lastModel(it);
                        std::memcpy(uniforms.current[i], currentMvp.m, sizeof currentMvp.m);
                        std::memcpy(uniforms.previous[i], previousMvp.m, sizeof previousMvp.m);
                    }
                    dev_->setPipeline(objectMotionInstancedPipeline_);
                    dev_->setUniforms(0,&uniforms,sizeof uniforms);
                } else {
                    const mat4 currentMvp = viewProj_ * sample.world;
                    const mat4 previousMvp = previousCamera * lastModel(sample);
                    MotionU uniforms{};
                    std::memcpy(uniforms.current,currentMvp.m,sizeof uniforms.current);
                    std::memcpy(uniforms.previous,previousMvp.m,sizeof uniforms.previous);
                    uniforms.params[0] = float(w);
                    uniforms.params[1] = float(h);
                    uniforms.params[2] = dev_->info().renderTargetFlipY ? 1.0f : 0.0f;
                    dev_->setPipeline(objectMotionPipeline_);
                    dev_->setUniforms(0,&uniforms,sizeof uniforms);
                }
                dev_->setVertexBuffer(sample.model->vb);
                dev_->setIndexBuffer(sample.model->ib);
                dev_->drawIndexed(sample.indexCount,
                    sample.firstIndex + sample.model->gpuFirstIndex,
                    int32_t(sample.model->gpuBaseVertex),
                    static_cast<uint32_t>(n));
                objectMotionStats_.rigidDraws++;
                objectMotionStats_.rigidInstances += static_cast<uint32_t>(n);
                first += n;
            }
        }
        // Alpha-mask replay must happen after rigid batches, before the
        // deformable pass, so cut-out fragments never mark empty pixels
        // with a bogus object velocity.
        if (objectMotionMaskedPipeline_.valid()) {
            struct MaskU {
                float current[16], previous[16], params[4];
                float uvTransform0[4], uvTransform1[4];
            };
            dev_->setPipeline(objectMotionMaskedPipeline_);
            for (const auto& it : modelItems_) {
                if (!eligible(it) || it.mat->alpha != AlphaMode::Mask ||
                    it.macroTemporalDepthEncoded)
                    continue;
                const Key key{it.motionPersistentId,it.motionNodeIndex};
                const auto previous = history.previous.find(key);
                if (!previous ||
                    previous->sourceModel != it.model) continue;
                const mat4 currentMvp = viewProj_ * it.world;
                const mat4 previousMvp = previousCamera * previous->world;
                MaskU u{};
                std::memcpy(u.current,currentMvp.m,sizeof u.current);
                std::memcpy(u.previous,previousMvp.m,sizeof u.previous);
                u.params[0]=float(w); u.params[1]=float(h);
                u.uvTransform0[0]=it.mat->uvOffset.x;
                u.uvTransform0[1]=it.mat->uvOffset.y;
                u.uvTransform0[2]=it.mat->uvScale.x;
                u.uvTransform0[3]=it.mat->uvScale.y;
                u.uvTransform1[0]=it.mat->uvRotation;
                u.uvTransform1[1]=it.mat->alphaCutoff;
                u.uvTransform1[2]=it.mat->baseColor.w;
                u.uvTransform1[3]=it.mat->vertexColors ? 1.0f : 0.0f;
                dev_->setUniforms(0,&u,sizeof u);
                gfx::TextureHandle base=white_;
                if (it.mat->baseTex >= 0 &&
                    size_t(it.mat->baseTex) < it.model->images.size()) {
                    auto tex=resolvedMaterialTexture(*it.model,*it.mat,&Material::baseTex);
                    if (tex.valid()) base=tex;
                }
                dev_->setTexture(1,base);
                dev_->setVertexBuffer(it.model->vb);
                dev_->setIndexBuffer(it.model->ib);
                dev_->drawIndexed(it.indexCount,
                    it.firstIndex + it.model->gpuFirstIndex,
                    int32_t(it.model->gpuBaseVertex));
                objectMotionStats_.cutoutDraws++;
            }
        }
        // Re-evaluate vertex deformation for BOTH poses. Current and prior
        // palette buffers are independent U3/U4 blocks (each <= 4KB).
        // Morph deltas are read from the same immutable model texture, with
        // current and previous weights in U5. No CPU mesh readback.
        if (objectMotionDeformedPipeline_.valid()) {
            struct MorphU {
                float currentW[8] = {};
                float previousW[8] = {};
                float info[4] = {};
                float info2[4] = {};
            };
            static_assert(sizeof(MorphU) <= 4096);
            dev_->setPipeline(objectMotionDeformedPipeline_);
            for (const auto& it : modelItems_) {
                if (!deformEligible(it)) continue;
                const DeformKey key{it.motionPersistentId,it.motionNodeIndex,
                                    it.geometryPrimitive};
                const auto prior = history.previousDeformed.find(key);
                const auto now = currentDeformed.find(key);
                if (!prior ||
                    !now ||
                    prior->hasSkin != now->hasSkin ||
                    prior->baked != now->baked ||
                    prior->sourceModel != now->sourceModel ||
                    it.baked) { ++objectMotionStats_.rejected; continue; }
                const auto& cur = *now;
                const auto& prev = *prior;
                const mat4 currentMvp = viewProj_ * cur.world;
                const mat4 previousMvp = previousCamera * prev.world;
                MotionU u{};
                std::memcpy(u.current,currentMvp.m,sizeof u.current);
                std::memcpy(u.previous,previousMvp.m,sizeof u.previous);
                u.params[0] = float(w);
                u.params[1] = float(h);
                u.params[2] = cur.hasSkin ? 1.0f : 0.0f;
                const bool morph = it.prim->morphTargets > 0 &&
                                   it.model->morphTex.valid();
                u.params[3] = morph ? 1.0f : 0.0f;
                MorphU mo{};
                std::memcpy(mo.currentW,cur.weights.data(),sizeof mo.currentW);
                std::memcpy(mo.previousW,prev.weights.data(),sizeof mo.previousW);
                if (morph) {
                    mo.info[0] = float(it.prim->morphTexel);
                    mo.info[1] = float(it.prim->firstVertex);
                    mo.info[2] = float(it.prim->vertexCount);
                    mo.info[3] = float(it.prim->morphTargets);
                    mo.info2[0] = float(it.model->morphTexWidth);
                }
                dev_->setUniforms(0,&u,sizeof u);
                dev_->setUniforms(3,cur.joints.data(),
                                  cur.joints.size()*sizeof(float));
                dev_->setUniforms(4,prev.joints.data(),
                                  prev.joints.size()*sizeof(float));
                dev_->setUniforms(5,&mo,sizeof mo);
                if (morph) dev_->setTexture(8,it.model->morphTex);
                dev_->setVertexBuffer(it.model->vb);
                dev_->setIndexBuffer(it.model->ib);
                dev_->drawIndexed(it.indexCount,
                    it.firstIndex + it.model->gpuFirstIndex,
                    int32_t(it.model->gpuBaseVertex));
                objectMotionStats_.skinnedDraws++;
            }
        }
        // Texture-baked animation: rows A/B and blend are independently
        // sampled for current and previous pose. Keep this separate from
        // CPU-palette skinning; no animation state is written back to ECS.
        if (objectMotionBakedPipeline_.valid()) {
            struct BakedMotionU {
                float current[16], previous[16], params[4];
            };
            struct BakedAnimU {
                float current[4], previous[4];
            };
            struct BakedMorphU {
                float current[8] = {};
                float previous[8] = {};
                float info[4] = {};
                float info2[4] = {};
            };
            static_assert(sizeof(BakedMorphU) <= 4096);
            dev_->setPipeline(objectMotionBakedPipeline_);
            for (const auto& it : modelItems_) {
                if (!it.baked || !deformEligible(it)) continue;
                const DeformKey key{it.motionPersistentId,it.motionNodeIndex,
                                     it.geometryPrimitive};
                const auto before = history.previousDeformed.find(key);
                const auto now = currentDeformed.find(key);
                if (!before ||
                    !now ||
                    before->sourceModel != now->sourceModel ||
                    !before->baked) continue;
                const mat4 currentMvp = viewProj_ * now->world;
                const mat4 previousMvp = previousCamera * before->world;
                BakedMotionU u{};
                std::memcpy(u.current,currentMvp.m,sizeof u.current);
                std::memcpy(u.previous,previousMvp.m,sizeof u.previous);
                u.params[0] = float(w); u.params[1] = float(h);
                const bool hasMorph = it.prim->morphTargets > 0 &&
                                      it.model->morphTex.valid();
                u.params[2] = hasMorph ? 1.0f : 0.0f;
                float palette[80] = {};
                for (size_t i=0;i<it.prim->jointPalette.size() && i<80;++i)
                    palette[i] = float(it.prim->jointPalette[i]);
                BakedAnimU anim{};
                const auto& a = now->animation, b = before->animation;
                anim.current[0]=a.x; anim.current[1]=a.y;
                anim.current[2]=a.z; anim.current[3]=a.w;
                anim.previous[0]=b.x; anim.previous[1]=b.y;
                anim.previous[2]=b.z; anim.previous[3]=b.w;
                BakedMorphU morph{};
                if (hasMorph) {
                    std::memcpy(morph.current,now->weights.data(),
                                sizeof morph.current);
                    std::memcpy(morph.previous,before->weights.data(),
                                sizeof morph.previous);
                    morph.info[0] = float(it.prim->morphTexel);
                    morph.info[1] = float(it.prim->firstVertex);
                    morph.info[2] = float(it.prim->vertexCount);
                    morph.info[3] = float(it.prim->morphTargets);
                    morph.info2[0] = float(it.model->morphTexWidth);
                }
                dev_->setUniforms(0,&u,sizeof u);
                dev_->setUniforms(3,palette,sizeof palette);
                dev_->setUniforms(4,&anim,sizeof anim);
                dev_->setUniforms(5,&morph,sizeof morph);
                dev_->setTexture(7,it.model->baked.tex);
                dev_->setTexture(8,hasMorph ? it.model->morphTex : white_);
                dev_->setVertexBuffer(it.model->vb);
                dev_->setIndexBuffer(it.model->ib);
                dev_->drawIndexed(it.indexCount,
                    it.firstIndex + it.model->gpuFirstIndex,
                    int32_t(it.model->gpuBaseVertex));
                objectMotionStats_.bakedDraws++;
            }
        }
        dev_->endPass();
        objectMotionStats_.submitted = true;
        post.acceptObjectMotionVectors(MotionTextureInput::declared(
            history.target,w,h,gfx::PixelFormat::RGBA16F));
        } // optional object-velocity rendering

    } // existing velocity target/depth gate
    } // previous camera velocity eligibility
    // ALWAYS produce current-frame coverage after the velocity phase,
    // including its history-seeding and RGBA16F-unavailable cases.
    renderCurrentFrameReactiveMask(post,history,sceneDepth,w,h);
    history.previous = std::move(current);
    history.previousDeformed = std::move(currentDeformed);
}

void Renderer3D::resolvePrisma() {
    closeSunVsmColour();
    if(dev_)checkGpuDevice(*dev_);
    if (!post_) {
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        markupReactiveRequest_={};
#endif
        sceneDepthConsumer_={};resolvedDepthSource_={};
        sunVsmSecondaryFeedback_.reset();sunVsmSecondaryFeedbackPrepared_=false;
        objectMotionStats_ = {};
        objectMotionStats_.reactiveCallbacksDropped =
            static_cast<uint32_t>(motionReactiveDraws_.size());
        motionReactiveDraws_.clear();
        displayDraws_.clear();
        closeSections();
        staticSurfaceFrame_.clear();staticSurfacePost_=nullptr;
        checkedReceiverFrame_.clear();checkedReceiverPost_=nullptr;cancelCheckedModelMacroReceivers();
        return;
    }
    PostProcess* post = post_;
    section("post.motion");
    auto displayDraws=std::move(displayDraws_);displayDraws_.clear();
    const auto displayDepth=resolvedDepthSource_;
    post_ = nullptr;
    dev_->endPass();
    if(sunVsmFeedbackPrepared_&&sunVsmReceiverFeedback_&&resolvedDepthSource_.valid()){
        section("shadow.vsmReceiverFeedback");
        sunVsmReceiverFeedback_->capture(resolvedDepthSource_,viewProj_,camPos_);
        section("post.motion");
    }
    if(sunVsmSecondaryFeedbackPrepared_&&sunVsmSecondaryFeedback_&&resolvedDepthSource_.valid()&&
       sunVsmSecondaryFeedbackAudience_.layers==visibilityMask_){
        section("shadow.vsmSecondaryFeedback");
        sunVsmSecondaryFeedback_->capture(resolvedDepthSource_,viewProj_,camPos_);
        section("post.motion");
    }
    sunVsmSecondaryFeedback_.reset();sunVsmSecondaryFeedbackPrepared_=false;
    if(localVsmFeedbackPrepared_&&localVsmFeedback_&&resolvedDepthSource_.valid()){
        section("shadow.localVsmReceiverFeedback");
        localVsmFeedback_->capture(resolvedDepthSource_,viewProj_);
        section("post.motion");
    }
    localVsmFeedbackPrepared_=false;localVsmGroundPrepared_=false;localVsmFeedbackEpoch_=0;
    sunVsmFeedbackPrepared_=false;sunVsmFeedbackEpoch_=0;
    auto depthConsumer=std::move(sceneDepthConsumer_);
    sceneDepthConsumer_={};
    if(depthConsumer&&resolvedDepthSource_.valid())depthConsumer(*dev_,resolvedDepthSource_,viewProj_,camPos_);
    resolvedDepthSource_={};
    // The actual main callbacks have encoded by now. Always report an
    // empty set as well, so switching back to fallback invalidates history.
    post->acceptStaticSurfaceHistory(staticSurfaceFrame_.keys(),
        staticSurfaceFrame_.complete()&&(!staticSurfacePost_||staticSurfacePost_==post));
    staticSurfaceFrame_.clear();staticSurfacePost_=nullptr;
    const auto checkedPlan=checkedReceiverFrame_.plan();
    post->acceptCheckedSurfaceReceiverFrame(checkedPlan,
        !checkedPlan.valid()||(checkedReceiverFrame_.complete()&&checkedReceiverPost_==post&&checkedModelMacroReceiversComplete()));
    checkedReceiverFrame_.clear();checkedReceiverPost_=nullptr;cancelCheckedModelMacroReceivers();
    renderObjectMotionVectors(*post);
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    markupReactiveRequest_={};
#endif
    PostFrame f{viewProj_, camPos_, lighting,
                sceneW_ > 0 ? sceneW_ : dev_->framebufferWidth(),
                sceneH_ > 0 ? sceneH_ : dev_->framebufferHeight(),
                quality_ != ShadowQuality::Off ? shadowMap_ : gfx::TextureHandle{},
                lightViewProj_,
                cam_.ortho ? -200.0f : cam_.zNear,
                cam_.ortho ? 1000.0f : cam_.zFar, cam_.ortho};
    auto skyView=cam_.view();
    for(int row=0;row<3;++row)skyView.at(row,3)=0.f;
    f.relativeViewProj=cam_.proj(f.height>0?float(f.width)/float(f.height):1.f,
                                dev_->info().clipDepthZeroToOne)*skyView;
    f.hasRelativeViewProj=true;
    f.forwardModelReflections = ssrThisFrame_ && modelReflections() && hdrFrame_ && traceActive();
    f.macroTemporal=macroTemporalStamp_;
    f.macroRigidMotion=macroRigidMotion_;
    f.macroReceivers=macroReceiverFrame_;
    // Use the actually submitted logical tier, not authored cap or a
    // requested quality. This does not claim per-pixel GPU visibility.
    uint8_t focusTier=0;
    for(uint8_t tier=1;tier<=3;++tier)if(macroDetailDraws_[tier])focusTier=tier;
    if(focusTier&&!cam_.obliqueClip&&f.width>0&&f.height>0){
        const auto projection=cam_.proj(float(f.width)/float(f.height),dev_->info().clipDepthZeroToOne);
        const auto targetView=cam_.view()*float4{cam_.target.x,cam_.target.y,cam_.target.z,1.f};
        f.macroFocus={focusTier,-targetView.z,std::abs(projection.at(1,1)),cam_.ortho,true};
    }
    section("post");
    post->resolve(*dev_, postOut_, f);
    macroReceiverFrame_={};macroReceiverSources_.clear();
    section("display");
    gfx::TextureInfo outputInfo{};
    int outputW=f.width,outputH=f.height;
    if(postOut_.colorTarget.valid() && dev_->textureInfo(postOut_.colorTarget,outputInfo)) {
        outputW=outputInfo.width;outputH=outputInfo.height;
    } else if(!postOut_.colorTarget.valid()) {
        outputW=dev_->framebufferWidth();outputH=dev_->framebufferHeight();
    }
    for(auto& draw:displayDraws)draw(*dev_,displayDepth,outputW,outputH);
    motionReactiveDraws_.clear();
    displayDraws_.clear();
    hdrFrame_ = false;
    closeSections();
}

} // namespace aiverse::render
