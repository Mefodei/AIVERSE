// SpectraFX opt-in homogeneous shared GPU particle arena.
//
// Several independent presentation emitters share ONE GPU particle storage
// pool, ONE evolution dispatch and ONE billboard draw. Each emitter still
// owns a spawn scheduler, pose and generation-safe CPU slot handles.
// Only effects with identical authored appearance and physical environment can
// inhabit an arena; heterogeneous effects remain in HybridPlayback.
// No authoritative ECS or network/save state is read or modified.
#pragma once
#include "engine/core/SceneRows.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "SpectraFxGpuParticleSlots.h"
#include "SpectraFxGpuSpawnScheduler.h"
#include "SpectraFxGpuLod.h"
#include "SpectraFxGpuBillboardRenderer.h"
#include "SpectraFxGpuCompaction.h"

namespace aiverse::fx {

// Two adjacent RGBA32F texels per physical slot (tint, then size).
// Callers start each publication with all-neutral texels. A stale
// generation is ignored even when its slot has been recycled.
template<class Alive>
inline void writeSharedLiveSlotAppearance(std::vector<render::float4>& texels,
        const std::vector<SpectraFxGpuParticleHandle>& handles,const LiveFxAppearance& value,Alive alive) {
    if(!value.valid())return;
    for(const auto h:handles){
        const size_t at=size_t(h.index)*2;
        if(!h.valid()||at+1>=texels.size()||!alive(h))continue;
        texels[at]={value.tint[0],value.tint[1],value.tint[2],value.tint[3]};
        texels[at+1]={value.size,1,1,1};
    }
}

class SpectraFxGpuSharedArena {
public:
    static constexpr size_t kMaxEmitterSources = 64;
    struct Config {
        uint32_t particles = 8192;
        SpectraFxGpuEnvironment environment{};
        SpectraFxGpuBillboardRenderer::Appearance appearance{};
        bool gpuIndirectCompaction = false;
    };
    struct EmitterConfig {
        SpectraFxGpuSpawnSettings spawn{};
        SpectraFxGpuLodSettings lod{};
        FxQuality quality = FxQuality::High;
    };
    struct Stats {
        uint64_t created = 0, removed = 0;
        uint64_t submitted = 0, rejected = 0;
        uint64_t gpuSteps = 0, gpuCompacted = 0, indirectUnavailable = 0;
        uint64_t appearanceUploads=0,appearanceUploadFailures=0;
    };

    SpectraFxGpuSharedArena() = default;
    SpectraFxGpuSharedArena(const SpectraFxGpuSharedArena&) = delete;
    SpectraFxGpuSharedArena& operator=(const SpectraFxGpuSharedArena&) = delete;
    ~SpectraFxGpuSharedArena() = default; // call shutdown before device destruction

    bool init(gfx::Device& device,Config config,
              gfx::ComputeHandle sharedEvolution={},
              gfx::ComputeHandle sharedCompaction={}) {
        shutdown();
        error_.clear();
        const auto& a=config.appearance;
        const auto validColor=[](render::float3 v) {
            return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z) &&
                   v.x>=0 && v.y>=0 && v.z>=0 &&
                   v.x<=8 && v.y<=8 && v.z<=8;
        };
        if(!config.particles || config.particles>SpectraFxGpuEvolution::kMaxParticles ||
           !SpectraFxGpuBillboardRenderer::validAppearance(a) ||
           !validColor(a.color)) {
            error_="SpectraFX shared arena capacity/appearance invalid";
            return false;
        }
        if(!slots_.init(device,config.particles,
                        config.environment.reportImpacts,
                        sharedEvolution,false,
                        SpectraFxGpuBillboardRenderer::requiresCrystalIdentity(config.appearance))) {
            error_="SpectraFX shared arena GPU storage initialization failed";
            return false;
        }
        if(!renderer_.init(device)||!renderer_.prepareAppearance(config.appearance)) {
            error_=renderer_.lastError();
            renderer_.release();
            slots_.shutdown();
            return false;
        }
        if(config.gpuIndirectCompaction &&
           !compact_.init(device,config.particles,sharedCompaction)) {
            // Keep the shared GPU arena usable even on Vulkan or when
            // Metal indirect compute resources cannot be created.
            ++stats_.indirectUnavailable;
        }
        device_=&device;
        config_=std::move(config);
        return true;
    }

