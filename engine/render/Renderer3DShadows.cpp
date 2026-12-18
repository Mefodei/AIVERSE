#include "Renderer3D.h"
#include "Renderer3DDrawUniforms.h"
#include "SunShadowReceiverFeedback.h"
#include "VirtualShadowLocalFeedback.h"
#include "SunShadowCasterPages.h"
#include "VirtualShadowLocalCasterPages.h"
#include "VirtualShadowLightRegistry.h"
#include "VirtualShadowSurfaceShaders.h"
#include "LumaWeaveShadowGpuPacket.h"
#include "SunShadowTerrainShaders.h"
#include "SunShadowSamplingShaders.h"
#include "Shaders.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::render {

using renderer3d_detail::DrawUniforms;

namespace {
struct FrameUniforms {
    float viewProj[16];
    float lightViewProj[16];
    float invViewProj[16];
    float sunDir[4], sunColor[4], skyColor[4], groundColor[4], fog[4], camPos[4], shadow[4], quality[4];
    float trace0[4], trace1[4], trace2[4], trace3[4];   // Shaders.h: traced terrain shadows + SSR
    float sunFarViewProj[16], sunFar[4];   // Shaders.h: far sun cascade (setSunShadowCascade)
    // Read only by model shaders built with AIVERSE_REFLECTION_PROBES (ReflectionProbeShaders.h).
    float reflectionProbe[reflection_probe::kUniformVec4 * 4];
};
struct SunVsmExtendedFrameUniforms {
    FrameUniforms base;
    SunVsmSamplingUniforms vsm;
};
static_assert(reflection_probe::kUniformVec4==25);
static_assert(offsetof(SunVsmExtendedFrameUniforms,vsm)==sizeof(FrameUniforms));
static_assert(sizeof(SunVsmExtendedFrameUniforms)<=4096);
void put3(float* d, float3 v, float w) { d[0] = v.x; d[1] = v.y; d[2] = v.z; d[3] = w; }
} // namespace

void Renderer3D::computeShadowMatrix(const Camera& cam, float aspect) {
    // Fit an orthographic light frustum around the part of the ground the camera sees.
    float3 pts[8];
    int n = 0;
    const float w = 1000.0f, h = w / aspect;
    const float sx[4] = {0, w, 0, w}, sy[4] = {0, 0, h, h};
    for (int i = 0; i < 4; ++i) {
        float3 g;
        if (!cam.screenToGround(sx[i], sy[i], w, h, g) || length(g - cam.target) > cam.distance * 3.0f) {
            float3 o, d;
            cam.screenRay(sx[i], sy[i], w, h, o, d);
            float3 flatD = normalize(float3{d.x, 0, d.z});
            g = cam.target + flatD * (cam.distance * 1.6f);
        }
        pts[n++] = g;
        pts[n++] = g + float3{0, 5.0f, 0}; // tall objects
    }
    if (hasShadowBounds_) {
        n=0;
        for(int z=0;z<2;++z)for(int y=0;y<2;++y)for(int x=0;x<2;++x)
            pts[n++]={x?shadowBoundsMax_.x:shadowBoundsMin_.x,y?shadowBoundsMax_.y:shadowBoundsMin_.y,z?shadowBoundsMax_.z:shadowBoundsMin_.z};
    }
    const float3 center=hasShadowBounds_?(shadowBoundsMin_+shadowBoundsMax_)*.5f:cam.target;
    float3 L = normalize(lighting.sunDir);
    float3 up = std::fabs(L.y) > 0.99f ? float3{0, 0, 1} : float3{0, 1, 0};
    mat4 view = mat4::lookAt(center + L * 60.0f, center, up);
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f, minZ = 1e9f, maxZ = -1e9f;
    for (int i = 0; i < n; ++i) {
        float3 p = view.transformPoint(pts[i]);
        minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
        minZ = std::min(minZ, p.z); maxZ = std::max(maxZ, p.z);
    }
    // texel snapping keeps shadow edges stable while the camera pans
    float size = std::max(maxX - minX, maxY - minY) + shadowLateralPadding_;
    float texel = size / float(std::max(shadowSize_, 16));
    shadowTexelWorld_ = texel;
    shadowExtent_ = size;
    float cx = std::floor((minX + maxX) * 0.5f / texel) * texel, cy = std::floor((minY + maxY) * 0.5f / texel) * texel;
    mat4 proj = mat4::ortho(cx - size * 0.5f, cx + size * 0.5f, cy - size * 0.5f, cy + size * 0.5f,
                            -maxZ - shadowNearPadding_, -minZ + shadowFarPadding_, dev_->info().clipDepthZeroToOne);
    lightViewProj_ = proj * view;
}

bool Renderer3D::setSunShadowCascade(float farRadius, int size) {
    if (!std::isfinite(farRadius) || farRadius <= 0.0f) {
        farShadowRadius_ = 0.0f; farShadowActive_ = farRenderThisFrame_ = farSampleValid_ = false;
        if (dev_ && farShadowMap_.valid()) retireRenderTargets(farShadowMap_);
        farShadowMap_ = {};
        farShadowSize_ = 0;
        return true;
    }
    if (!dev_ || dev_->maxFragmentTextureSlots() <= kSunFarShadowSlot) return false;
    const auto backend = dev_->info().backend;
    if (backend != gfx::Backend::Metal && backend != gfx::Backend::Vulkan) return false;
    size = std::clamp(size, 512, 8192);
    if (!farShadowMap_.valid() || farShadowSize_ != size) {
        gfx::TextureDesc td;
        td.width = td.height = size;
        td.format = gfx::PixelFormat::Depth;
        td.renderTarget = true;
        td.compare = false;
        td.filter = gfx::Filter::Nearest;
        td.label = "sun shadow far cascade";
        auto replacement = dev_->createTexture(td);
        if (!replacement.valid()) return false;
        retireRenderTargets(farShadowMap_);
        farShadowMap_ = replacement;
        farShadowSize_ = size;
        farSampleValid_ = false;
    }
    if (std::min(farRadius, 20000.0f) != farShadowRadius_) farSampleValid_ = false;
    farShadowRadius_ = std::min(farRadius, 20000.0f);
    return true;
}

// The far cascade covers a square of 2 * radius around a point half a radius ahead of the eye
// (flattened view direction), so the map spends its texels where the camera looks.
void Renderer3D::computeFarShadowMatrix(const Camera& cam) {
    farShadowActive_ = farRenderThisFrame_ = false;
    if (quality_ == ShadowQuality::Off || quality_ == ShadowQuality::Low) {
        // Keep the allocation across governor transitions but refresh before sampling again.
        farSampleValid_ = false;
        return;
    }
    if (farShadowRadius_ <= 0.0f || !farShadowMap_.valid() || farShadowSize_ <= 0 || !dev_ ||
        cam.ortho) return;   // independent of setShadowBounds (the near map)
    const float R = farShadowRadius_;
    const float3 eye = cam.eye();
    float3 fwd = cam.target - eye;
    fwd.y = 0.0f;
    const float fl = length(fwd);
    fwd = fl > 1e-4f ? fwd * (1.0f / fl) : float3{0, 0, 1};
    const float3 center = eye + fwd * (R * 0.5f);
    const float halfH = std::max(R * 0.35f, 150.0f);
    const float3 L = normalize(lighting.sunDir);
    const float3 up = std::fabs(L.y) > 0.99f ? float3{0, 0, 1} : float3{0, 1, 0};
    const mat4 view = mat4::lookAt(center + L * 60.0f, center, up);
    float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f, minZ = 1e30f, maxZ = -1e30f;
    for (int i = 0; i < 8; ++i) {
        const float3 c = center + float3{(i & 1) ? R : -R, (i & 2) ? halfH : -halfH, (i & 4) ? R : -R};
        const float3 p = view.transformPoint(c);
        minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
        minZ = std::min(minZ, p.z); maxZ = std::max(maxZ, p.z);
    }
    const float size = std::max(maxX - minX, maxY - minY) + 2.0f;
    const float texel = size / float(farShadowSize_);
    const float cx = std::floor((minX + maxX) * 0.5f / texel) * texel, cy = std::floor((minY + maxY) * 0.5f / texel) * texel;
    const float zn = -maxZ - 600.0f, zf = -minZ + 10.0f;   // casters up to 600 m towards the sun
    const mat4 proj = mat4::ortho(cx - size * 0.5f, cx + size * 0.5f, cy - size * 0.5f, cy + size * 0.5f,
                                  zn, zf, dev_->info().clipDepthZeroToOne);
    farLightViewProj_ = proj * view;
    farShadowTexelWorld_ = texel;
    farShadowDepthRange_ = std::max(zf - zn, 1.0f);
    farShadowActive_ = true;
    farRenderThisFrame_ = !farSampleValid_ || dot(L, farSampleSunDir_) < 0.99999f ||
                          ++farFramesSince_ >= farRefreshFrames_;
}

bool Renderer3D::setSunVsmAudience(const SunVsmAudience& scope){
    if(!scope.unrestricted()||scope.layers!=visibilityMask_||sunVsmBorrowRequested_||sunVsmCasterRequested_||
       sunVsmFeedbackEpoch_||localVsmFeedbackEpoch_||modelDrawInvocation_||
       !modelItems_.empty()||!items_.empty()||modelSubmissionMainEncoded_)return false;
    sunVsmAudience_=scope;return true;
}

