#include "RtMaterials.h"
#include "Renderer3D.h"
#include "BspVisibility.h"
#include "../gfx/GpuTier.h"
#include "ModelMerge.h"
#include "MacroMicroOptics.h"
#include "MacroProjectedDetail.h"
#include "MacroUploadedRelief.h"
#include "MacroSurfaceRayBinding.h"
#include "MacroSurfaceRayPlanarModel.h"
#include "ModelVirtualTextureSampling.h"
#include "ModelSamplingPolicy.h"
#include "Animation.h"
#include "ModelVisibility.h"
#include "ModelLodTransition.h"
#include "ModelHostRigidLod.h"
#include "StaticModelCachePolicy.h"
#include "GiMainCpuBridge.h"
#include "GiMainGpuBridge.h"
#include "GiTextureBudget.h"
#include "ModelVertexStreamOverride.h"
#include <algorithm>
#include <optional>
#include <cmath>
#include <cstdlib>
#include <limits>
#include "Renderer3DModelDetails.h"
#include "Renderer3DModelShadowChecks.h"

namespace aiverse::render {
using namespace model_detail;


// Rigged draws (windRigGraph materials): fill scene wind and the editor
// debug material override, then resubmit once. Returns true if resubmitted.
bool Renderer3D::applyWindRig(const ModelDraw& d,bool captureVsm) {
    const bool debug = windDebugView_ == wind::WindDebugView::Parts ||
                       windDebugView_ == wind::WindDebugView::Depth ||
                       windDebugView_ == wind::WindDebugView::Weight;
    const bool needWind = !d.useVertexParameters && sceneWind_.enabled();
    if (!debug && !needWind) return false;
    const auto& source = d.materials && d.materials->size() >= d.model->materials.size()
        ? *d.materials : d.model->materials;
    const auto& rigGraph = wind::windRigGraph();
    bool rigged = false;
    for (const auto& mat : source) if (mat.shaderGraph == rigGraph) { rigged = true; break; }
    if (!rigged) return false;
    ModelDraw copy = d;
    if (needWind) {
        const auto params = wind::windRigParamsForDraw(sceneWind_, d.world);
        copy.useVertexParameters = true;
        copy.vertexParameters = wind::windRigVertexParameters(params);
        copy.maxVertexOffsetMetres = std::max(copy.maxVertexOffsetMetres,
                                              std::min(10.f, wind::windRigMaxOffsetMetres(params)));
    }
    if (debug) {
        const void* key = d.materials ? static_cast<const void*>(d.materials) : static_cast<const void*>(d.model);
        auto& cached = windDebugMaterials_[key];
        if (cached.model != d.model || cached.revision != d.model->materialRevision || cached.count != source.size() ||
            cached.materials.size() != source.size()) {
            cached.materials = source;
            const auto program = wind::windRigDebugGraph(windDebugView_);
            for (auto& mat : cached.materials) if (mat.shaderGraph == rigGraph) mat.shaderGraph = program;
            cached.model = d.model;
            cached.revision = d.model->materialRevision;
            cached.count = source.size();
        }
        copy.materials = &cached.materials;
        copy.materialOwnerKey = 0; copy.materialOwnerRevision = 0;
        copy.staticPacketRevision = 0;
    }
    if (!copy.useVertexParameters) copy.useVertexParameters = d.useVertexParameters;
    // Guard: the copy carries vertex parameters and/or debug materials, so the
    // recursive call returns false here.
    if (!debug) { drawModelImpl(copy,captureVsm); return true; }
    const auto saved = windDebugView_;
    windDebugView_ = wind::WindDebugView::Off;
    drawModelImpl(copy,captureVsm);
    windDebugView_ = saved;
    return true;
}

void Renderer3D::drawModel(const ModelDraw& d) {
    drawModelImpl(d,true);
}

void Renderer3D::drawModelImpl(const ModelDraw& d,bool captureVsm) {
    // Resolve the exact owner wind parameters BEFORE capturing the source.
    // Recursive resubmission preserves the caller's capture policy; never
    // capture the unprepared source or a portable cut a second time.
    if(d.model&&d.model->vb.valid()&&!d.model->nodes.empty()&&
       (d.layers&visibilityMask_)&&applyWindRig(d,captureVsm))return;
    // Capture before LOD/camera/shadow culling or packet-cache reuse.
    if(captureVsm&&sunVsmCasterCollecting_)captureSunVsmModel(d);
    ProfileTimer timer(profiling_?&profile_.submitMs:nullptr);
    const Model* m = d.model;
    if (!m || !m->vb.valid() || m->nodes.empty()) return;
    if(d.nodeMask&&(d.nodeMask->size()!=m->nodes.size()||d.persistentId||d.staticCache||(d.flags&kDrawStatic)))return;
    if ((d.layers & visibilityMask_) == 0) return;
    if(modelPacketTap_){
        if(!captureVsm&&sunVsmCasterCollecting_){
            auto packet=d;packet.cameraSceneGeometryPacket=true;modelPacketTap_(packet);
        }else modelPacketTap_(d);
    }
    const auto overrideStatus = modelVertexOverrideStatus(
        *m, d.vertexOverride, d.vertexOverrideCount);
    if (overrideStatus != ModelVertexOverrideStatus::Ready &&
        overrideStatus != ModelVertexOverrideStatus::Disabled) {
        // An invalid override must not silently draw stale/unmorphed geometry.
        modelError_ = "model vertex override: rejected invalid/pooled 60B stream";
        return;
    }
    const bool customVertexStream = overrideStatus == ModelVertexOverrideStatus::Ready;
    // Admit the actual dedicated 60B stream before any raster/RT path can
    // consume it. Vulkan storage output has both vertex-input and SSBO
    // usage; compute completion is ordered before vertex input by the RHI.
    // Never mix this stream with pooled, static or independent indexed draws.
    if(customVertexStream&&
       (!modelVertexOverrideGpuReady(*dev_,*m,d.vertexOverride,d.vertexOverrideCount)||
        (d.flags&kDrawStatic)||d.baked||d.gpuIndexed.valid()||
        !d.gpuIndexedPrimitives.empty()||!d.gpuShadowPrimitives.empty())){
        modelError_="model vertex override: unsupported backend, extent or draw route";
        return;
    }
    const bool certifiedVsmStream=customVertexStream&&sunVsmCasterCollecting_&&
        sunVsmCertifiedPredeformed(*dev_,d);
    const bool certifiedVsmWind=sunVsmCasterCollecting_&&
        windDebugView_==wind::WindDebugView::Off&&sunVsmCertifiedShaderAnimation(d,true);
    const bool certifiedVsmImpostor=certifiedVsmWind&&sunVsmCertifiedImpostor(d);
    const bool certifiedVsmAnimation=sunVsmCasterCollecting_&&
        (sunVsmCertifiedShaderAnimation(d,false,certifiedVsmStream)||certifiedVsmWind);
    // Same admitted source for ray tracing, before camera/shadow culling.
    if(rtScene_)collectRayTracingModel(d,customVertexStream);
    if(automaticAoCaptureActive())captureAutomaticAoModel(d,customVertexStream);
    const uint64_t drawInvocation=++modelDrawInvocation_;
    if (customVertexStream && d.persistentId) {
        // A character that switched from a static source VB to a dynamic
        // override must not keep its previous persistent GPU draw record.
        const auto stale = persistentIds_.find(d.persistentId);
        if (stale != persistentIds_.end()) {
            persistentScene_.erase(stale->second.handle);
            persistentIds_.erase(stale);
        }
    }
    if (!customVertexStream) recordPersistentModel(d);
    // Partial primitive draws and per-instance vertex parameters cannot
    // replay an immutable whole-model static packet/cache.
    const bool techniques = d.variant < 0 && !m->materialTechniques.bySource.empty();
    unsigned techniqueCaps = 0;
    if (techniques) {
        if (dev_->supportsCompute()) techniqueCaps |= TechniqueCompute;
        if (dev_->supports(gfx::PixelFormat::RGBA16F)) techniqueCaps |= TechniqueHdr;
        if (dev_->supportsTextureDimension(gfx::TextureDimension::Texture2DArray)) techniqueCaps |= TechniqueTextureArrays;
    }
    const bool hostRigidLod=hostRigidLodDrawAdmitted(d);
    // Explicit owner selection must not replay a static packet with a
    // different mesh or be replaced later by GPU screen-size selection.
    const bool specialDraw = d.hostSelectedRigidLod || techniques || d.primitiveMaterialFilter >= 0 || d.useVertexParameters || d.nodeMask || m->bspVisibility;
    if (capture_ && (d.flags & kDrawStatic) && d.primitiveMaterialFilter < 0 && !d.materialMask) {   // light baker: the static scene, every node in world space
        const auto& pose = d.nodeWorld && d.nodeWorld->size() == m->nodes.size() ? *d.nodeWorld : m->bindWorld;
        std::vector<mat4> nodeWorld(pose.size());
        for (size_t i = 0; i < pose.size(); ++i) nodeWorld[i] = d.world * pose[i];
        capture_(d, nodeWorld);
    }
    const auto& graphMaterials = d.materials && d.materials->size() >= m->materials.size()
        ? *d.materials : m->materials;
    // This lookup is entirely optional. Without explicit owner identity and
    // owner revision, the original full material fingerprint path is used.
    const SharedMaterialEntry* sharedMaterials =
        staticRenderPacketsEnabled_ && d.model && d.persistentId
            ? cachedSharedMaterialState(*m, d, graphMaterials) : nullptr;
    const bool activeDisplacement = sharedMaterials
        ? int(matQuality_) >= sharedMaterials->minVertexOffsetQuality
        : std::any_of(
            graphMaterials.begin(), graphMaterials.end(), [this](const Material& mat) {
                return mat.shaderGraph && int(matQuality_) >= mat.shaderGraph->minQuality &&
                       mat.shaderGraph->outputs.count("vertexOffset");
            });
    // Only the geometry-revision-dependent asset traits are memoized.
    // Current draw flags, pose and displacement remain live per instance.
    ModelStaticEligibility eligibility{};
    if ((staticModelCacheEnabled_ || staticRenderPacketsEnabled_) &&
        d.persistentId && (d.flags & kDrawStatic))
        eligibility = cachedStaticModelEligibility(*m);
    const StaticModelCache* cache = d.staticCache;
    if (customVertexStream) cache = nullptr;
    if (cache && (specialDraw || !staticModelCacheGeometryCompatible(*cache, d, activeDisplacement)))
        cache = nullptr;
    if (!customVertexStream && !cache && !specialDraw && staticModelCacheEnabled_) {
        if (staticModelCacheDrawCandidate(d, activeDisplacement, eligibility)) {
            auto& entry = staticModelCaches_[d.persistentId];
            const bool unchanged =
                entry.vertexBuffer == m->vb.id &&
                entry.indexBuffer == m->ib.id &&
                entry.geometryRevision == m->geometryRevision &&
                staticModelCacheGeometryCompatible(entry.cache, d, false);
            if (!unchanged) {
                entry.cache.prepare(*m, d.world);
                entry.vertexBuffer = m->vb.id;
                entry.indexBuffer = m->ib.id;
                entry.geometryRevision = m->geometryRevision;
                ++staticModelCacheStats_.rebuilds;
            } else {
                ++staticModelCacheStats_.hits;
            }
            entry.seen = staticModelCacheEpoch_;
            cache = &entry.cache;
        } else {
            ++staticModelCacheStats_.declined;
        }
    }
    if (cache) ++profile_.cachedModels;
    // Whole-model culling continues to use the current camera / shadow frusta.
    float3 c = (m->boundsMin + m->boundsMax) * 0.5f,
           e = (m->boundsMax - m->boundsMin) * 0.75f + float3{0.1f, 0.1f, 0.1f};
    const bool displaced = cache ? cache->displaced : activeDisplacement;
    // Bounded vertex graphs retain conservative node culling/LOD.
    // Unknown displacement stays uncullable (legacy safe fallback).
    const float offset=(displaced && std::isfinite(d.maxVertexOffsetMetres) &&
                        d.maxVertexOffsetMetres>0.0f &&
                        d.maxVertexOffsetMetres<=10.0f) ?
                        d.maxVertexOffsetMetres : 0.0f;
    const bool unboundedDisplacement=displaced && offset==0.0f;
    const float3 margin{offset,offset,offset};
    const bool inView = customVertexStream || certifiedVsmAnimation || unboundedDisplacement || (cache?modelBoxVisible(viewProj_,cache->min,cache->max):modelBoxVisible(viewProj_ * d.world, c - e - margin, c + e + margin));
    const bool inShadow = quality_ != ShadowQuality::Off && !(d.flags & kDrawNoCastShadow) && (d.tint.w >= 0.99f || (d.flags & kDrawKeepShadow)) && d.dissolve <= 0 &&
                          (customVertexStream || certifiedVsmAnimation || unboundedDisplacement || (cache?sunCasterVisible(mat4::identity(),cache->min,cache->max):sunCasterVisible(d.world, c - e - margin, c + e + margin)));
    if (!inView && !inShadow) {
        // A reflection probe bake this frame (Renderer3DProbes.cpp) re-culls rigid parts per cube face.
        if (!probeCaptureKeep_ || customVertexStream || unboundedDisplacement) return;
        float3 lo, hi;
        if (cache) { lo = cache->min; hi = cache->max; }
        else {
            lo = {1e30f, 1e30f, 1e30f}; hi = {-1e30f, -1e30f, -1e30f};
            for (int k = 0; k < 8; ++k) {
                const float3 q = d.world.transformPoint({c.x + (k & 1 ? e.x : -e.x), c.y + (k & 2 ? e.y : -e.y), c.z + (k & 4 ? e.z : -e.z)});
                lo = min3(lo, q); hi = max3(hi, q);
            }
        }
        if (!probeCaptureKeeps(lo, hi)) return;
    }
    const std::vector<mat4>& world = d.nodeWorld && d.nodeWorld->size() == m->nodes.size() ? *d.nodeWorld : m->bindWorld;
    const std::vector<Material>& mats = d.materials && d.materials->size() >= m->materials.size() ? *d.materials : m->materials;
    const bool usePose = d.pose && d.pose->size() == m->nodes.size();
    float4 anim{0, 0, 0, 0};
    const bool canBake = d.baked && m->baked.tex.valid();
    if (canBake) {
        const BakedSample& b = *d.baked;
        anim = {float(bakedRow(*m, b.clipA, b.timeA, b.loopA)), float(bakedRow(*m, b.clipB, b.timeB, b.loopB)), std::clamp(b.mix, 0.0f, 1.0f), 0};
    }
    // Revision-aware immutable CPU packet replay. Material copies are
    // checked by resolved GPU state and remapped by index, never by stale
    // vector element pointers. Camera, sun shadow, LOD and depth remain live.
    const auto& gpuPolicy=GpuDrawPolicy::current();
    const bool gpuLod=gpuAuthoredDrawEnabled_ && modelMultiDrawEnabled_ && modelLodEnabled_ &&
        gpuPolicy.lod && (d.flags & kDrawStatic) && !m->hasPortableImageAlias() &&
        dev_ && gpuPolicy.available(*dev_);
    const bool gpuPacketLod=gpuLod && staticRenderPacketsEnabled_ &&
        std::any_of(m->meshes.begin(),m->meshes.end(),[](const MeshDef& mesh){return !mesh.lods.empty();});
    // Tracked draws need current-frame provenance, never cached invocation IDs.
    const bool packetEligible = !customVertexStream && !certifiedVsmAnimation && trackedModelCount_ == 0 &&
        staticRenderPacketsEnabled_ && !m->batching.independentShadowLod && !gpuPacketLod && !specialDraw &&
        staticRenderPacketDrawCandidate(d, activeDisplacement, bakedActive(),
                                        lodDiagnosticsEnabled_ || modelLodReportEnabled_, eligibility);
    const size_t packetStart = modelItems_.size();
    std::vector<int> packetSelectedMeshes;
    bool packetHasFade = false;
    // The selected-mesh vector is needed only if a packet is missing or
    // invalidated. Never allocate it on a successful hot replay.
    if (packetEligible) {
        auto found = staticRenderPackets_.find(d.persistentId);
        if (found != staticRenderPackets_.end()) {
            StaticPacketEntry& packet = found->second;
            const bool sameSource = packet.geometryRevision == m->geometryRevision &&
                packet.materialRevision == m->materialRevision &&
                packet.vertexBuffer == m->vb.id && packet.indexBuffer == m->ib.id &&
                packet.selectedMeshes.size() == m->nodes.size() &&
                packet.hasNodeMaterialOverride == (d.nodeMaterial != nullptr) &&
                (!d.nodeMaterial || packet.nodeMaterialSnapshot == *d.nodeMaterial) &&
                equivalentStaticRenderPacketDraw(packet.draw, d) &&
                (sharedMaterials
                    ? packet.sharedMaterialSerial == sharedMaterials->serial
                    : (packet.sharedMaterialSerial == 0 &&
                       staticPacketMaterialStateMatches(
                           *m, mats, packet.materialsSnapshot, packet.materialHashes))) &&
                std::all_of(packet.items.begin(), packet.items.end(),
                    [m, &mats](const ModelItem& item) {
                        return item.model == m && item.prim &&
                            item.sourceNode >= 0 &&
                            size_t(item.sourceNode) < m->nodes.size() &&
                            item.materialIndex >= 0 &&
                            size_t(item.materialIndex) < mats.size();
                    });
            if (sameSource) {
                // Reuse a renderer-owned buffer instead of allocating on
                // each cache hit across thousands of static entities.
                auto& nodeStates = staticPacketNodeScratch_;
                nodeStates.resize(m->nodes.size());
                bool sameLods = true;
                const bool opaque = d.tint.w >= .99f && d.dissolve <= 0 &&
                    !transparentItem(d.flags) &&
                    std::none_of(mats.begin(), mats.end(), [](const Material& mat) {
                        return alphaBlended(mat.alpha) || mat.transparent;
                    });
                const float fadeWidth = opaque && !m->geometry &&
                    matQuality_ != MaterialQuality::Low ? modelLodFadeWidth_ : 0.0f;
                for (int n : m->order) {
                    const Node& node = m->nodes[size_t(n)];
                    if (node.mesh < 0) continue;
                    const MeshDef& mesh = m->meshes[size_t(node.mesh)];
                    const mat4 xf = cache ? cache->transforms[size_t(n)]
                                          : d.world * world[size_t(n)];
                    auto& st = nodeStates[size_t(n)];
                    st.inView = inView;
                    st.inShadow = inShadow;
                    if (modelCullingEnabled_) {
                        st.inView = inView && modelBoxVisible(viewProj_ * xf,
                                                              mesh.boundsMin, mesh.boundsMax);
                        st.inShadow = inShadow && sunCasterVisible(xf,
                                                                   mesh.boundsMin, mesh.boundsMax);
                    }
                    ModelLodBlend lod{node.mesh};
                    // Explicit variant/node-material selection disables normal
                    // CPU LOD selection in the baseline model draw path too.
                    if (modelLodEnabled_ && d.variant < 0 && !d.nodeMaterial &&
                        !mesh.lods.empty()) {
                        const float error = length(mesh.boundsMax - mesh.boundsMin);
                        const bool z01 = dev_->info().clipDepthZeroToOne;
                        const float cameraPixels = st.inView
                            ? geometryErrorPixels(viewProj_ * xf, mesh.boundsMin,
                                                  mesh.boundsMax, error,
                                                  sceneW_, sceneH_, z01) : 0.0f;
                        float pixels = cameraPixels;
                        if (st.inShadow)
                            pixels = std::max(pixels, geometryErrorPixels(
                                lightViewProj_ * xf, mesh.boundsMin, mesh.boundsMax,
                                error, shadowSize_, shadowSize_, z01));
                        if (!st.inView && !st.inShadow)
                            pixels = std::numeric_limits<float>::infinity();
                        lod = d.lodLevel >= 0 ? forcedModelLod(node.mesh, mesh.lods, d.lodLevel)
                                              : selectModelLod(node.mesh, mesh.lods, pixels, fadeWidth);
                    }
                    st.mesh = lod.mesh;
                    st.level = lod.level;
                    st.transitioning = lod.incoming >= 0;
                    if (st.transitioning ||
                        st.mesh != packet.selectedMeshes[size_t(n)]) {
                        sameLods = false;
                        break;
                    }
                }
                if (sameLods) {
                    packet.seen = staticRenderPacketEpoch_;
                    ++staticRenderPacketStats_.hits;
                    size_t itemIndex = 0;
                    for (int n : m->order) {
                        const Node& node = m->nodes[size_t(n)];
                        if (node.mesh < 0) continue;
                        const auto& st = nodeStates[size_t(n)];
                        ++modelStats_.nodes;
                        ++modelStats_.lodNodes[std::min<size_t>(st.level, 3)];
                        if (st.mesh != node.mesh) ++profile_.lodNodes;
                        if (!st.inView && !st.inShadow && modelCullingEnabled_)
                            ++modelStats_.culledNodes;
                        while (itemIndex < packet.items.size() &&
                               packet.items[itemIndex].sourceNode == n) {
                            ModelItem item = packet.items[itemIndex++];
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
                            item.markupEntity=d.markupEntity;
                            item.markupAuthoredToken=d.markupAuthoredToken;
#endif
                            // Index validation is completed before replay,
                            // so no individual source draw can disappear here.
                            item.mat = &mats[size_t(item.materialIndex)];
                            item.paletteMaterials = item.materialRole == 2 ? &mats : nullptr;
                            item.inView = item.shadowRole != 2 && st.inView;
                            item.inShadow = st.inShadow && item.castShadow;
                            const float3 center = item.world.transformPoint(
                                (item.prim->boundsMin + item.prim->boundsMax) * 0.5f);
                            item.depth = cam_.ortho
                                ? dot(center - camPos_, normalize(cam_.target - camPos_))
                                : length(center - camPos_);
                            modelItems_.push_back(std::move(item));
                        }
                    }
                    return;
                }
            }
        }
    } else if (staticRenderPacketsEnabled_) {
        ++staticRenderPacketStats_.declined;
    }
    if (packetEligible)
        packetSelectedMeshes.assign(m->nodes.size(), -1);
    // Opt-in per-draw LOD report (index: entries may reallocate in this call).
    size_t lodReportIndex = SIZE_MAX;
    if (modelLodReportEnabled_ && d.persistentId != 0) {
        for (size_t k = 0; k < modelLodReport_.size(); ++k)
            if (modelLodReport_[k].persistentId == d.persistentId) { lodReportIndex = k; break; }
        if (lodReportIndex == SIZE_MAX && modelLodReport_.size() < 4096) {
            lodReportIndex = modelLodReport_.size();
            modelLodReport_.push_back({});
            modelLodReport_.back().persistentId = d.persistentId;
        }
    }
    std::optional<float> drawFadeWidth;
    for (int n : m->order) {
        if(d.nodeMask&&!(*d.nodeMask)[size_t(n)])continue;
        const Node& node = m->nodes[size_t(n)];
        if (node.mesh < 0) continue;
        ++modelStats_.nodes;
        const MeshDef& baseMesh = m->meshes[size_t(node.mesh)];
        const bool rigid = !customVertexStream && node.skin < 0 && !baseMesh.deformable && !unboundedDisplacement;
        // Facial morphing is a deformation even without bones. Permit
        // explicitly authored morph-aware LODs for such models; the current
        // draw packet still has the only parent/child pose writer.
        const bool baseHasMorph=std::any_of(
            baseMesh.primitives.begin(),baseMesh.primitives.end(),
            [](const Primitive& p){return p.morphTargets>0;});
        // The Model's import-time expanded bounds cover every independent
        // channel at normalized weights in [0,1]. If an additive/authoring
        // Graph sends negative or >1 weights, stay at LOD0 rather than
        // choosing a coarse LOD with unbounded screen-size estimates.
        bool morphWeightsBounded=true;
        bool morphMappingsReady=true;
        if(baseHasMorph) {
            int maxChannels=0;
            for(const auto& p:baseMesh.primitives)
                maxChannels=std::max(maxChannels,p.morphTargets);
            if(maxChannels>kMaxMorphTargets) {
                // Native Models may bypass importer upload preflight.
                // Never read beyond NodePose::w for such invalid assets.
                morphWeightsBounded=false;
                morphMappingsReady=false;
            }else {
                const float* weights=usePose
                    ? (*d.pose)[size_t(n)].w:node.weights;
                for(int k=0;k<maxChannels;++k)
                    if(!std::isfinite(weights[k]) ||
                       weights[k]<0.f || weights[k]>1.f) {
                        morphWeightsBounded=false;break;
                    }
            }
            // Native hosts may author ModelLod directly. If their morph
            // remap is absent/incomplete, fall back to LOD0 instead of
            // displaying a bind-face or mismatched expression on LOD1.
            for(const auto& lod:baseMesh.lods) {
                if(lod.mesh<0 || size_t(lod.mesh)>=m->meshes.size()) {
                    morphMappingsReady=false;break;
                }
                int targetCount=0;
                for(const auto& p:m->meshes[size_t(lod.mesh)].primitives)
                    targetCount=std::max(targetCount,p.morphTargets);
                if(targetCount<=0 ||
                   lod.morphSourceForTarget.size()<size_t(targetCount)) {
                    morphMappingsReady=false;break;
                }
                for(int k=0;k<targetCount;++k) {
                    const int src=lod.morphSourceForTarget[size_t(k)];
                    if(src<0 || src>=maxChannels) {
                        morphMappingsReady=false;break;
                    }
                }
                if(!morphMappingsReady)break;
            }
        }
        const bool morphLod=node.skin<0 && !unboundedDisplacement &&
                            baseHasMorph && morphWeightsBounded &&
                            morphMappingsReady;
        const mat4 nodeWorld = cache ? cache->transforms[size_t(n)] : d.world * world[size_t(n)];
        int bspCluster = -1;
        if (m->bspVisibility && node.mesh == 0 && modelCullingEnabled_ && !cam_.ortho &&
            !unboundedDisplacement && !customVertexStream && !d.baked) {
            const float3 localEye = nodeWorld.inverse().transformPoint(camPos_);
            if (length(nodeWorld.transformPoint(localEye) - camPos_) < 0.01f)
                bspCluster = m->bspVisibility->cameraCluster(localEye);
        }
        bool nodeView = inView, nodeShadow = inShadow;
        if (rigid && modelCullingEnabled_ && !certifiedVsmAnimation) {
            nodeView = inView && modelBoxVisible(viewProj_ * nodeWorld, baseMesh.boundsMin-margin, baseMesh.boundsMax+margin);
            nodeShadow = inShadow && sunCasterVisible(nodeWorld, baseMesh.boundsMin-margin, baseMesh.boundsMax+margin);
            if (!nodeView && !nodeShadow) ++modelStats_.culledNodes; // retained for later mirror/spot frusta
        }
        int meshIndex = node.mesh; size_t level = 0;
        ModelLodBlend lodBlend{node.mesh};
        float gpuShadowFloor=0;
        // Palette poses provide conservative current skin bounds. Baked-only draws keep
        // LOD0 until they supply pose bounds; bind bounds can underestimate a bent limb.
        const bool skinLod = node.skin >= 0 && !unboundedDisplacement && usePose &&
            !canBake && d.nodeWorld && d.nodeWorld->size() == m->nodes.size() &&
            (!baseHasMorph || (morphWeightsBounded && morphMappingsReady));
        const bool lodEligible = !customVertexStream && !certifiedVsmAnimation && (rigid || skinLod || morphLod) &&
                                 !baseMesh.lods.empty() &&
                                 d.variant < 0 && !d.nodeMaterial;
        // CPU-owned rigid scenery only. GPU-authored packets retain their own
        // mesh/primitive identities and never borrow a second shadow LOD.
        const bool independentLod=!techniques&&m->batching.independentShadowLod&&rigid&&lodEligible&&!m->geometry&&
            !d.gpuIndexed.valid()&&d.gpuIndexedPrimitives.empty()&&d.gpuShadowPrimitives.empty();
        int shadowLodMesh=node.mesh;
        if(hostRigidLod){
            lodBlend=forcedModelLod(node.mesh,baseMesh.lods,d.lodLevel);
            meshIndex=lodBlend.mesh;level=lodBlend.level;shadowLodMesh=meshIndex;
            if(meshIndex!=node.mesh)++profile_.lodNodes;
        }else if (!d.hostSelectedRigidLod && modelLodEnabled_ && lodEligible) {
            mat4 lodWorld = nodeWorld;
            // Detail is chosen by the projected size of the geometry itself.
            // The vertex-offset margin (wind, up to 10 m) only widens the
            // culling box: on a 2 m branch it would pin every node at LOD0.
            float3 lodMin = baseMesh.boundsMin, lodMax = baseMesh.boundsMax;
            if (skinLod) {
                lodMin = {1e30f, 1e30f, 1e30f}; lodMax = {-1e30f, -1e30f, -1e30f};
                const Skin& skin = m->skins[size_t(node.skin)];
                for (const auto& prim : baseMesh.primitives) for (uint16_t joint : prim.jointPalette) {
                    if (size_t(joint) >= skin.joints.size()) continue;
                    const mat4 bone = world[size_t(skin.joints[joint])] * skin.inverseBind[joint];
                    for (int corner = 0; corner < 8; ++corner) {
                        const float3 v = bone.transformPoint({corner & 1 ? prim.boundsMax.x : prim.boundsMin.x, corner & 2 ? prim.boundsMax.y : prim.boundsMin.y, corner & 4 ? prim.boundsMax.z : prim.boundsMin.z});
                        lodMin = {std::min(lodMin.x, v.x), std::min(lodMin.y, v.y), std::min(lodMin.z, v.z)};
                        lodMax = {std::max(lodMax.x, v.x), std::max(lodMax.y, v.y), std::max(lodMax.z, v.z)};
                    }
                }
                lodWorld = d.world;
            }
            const float error = length(lodMax - lodMin);
            const bool zeroToOne = dev_->info().clipDepthZeroToOne;
            const float cameraPixels = nodeView
                ? geometryErrorPixels(viewProj_ * lodWorld, lodMin, lodMax, error,
                                       sceneW_, sceneH_, zeroToOne) * modelLodScale_ : 0.0f;
            float pixels = cameraPixels;
            const float shadowPixels=nodeShadow?geometryErrorPixels(lightViewProj_*lodWorld,lodMin,lodMax,error,shadowSize_,shadowSize_,zeroToOne)*modelLodScale_*shadowLodScale_:0.f;
            // Opt-in size cull (".batching.json" cullPixels), measured in
            // real projected pixels, independent of the LOD scale.
            // Nodes outside both frusta keep the old path (later mirror passes).
            if(m->batching.cullPixels>0.f && d.lodLevel<0 && rigid && (nodeView || nodeShadow)) {
                const float cull=m->batching.cullPixels*modelLodScale_;
                if(nodeView && cameraPixels<cull) nodeView=false;
                if(nodeShadow && shadowPixels<cull*shadowLodScale_) nodeShadow=false;
                if(!nodeView && !nodeShadow) { ++modelStats_.culledNodes; continue; }
            }
            if(d.lodLevel>=0)shadowLodMesh=forcedModelLod(node.mesh,baseMesh.lods,d.lodLevel).mesh;
            else if(independentLod)shadowLodMesh=selectModelLod(node.mesh,baseMesh.lods,shadowPixels,0.f).mesh;
            else if(nodeShadow) {
                pixels=std::max(pixels,shadowPixels);
                gpuShadowFloor=shadowPixels;
            }
            if (!nodeView && !nodeShadow) {
                // Later mirror/spot frusta: no frustum here, so estimate the
                // size from the distance to the camera instead of forcing
                // LOD0 (a planar reflection sees the same distances).
                const mat4 clip = viewProj_ * lodWorld;
                const float3 centre = (lodMin + lodMax) * .5f;
                const float4 cc = clip * float4{centre.x, centre.y, centre.z, 1};
                const float focal = length(float3{clip.at(1,0), clip.at(1,1), clip.at(1,2)});
                const float dist = std::max(std::fabs(cc.w), error);
                pixels = std::isfinite(cc.w) && std::isfinite(focal)
                    ? .5f * float(sceneH_) * error * focal / dist * modelLodScale_
                    : std::numeric_limits<float>::infinity();
            }
            if (!drawFadeWidth) {
                const bool canFade = !m->geometry && matQuality_ != MaterialQuality::Low &&
                    d.tint.w >= .99f && d.dissolve <= 0 && !transparentItem(d.flags) &&
                    std::none_of(mats.begin(), mats.end(), [](const Material& mat) {
                        return alphaBlended(mat.alpha) || mat.transparent;
                    });
                drawFadeWidth = canFade ? modelLodFadeWidth_ : 0.f;
            }
            const float fadeWidth = *drawFadeWidth;
            if (independentLod && d.lodLevel < 0 && rigidHeroTriangleBudget_ && rigidHeroRadius_ > 0) {
                // Distance to the transformed section bounds. An elongated section
                // can come close at either end while its centre is still distant.
                const float3 half = (lodMax - lodMin) * .5f;
                const float3 offset = camPos_ - nodeWorld.transformPoint((lodMin + lodMax) * .5f);
                const auto axisGap = [&](int row, float delta) {
                    const float extent = std::fabs(nodeWorld.at(row,0))*half.x +
                        std::fabs(nodeWorld.at(row,1))*half.y + std::fabs(nodeWorld.at(row,2))*half.z;
                    return std::max(0.f, std::fabs(delta) - extent);
                };
                const float distance = length(float3{axisGap(0,offset.x),axisGap(1,offset.y),axisGap(2,offset.z)});
                if (distance > 0)
                    pixels = std::min(pixels,baseMesh.lods.front().maxPixels * rigidHeroRadius_ / distance);
            }
            lodBlend=d.lodLevel>=0?forcedModelLod(node.mesh,baseMesh.lods,d.lodLevel)
                                   :selectModelLod(node.mesh,baseMesh.lods,pixels,fadeWidth);
            if (independentLod && d.lodLevel < 0 && rigidHeroTriangleBudget_ != 0) {
                if (shadowLodMesh == node.mesh) shadowLodMesh = baseMesh.lods.front().mesh;
                if (lodBlend.mesh == node.mesh) {
                    uint64_t triangles = 0;
                    for (const auto& primitive : baseMesh.primitives) triangles += primitive.indexCount / 3;
                    const uint64_t spent = modelStats_.rigidHeroTriangles;
                    if (nodeView && spent <= rigidHeroTriangleBudget_ && triangles <= rigidHeroTriangleBudget_ - spent) {
                        modelStats_.rigidHeroTriangles += triangles;
                    } else {
                        lodBlend = forcedModelLod(node.mesh, baseMesh.lods, 1);
                        if (nodeView) ++modelStats_.rigidHeroDenials;
                    }
                }
            }
            meshIndex=lodBlend.mesh;level=lodBlend.level;
            // This extra camera-only LOD selection is a diagnostic, not
            // part of rendering. Avoid doing it on every frame when the
            // LOD inspector is closed, especially in dense cities.
            if (lodDiagnosticsEnabled_ && nodeView && nodeShadow && pixels > cameraPixels &&
                selectModelLod(node.mesh, baseMesh.lods, cameraPixels, fadeWidth).level > level) {
                ++modelStats_.cameraShadowLimitedLod;
                if (lodDebugTarget_ && d.persistentId == lodDebugTarget_)
                    ++lodDebugSample_.shadowLimited;
            }
            if(lodBlend.incoming>=0)++profile_.lodTransitionNodes;
            if (meshIndex != node.mesh) ++profile_.lodNodes;
        }
        if (packetEligible) {
            packetSelectedMeshes[size_t(n)] = meshIndex;
            packetHasFade |= lodBlend.incoming >= 0;
        }
        ++modelStats_.lodNodes[std::min<size_t>(level, 3)];
        if (lodReportIndex != SIZE_MAX && nodeView) {
            auto& entry = modelLodReport_[lodReportIndex];
            ++entry.visibleNodes;
            ++entry.levels[std::min<size_t>(level, 3)];
            if (lodBlend.incoming >= 0) ++entry.transitions;
            if (!baseMesh.lods.empty()) ++entry.withChain;
            entry.maxChainLevels = std::max(entry.maxChainLevels, uint32_t(baseMesh.lods.size()));
        }
        if (lodDiagnosticsEnabled_ && nodeView) {
            ++modelStats_.cameraLodNodes[std::min<size_t>(level, 3)];
            if (baseMesh.lods.empty()) ++modelStats_.cameraNoLodChains;
            else {
                ++modelStats_.cameraLodChains;
                if (!lodEligible) ++modelStats_.cameraLodBlocked;
            }
            // Editor only: the selected map entity provides a stable ID from
            // SceneObject::persistentKey, so we can inspect its actual LOD
            // without storing per-entity traces or changing draw grouping.
            if (lodDebugTarget_ && d.persistentId == lodDebugTarget_) {
                lodDebugSample_.matched = true;
                ++lodDebugSample_.visibleNodes;
                ++lodDebugSample_.levels[std::min<size_t>(level, 3)];
                if (baseMesh.lods.empty()) ++lodDebugSample_.withoutChain;
                else ++lodDebugSample_.withChain;
            }
        }
        // Shadow batch (mergeStaticPrimitives): one shadow draw covers the opaque parts of the mesh.
        // Material copies are common in game views; only shadow-incompatible overrides disable batching.
        const int cameraParts=lodBlend.incoming>=0?2:1;
        // Both CPU fallback halves come from this node's same LOD chain.
        std::optional<bool> compatibleGpuChain;
        const size_t nodeStart=modelItems_.size();
        const bool separateShadow=!d.hostSelectedRigidLod&&independentLod&&modelLodEnabled_&&nodeShadow&&std::any_of(baseMesh.primitives.begin(),baseMesh.primitives.end(),[&](const Primitive& p){return p.material>=0&&size_t(p.material)<mats.size()&&mats[size_t(p.material)].castShadow;});
        for(int part=0;part<cameraParts+(separateShadow?1:0);++part) {
        const bool shadowOnly=part==cameraParts;
        meshIndex=shadowOnly?shadowLodMesh:(part?lodBlend.incoming:lodBlend.mesh);
        const MeshDef& drawMesh = m->meshes[size_t(meshIndex)];
        // The authored LOD edge owns the mapping. A visual LOD can have
        // fewer/reordered expression channels than the original source mesh.
        // Never use target slot indices to read source NodePose weights.
        const ModelLod* morphMapping=nullptr;
        if(meshIndex!=node.mesh)
            for(const auto& lod:baseMesh.lods)
                if(lod.mesh==meshIndex) {morphMapping=&lod;break;}
        // A GPU-indexed source has separate GPU command packets for each
        // original primitive. Never replace those originals with the CPU
        // shadow/material batch proxy: one ModelItem must own one material.
        // If Vulkan indirect is rejected later, original items still draw
        // through the exact conventional material/instance code path.
        const bool gpuPacketSource = d.gpuIndexed.valid() ||
                                     !d.gpuIndexedPrimitives.empty() ||
                                     !d.gpuShadowPrimitives.empty();
        const bool shadowBatch = !techniques && !customVertexStream && !certifiedVsmWind && d.primitiveMaterialFilter < 0 && !d.materialMask &&
                                 !gpuPacketSource && !m->geometry &&
                                 !d.nodeMaterial && d.variant < 0 &&
                                 shadowBatchCompatible(drawMesh,mats);
        std::vector<const MaterialBatch*> colourBatches;
        if (bspCluster < 0 && !techniques && !customVertexStream && !certifiedVsmWind && !shadowOnly && d.primitiveMaterialFilter < 0 && !d.materialMask && !gpuPacketSource &&
            !m->geometry && !d.nodeMaterial &&
            d.variant < 0 && d.tint.w >= .99f && !transparentItem(d.flags))
            for (const auto& batch : drawMesh.materialBatches)
                if (materialBatchCompatible(drawMesh, batch, mats)) colourBatches.push_back(&batch);
        const double techniqueDistance = techniques
            ? length(nodeWorld.transformPoint((baseMesh.boundsMin + baseMesh.boundsMax) * 0.5f) - camPos_)
            : 0.0;
        // All primitives in this selected mesh share its flattened base index.
        size_t primitiveBase = cache ? cache->primitiveOffsets[size_t(meshIndex)] : 0;
        if (!cache)
            for (int mesh = 0; mesh < meshIndex; ++mesh)
                primitiveBase += m->meshes[size_t(mesh)].primitives.size();
        // A validated rigid pair shares all instance and material state.
        // Preserve both full CPU fallback items, including mesh provenance
        // and independent depth, without preparing identical bindings twice.
        if (part==1 && !shadowOnly && !shadowBatch && !bakedActive() && !m->bspVisibility &&
            modelItems_.size()==nodeStart+1 && modelItems_.back().gpuLodPart==1 &&
            !modelItems_.back().particleSide && modelItems_.back().gi==0) {
            modelItems_.push_back(modelItems_.back());
            auto& far=modelItems_.back();
            const auto& p=drawMesh.primitives.front();
            far.prim=&p;
            far.meshIndex=uint32_t(meshIndex);
            far.geometryPrimitive=primitiveBase;
            far.firstIndex=p.firstIndex;far.indexCount=p.indexCount;
            far.lodInvert=false;far.gpuLodPart=2;far.lodTintLevel=float(level+1);
            const float3 wc=far.world.transformPoint((p.boundsMin+p.boundsMax)*.5f);
            far.depth=cam_.ortho ? dot(wc-camPos_,normalize(cam_.target-camPos_)) : length(wc-camPos_);
            if (lodReportIndex!=SIZE_MAX && far.inView)
                modelLodReport_[lodReportIndex].cameraTriangles+=p.indexCount/3;
            continue;
        }
        auto addItem = [&](const Primitive& p, uint8_t shadowRole, uint8_t materialRole = 0,
                           uint32_t originalPrimitive=UINT32_MAX) {
            if(shadowOnly) {
                if(shadowRole==1)return; // covered by the opaque shadow batch
                shadowRole=2; // excludes shadow detail from reflections/auxiliary colour
            }
            if (p.indexCount == 0 ||
                (d.primitiveMaterialFilter >= 0 &&
                 p.material != d.primitiveMaterialFilter)) return;
            if (d.materialMask && (p.material < 0 || size_t(p.material) >= d.materialMask->size() ||
                                   !(*d.materialMask)[size_t(p.material)])) return;
            int mi = techniques ? m->materialTechniques.select(p.material, techniqueDistance, techniqueCaps, materialScheme_) : p.material;
            if (d.variant >= 0 && d.variant < int(p.variantMaterial.size()) && p.variantMaterial[size_t(d.variant)] >= 0) mi = p.variantMaterial[size_t(d.variant)];
            if (d.nodeMaterial && size_t(n) < d.nodeMaterial->size() && (*d.nodeMaterial)[size_t(n)] >= 0 && &mats == d.materials) mi = (*d.nodeMaterial)[size_t(n)];
            ModelItem it;
            it.sourceNode = n;
            it.nodeIndex=uint32_t(n);
            it.meshIndex=uint32_t(meshIndex);
            it.drawInvocation=drawInvocation;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
            it.markupEntity=d.markupEntity;
            it.markupAuthoredToken=d.markupAuthoredToken;
#endif
            it.primitiveIndex=originalPrimitive;
            it.vertexOverrideCount=customVertexStream?
                d.vertexOverrideCount:0;
            it.displacedVertexSource=displaced;
            it.geometry = d.geometry;
            // Copy GPU packets BY VALUE into the renderer's immutable
            // ModelItem list. Mesh/material identities come from original
            // primitives, not from the atomic GPU output order. CPU batch
            // proxies and alternate authored LODs never borrow a packet.
            if(!techniques && shadowRole!=2 && materialRole==0 && part==0) {
                if(!d.gpuIndexedPrimitives.empty()) {
                    const uint32_t primitiveId=uint32_t(
                        &p-drawMesh.primitives.data());
                    for(const auto& packet:d.gpuIndexedPrimitives) {
                        if(packet.sourceMesh==uint32_t(meshIndex) &&
                           packet.sourcePrimitive==primitiveId &&
                           packet.sourceFirstIndex==p.firstIndex &&
                           packet.sourceIndexCount==p.indexCount &&
                           packet.expectedMaterial==uint32_t(p.material)){
                            it.gpuIndexed=packet;
                            break;
                        }
                    }
                }else{
                    it.gpuIndexed=d.gpuIndexed;
                }
                if(!d.gpuShadowPrimitives.empty()){
                    const uint32_t primitiveId=uint32_t(
                        &p-drawMesh.primitives.data());
                    for(const auto& packet:d.gpuShadowPrimitives) {
                        if(packet.sourceMesh==uint32_t(meshIndex) &&
                           packet.sourcePrimitive==primitiveId &&
                           packet.sourceFirstIndex==p.firstIndex &&
                           packet.sourceIndexCount==p.indexCount &&
                           packet.expectedMaterial==uint32_t(p.material)){
                            it.gpuShadowIndexed=packet;
                            break;
                        }
                    }
                }
            }
            if(!shadowOnly&&lodBlend.incoming>=0){it.lodThreshold=lodBlend.progress;it.lodInvert=(part==0);}
            it.lodTintLevel=d.debugLodLevel>=0.f?d.debugLodLevel:baseMesh.lods.empty()?-1.f:
                float(level+(part==1&&!shadowOnly&&lodBlend.incoming>=0?1u:0u));
            it.firstIndex = p.firstIndex; it.indexCount = p.indexCount;
            // Restrict GPU LOD to a single compatible rigid primitive in each
            // level of the authored chain. The non-instanced Metal/Vulkan indirect route
            // can carry the GPU dither mask in baseInstance. ICB owns that
            // field for its instance table and keeps the CPU fade fallback.
            static const bool directLod = [] {
                auto on=[](const char* key) { const char* v=std::getenv(key); return v && std::strcmp(v,"1")==0; };
                return !on("AIVERSE_GPU_ENCODED_ICB") &&
                       !on("AIVERSE_GPU_ICB_ADAPTIVE") && !on("AIVERSE_BATCH_AUTO");
            }();
            const float gpuWidth = gpuLod && directLod &&
                !techniques && !gpuPacketSource && !d.materialMask && d.primitiveMaterialFilter<0 &&
                bspCluster<0 && !unboundedDisplacement && d.debugLodLevel<0 ?
                drawFadeWidth.value_or(0.f) : 0.f;
            if (gpuLod && !d.hostSelectedRigidLod && !separateShadow && modelLodEnabled_ && rigid && !m->geometry &&
                (lodBlend.incoming < 0 || gpuWidth>0) && d.lodLevel<0 && lodEligible &&
                !(independentLod && rigidHeroTriangleBudget_) && d.variant < 0 && !d.nodeMaterial &&
                !shadowBatch && materialRole == 0 && shadowRole == 0 &&
                (directLod || baseMesh.lods.size()==1) && baseMesh.primitives.size()==1 &&
                baseMesh.materialBatches.empty()) {
                const auto& nearPrim=baseMesh.primitives.front();
                // All alternatives share one material, a pooled vertex base
                // and a conservative bound for both Hi-Z classifications.
                auto compatible=[&](const Primitive& prim) {
                    const auto& lo=prim.boundsMin; const auto& hi=prim.boundsMax;
                    const uint64_t end=uint64_t(prim.firstIndex)+prim.indexCount;
                    return prim.material==nearPrim.material && prim.indexCount &&
                           end+m->gpuFirstIndex<=UINT32_MAX &&
                           (!m->gpuPoolIndexBytes || end<=m->gpuPoolIndexBytes/sizeof(uint32_t)) &&
                           !prim.morphTargets && prim.jointPalette.empty() &&
                           lo.x>=baseMesh.boundsMin.x && lo.y>=baseMesh.boundsMin.y && lo.z>=baseMesh.boundsMin.z &&
                           hi.x<=baseMesh.boundsMax.x && hi.y<=baseMesh.boundsMax.y && hi.z<=baseMesh.boundsMax.z &&
                           lo.x<=hi.x && lo.y<=hi.y && lo.z<=hi.z;
                };
                if (!compatibleGpuChain.has_value()) {
                    bool valid=compatible(nearPrim);
                    float previous=std::numeric_limits<float>::infinity();
                    for (const auto& lod:baseMesh.lods) {
                        if (lod.mesh<0 || size_t(lod.mesh)>=m->meshes.size() ||
                            !(lod.maxPixels>0 && lod.maxPixels<previous)) { valid=false; break; }
                        const auto& mesh=m->meshes[size_t(lod.mesh)];
                        if (mesh.deformable || mesh.primitives.size()!=1 ||
                            !mesh.materialBatches.empty() || !compatible(mesh.primitives.front())) {
                            valid=false;
                            break;
                        }
                        previous=lod.maxPixels;
                    }
                    compatibleGpuChain=valid;
                }
                if (*compatibleGpuChain && &p==&drawMesh.primitives.front()) {
                    it.gpuLodAvailable=true;
                    it.gpuLodBaseMesh=uint32_t(node.mesh);
                    it.gpuLodNear={nearPrim.indexCount,1u,nearPrim.firstIndex+m->gpuFirstIndex,
                                   int32_t(m->gpuBaseVertex),0};
                    it.gpuLodMaxPixels=baseMesh.lods.front().maxPixels;
                    it.gpuLodFadeWidth=gpuWidth;
                    it.gpuLodShadowPixels=gpuShadowFloor;
                    if (lodBlend.incoming>=0) it.gpuLodPart=uint8_t(part+1);
                    it.gpuLodError=length(baseMesh.boundsMax-baseMesh.boundsMin);
                    it.gpuLodBoundsMin=baseMesh.boundsMin;
                    it.gpuLodBoundsMax=baseMesh.boundsMax;
                }
            }
            it.geometryPrimitive = shadowRole == 2 || materialRole == 2 ? 0 : primitiveBase + originalPrimitive;
            const int materialIndex = std::clamp(mi, 0, int(mats.size()) - 1);
            it.model = m; it.prim = &p; it.materialIndex = materialIndex;
            it.mat = &mats[size_t(materialIndex)];
            it.vertexOverride = customVertexStream ? d.vertexOverride : gfx::BufferHandle{};
            it.tint = d.tint; it.team = d.team; it.flash = d.flash; it.flashColor = d.flashColor; it.flags = d.flags | (mats[size_t(std::clamp(mi, 0, int(mats.size()) - 1))].transparent ? uint32_t(kDrawTransparent) : 0u);
            it.dissolve = d.dissolve; it.teamGlow = d.teamGlow; it.outline = d.outline;
            it.rigid = rigid;
            it.sunVsmCertifiedVertexStream=certifiedVsmStream&&
                ((node.skin<0&&p.jointPalette.empty())||
                 (certifiedVsmAnimation&&node.skin>=0&&!p.jointPalette.empty()))&&
                meshIndex==node.mesh&&!displaced&&materialRole==0&&shadowRole==0;
            it.motionPersistentId = d.persistentId;
            // Deliberately disjoint from ordinary/static/RT identities. The
            // portable host does not opt into cached original draw packets.
            it.macroReceiverPersistentId = !d.persistentId&&!d.staticPacketRevision&&!d.staticCache?
                d.macroReceiverPersistentId:0;
            it.motionNodeIndex = n;
            it.castShadow = !(d.flags & kDrawNoCastShadow) && (d.tint.w >= 0.99f || (d.flags & kDrawKeepShadow)) && d.dissolve <= 0 && it.mat->castShadow && !alphaBlended(it.mat->alpha) && !transparentItem(it.flags);
            it.inView = nodeView && !shadowOnly &&
                (bspCluster < 0 || meshIndex != node.mesh ||
                 m->bspVisibility->visible(bspCluster, originalPrimitive));
            it.inShadow = nodeShadow && it.castShadow && (shadowOnly||!separateShadow);
            if (lodReportIndex != SIZE_MAX && it.inView && materialRole != 1 && shadowRole != 2)
                modelLodReport_[lodReportIndex].cameraTriangles += p.indexCount / 3;
            it.joints = -1; it.baked = false; it.anim = anim; it.morph = -1;
            const bool skinnedPrim = node.skin >= 0 && !p.jointPalette.empty();
            if (skinnedPrim && canBake && node.skin == m->baked.skin) {
                it.baked = true;
                it.world = d.world;
            } else if (skinnedPrim) {
                // joint matrices are in model space: the mesh node transform is ignored (glTF skinning rule)
                paletteMatrices(*m, m->skins[size_t(node.skin)], p, world, palette_);
                it.joints = int32_t(jointData_.size());
                jointData_.resize(jointData_.size() + kJointFloats, 0.0f);
                float* dst = jointData_.data() + it.joints;
                for (size_t j = 0; j < palette_.size() && j < size_t(kMaxPaletteJoints); ++j)
                    for (int r = 0; r < 3; ++r)
                        for (int col = 0; col < 4; ++col) dst[j * 12 + size_t(r) * 4 + size_t(col)] = palette_[j].at(r, col);
                it.world = d.world;
            } else {
                it.world = nodeWorld;
            }
            if (!customVertexStream && p.morphTargets > 0 &&
                p.morphTargets <= kMaxMorphTargets && m->morphTex.valid()) {
                const float* weights = usePose
                    ? (*d.pose)[size_t(n)].w : node.weights;
                const auto sourceChannelFor=[&](int target)->int {
                    if(!morphMapping)return target; // original LOD0 order
                    const auto& map=morphMapping->morphSourceForTarget;
                    return size_t(target)<map.size()?map[size_t(target)]:-1;
                };
                // Sparse palette indexes TARGET morph texture slots, while
                // values come from the exact mapped SOURCE NodePose channel.
                // Invalid/unmapped source indices or NaNs cannot enter GPU.
                bool valid=true;
                int active=0;
                for(int channel=0;channel<p.morphTargets;++channel) {
                    const int source=sourceChannelFor(channel);
                    if(source<0 || source>=kMaxMorphTargets ||
                       !std::isfinite(weights[source])) {
                        valid=false;break;
                    }
                    active+=weights[source]!=0.f;
                }
                if(valid && active>0) {
                    it.morph=int32_t(morphData_.size());
                    const size_t off=morphData_.size();
                    morphData_.resize(
                        off+2u*size_t(kMaxMorphTargets)+1u,0.f);
                    int slot=0;
                    for(int channel=0;channel<p.morphTargets;++channel) {
                        const float value=weights[sourceChannelFor(channel)];
                        if(value==0.f)continue;
                        morphData_[off+size_t(slot)]=value;
                        morphData_[off+size_t(kMaxMorphTargets)+size_t(slot)]=
                            float(channel);
                        ++slot;
                    }
                    morphData_[off+2u*size_t(kMaxMorphTargets)]=float(slot);
                }
            }
            it.sunVsmCertifiedShaderPose=certifiedVsmAnimation&&!certifiedVsmWind&&
                (!customVertexStream||(it.sunVsmCertifiedVertexStream&&it.joints>=0&&!it.baked&&it.morph<0))&&
                (it.joints>=0||it.baked||p.morphTargets>0)&&meshIndex==node.mesh&&
                !displaced&&materialRole==0&&shadowRole==0;
            float3 wc = it.world.transformPoint((p.boundsMin + p.boundsMax) * 0.5f);
            // sort distance: ortho cameras along the view direction (Unity's TransparencySortMode.Default), else from the eye
            it.depth = cam_.ortho ? dot(wc - camPos_, normalize(cam_.target - camPos_)) : length(wc - camPos_);
            bakedItem(it, d, n);
            // Main branch ShaderGraph vertex params reuse Inst.anim only
            // when not overwritten by baked clips, morphs or lightmaps.
            if(d.useVertexParameters && it.joints<0 && !it.baked &&
               it.morph<0 && it.gi!=1 && it.mat->shaderGraph)
                it.anim=d.vertexParameters;
            const int certifiedWindMesh=hostRigidLod?hostRigidLodMesh(*m,node,d.lodLevel):node.mesh;
            it.sunVsmCertifiedWind=certifiedVsmWind&&
                (it.mat->shaderGraph==wind::windRigGraph()||
                 (certifiedVsmImpostor&&(!it.mat->shaderGraph||it.mat->shaderGraph==terraweave::canopyWindGraph())))&&
                it.joints<0&&!it.baked&&it.morph<0&&!it.gi&&!customVertexStream&&
                meshIndex==certifiedWindMesh&&materialRole==0&&shadowRole==0;
            it.shadowRole = shadowRole;
            it.materialRole = materialRole;
            if (materialRole == 2) it.paletteMaterials = &mats;
            if (shadowRole == 2) it.inView = false;   // the batch exists only for shadow passes
            const auto& mix=it.mat->macroParticleMix;
            if(mix.material>=0&&size_t(mix.material)<mats.size()&&mix.cellMetres>=1e-6f&&mix.cellMetres<=100.f&&
               mix.fraction>0.f&&mix.fraction<=1.f&&it.mat->shading==ShadingModel::Pbr&&
               mix.material!=materialIndex&&materialRole==0&&shadowRole!=2&&it.tint.w>=.99f&&
               !transparentItem(it.flags)&&it.mat->alpha==AlphaMode::Opaque){
                const auto& secondary=mats[size_t(mix.material)];
                if(secondary.alpha==AlphaMode::Opaque&&secondary.shading==ShadingModel::Pbr){
                    if(!mix.vertexAlpha&&mix.fraction>=1.f){
                        it.mat=&secondary;it.materialIndex=mix.material;
                    }else{
                        it.particleParams={it.mat->macro.tileMetresU/mix.cellMetres,it.mat->macro.tileMetresV/mix.cellMetres,
                            mix.vertexAlpha?-(1.f+mix.fraction):mix.fraction,std::bit_cast<float>(mix.seed)};
                        it.particleTraceEligible=it.gi==0&&it.morph<0&&!it.mat->shaderGraph&&!secondary.shaderGraph&&
                            dev_->maxFragmentTextureSlots()>=16;
                        it.particleSide=1;
                        modelItems_.push_back(it);
                        it.particleSide=2;it.mat=&secondary;it.materialIndex=mix.material;
                        it.inShadow=false;it.castShadow=false;
                    }
                }
            }
            modelItems_.push_back(it);
        };
        for (size_t i = 0; i < drawMesh.primitives.size(); ++i) {
            const auto& p = drawMesh.primitives[i];
            bool covered = false;
            for (const auto* batch : colourBatches)
                covered |= std::find(batch->parts.begin(), batch->parts.end(), i) != batch->parts.end();
            addItem(p, shadowBatch && p.shadowBatched ? 1 : 0,
                    covered ? 1 : 0,uint32_t(i));
        }
        for (const auto* batch : colourBatches) addItem(batch->primitive, 0, 2);
        if (shadowBatch) addItem(drawMesh.shadowBatch, 2);
        }
    }
    if (packetEligible) {
        // Crossfade blends depend continuously on camera pixels, so never
        // replay a stored packet across a transition. Frame falls back to
        // ordinary drawModel even if the last stable LOD had a packet.
        constexpr size_t kMaxPacketItems = 128;
        constexpr size_t kMaxPacketBytes = 64u * 1024u * 1024u;
        const size_t count = modelItems_.size() - packetStart;
        const size_t newBytes = count * sizeof(ModelItem) +
            (sharedMaterials ? 0 : mats.size() * (sizeof(Material) + sizeof(uint64_t))) +
            packetSelectedMeshes.size() * sizeof(int) +
            (d.nodeMaterial ? d.nodeMaterial->size() * sizeof(int) : 0);
        auto old = staticRenderPackets_.find(d.persistentId);
        const size_t replacedBytes = old == staticRenderPackets_.end()
            ? 0 : staticPacketBytes(old->second);
        if (!packetHasFade && count <= kMaxPacketItems &&
            newBytes <= kMaxPacketBytes &&
            newBytes <= kMaxPacketBytes - (staticRenderPacketBytes_ - replacedBytes)) {
            StaticPacketEntry& packet = staticRenderPackets_[d.persistentId];
            packet.draw = d;
            packet.draw.staticCache = nullptr;
            packet.draw.materials = nullptr; // don't retain caller-owned vector
            packet.draw.nodeMaterial = nullptr;
            packet.hasNodeMaterialOverride = d.nodeMaterial != nullptr;
            if (d.nodeMaterial)
                packet.nodeMaterialSnapshot = *d.nodeMaterial;
            else
                packet.nodeMaterialSnapshot.clear();
            packet.geometryRevision = m->geometryRevision;
            packet.materialRevision = m->materialRevision;
            packet.sharedMaterialSerial = sharedMaterials ? sharedMaterials->serial : 0;
            packet.vertexBuffer = m->vb.id;
            packet.indexBuffer = m->ib.id;
            packet.seen = staticRenderPacketEpoch_;
            packet.items.assign(modelItems_.begin() + packetStart, modelItems_.end());
            packet.selectedMeshes = std::move(packetSelectedMeshes);
            if (sharedMaterials) {
                // Fingerprints are shared across all objects with this owner.
                // Free prior unversioned snapshot allocations on migration;
                // clear() alone would retain capacity outside the 64 MiB cap.
                std::vector<uint64_t>().swap(packet.materialHashes);
                std::vector<Material>().swap(packet.materialsSnapshot);
            } else {
                packet.materialHashes = staticPacketMaterialHashes(*m, mats);
                packet.materialsSnapshot = mats;
            }
            staticRenderPacketBytes_ = staticRenderPacketBytes_ - replacedBytes +
                                       staticPacketBytes(packet);
            ++staticRenderPacketStats_.rebuilds;
        } else {
            ++staticRenderPacketStats_.declined;
            if (old != staticRenderPackets_.end()) {
                staticRenderPacketBytes_ -= replacedBytes;
                staticRenderPackets_.erase(old);
            }
        }
    }
}

} // namespace aiverse::render