    bool addEmitter(uint64_t generationSafeKey,EmitterConfig config,
                    render::float3 position={},render::float3 direction={0,1,0}) {
        if(!ready() || !generationSafeKey ||
           emitters_.size()>=kMaxEmitterSources ||
           emitters_.find(generationSafeKey)!=emitters_.end() ||
           !config.lod.validate() || !finite(position) || !finite(direction))
            return false;
        Emitter e;
        if(!SpectraFxGpuSpawnScheduler::configureState(e.scheduler,config.spawn)) return false;
        e.config=std::move(config);
        e.position=position;
        e.direction=direction;
        if(config_.appearance.shape==SpectraFxGpuBillboardRenderer::Shape::Billboard)LiveGpuFxAppearanceState::activate(e.appearance);
        emitters_.emplace(generationSafeKey,std::move(e));
        ++stats_.created;
        return true;
    }

    bool moveEmitter(uint64_t key,render::float3 position,
                     render::float3 direction={0,1,0}) {
        auto it=emitters_.find(key);
        if(it==emitters_.end() || !finite(position) || !finite(direction))
            return false;
        it->second.position=position;
        it->second.direction=direction;
        return true;
    }

    // If killExisting=false, old particles finish naturally after the source
    // is detached (their GPU slots retire automatically). Kill requires a
    // shared-buffer-safe point, outside compute and render encoders.
    bool removeEmitter(uint64_t key,bool killExisting=false) {
        auto it=emitters_.find(key);
        if(it==emitters_.end()) return false;
        if(killExisting) {
            if(!device_->canUpdateSharedBuffers()) return false;
            for(const auto& handle:it->second.particles) {
                if(slots_.alive(handle) && !slots_.kill(handle)) return false;
            }
        }
        if(it->second.appearance.value_!=LiveFxAppearance{})appearanceReady_=false;
        emitters_.erase(it);
        ++stats_.removed;
        return true;
    }

    // Source-global presentation budget only; valid for all compatible
    // emitters in this arena. The physical GPU buffer capacity is unchanged.
    void setGlobalQuality(FxQuality quality) {globalQuality_=quality;}
    FxQuality globalQuality() const {return globalQuality_;}
    void setExternalSpawnScale(float scale) {
        if(std::isfinite(scale))
            externalSpawnScale_=std::clamp(scale,0.0f,1.0f);
    }

    // Run ONCE for this arena each frame after beginFrame, before the scene
    // pass. All compatible sources share a single GPU compute dispatch.
    bool update(float dt,render::float3 cameraEye) {
        if(!ready() || !finite(cameraEye) || !std::isfinite(dt) ||
           dt<0 || dt>0.1f || !device_->canUpdateSharedBuffers()) return false;
        for(auto pair:emitters_) {
            auto& emitter=pair.second;
            // Bound retained handles by actively pruning dead/reused slots.
            auto& tracked=emitter.particles;
            tracked.erase(std::remove_if(tracked.begin(),tracked.end(),
                [this](SpectraFxGpuParticleHandle h) {return !slots_.alive(h);}),
                tracked.end());
            if(dt<=0) continue; // paused: no burst or new emissions
            const float distance=spectraFxDistance(cameraEye,emitter.position);
            const float spawnScale=spectraFxSpawnQualityScale(
                                   std::min(emitter.config.quality,globalQuality_)) *
                                   emitter.config.lod.spawnScale(distance) *
                                   externalSpawnScale_;
            const bool ok=SpectraFxGpuSpawnScheduler::tickState(emitter.scheduler,
                dt,emitter.position,emitter.direction,spawnScale,
                [this,&emitter](render::float3 pos,render::float3 vel,float life) {
                    auto h=slots_.emit({pos,vel,0,life});
                    if(!h.valid()) {++stats_.rejected;return false;}
                    emitter.particles.push_back(h);
                    ++stats_.submitted;
                    return true;
                });
            if(!ok) {error_="SpectraFX shared emitter spawn frame invalid";return false;}
        }
        if(!slots_.step(dt,config_.environment)) {
            error_="SpectraFX shared arena GPU evolution failed";
            return false;
        }
        ++stats_.gpuSteps;
        if(compact_.ready()) {
            if(compact_.prepare(slots_.evolution())) ++stats_.gpuCompacted;
            else ++stats_.indirectUnavailable;
        }
        // Optional appearance failures must not trigger simulation fallback.
        prepareLiveAppearanceFrame();
        return true;
    }