std::weak_ptr<const SunVsmPagePublication> Renderer3D::publishSunVsmForViews(uint64_t ownerPublication){
    if(!dev_||!sunVsmLightingStats_.admitted||sunVsmBorrowRequested_||sunVsmAudienceChanged_||
       !sunVsmCasterPages_||!sunVsmReceiverFeedback_||!dev_->gpuHealthy())return {};
    const auto& projection=sunVsmReceiverFeedback_->projection();
    if(projection.audience!=sunVsmAudience_||projection.worldEpoch!=sunVsmCasterEpoch_)return {};
    return sunVsmCasterPages_->publishForViews(*dev_,projection,ownerPublication);
}

bool Renderer3D::requestBorrowedSunVsmLighting(std::weak_ptr<const SunVsmPagePublication> source,
        const SunVsmAudience& audience,uint64_t ownerPublication,uint64_t worldEpoch){
    auto publication=source.lock();
    if(!dev_||!publication||!publication->readable(*dev_,audience,ownerPublication,worldEpoch)||
       !dev_->gpuHealthy()||!geometryMainView_||auxiliaryModelPass_||quality_!=ShadowQuality::High||
       sunVsmColourRequested_||sunVsmCasterRequested_||localVsmCasterRequested_||
       hwShadowCompare_||mobileGlslBackend(*dev_)||modelMultiDrawEnabled_||gpuAuthoredDrawEnabled_||
       dev_->maxUniformBytes()<sizeof(SunVsmExtendedFrameUniforms)||
       dev_->maxFragmentTextureSlots()<=(publication->binding.split()?kSunVsmDynamicTableSlot:kSunVsmPageTableSlot)||
       !vsmBackend(*dev_)||
       !setSunVsmAudience(audience))return false;
    sunVsmBorrowed_=std::move(source);sunVsmBorrowRequested_=true;
    sunVsmBorrowOwner_=ownerPublication;sunVsmBorrowEpoch_=worldEpoch;
    sunVsmSplitRequested_=publication->binding.split();
    sunVsmColourRequested_=true;sunVsmLightingStats_.requested=true;
    return true;
}

bool Renderer3D::requestCheckedBorrowedSunVsmLighting(std::weak_ptr<const SunVsmPagePublication> source,
        const SunVsmAudience& audience,uint64_t ownerPublication,uint64_t worldEpoch,uint64_t alphaEpoch){
    auto publication=source.lock();
    if(!dev_||!publication||!publication->cohort.valid()||!sunVsmCasterPages_||
       !sunVsmCasterPages_->sameFenceOwner(*dev_)||!sunVsmCasterPages_->ownsPublication(*publication)||modelLodEnabled_)return false;
    const bool fixedTerrain=publication->cohort.hasFixedTerrain();
    if(fixedTerrain&&!sunVsmFixedTerrainEye(cam_.eye()))return false;
    if(!requestBorrowedSunVsmLighting(source,audience,ownerPublication,worldEpoch))return false;
    sunVsmFixedTerrainBase_=fixedTerrain;
    sunVsmBorrowChecked_=true;sunVsmBorrowMatched_=false;
    sunVsmCasterEpoch_=worldEpoch;sunVsmAlphaEpoch_=alphaEpoch;
    // Reuse the reset write-side CPU roster, but never update/allocate atlas.
    sunVsmCasterCollecting_=true;return true;
}

std::shared_ptr<const SunVsmPagePublication> Renderer3D::currentBorrowedSunVsm()const{
    if(!sunVsmBorrowRequested_||(sunVsmBorrowChecked_&&!sunVsmBorrowMatched_)||!dev_||sunVsmAudienceChanged_||
       sunVsmAudience_.layers!=visibilityMask_||!dev_->gpuHealthy())return {};
    auto source=sunVsmBorrowed_.lock();
    if(!source||!source->readable(*dev_,sunVsmAudience_,sunVsmBorrowOwner_,sunVsmBorrowEpoch_)||
       !sunVsmFinitePoint(lighting.sunDir)||length(lighting.sunDir)<1e-6f||
       !std::isfinite(length(lighting.sunDir))||
       !sunVsmSamePoint(normalize(lighting.sunDir),source->projection.towardsSun))return {};
    return source;
}

bool Renderer3D::setSunVsmSecondaryDemand(const SunVsmSecondaryDemand& demand){
    if(!sunVsmCasterRequested_||!sunVsmCasterCollecting_||sunVsmBorrowRequested_||localVsmOnly_||
       sunVsmAudienceChanged_||!sunVsmAudience_.unrestricted()||!sunVsmAudience_.audience||
       modelDrawInvocation_||!modelItems_.empty()||!items_.empty()||!customShadow_.empty()||
       !customOpaque_.empty()||modelSubmissionMainEncoded_||!demand.bounded())return false;
    for(const auto& view:demand.views)if(view.sourceDevice!=dev_)return false;
    if(demand.views.empty()){sunVsmSecondaryDemand_.reset();return true;}
    try{sunVsmSecondaryDemand_=std::make_shared<const SunVsmSecondaryDemand>(demand);}
    catch(...){return false;}
    return true;
}

bool Renderer3D::requestSecondarySunVsmFeedback(std::shared_ptr<SunShadowReceiverFeedback> producer,
        const SunVsmAudience& audience,const SunVsmWorldBounds& bounds,uint64_t epoch){
    if(!dev_||!producer||!producer->ready()||!producer->belongsTo(*dev_)||
       producer==sunVsmReceiverFeedback_||!epoch||!bounds.valid()||!audience.audience||
       !audience.unrestricted()||audience.layers!=visibilityMask_||!geometryMainView_||
       auxiliaryModelPass_||sunVsmCasterRequested_||sunVsmFeedbackEpoch_||
       sunVsmSecondaryFeedback_||modelDrawInvocation_||!items_.empty()||!modelItems_.empty()||
       !customShadow_.empty()||!customOpaque_.empty()||modelSubmissionMainEncoded_)return false;
    sunVsmSecondaryFeedback_=std::move(producer);sunVsmSecondaryFeedbackBounds_={true,bounds.lo,bounds.hi};
    sunVsmSecondaryFeedbackAudience_=audience;sunVsmSecondaryFeedbackEpoch_=epoch;return true;
}

bool Renderer3D::setSunVsmSourceBounds(float3 lo,float3 hi){
    if(!SunVsmWorldBounds{lo,hi}.valid())return false;
    if(sunVsmCasterRequested_||sunVsmFeedbackEpoch_)
        return sunVsmCasterRequested_&&sunVsmCasterCollecting_&&sunVsmSourceBounds_.set&&
            !modelDrawInvocation_&&modelItems_.empty()&&items_.empty()&&
            customShadow_.empty()&&customOpaque_.empty()&&!modelSubmissionMainEncoded_&&
            sunVsmSamePoint(lo,sunVsmSourceBounds_.lo)&&sunVsmSamePoint(hi,sunVsmSourceBounds_.hi);
    sunVsmSourceBounds_={true,lo,hi};return true;
}

bool Renderer3D::requestSunVsmCasterPages(uint64_t epoch,uint64_t alphaEpoch,bool split,int pageJobs) {
    if(!epoch||!dev_||!dev_->supportsPersistentDepthAtlas()||
       sunVsmBorrowRequested_||!sunVsmAudience_.unrestricted()||sunVsmAudienceChanged_||sunVsmAudience_.layers!=visibilityMask_||
       !geometryMainView_||auxiliaryModelPass_||(!hasShadowBounds_&&!sunVsmSourceBounds_.set)||
       quality_!=ShadowQuality::High||modelDrawInvocation_||!modelItems_.empty()||
       !items_.empty()||!customShadow_.empty()||!customOpaque_.empty()||modelSubmissionMainEncoded_||
       sunVsmCasterRequested_)return false;
    const auto source=sunVsmSourceBounds_.set?sunVsmSourceBounds_:shadowBoundsState();
    const SunVsmWorldBounds envelope{source.lo,source.hi};
    if(!envelope.valid())return false;
    sunVsmSourceBounds_=source;
    if(!sunVsmCasterPages_)sunVsmCasterPages_=std::make_shared<SunVsmCasterPages>(vsmDirectionalPhysicalPages_);
    sunVsmCasterPages_->begin();
    sunVsmCasterRequested_=sunVsmCasterCollecting_=true;sunVsmCasterEpoch_=epoch;sunVsmAlphaEpoch_=alphaEpoch;sunVsmSplitRequested_=split;
    sunVsmPageJobs_=clampSunVsmPageJobs(pageJobs);
    requestSunVsmReceiverFeedback(epoch);
    return true;
}