    std::vector<LiveSpawnEmissionTarget> liveSpawnEmissionTargets()const{
        std::vector<LiveSpawnEmissionTarget> result;
        if(!ready()||!device_->gpuHealthy())return result;
        for(const auto& [key,source]:emitters_)
            if(auto t=SpectraFxGpuSpawnScheduler::emissionTarget(source.scheduler,"Shared GPU scheduler source"))result.push_back(std::move(*t));
        return result;
    }
    std::optional<LiveSpawnEmissionTarget> liveSpawnEmissionTarget(uint64_t publication)const{
        if(!publication||!ready()||!device_->gpuHealthy())return {};
        for(const auto& [key,source]:emitters_)
            if(auto t=SpectraFxGpuSpawnScheduler::emissionTarget(source.scheduler,"Shared GPU scheduler source");t&&t->publication==publication)return t;
        return {};
    }
    bool publishLiveSpawnEmission(uint64_t publication,uint64_t version,const LiveSpawnEmission& value)noexcept{
        if(!publication||!ready()||!device_->gpuHealthy())return false;
        for(auto [key,source]:emitters_)
            if(SpectraFxGpuSpawnScheduler::publishEmission(source.scheduler,publication,version,value))return true;
        return false;
    }
    std::vector<LiveFxTarget> liveAppearanceTargets() const {
        std::vector<LiveFxTarget> result;
        if(!ready())return result;
        for(const auto& [key,source]:emitters_)if(auto t=target(source))result.push_back(std::move(*t));
        return result;
    }
    std::optional<LiveFxTarget> liveAppearanceTarget(uint64_t publication) const {
        if(!ready()||!publication)return {};
        for(const auto& [key,source]:emitters_)if(source.appearance.publication_==publication)return target(source);
        return {};
    }
    bool publishLiveAppearance(uint64_t publication,uint64_t version,const LiveFxAppearance& value) {
        if(!ready()||!publication)return false;
        SpectraFxGpuBillboardRenderer::Appearance composed;
        if(!SpectraFxGpuBillboardRenderer::composeLiveBillboard(config_.appearance,value,composed))return false;
        for(auto [key,source]:emitters_)if(source.appearance.publication_==publication){
            if(!liveCount(source)||!LiveGpuFxAppearanceState::publish(source.appearance,publication,version,value))return false;
            appearanceReady_=false;return true;
        }
        return false;
    }

    // Render-thread, outside encoders. Also called by paused presentation
    // refresh, without stepping the arena or consuming its spawn scheduler.
    bool prepareLiveAppearanceFrame() {
        appearanceEnabled_=false;
        bool edited=false;
        for(const auto& [key,source]:emitters_)if(source.appearance.value_!=LiveFxAppearance{}&&liveCount(source)){edited=true;break;}
        if(!edited){appearanceReady_=true;return true;}
        auto fail=[this]{
            ++stats_.appearanceUploadFailures;appearanceReady_=false;
            error_="SpectraFX shared per-slot appearance publication failed";return false;
        };
        if(!ready()||!device_->gpuHealthy()||!device_->canUpdateSharedBuffers()||!device_->gpuSubmissionFence())return fail();
        const int width=int(SpectraFxGpuEvolution::kTextureWidth)*2;
        const int height=int((capacity()+SpectraFxGpuEvolution::kTextureWidth-1)/SpectraFxGpuEvolution::kTextureWidth);
        const size_t count=size_t(width)*size_t(height);
        if(!appearanceTexture_.valid()){
            appearanceBudget_=device_->acquireGpuAllocationBudget();
            const size_t charge=count*sizeof(render::float4);
            if(!appearanceBudget_||!appearanceBudget_->reserve(charge))return fail();
            gfx::TextureDesc desc{};
            desc.width=width;desc.height=height;desc.format=gfx::PixelFormat::RGBA32F;
            desc.filter=gfx::Filter::Nearest;desc.label="SpectraFX shared slot appearance";
            appearanceTexture_=device_->createTexture(desc);
            if(!appearanceTexture_.valid()){appearanceBudget_->retire(charge,0);return fail();}
            appearanceCharge_=charge;
        }
        appearanceTexels_.assign(count,{1,1,1,1});
        for(const auto& [key,source]:emitters_)if(source.appearance.value_!=LiveFxAppearance{})
            writeSharedLiveSlotAppearance(appearanceTexels_,source.particles,source.appearance.value_,
                                          [this](auto h){return slots_.alive(h);});
        gfx::TextureUploadDesc upload{};
        upload.width=width;upload.height=height;upload.rowPitchBytes=width*int(sizeof(render::float4));
        upload.data=appearanceTexels_.data();
        appearanceFence_=std::max(appearanceFence_,device_->gpuSubmissionFence());
        if(!device_->updateTextureRegion(appearanceTexture_,upload))return fail();
        ++stats_.appearanceUploads;appearanceEnabled_=true;appearanceReady_=true;return true;
    }
    bool liveAppearanceReady() const noexcept{return appearanceReady_;}

    // One draw for all sources; compaction resolves the original slot
    // before sampling appearance. No position readback or per-source draw.
    bool render(const render::mat4& viewProj,
                render::float3 cameraRight,render::float3 cameraUp) {
        if(!appearanceReady_)return false;
        const bool ok=ready() && renderer_.draw(
            slots_.evolution(),viewProj,cameraRight,cameraUp,
            config_.appearance,compact_.ready()?&compact_:nullptr,nullptr,1.f,
            appearanceEnabled_?appearanceTexture_:gfx::TextureHandle{});
        if(appearanceEnabled_){
            appearanceFence_=std::max(appearanceFence_,device_->gpuSubmissionFence());
            if(!ok){appearanceReady_=false;error_="SpectraFX shared appearance draw failed";}
        }
        return ok;
    }

    bool ready() const {
        return device_ && slots_.evolution().ready() && renderer_.ready();
    }
    size_t emitterCount() const {return emitters_.size();}
    uint32_t aliveParticles() const {return slots_.activeCount();}
    uint32_t capacity() const {return slots_.capacity();}
    uint64_t nominalGpuBytes() const {
        if(!ready()) return 0;
        return slots_.evolution().nominalGpuBytes() +
               compact_.nominalGpuBytes()+appearanceCharge_;
    }
    const Stats& stats() const {return stats_;}
    const std::string& lastError() const {return error_;}
    const SpectraFxGpuParticleSlots& slots() const {return slots_;}

    void shutdown() {
        emitters_.clear();
        if(device_&&appearanceTexture_.valid())device_->destroyTexture(appearanceTexture_);
        if(appearanceBudget_&&appearanceCharge_){
            appearanceBudget_->retire(appearanceCharge_,appearanceFence_);
            if(device_)appearanceBudget_->collect(device_->gpuCompletedFence());
        }
        appearanceTexture_={};appearanceBudget_.reset();appearanceCharge_=0;appearanceFence_=0;
        appearanceTexels_.clear();appearanceReady_=true;appearanceEnabled_=false;
        compact_.release();
        renderer_.release();
        slots_.shutdown();
        device_=nullptr;
    }

private:
    struct Emitter {
        EmitterConfig config{};
        SpectraFxGpuSpawnState scheduler{};
        render::float3 position{},direction{0,1,0};
        std::vector<SpectraFxGpuParticleHandle> particles;
        LiveGpuFxAppearanceData appearance;
    };
    uint32_t liveCount(const Emitter& source) const {
        return uint32_t(std::count_if(source.particles.begin(),source.particles.end(),[this](auto h){return slots_.alive(h);}));
    }
    std::optional<LiveFxTarget> target(const Emitter& source) const {
        const auto count=liveCount(source);
        if(!source.appearance.publication_||!count)return {};
        return LiveFxTarget{-1,source.appearance.publication_,source.appearance.version_,
                            source.appearance.value_,count,"Shared GPU billboard source"};
    }
    static bool finite(render::float3 v) {
        return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);
    }
    gfx::Device* device_=nullptr;
    Config config_{};
    SpectraFxGpuParticleSlots slots_{};
    SpectraFxGpuBillboardRenderer renderer_{};
    SpectraFxGpuCompaction compact_{};
    gfx::TextureHandle appearanceTexture_{};
    std::shared_ptr<gfx::GpuAllocationBudget> appearanceBudget_;
    std::vector<render::float4> appearanceTexels_;
    size_t appearanceCharge_=0;
    uint64_t appearanceFence_=0;
    bool appearanceReady_=true,appearanceEnabled_=false;
    view::OrderedSceneRows<Emitter> emitters_;
    Stats stats_{};
    float externalSpawnScale_=1.0f;
    FxQuality globalQuality_=FxQuality::High;
    std::string error_;
};

} // namespace aiverse::fx