bool Renderer3D::configureVirtualShadowPagePools(int totalPages,int directionalPerDomain,int localPages){
    if(sunVsmCasterPages_||localVsmCasterPages_)return false;
    const VirtualShadowPoolBudget budget{totalPages,directionalPerDomain,localPages};
    if(!budget.valid())return false;
    vsmDirectionalPhysicalPages_=directionalPerDomain;vsmLocalPhysicalPages_=localPages;
    return true;
}
bool Renderer3D::requestLocalVsmCasterPages(uint64_t epoch,uint64_t alphaEpoch,
        size_t faceBudget,int totalPageJobs){
    if(!epoch||!faceBudget||localVsmCasterRequested_||modelDrawInvocation_||
       !modelItems_.empty()||!items_.empty()||modelSubmissionMainEncoded_)return false;
    const int jobs=clampSunVsmPageJobs(totalPageJobs);
    if(sunVsmCasterRequested_){
        if(!sunVsmCasterCollecting_||sunVsmCasterEpoch_!=epoch||
           sunVsmAlphaEpoch_!=alphaEpoch||sunVsmPageJobs_!=jobs)return false;
    }else{
        if(!requestSunVsmCasterPages(epoch,alphaEpoch,false,jobs))return false;
        localVsmOnly_=true;sunVsmFeedbackEpoch_=0;
    }
    localVsmCasterRequested_=true;
    requestLocalVsmReceiverFeedback(epoch,faceBudget);
    return true;
}
bool Renderer3D::requestLocalVsmSurfaceLighting(uint64_t epoch,uint64_t alphaEpoch,
        size_t faceBudget,int totalPageJobs){
    if(!dev_||!localVsmSurfaceSlotsFit(dev_->maxFragmentTextureSlots(),sunVsmColourRequested_)||
       dev_->maxUniformBytes()<sizeof(LocalVsmSurfaceUniforms)||
       !vsmBackend(*dev_))return false;
    if(!requestLocalVsmCasterPages(epoch,alphaEpoch,faceBudget,totalPageJobs))return false;
    localVsmSurfaceRequested_=true;localVsmSurfaceStats_.requested=true;return true;
}
bool Renderer3D::requestLocalVsmLumaCasterPages(const LumaWeaveRegistry& sources,
        uint64_t epoch,uint64_t alphaEpoch,size_t faceBudget,int totalPageJobs,uint64_t geometryRevision){
    // Snapshot the authoritative Luma registry, never enqueue into legacy.
    std::shared_ptr<const LumaWeaveRegistry> snapshot;
    try{snapshot=std::make_shared<const LumaWeaveRegistry>(sources);}catch(...){return false;}
    if(!requestLocalVsmCasterPages(epoch,alphaEpoch,faceBudget,totalPageJobs))return false;
    localVsmLumaSources_=std::move(snapshot);localVsmLumaGeometryRevision_=geometryRevision;return true;
}

bool Renderer3D::buildLumaVsmGpuPacket(const LumaGpuInputPacket& sources,uint64_t geometryRevision,
        LumaVsmGpuPacket& out)const{
    out={};
    if(!dev_||!dev_->gpuHealthy()||!geometryMainView_||auxiliaryModelPass_||
       lights.count()!=0||!localVsmLumaSources_||!localVsmCasterPages_||!geometryRevision||
       geometryRevision!=localVsmLumaGeometryRevision_||!sunVsmCasterEpoch_||
       !localVsmCasterPages_->stats().complete)return false;
    const auto fence=dev_->gpuSubmissionFence();
    const auto binding=localVsmCasterPages_->bindingForFrame(fence);
    return packLumaVsmGpuPacket(*localVsmLumaSources_,sources,binding,
        localVsmCasterPages_->projections(),
        {sunVsmCasterEpoch_,geometryRevision,sources.sourceRevision,fence},out);
}
const SunShadowReceiverFeedback* Renderer3D::sunVsmStreamingFeedback()const {
    // Advisory previous completed feedback, before any new residency
    // mutation. Do not initialize, capture or consume GPU feedback here.
    if(localVsmOnly_||!sunVsmCasterCollecting_||!sunVsmCasterRequested_||!sunVsmPageJobs_||
       !dev_||!geometryMainView_||auxiliaryModelPass_||!sunVsmReceiverFeedback_||
       !sunVsmSourceBounds_.set||quality_!=ShadowQuality::High)return nullptr;
    const auto& feedback=*sunVsmReceiverFeedback_;
    const auto& p=feedback.projection();
    const auto& stats=feedback.stats();
    if(!feedback.ready()||!p.valid()||p.worldEpoch!=sunVsmCasterEpoch_||
       p.audience!=sunVsmAudience_||sunVsmAudienceChanged_||
       stats.expired||!stats.validFrame||feedback.requests().empty()||
       !sunVsmFeedbackFresh(stats.consumedFence,dev_->gpuSubmissionFence()))return nullptr;
    // The light basis and depth interval must still describe this view.
    SunVsmProjectionTracker current;
    if(!current.update(lighting.sunDir,{sunVsmSourceBounds_.lo,sunVsmSourceBounds_.hi},
                       sunVsmCasterEpoch_,sunVsmAudience_))return nullptr;
    const auto& q=current.projection();
    if(!sunVsmSamePoint(p.towardsSun,q.towardsSun)||!sunVsmSamePoint(p.right,q.right)||
       !sunVsmSamePoint(p.up,q.up)||p.minLightZ!=q.minLightZ||p.maxLightZ!=q.maxLightZ||
       !sunVsmSameFeedbackFrame(feedback.frame(),p.frameAt(cam_.target)))return nullptr;
    return &feedback;
}

bool Renderer3D::sunVsmContainsSourceBounds(float3 lo,float3 hi)const noexcept {
    return sunVsmCasterCollecting_&&sunVsmSourceBounds_.set&&
        sunVsmContainsBounds({sunVsmSourceBounds_.lo,sunVsmSourceBounds_.hi},{lo,hi});
}

void Renderer3D::rejectSunVsmCasterSource() noexcept {
    if(sunVsmCasterCollecting_&&sunVsmCasterPages_)
        sunVsmCasterPages_->roster().refuse(SunVsmCasterRefusal::Incomplete);
}

bool Renderer3D::setSunVsmFixedTerrainBase(bool enabled){
    if(sunVsmCasterRequested_||sunVsmCasterCollecting_||sunVsmBorrowRequested_||
       !items_.empty()||!modelItems_.empty()||!customOpaque_.empty()||!customShadow_.empty()||
       modelDrawInvocation_||modelSubmissionMainEncoded_)return false;
    if(enabled&&(!dev_||!geometryMainView_||auxiliaryModelPass_||!sunVsmFixedTerrainEye(cam_.eye())))return false;
    sunVsmFixedTerrainBase_=enabled;return true;
}
bool Renderer3D::addSunVsmTerrainCasterSource(const SunVsmCasterDraw& record){
    if(!sunVsmCasterCollecting_||!sunVsmCasterPages_)return false;
    const auto eye=cam_.eye();
    if(!dev_||!geometryMainView_||auxiliaryModelPass_||
       record.layout!=SunVsmCasterLayout::Terrain||!record.valid()||
       record.terrainFence!=dev_->gpuSubmissionFence()||
       record.terrainFixedBase!=sunVsmFixedTerrainBase_||
       (record.terrainFixedBase?!sunVsmFixedTerrainEye(eye):
        !sunVsmSamePoint(eye,{record.terrainMorph[0],record.terrainMorph[1],record.terrainMorph[2]}))){
        rejectSunVsmCasterSource();return false;
    }
    return sunVsmCasterPages_->roster().add(record);
}

bool Renderer3D::excludeSunVsmCasterSource(float3 lo,float3 hi) {
    if(!sunVsmCasterCollecting_||!sunVsmCasterPages_)return false;
    return sunVsmCasterPages_->roster().exclude({lo,hi});
}

bool Renderer3D::requestSunVsmLighting(uint64_t epoch,uint64_t alphaEpoch,bool split,int pageJobs) {
    if(!dev_||dev_->maxFragmentTextureSlots()<=(split?kSunVsmDynamicTableSlot:kSunVsmPageTableSlot)||
       dev_->maxUniformBytes()<sizeof(SunVsmExtendedFrameUniforms)||
       hwShadowCompare_||mobileGlslBackend(*dev_)||modelMultiDrawEnabled_||gpuAuthoredDrawEnabled_)
        return false;
    if(!vsmBackend(*dev_))return false;
    if(!requestSunVsmCasterPages(epoch,alphaEpoch,split,pageJobs))return false;
    sunVsmColourRequested_=true;sunVsmLightingStats_.requested=true;
    return true;
}

bool Renderer3D::queueSunVsmRoadOverlay(CustomDraw fn){
    if(!fn||!sunVsmCasterCollecting_||!sunVsmCasterPages_||
       sunVsmRoadOverlayCount_||modelSubmissionMainEncoded_||
       sunVsmCasterPages_->roster().stats().refusal!=SunVsmCasterRefusal::None)return false;
    custom_.push_back(std::move(fn));++sunVsmRoadOverlayCount_;return true;
}
bool Renderer3D::queueSunVsmGroundOverlay(CustomDraw fn){
    if(!fn||!sunVsmCasterCollecting_||!sunVsmCasterPages_||
       sunVsmGroundOverlayCount_||modelSubmissionMainEncoded_||
       sunVsmCasterPages_->roster().stats().refusal!=SunVsmCasterRefusal::None)return false;
    custom_.push_back(std::move(fn));++sunVsmGroundOverlayCount_;return true;
}
void Renderer3D::queueSunVsmGameplayOverlay(CustomDraw fn){
    if(!fn)return;
    if(sunVsmCasterCollecting_&&!modelSubmissionMainEncoded_)++sunVsmGameplayOverlayCount_;
    custom_.push_back(std::move(fn));
}
bool Renderer3D::hasUnqualifiedSunVsmOpaque()const{
    return !customOpaque_.empty()&&(customOpaque_.size()!=1||
        !customOpaque_.front().sunVsmTerrain||!customOpaque_.front().ordinary||
        customOpaque_.front().selected||customOpaque_.front().bind);
}
bool Renderer3D::queueSunVsmTerrainOpaque(CustomDraw fn){
    if(!fn||!sunVsmCasterCollecting_||!sunVsmCasterPages_||
       !customOpaque_.empty()||modelSubmissionMainEncoded_)return false;
    const auto& roster=sunVsmCasterPages_->roster();
    if(roster.stats().refusal!=SunVsmCasterRefusal::None||
       std::none_of(roster.draws().begin(),roster.draws().end(),[](const auto& d){
           return d.layout==SunVsmCasterLayout::Terrain;
       }))return false;
    customOpaque_.push_back({std::move(fn),{},{},true});return true;
}

bool Renderer3D::sunVsmColourResourcesCurrent()const {
    if(!sunVsmColourPass_||sunVsmAudienceChanged_||sunVsmAudience_.layers!=visibilityMask_||
       !dev_||!dev_->gpuHealthy()||!geometryMainView_||auxiliaryModelPass_||probeBakePass_||
       quality_!=ShadowQuality::High||!shadowMap_.valid())return false;
    const auto borrowed=currentBorrowedSunVsm();
    if(sunVsmBorrowRequested_?!borrowed:(!sunVsmCasterPages_||!sunVsmReceiverFeedback_))return false;
    const auto b=borrowed?borrowed->binding:sunVsmCasterPages_->bindingForFrame(dev_->gpuSubmissionFence());
    const auto& projection=borrowed?borrowed->projection:sunVsmReceiverFeedback_->projection();
    return b.valid()&&b.split()==sunVsmSplitRequested_&&b.frame.spaceRevision==projection.spaceRevision&&
           b.frameFence==sunVsmLightingStats_.bindingFence;
}

bool Renderer3D::prepareSunVsmColour(const gfx::PassDesc& pass,int w,int h) {
    sunVsmColourPass_=false;
    const auto borrowed=currentBorrowedSunVsm();
    if(!sunVsmColourRequested_||(sunVsmBorrowRequested_?!borrowed:(!sunVsmCasterPages_||!sunVsmReceiverFeedback_))||
       !dev_||!post_||quality_!=ShadowQuality::High||!geometryMainView_||auxiliaryModelPass_||
       probeBakePass_||hwShadowCompare_||gpuModelCommandsReady_||!gpuEncodedBatches_.empty()||
       gpuAuthoredDrawEnabled_||modelMultiDrawEnabled_||drawCallDebug_||studioDebugMode_||
       sceneSelectionOutline_||custom_.size()!=sunVsmRoadOverlayCount_+sunVsmGroundOverlayCount_+sunVsmGameplayOverlayCount_||hasUnqualifiedSunVsmOpaque()||!customShadow_.empty()||
       surfaceGBufferRequested_||post_->wantsSurfaceGBuffer()||post_->wantsSpecularGBuffer()||
       post_->opaqueIndirectDiffuseTargetBudget()||
       ((post_->wantsMaterialReceiverPass()||post_->wantsSurfaceReceiverPass())&&!post_->allowsSunVsmMaterialReceivers())||
       post_->temporalShadowResolve()||post_->temporalColorResolve()||
       macroSurfaceRayEnabled_||macroSelectedCommands_.active()||macroOpaqueTilePass_||rtReflectionsFrame_||
       rippleAtlasBinding_||!pass.clearColorEnabled||!pass.clearDepthEnabled||pass.clearDepth!=1.f||
       !pass.colorTarget.valid()||!pass.depthTarget.valid()||w<1||h<1)return false;
    // The existing colour ABI remains unchanged on any failed preflight.
    if(const char* noSample=std::getenv("AIVERSE_SHADOW_SAMPLE");noSample&&*noSample=='0')return false;
    if(const char* waterDebug=std::getenv("AIVERSE_NEREID_DIAGNOSTIC");waterDebug&&*waterDebug)return false;
    gfx::TextureInfo colour{},depth{},atlas{},table{};
    const auto fence=dev_->gpuSubmissionFence();
    const auto b=borrowed?borrowed->binding:sunVsmCasterPages_->bindingForFrame(fence);
    if(!b.valid()||!dev_->textureInfo(pass.colorTarget,colour)||!dev_->textureInfo(pass.depthTarget,depth)||
       colour.width!=w||colour.height!=h||depth.width!=w||depth.height!=h||
       colour.sampleCount!=1||depth.sampleCount!=1||depth.format!=gfx::PixelFormat::Depth||
       !depth.depthReplay||(colour.format!=gfx::PixelFormat::RGBA8&&colour.format!=gfx::PixelFormat::RGBA16F)||
       !dev_->textureInfo(b.atlas,atlas)||!dev_->textureInfo(b.table,table)||
       atlas.format!=gfx::PixelFormat::Depth||atlas.width!=b.layout.width()||atlas.height!=b.layout.height()||
       table.format!=gfx::PixelFormat::RGBA8||table.width!=kSunVsmPagesPerLevel||table.height!=kSunVsmPagesPerLevel)
        return false;
    if(b.split()!=sunVsmSplitRequested_)return false;
    if(b.split()){
        if(dev_->maxFragmentTextureSlots()<=kSunVsmDynamicTableSlot||
           !dev_->textureInfo(b.dynamicAtlas,atlas)||!dev_->textureInfo(b.dynamicTable,table)||
           atlas.format!=gfx::PixelFormat::Depth||atlas.width!=b.layout.width()||atlas.height!=b.layout.height()||
           table.format!=gfx::PixelFormat::RGBA8||table.width!=kSunVsmPagesPerLevel||table.height!=kSunVsmPagesPerLevel)
            return false;
    }
    SunVsmSamplingUniforms check;
    const auto& projection=borrowed?borrowed->projection:sunVsmReceiverFeedback_->projection();
    if(!sunVsmPackSampling(b,projection,fence,w,h,
                           clipDepthZeroToOne(),shadowNormalBiasTexels_,check))return false;
    sunVsmLightingStats_.bindingFence=fence;sunVsmLightingStats_.admitted=true;
    sunVsmLightingStats_.borrowedPages=bool(borrowed);
    sunVsmColourPass_=true;return true;
}

bool Renderer3D::bindSunVsmReceiverTextures() {
    if(!sunVsmColourResourcesCurrent())return false;
    const auto borrowed=currentBorrowedSunVsm();
    if(sunVsmBorrowRequested_&&!borrowed)return false;
    const auto b=borrowed?borrowed->binding:sunVsmCasterPages_->bindingForFrame(dev_->gpuSubmissionFence());
    dev_->setTexture(kSunVsmAtlasSlot,b.atlas);
    dev_->setTexture(kSunVsmPageTableSlot,b.table);
    if(b.split()){
        dev_->setTexture(kSunVsmDynamicAtlasSlot,b.dynamicAtlas);
        dev_->setTexture(kSunVsmDynamicTableSlot,b.dynamicTable);
    }
    return dev_->gpuHealthy();
}

gfx::PipelineHandle Renderer3D::sunVsmLitPipeline(bool combined,bool waterBlend) {
    if(combined&&waterBlend)return {};
    if(!sunVsmColourResourcesCurrent()||(combined&&!localVsmSurfaceSlotsFit(dev_->maxFragmentTextureSlots(),true)))return {};
    const size_t mode=(sunVsmSplitRequested_?1:0)+(waterBlend?4:(combined?2:0));
    if(!sunVsmLitAttempted_[mode]){
        sunVsmLitAttempted_[mode]=true;
        std::string vs=shaders::kLitVS,fs=shaders::kLitFS,msl=shaders::kLitMSL;
        if(!(combined?local_vsm_surface_shader::injectCombined(vs,fs,msl,false,sunVsmSplitRequested_):
             sun_vsm_sampling_shader::injectReceiverVariant(vs,fs,msl,false,sunVsmSplitRequested_)))return {};
        gfx::ShaderDesc s;s.glslVertex=vs.c_str();s.glslFragment=fs.c_str();s.msl=msl.c_str();
        s.uniformSlots=combined?4:3;s.textureSlots=(combined?kCombinedVsmLocalSpotSlot:(sunVsmSplitRequested_?kSunVsmDynamicTableSlot:kSunVsmPageTableSlot))+1;
        s.requireLinkedProgram=true;s.label=combined?"combined sun/local VSM lit receiver":"sun VSM lit receiver";
        sunVsmLitShader_[mode]=dev_->createShader(s);
        if(!sunVsmLitShader_[mode].valid())return {};
        gfx::PipelineDesc p;p.shader=sunVsmLitShader_[mode];
        p.attrs[0]={0,gfx::VertexFormat::Float3,0};p.attrs[1]={1,gfx::VertexFormat::Float3,12};
        p.attrs[2]={2,gfx::VertexFormat::UByte4N,24};p.attrCount=3;
        p.stride=sizeof(MeshVertex);p.indexType=gfx::IndexType::UInt32;
        if(waterBlend){p.blend=gfx::BlendMode::Alpha;p.depthWrite=false;}
        p.label=waterBlend?"sun VSM water blend receiver":"sun VSM lit receiver";
        sunVsmLitPipe_[mode]=dev_->createPipeline(p);
    }
    return sunVsmLitPipe_[mode];
}

gfx::PipelineHandle Renderer3D::localVsmSurfaceLitPipeline(){
    if(localVsmSurfaceAttempted_)return localVsmSurfacePipe_;
    localVsmSurfaceAttempted_=true;
    std::string fs=shaders::kLitFS,msl=shaders::kLitMSL;
    if(!local_vsm_surface_shader::injectMesh(fs,msl))return {};
    gfx::ShaderDesc s;s.glslVertex=shaders::kLitVS;s.glslFragment=fs.c_str();s.msl=msl.c_str();
    s.uniformSlots=4;s.textureSlots=kLocalVsmSurfaceSpotSlot+1;
    s.requireLinkedProgram=true;s.label="local VSM 3D mesh receiver";
    localVsmSurfaceShader_=dev_->createShader(s);
    if(!localVsmSurfaceShader_.valid())return {};
    gfx::PipelineDesc p;p.shader=localVsmSurfaceShader_;
    p.attrs[0]={0,gfx::VertexFormat::Float3,0};p.attrs[1]={1,gfx::VertexFormat::Float3,12};
    p.attrs[2]={2,gfx::VertexFormat::UByte4N,24};p.attrCount=3;
    p.stride=sizeof(MeshVertex);p.indexType=gfx::IndexType::UInt32;
    p.label="local VSM 3D mesh receiver";
    localVsmSurfacePipe_=dev_->createPipeline(p);return localVsmSurfacePipe_;
}
void Renderer3D::collectSunVsmImmediateCasters(SunVsmCasterRoster& roster){
    // The unversioned custom shadow callbacks can submit arbitrary depth;
    // never publish a partial shadow map if they are present.
    if(!customShadow_.empty()||hasUnqualifiedSunVsmOpaque())
        roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);
    for(const auto& it:items_){
        if(roster.stats().refusal!=SunVsmCasterRefusal::None)break;
        if(it.sunVsmExplicitGroundCaster||it.flags&(kDrawNoCastShadow|kDrawUnlit))continue;
        if(!std::isfinite(it.color.w)){roster.refuse(SunVsmCasterRefusal::UnsupportedMaterial);break;}
        if(it.color.w<.99f)continue;
        if(!it.mesh||it.flags&(kDrawWaterSurface|kDrawNereidCascade)){
            roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);break;
        }
        if(!it.mesh->indexCount)continue;
        SunVsmCasterDraw record;
        record.vertex=it.mesh->vb;record.index=it.mesh->ib;record.indexCount=it.mesh->indexCount;
        record.layout=SunVsmCasterLayout::Mesh;
        record.geometryRevision=record.materialRevision=sunVsmCasterEpoch_;
        record.staticCaster=(it.flags&kDrawStatic)!=0;
        gfx::BufferInfo ib{},vb{};
        if(!dev_->bufferInfo(record.index,ib)||!dev_->bufferInfo(record.vertex,vb)||
           uint64_t(record.indexCount)*sizeof(uint32_t)>ib.logicalBytes||vb.logicalBytes<sizeof(MeshVertex)||
           !sunVsmSetCasterTransform(record,it.model,it.mesh->boundsMin,it.mesh->boundsMax)){
            roster.refuse(SunVsmCasterRefusal::InvalidRange);break;
        }
        if(!roster.add(std::move(record)))break;
    }
}
void Renderer3D::renderSunVsmCasterPages() {
    // No writes/suspension of the primary owner during read-only camera
    // replay. A rejected lease simply leaves conventional receivers active.
    if(sunVsmBorrowRequested_){
        if(localVsmCasterPages_)localVsmCasterPages_->suspend();
        if(sunVsmBorrowChecked_){
            sunVsmLightingStats_.borrowCohortChecked=true;
            const auto publication=sunVsmBorrowed_.lock();
            if(dev_&&publication&&sunVsmCasterPages_&&!sunVsmAudienceChanged_&&
               !modelLodEnabled_&&!modelMultiDrawEnabled_&&!gpuAuthoredDrawEnabled_&&
               publication->readable(*dev_,sunVsmAudience_,sunVsmBorrowOwner_,sunVsmBorrowEpoch_)){
                auto& roster=sunVsmCasterPages_->roster();
                collectSunVsmImmediateCasters(roster);
                const auto started=std::chrono::steady_clock::now();
                const auto result=publication->cohort.compare(roster,dev_->gpuSubmissionFence());
                sunVsmLightingStats_.borrowCohortCompareUs=
                    std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-started).count();
                sunVsmLightingStats_.borrowCohortResult=uint8_t(result);
                sunVsmLightingStats_.borrowCohortRecords=publication->cohort.drawCount();
                sunVsmLightingStats_.borrowCohortExclusions=publication->cohort.exclusionCount();
                sunVsmLightingStats_.borrowCohortCpuBytes=publication->cohort.recordStorageBytes();
                sunVsmBorrowMatched_=result==SunVsmCohortComparison::Match;
            }
            sunVsmLightingStats_.borrowCohortMatched=sunVsmBorrowMatched_;
        }
        return;
    }
    if(!sunVsmCasterPages_)return;
    if(sunVsmSecondaryFeedbackPrepared_&&!sunVsmCasterRequested_&&!localVsmCasterRequested_&&
       dev_&&sunVsmCasterPages_->sameFenceOwner(*dev_)){
        if(localVsmCasterPages_)localVsmCasterPages_->suspend();
        sunVsmLightingStats_.secondaryFeedbackPreservedPrimary=true;
        return;
    }
    const bool common=sunVsmCasterRequested_&&geometryMainView_&&!auxiliaryModelPass_&&
        !sunVsmAudienceChanged_&&sunVsmAudience_.unrestricted()&&sunVsmAudience_.layers==visibilityMask_&&
        quality_==ShadowQuality::High;
    const bool directional=common&&!localVsmOnly_&&sunVsmFeedbackPrepared_&&sunVsmReceiverFeedback_&&
        sunVsmFeedbackEpoch_==sunVsmCasterEpoch_&&
        sunVsmReceiverFeedback_->projection().worldEpoch==sunVsmCasterEpoch_&&
        sunVsmReceiverFeedback_->projection().audience==sunVsmAudience_;
    const bool local=common&&localVsmCasterRequested_&&localVsmRegistry_&&
        localVsmFeedbackEpoch_==sunVsmCasterEpoch_&&
        ((localVsmLumaSources_||localVsmSurfaceRequested_)?(localVsmFeedbackPrepared_&&localVsmFeedback_):localVsmGroundPrepared_);
    if(!local&&localVsmCasterPages_)localVsmCasterPages_->suspend();
    if(!directional&&!local){sunVsmCasterPages_->suspend();return;}
    sunVsmCasterRequested_=false;localVsmCasterRequested_=false;
    auto& roster=sunVsmCasterPages_->roster();
    collectSunVsmImmediateCasters(roster);
    // Same production opaque sun-shadow VS and depth bias, specialized
    // only for the existing ModelVertex layout and double-sided material.
    // Do not call ordinary renderModels(0): that queue is camera/LOD culled.
    if(roster.stats().refusal==SunVsmCasterRefusal::None&&!sunVsmCasterPipesAttempted_){
        sunVsmCasterPipesAttempted_=true;
        for(size_t i=0;i<sunVsmRigidModelPipes_.size();++i){
            gfx::PipelineDesc sp;
            sp.shader=shadowShader_;sp.attrs[0]={0,gfx::VertexFormat::Float3,0};
            sp.attrCount=1;sp.stride=sizeof(ModelVertex);sp.indexType=gfx::IndexType::UInt32;
            sp.depthOnly=true;sp.cull=i?gfx::CullMode::None:gfx::CullMode::Back;
            sp.depthBiasConstant=2.f;sp.depthBiasSlope=2.5f;
            sp.label="sun VSM rigid caster";
            sunVsmRigidModelPipes_[i]=dev_->createPipeline(sp);
        }
    }
    if(!shadowPipe_.valid()||!sunVsmRigidModelPipes_[0].valid()||!sunVsmRigidModelPipes_[1].valid())
        roster.refuse(SunVsmCasterRefusal::Pipeline);
    // Even when every requested page is already resident, validate the
    // current certified coverage handles before exposing the old depth.
    for(const auto& record:roster.draws()){
        if(record.layout==SunVsmCasterLayout::Terrain){
            gfx::BufferInfo vb{},ib{};
            if(record.terrainFence!=dev_->gpuSubmissionFence()||
               record.terrainFixedBase!=sunVsmFixedTerrainBase_||
               (record.terrainFixedBase?!sunVsmFixedTerrainEye(cam_.eye()):
                !sunVsmSamePoint(cam_.eye(),{record.terrainMorph[0],record.terrainMorph[1],record.terrainMorph[2]}))||
               !dev_->bufferInfo(record.vertex,vb)||!dev_->bufferInfo(record.index,ib)||
               uint64_t(record.terrainVertexCount)*kSunVsmTerrainVertexStride>vb.logicalBytes||
               uint64_t(record.indexCount)*sizeof(uint32_t)>ib.logicalBytes){
                roster.refuse(SunVsmCasterRefusal::InvalidRange);break;
            }
            if(!sunVsmTerrainAttempted_){
                sunVsmTerrainAttempted_=true;
                gfx::ShaderDesc sd;
                sd.glslVertex=sun_vsm_terrain_shader::vs;sd.glslFragment=sun_vsm_terrain_shader::fs;
                sd.msl=sun_vsm_terrain_shader::msl;sd.uniformSlots=1;sd.label="VSM terrain CDLOD depth";
                sunVsmTerrainShader_=dev_->createShader(sd);
                if(sunVsmTerrainShader_.valid()){
                    gfx::PipelineDesc p;
                    p.shader=sunVsmTerrainShader_;
                    p.attrs[0]={0,gfx::VertexFormat::Float3,0};
                    p.attrs[1]={1,gfx::VertexFormat::Float2,kSunVsmTerrainMorphOffset};
                    p.attrCount=2;p.stride=kSunVsmTerrainVertexStride;p.indexType=gfx::IndexType::UInt32;
                    p.depthOnly=true;p.cull=gfx::CullMode::None;
                    p.depthBiasConstant=2.f;p.depthBiasSlope=2.5f;p.label="VSM terrain CDLOD depth";
                    sunVsmTerrainPipe_=dev_->createPipeline(p);
                }
            }
            if(!sunVsmTerrainPipe_.valid()){roster.refuse(SunVsmCasterRefusal::Pipeline);break;}
        }
        if(record.vertexStreamRevision){
            gfx::BufferInfo vb{},ib{};
            if(!dev_->bufferInfo(record.vertex,vb)||!dev_->bufferInfo(record.index,ib)||
               uint64_t(record.vertexStreamCount)*sizeof(ModelVertex)>vb.logicalBytes||
               (uint64_t(record.firstIndex)+record.indexCount)*sizeof(uint32_t)>ib.logicalBytes){
                roster.refuse(SunVsmCasterRefusal::InvalidRange);break;
            }
        }
        if(record.animation&&record.animation->windRig){
            const auto& a=*record.animation;
            for(size_t i=0;i<2;++i){
                gfx::TextureInfo info{};
                if(!dev_->textureInfo(a.windTextures[i],info)||info.format!=gfx::PixelFormat::RGBA8||
                   info.sampleCount!=1||info.width!=wind::kTextureWidth||info.height!=a.windHeights[i]){
                    roster.refuse(SunVsmCasterRefusal::InvalidRange);break;
                }
            }
        }
        if(record.animation&&record.animation->baked){
            gfx::TextureInfo info{};const auto& a=*record.animation;
            if(!dev_->textureInfo(a.bakedTexture,info)||info.format!=gfx::PixelFormat::RGBA32F||
               info.sampleCount!=1||info.width!=int(a.bakedJoints*3)||info.height!=int(a.bakedRows)){
                roster.refuse(SunVsmCasterRefusal::InvalidRange);break;
            }
        }
        if(record.animation&&record.animation->morph){
            gfx::TextureInfo info{};const auto& a=*record.animation;
            if(!dev_->textureInfo(a.morphTexture,info)||info.format!=gfx::PixelFormat::RGBA32F||
               info.sampleCount!=1||info.width!=int(a.weights[132])||info.height<=0||
               uint64_t(a.weights[128])+uint64_t(a.weights[130])*uint64_t(a.weights[131])*2>
                    uint64_t(info.width)*uint64_t(info.height)){
                roster.refuse(SunVsmCasterRefusal::InvalidRange);break;
            }
        }
        if(!record.alphaEpoch)continue;
        gfx::TextureInfo info{};
        if(record.alphaEpoch!=sunVsmAlphaEpoch_||!dev_->textureInfo(record.alphaBase,info)||
           info.sampleCount!=1||info.format==gfx::PixelFormat::Depth||(record.alphaCoverage.valid()&&
           (!dev_->textureInfo(record.alphaCoverage,info)||info.sampleCount!=1||info.format!=gfx::PixelFormat::R8))){
            roster.refuse(SunVsmCasterRefusal::UnsupportedMaterial);break;
        }
    }
    if(!(diagnosticModelPassMask_&1u))roster.refuse(SunVsmCasterRefusal::Incomplete);
    const auto encode=[&](const SunVsmCasterDraw& record,const mat4& pageMatrix){
            if(record.layout==SunVsmCasterLayout::Terrain){
                if(!dev_->setPipelineChecked(sunVsmTerrainPipe_))return false;
                std::array<float,24> u{};
                std::copy(pageMatrix.m,pageMatrix.m+16,u.begin());
                std::copy_n(record.terrainMorph.begin(),3,u.begin()+16);
                u[20]=record.terrainMorph[3];u[21]=record.terrainMorph[4];
                dev_->setUniforms(0,u.data(),sizeof u);
                dev_->setVertexBuffer(record.vertex);dev_->setIndexBuffer(record.index);
                return dev_->drawIndexedChecked(record.indexCount,0,0,1,true)&&dev_->gpuHealthy();
            }
            const auto pipe=record.animation?record.animationPipeline:record.alphaEpoch?record.alphaPipeline:
                record.layout==SunVsmCasterLayout::Mesh?shadowPipe_:
                sunVsmRigidModelPipes_[record.doubleSided?1:0];
            if(!dev_->setPipelineChecked(pipe))return false;
            // Bind the existing shadow shader ABI without changing the
            // renderer's conventional near/far matrices or render counters.
            FrameUniforms frame{};
            std::memcpy(frame.lightViewProj,pageMatrix.m,sizeof frame.lightViewProj);
            dev_->setUniforms(1,&frame,sizeof frame);
            if(record.animation){
                // Existing animated model shadow vertex shader, plus the
                // same certified material coverage used by rigid masks.
                // Opaque draws retain a zero U2 for unused UV output.
                std::array<float,36> instance{};
                std::copy(record.world.begin(),record.world.end(),instance.begin());
                instance[16]=instance[17]=instance[18]=instance[19]=instance[32]=1.f;
                const std::array<float,40> material{};
                const auto& a=*record.animation;
                if(a.baked)std::copy(a.bakedSample.begin(),a.bakedSample.end(),instance.begin()+28);
                if(a.windRig||a.canopyWind)
                    std::copy(a.windParameters.begin(),a.windParameters.end(),instance.begin()+28);
                if(a.windRig){
                    dev_->setTexture(13,a.windTextures[0]);dev_->setTexture(14,a.windTextures[1]);
                }
                dev_->setUniforms(0,instance.data(),sizeof instance);
                dev_->setUniforms(2,record.alphaEpoch?record.alphaU2.data():material.data(),sizeof material);
                if(record.alphaEpoch){
                    dev_->setTexture(1,record.alphaBase);
                    if(record.alphaCoverage.valid())dev_->setTexture(15,record.alphaCoverage);
                }
                if(a.skin)dev_->setUniforms(3,a.joints.data(),sizeof a.joints);
                if(a.baked){
                    dev_->setUniforms(3,a.bakedPalette.data(),sizeof a.bakedPalette);
                    dev_->setTexture(7,a.bakedTexture);
                }
                if(a.morph){
                    dev_->setUniforms(4,a.weights.data(),sizeof a.weights);
                    dev_->setTexture(8,a.morphTexture);
                }
            }else if(record.alphaEpoch){
                // Ordinary single-instance model shadow ABI: MU0, MU2,
                // base alpha and optional R8 coverage. No camera/LOD replay.
                gfx::TextureInfo info{};
                if(record.alphaEpoch!=sunVsmAlphaEpoch_||!dev_->textureInfo(record.alphaBase,info)||
                   (record.alphaCoverage.valid()&&!dev_->textureInfo(record.alphaCoverage,info)))return false;
                std::array<float,36> instance{};
                std::copy(record.world.begin(),record.world.end(),instance.begin());
                instance[16]=instance[17]=instance[18]=instance[19]=instance[32]=1.f;
                dev_->setUniforms(0,instance.data(),sizeof instance);
                dev_->setUniforms(2,record.alphaU2.data(),sizeof record.alphaU2);
                dev_->setTexture(1,record.alphaBase);
                if(record.alphaCoverage.valid())dev_->setTexture(15,record.alphaCoverage);
            }else{
                DrawUniforms u{};
                std::copy(record.world.begin(),record.world.end(),u.model);
                dev_->setUniforms(0,&u,sizeof u);
            }
            dev_->setVertexBuffer(record.vertex);dev_->setIndexBuffer(record.index);
            return dev_->drawIndexedChecked(record.indexCount,record.firstIndex,
                       int32_t(record.baseVertex),1,true)&&dev_->gpuHealthy();
        };
    const SunVsmInstanceDraw encodeInstances=[&](std::span<const SunVsmCasterDraw* const> members,
            const mat4& pageMatrix){
        if(members.size()<2||members.size()>instanceLimit_||
           instanceLimit_>SunVsmPageAnimationBatch::capacity||!members.front())return false;
        const auto& first=*members.front();
        if(!sunVsmBatchableAnimation(first))return false;
        for(const auto* member:members)
            if(!member||!sunVsmCompatibleAnimationBatch(first,*member))return false;
        // A missing optional PSO was already routed to singles by the
        // page batcher. A checked binding/encode failure refuses this tile;
        // never retry an attempted GPU submission into the same page.
        if(!dev_->setPipelineChecked(first.animationInstancedPipeline))return false;
        FrameUniforms frame{};
        std::memcpy(frame.lightViewProj,pageMatrix.m,sizeof frame.lightViewProj);
        dev_->setUniforms(1,&frame,sizeof frame);
        std::array<float,SunVsmPageAnimationBatch::capacity*36> rows{};
        for(size_t i=0;i<members.size();++i){
            const auto& record=*members[i];const auto& a=*record.animation;
            auto* row=rows.data()+i*36;
            std::copy(record.world.begin(),record.world.end(),row);
            row[16]=row[17]=row[18]=row[19]=row[32]=1.f;
            const auto& anim=a.baked?a.bakedSample:a.windParameters;
            std::copy(anim.begin(),anim.end(),row+28);
        }
        dev_->setUniforms(0,rows.data(),size_t(instanceLimit_)*36*sizeof(float));
        const std::array<float,40> material{};
        dev_->setUniforms(2,first.alphaEpoch?first.alphaU2.data():material.data(),sizeof material);
        if(first.alphaEpoch){
            dev_->setTexture(1,first.alphaBase);
            if(first.alphaCoverage.valid())dev_->setTexture(15,first.alphaCoverage);
        }
        const auto& a=*first.animation;
        if(a.baked){
            dev_->setUniforms(3,a.bakedPalette.data(),sizeof a.bakedPalette);
            dev_->setTexture(7,a.bakedTexture);
        }else{
            dev_->setTexture(13,a.windTextures[0]);dev_->setTexture(14,a.windTextures[1]);
        }
        dev_->setVertexBuffer(first.vertex);dev_->setIndexBuffer(first.index);
        return dev_->drawIndexedChecked(first.indexCount,first.firstIndex,int32_t(first.baseVertex),
            uint32_t(members.size()),true)&&dev_->gpuHealthy();
    };
    const auto fence=dev_->gpuSubmissionFence();
    const auto total=size_t(sunVsmPageJobs_);
    std::vector<LocalShadowRequest> groundRequests;
    std::span<const LocalShadowRequest> localRequests;
    if(local){
        if(localVsmLumaSources_||localVsmSurfaceRequested_)localRequests=localVsmFeedback_->requests();
        else if(lights.localVsmGroundRequests(localVsmRegistry_->projections(),groundRequests))
            localRequests=groundRequests;
    }
    const bool localDemand=local&&!localRequests.empty();
    const auto directionalBudget=virtualShadowDirectionalQuota(total,directional,localDemand,fence);
    size_t spent=0;
    if(directional){
        const auto& feedback=*sunVsmReceiverFeedback_;
        auto requests=feedback.requests();
        std::vector<SunVsmRequest> merged;
        if(sunVsmSecondaryDemand_){
            SunVsmMultiViewStats demandStats;
            if(sunVsmMergeViewDemand(feedback.projection(),feedback.frame(),requests,
                    *sunVsmSecondaryDemand_,fence,merged,demandStats))requests=merged;
            sunVsmLightingStats_.secondaryDemandViews=demandStats.acceptedViews;
            sunVsmLightingStats_.secondaryDemandRejected=demandStats.rejectedViews;
            sunVsmLightingStats_.secondaryDemandOutside=demandStats.outsideRequests;
            sunVsmLightingStats_.secondaryDemandDuplicates=demandStats.duplicateRequests;
            sunVsmLightingStats_.secondaryDemandOmitted=demandStats.omittedRequests;
        }
        sunVsmCasterPages_->update(*dev_,feedback.projection(),feedback.frame(),
            {sunVsmSourceBounds_.lo,sunVsmSourceBounds_.hi},requests,true,
            encode,sunVsmSplitRequested_,int(directionalBudget),encodeInstances,instanceLimit_);
        const auto& st=sunVsmCasterPages_->stats();
        if(st.depth.frameFence==fence)spent+=st.depth.jobsScheduled;
        if(sunVsmSplitRequested_&&st.dynamicDepth.frameFence==fence)spent+=st.dynamicDepth.jobsScheduled;
    }
    if(local){
        if(!localVsmCasterPages_)localVsmCasterPages_=std::make_shared<LocalVsmCasterPages>(vsmLocalPhysicalPages_);
        localVsmCasterPages_->update(*dev_,localVsmRegistry_->projections(),
            roster.draws(),roster.excludedWorldBounds(),
            {sunVsmSourceBounds_.lo,sunVsmSourceBounds_.hi},sunVsmCasterEpoch_,
            localRequests,sunVsmRemainingPageBudget(total,spent),
            roster.stats().refusal==SunVsmCasterRefusal::None&&(!directional||roster.stats().complete),encode,encodeInstances,instanceLimit_);
    }
    if(!directional)sunVsmCasterPages_->suspend();
}

void Renderer3D::renderFarSunShadow() {
    if (!farShadowActive_ || !farRenderThisFrame_ || !farShadowMap_.valid() ||
        quality_ == ShadowQuality::Off || quality_ == ShadowQuality::Low) return;
    const mat4 savedLVP = lightViewProj_;
    const bool savedAux = auxiliaryModelPass_;
    lightViewProj_ = farLightViewProj_;
    geometryShadowSize_ = farShadowSize_;
    farShadowPass_ = true;
    gfx::PassDesc sp;
    sp.depthTarget = farShadowMap_;
    sp.clearColorEnabled = false;
    sp.clearDepthEnabled = true;
    dev_->beginPass(sp);
    dev_->setViewport({0, 0, farShadowSize_, farShadowSize_});
    dev_->setPipeline(shadowPipe_);
    uploadFrameUniforms(true);
    for (auto& it : items_) {
        if (it.flags & (kDrawNoCastShadow | kDrawUnlit) || it.color.w < 0.99f) continue;
        DrawUniforms u{};
        std::memcpy(u.model, it.model.m, sizeof u.model);
        dev_->setUniforms(0, &u, sizeof u);
        dev_->setVertexBuffer(it.mesh->vb);
        dev_->setIndexBuffer(it.mesh->ib);
        dev_->drawIndexed(it.mesh->indexCount);
        ++drawCalls_;
    }
    auxiliaryModelPass_ = true;   // per-item re-cull against the far frustum, no Strata sun packets
    renderModels(0);
    auxiliaryModelPass_ = savedAux;
    dev_->endPass();
    farShadowPass_ = false;
    lightViewProj_ = savedLVP;
    geometryShadowSize_ = shadowSize_;
    farSampleViewProj_ = farLightViewProj_;
    farSampleTexel_ = farShadowTexelWorld_;
    farSampleDepthRange_ = farShadowDepthRange_;
    farSampleSunDir_ = normalize(lighting.sunDir);
    farSampleValid_ = true;
    farFramesSince_ = 0;
}

bool Renderer3D::addSunVsmGroundMesh(const SunVsmCasterDraw& record){
    if(!sunVsmCasterCollecting_||!sunVsmCasterPages_)return false;
    gfx::BufferInfo vb{},ib{};
    if(!dev_||!geometryMainView_||auxiliaryModelPass_||!record.valid()||
       record.layout!=SunVsmCasterLayout::Mesh||record.staticCaster||
       !record.sourceGeneration||record.firstIndex||record.baseVertex||
       !dev_->bufferInfo(record.vertex,vb)||!dev_->bufferInfo(record.index,ib)||
       vb.logicalBytes<sizeof(MeshVertex)||
       uint64_t(record.indexCount)*sizeof(uint32_t)>ib.logicalBytes){
        rejectSunVsmCasterSource();return false;
    }
    return sunVsmCasterPages_->roster().add(record);
}
void Renderer3D::drawSunVsmGroundRock(const Mesh& mesh){
    // Retain original conventional caster flags, colour and camera tap.
    // Only the VSM roster skips this duplicate of the all-chunk record.
    drawMeshSnapshot(mesh,mat4{},{1,1,1,1},0,.12f);
    items_.back().sunVsmExplicitGroundCaster=true;
}

static float shadowTapOverride() {
    static const float tapsOverride = [] { const char* e = std::getenv("AIVERSE_SHADOW_TAPS"); return e ? float(std::atof(e)) : 0.0f; }();
    return tapsOverride;
}

bool Renderer3D::mobileSingleCompare() const {
    return dev_ && mobileGlslBackend(*dev_) &&
        mobileShadowFilter_ && quality_ == ShadowQuality::Low &&
        !(shadowTapOverride() > 0.f) && !lights.hasStaticLightGrid();
}

void Renderer3D::uploadFrameUniforms(bool forShadow,CustomSunFrame* snapshot) {
    FrameUniforms f{};
    std::memcpy(f.viewProj, viewProj_.m, sizeof f.viewProj);
    std::memcpy(f.lightViewProj, lightViewProj_.m, sizeof f.lightViewProj);
    std::memcpy(f.invViewProj, invViewProj_.m, sizeof f.invViewProj);
    put3(f.sunDir, normalize(lighting.sunDir), lighting.sunIntensity);
    // trace tier: terrain shadows march the height field; SSR when the scene targets are bound this frame
    if (traceActive() && !forShadow) {
        const HeightField& h = heightField_;
        f.trace0[0] = h.originX; f.trace0[1] = h.originZ;
        f.trace0[2] = 1.0f / std::max(h.extentX, 1e-3f); f.trace0[3] = 1.0f / std::max(h.extentZ, 1e-3f);
        f.trace1[0] = h.heightMin; f.trace1[1] = h.heightRange;
        f.trace1[2] = std::max(lighting.terrainShadowDistance, 2.0f);
        f.trace1[3] = std::max(lighting.terrainShadowSoftness, 0.005f);
    }
    // .25 = captured opaque depth/colour for NEREID optics only;
    // 1/2 additionally permit the existing water/model SSR ray march.
    put3(f.trace2, camFwd_, ssrThisFrame_ && !forShadow ?
         (traceActive() ? (modelReflections() ? 2.0f : 1.0f) : 0.25f) : 0.0f);
    f.trace3[0] = ssrFrameDistance_;     // SSR march distance (world)
    f.trace3[1] = ssrFrameThickness_;    // thickness: a ray passing further behind a surface is a miss (thin objects)
    // equal screen steps (+6 bisections); the fraction carries the per-frame SSR ray-offset seed (1/64 units)
    // when a temporal colour resolve averages it, else 0 (static pattern: no shimmer without history)
    f.trace3[2] = float(ssrFrameSteps_) +
        (post_ && post_->temporalColorResolve() ? float(ssrFrameSeed_++ % 64u) / 64.0f : 0.0f);
    f.trace3[3] = 0.08f;    // terrain shadow ray bias above the receiver (avoids self-shadowing on slopes)
    put3(f.sunColor, lighting.sunColor, 1);
    put3(f.skyColor, lighting.skyColor, lighting.tonemap ? 1.0f : 0.0f);   // w: tonemap switch of the lit shaders
    put3(f.groundColor, lighting.groundColor, lighting.srgbModels ? 2.0f : 1.0f);   // w: model output encoding (2 = sRGB)
    put3(f.fog, lighting.fogColor, lighting.fogDensity);
    put3(f.camPos, camPos_, graphTime_);
    const bool zeroToOne = dev_->info().clipDepthZeroToOne;
    f.shadow[0] = dev_->info().renderTargetFlipY ? 1.0f : 0.0f;
    f.shadow[1] = zeroToOne ? 1.0f : 0.5f;
    f.shadow[2] = zeroToOne ? 0.0f : 0.5f;
    f.shadow[3] = 1.0f / float(std::max(shadowSize_, 16));
    // More PCF samples preserve fine shadow silhouettes in wide penumbrae.
    // Low stays at four taps; medium/high retain the nine-sample blocker search.
    f.quality[0] = quality_ == ShadowQuality::High ? 24.0f : quality_ == ShadowQuality::Medium ? 12.0f : 4.0f;
    bool filterCapped = false;
    {
        // Maximum search/filter radius; PCSS can narrow contacts to half a texel.
        float radiusWorld = std::max(lighting.shadowSoftness, shadowTexelWorld_ * 1.5f);
        if (shadowMaxFilterTexels_ > 0.0f && radiusWorld > shadowTexelWorld_ * shadowMaxFilterTexels_) {
            radiusWorld = shadowTexelWorld_ * shadowMaxFilterTexels_;
            filterCapped = true;
        }
        // Low (4 fixed taps): a wide radius would show 4 offset copies, keep it around two texels
        if (quality_ == ShadowQuality::Low) radiusWorld = std::min(radiusWorld, shadowTexelWorld_ * 2.0f);
        f.quality[2] = radiusWorld / std::max(shadowExtent_, .01f);
        // Keep receiver displacement tied to resolution, not penumbra width: thin folds must not detach.
        f.quality[3] = shadowTexelWorld_ * shadowNormalBiasTexels_;
    }
    // Fractional tap count encodes temporal PCSS sampling without changing U1 layout.
    // This flag is active only for the HDR ScreenLighting TAA path; static PCF stays stable elsewhere.
    if (!forShadow && quality_ >= ShadowQuality::Medium && post_ && post_->temporalShadowResolve())
        f.quality[0] += 0.5f;
    else if (mobileShadowFilter_ && quality_ >= ShadowQuality::Medium)
        f.quality[0] = (quality_ == ShadowQuality::High ? 12.0f : 8.0f) + 0.75f;   // Shaders.h: fixed disk
    else if (mobileShadowFilter_ && quality_ == ShadowQuality::Low)
        f.quality[0] = 1.0f;   // one bilinear compare: Adreno 610 at 720p 65 -> 50 ms a frame against 4 taps
    const float tapsOverride = shadowTapOverride();
    if (tapsOverride > 0) f.quality[0] = tapsOverride;   // testing: 1 = one bilinear compare, 4 = fixed 4 taps, 8.75 = fixed 8-tap disk
    // A capped few-texel radius is covered by 12 taps (rotated under TAA): 24 cost ~4.5 ms at a soil close-up.
    else if (filterCapped && f.quality[0] > 12.0f) f.quality[0] = 12.0f + (f.quality[0] - std::floor(f.quality[0]));
    f.quality[1] = quality_ == ShadowQuality::Off || forShadow ? 0.0f : lighting.shadowContactHardening ? 2.0f : 1.0f;
    // A capped radius of a few texels leaves PCSS nothing to vary: skip its 9-tap blocker search
    // (36 raw depth fetches on a magnified receiver) and filter the fixed disk.
    if (filterCapped && f.quality[1] > 1.5f) f.quality[1] = 1.0f;
    // Active reflection probes (count 0 while the probes themselves are captured: one bounce, no feedback).
    if (!forShadow && !probeBakePass_) std::memcpy(f.reflectionProbe, probeUniforms_.data(), sizeof f.reflectionProbe);
    {   // far sun cascade: x on, y depth bias, z filter radius (far uv), w normal offset (world)
        std::memcpy(f.sunFarViewProj, farSampleViewProj_.m, sizeof f.sunFarViewProj);
        const bool far = farShadowActive_ && farSampleValid_ && !forShadow && !probeBakePass_ &&
                         quality_ != ShadowQuality::Off && quality_ != ShadowQuality::Low && f.quality[1] > 0.0f;
        const float texel = farSampleTexel_, extent = texel * float(std::max(farShadowSize_, 1));
        f.sunFar[0] = far ? 1.0f : 0.0f;
        f.sunFar[1] = 1.5f * texel / farSampleDepthRange_;
        f.sunFar[2] = std::clamp(lighting.shadowSoftness, texel * 1.5f, texel * 3.0f) / std::max(extent, 1.0f);
        f.sunFar[3] = texel * 1.5f;
    }
    static const bool noSample = [] { const char* e = std::getenv("AIVERSE_SHADOW_SAMPLE"); return e && *e == '0'; }();
    if (noSample) f.quality[1] = 0.0f;   // testing: the shadow pass runs, the lit shaders do not read it
    bool extended=false;
    if(!forShadow&&!snapshot&&sunVsmColourResourcesCurrent()){
        SunVsmExtendedFrameUniforms packet{};
        packet.base=f;
        const auto borrowed=currentBorrowedSunVsm();
        const auto binding=borrowed?borrowed->binding:sunVsmCasterPages_->bindingForFrame(dev_->gpuSubmissionFence());
        const auto& projection=borrowed?borrowed->projection:sunVsmReceiverFeedback_->projection();
        if(sunVsmPackSampling(binding,projection,binding.frameFence,
                              sceneW_,sceneH_,zeroToOne,shadowNormalBiasTexels_,packet.vsm)){
            if(noSample)packet.vsm.depthRange.w=0;
            dev_->setUniforms(1,&packet,sizeof packet);extended=true;
        }else closeSunVsmColour();
    }
    if(!extended)dev_->setUniforms(1, &f, sizeof f);
    if(snapshot) {
        static_assert(sizeof f<=4096);
        std::memcpy(snapshot->bytes.data(),&f,sizeof f);
        snapshot->size=sizeof f;snapshot->fence=dev_->gpuSubmissionFence();
        snapshot->shadow=shadowMap_;snapshot->hardwareCompare=hwShadowCompare_;
    }
}

bool Renderer3D::rebindCustomSunFrame(const CustomSunFrame& snapshot) {
    if(!dev_||!macroTileActiveViewEpoch_||!snapshot.fence||
       snapshot.fence!=dev_->gpuSubmissionFence()||snapshot.size!=sizeof(FrameUniforms)||
       snapshot.shadow!=shadowMap_||snapshot.hardwareCompare!=hwShadowCompare_||
       !dev_->gpuHealthy())return false;
    dev_->setUniforms(1,snapshot.bytes.data(),snapshot.size);
    bindShadowMap(0);
    return dev_->gpuHealthy();
}

void Renderer3D::bindShadowMap(int slot) {
    // Far cascade slot: always bound on devices that have it (the near map stands in while the
    // cascade is off; the shaders read it only when U1.sunFar.x is set).
    if (shadowMap_.valid() && dev_->maxFragmentTextureSlots() > kSunFarShadowSlot)
        dev_->setTexture(kSunFarShadowSlot, farShadowMap_.valid() ? farShadowMap_ : shadowMap_);
    if (!hwShadowCompare_ || !shadowMap_.valid()) { dev_->setTexture(slot, shadowMap_); return; }
    if (!shadowCompareSampler_.valid()) {
        gfx::SamplerDesc sd;
        sd.minFilter = sd.magFilter = gfx::Filter::Linear;   // hardware 2x2 PCF
        sd.mipFilter = gfx::SamplerMipFilter::None;
        sd.compare = true;
        sd.comparison = gfx::CompareFunction::LessEqual;      // lit when the receiver depth <= the stored depth
        shadowCompareSampler_ = dev_->createSampler(sd);
    }
    if (shadowCompareViewFor_ != shadowMap_.id) {
        if (shadowCompareView_.valid()) dev_->destroyTextureView(shadowCompareView_);
        gfx::TextureViewDesc vd;
        vd.aspect = gfx::TextureAspect::Depth;
        shadowCompareView_ = dev_->createTextureView(shadowMap_, vd);
        shadowCompareViewFor_ = shadowMap_.id;
    }
    if (!shadowCompareView_.valid() || !shadowCompareSampler_.valid() ||
        !dev_->bindTextureView(slot, shadowCompareView_, shadowCompareSampler_))
        dev_->setTexture(slot, shadowMap_);   // no compare view: shadows read wrong for this frame, never crash
}

void Renderer3D::bindLitFrame() {
    uploadFrameUniforms(false);
    bindShadowMap(0);
    lights.bind();
}

void Renderer3D::bindTraceTextures() {
    bindTrace(3);
    bindSceneTextures(4, 5);
}


// Sun shadow map: the ordinary opaque meshes, model casters and custom shadow callbacks in one depth pass.
// render() calls it first among the shadow passes (section shadow.sun).
void Renderer3D::renderSunShadowMap() {
    if (quality_ != ShadowQuality::Off && shadowMap_.valid()) {
        gfx::PassDesc sp;
        sp.depthTarget = shadowMap_;
        sp.clearColorEnabled = false;
        sp.clearDepthEnabled = true;
        dev_->beginPass(sp);
        dev_->setViewport({0, 0, shadowSize_, shadowSize_});
        dev_->setPipeline(shadowPipe_);
        uploadFrameUniforms(true);
        for (auto& it : items_) {
            if (it.flags & (kDrawNoCastShadow | kDrawUnlit) || it.color.w < 0.99f) continue;
            DrawUniforms u{};
            std::memcpy(u.model, it.model.m, sizeof u.model);
            dev_->setUniforms(0, &u, sizeof u);
            dev_->setVertexBuffer(it.mesh->vb);
            dev_->setIndexBuffer(it.mesh->ib);
            dev_->drawIndexed(it.mesh->indexCount);
            ++drawCalls_;
        }
        renderModels(0);
        for (auto& fn : customShadow_) fn(*dev_);
        dev_->endPass();
    }
}

} // namespace aiverse::render
