// Shared presentation owner for dense volume instances. No ECS or game dependency.
#pragma once
#include "SpectraGpuVolumeRenderer.h"
#include "SpectraFunctionalSceneScheduler.h"
#include "SpectraVolumeGraph.h"
#include "SpectraGraphRuntime.h"
#include "SpectraSceneVolumetricParticles.h"
#include <map>
#include <array>
#include <set>
#include <memory>
#include <string>

namespace aiverse::spectra::volume {
// Main renderer plus a bounded set of isolated secondary view renderers.
// Releasing a renderer uses its existing fence-retired allocation ledger.
class VolumeViewRenderers {
public:
    static constexpr size_t secondaryCapacity=4;
    GpuVolumeRenderer* acquire(uint64_t key){
        if(!key)return &primary_;
        for(auto& slot:secondary_)if(slot.renderer&&slot.view==key)return slot.renderer.get();
        for(auto& slot:secondary_)if(!slot.renderer){
            slot.renderer=std::make_unique<GpuVolumeRenderer>();
            slot.view=key;
            return slot.renderer.get();
        }
        return nullptr;
    }
    void retain(const std::set<uint64_t>& live){
        for(auto& slot:secondary_)if(slot.renderer&&!live.contains(slot.view))slot={};
    }
    void shutdown(){primary_.shutdown();for(auto& slot:secondary_)slot={};}
    size_t allocatedBytes()const{
        size_t n=primary_.allocatedBytes();
        for(const auto& slot:secondary_)if(slot.renderer)n+=slot.renderer->allocatedBytes();
        return n;
    }
private:
    // Device leases are bounded by the number of views, independent of scene entities.
    struct ViewSlot { uint64_t view=0; std::unique_ptr<GpuVolumeRenderer> renderer; };
    GpuVolumeRenderer primary_;
    std::array<ViewSlot,secondaryCapacity> secondary_{};
};
class VolumeInstance final {
public:
    bool init(gfx::Device& device,const Asset& asset,float3 anchor={},const fx::SdfResourceReader& reader={},float scale=1.f,const functional::SceneFunctionalAsset* analytic=nullptr){
        if(!between(scale,.001f,100.f)||!validAttachment(asset.attachment)||!supportsVolumeRender(device)||!bounded(anchor,1e6f)||!between(asset.physisWindResponse,0,20)||!between(asset.physisGravityBlend,0,1)){error_="Invalid volume anchor or GPU backend";return false;}
        std::optional<functional::SceneFunctionalAsset> analyticPlaced;
        if(analytic){
            analyticPlaced=*analytic;auto& def=analyticPlaced->definition;
            def.origin=anchor+def.origin*scale;def.drift=def.drift*scale;def.scale*=scale;
            if(!analyticPlaced->valid()){error_="Invalid placed functional field";return false;}
        }
        Asset placed=asset;placed.simulation.origin=placed.simulation.origin*scale+anchor;
        placed.simulation.cellSize*=scale;
        const auto place=[&](Source& s){s.position=s.position*scale+anchor;s.radius*=scale;};
        for(auto& s:placed.sources)place(s);
        if(placed.impulse)place(*placed.impulse);
        for(auto& light:placed.lights){light.position=light.position*scale+anchor;light.radius*=scale;}
        RenderSettings lighting;
        lighting.steps=std::max(64u,placed.simulation.dimension);
        for(const auto& light:placed.lights){
            PointLight point;
            point.position=light.position;point.color=light.color;
            point.radius=light.radius;point.intensity=light.intensity;
            lighting.pointLights.push_back(point);
        }
        if(!lighting.valid()){error_="Invalid placed volume lighting";return false;}
        fx::StaticSdfVolume sdf;
        if(!placed.obstacle.empty()){
            if(!reader){error_="Volume obstacle requires a resource reader";return false;}
            if(!fx::loadSdfBinary(placed.obstacle,reader,sdf,error_))return false;
            sdf.origin=sdf.origin*scale+anchor;sdf.spacing*=scale;
            // Only the sign is used to build the local solid mask.
        }
        if(!placed.simulation.valid()||!placed.material.valid()||placed.sources.size()>kMaxSources||
           (placed.impulse&&(!placed.impulse->valid()||!between(placed.impulseSeconds,.001f,1.f)))){
            error_="Invalid placed volume";return false;
        }
        for(const auto& s:placed.sources)if(!s.valid()){error_="Invalid placed source";return false;}
        auto next=std::make_unique<GpuGasGrid>();
        if(!next->init(device,placed.simulation,sdf)||!next->setSources(placed.sources)){
            error_=next->error();return false;
        }
        if(placed.impulse&&!next->queueImpulse(*placed.impulse,placed.impulseSeconds)){
            error_="Volume impulse rejected";return false;
        }
        renderer_.shutdown();grid_=std::move(next);asset_=std::move(placed);settings_=std::move(lighting);
        anchor_=anchor;analytic_=std::move(analyticPlaced);analyticTicks_=0;deposits_.clear();liveAppearance_.activate();error_.clear();return true;
    }
    // A trail moves injection and lights within the original grid. Follow carries the whole field.
    bool follow(float3 anchor){
        if(asset_.attachment=="world")return true;
        if(!grid_||!bounded(anchor,1e6f))return false;
        const auto delta=anchor-anchor_;
        if(delta.x==0&&delta.y==0&&delta.z==0)return true;
        auto next=asset_;auto analyticNext=analytic_;
        if(analyticNext){analyticNext->definition.origin=analyticNext->definition.origin+delta;if(!analyticNext->valid())return false;}
        if(next.attachment=="follow")next.simulation.origin=next.simulation.origin+delta;
        if(!next.simulation.valid())return false;
        for(auto& s:next.sources){s.position=s.position+delta;if(!s.valid())return false;}
        if(next.impulse){next.impulse->position=next.impulse->position+delta;if(!next.impulse->valid())return false;}
        for(auto& light:next.lights){light.position=light.position+delta;if(!light.valid())return false;}
        // Transient deposits are explicitly world-space, not authored local sources.
        if(next.attachment=="follow"){
            if(!grid_->translate(delta))return false;
        }else if(!grid_->translateQueuedImpulse(delta))return false;
        asset_=std::move(next);analytic_=std::move(analyticNext);
        for(size_t i=0;i<asset_.lights.size();++i)settings_.pointLights[i].position=asset_.lights[i].position;
        anchor_=anchor;return true;
    }
    void shutdown(){liveAppearance_.reset();renderer_.shutdown();grid_.reset();analytic_.reset();analyticTicks_=0;asset_={};settings_={};deposits_.clear();error_.clear();}
    bool step(){
        if(!grid_){error_="No volume";return false;}
        auto sources=asset_.sources;
        sources.insert(sources.end(),deposits_.begin(),deposits_.end());
        if(!grid_->setSources(sources)||!grid_->step()){error_=grid_->error();return false;}
        deposits_.clear();if(analytic_&&analyticTicks_<uint64_t(functional::kMaxTime*60))++analyticTicks_;return true;
    }
    bool clear(bool retrigger){
        if(!grid_||!grid_->clear()){error_=grid_?grid_->error():"No volume";return false;}
        deposits_.clear();analyticTicks_=0;liveAppearance_.activate();
        return !retrigger||!asset_.impulse||trigger();
    }
    bool trigger(){return grid_&&asset_.impulse&&(grid_->impulsePending()||grid_->queueImpulse(*asset_.impulse,asset_.impulseSeconds));}
    // Render-owner API: update authored continuous sources with transient particle
    // deposits for one accepted tick. A failed step retains deposits for retry.
    bool deposit(const Source& source){
        if(!grid_||!source.valid()||asset_.sources.size()+deposits_.size()>=kMaxSources)return false;
        deposits_.push_back(source);return true;
    }
    // PHYSIS wind channels are velocity, not acceleration. Convert to an
    // authored acceleration approximation using a response (1/s).
    // Missing or invalid vectors restore authored values, never stale fields.
    void applyEnvironment(const DataInterfaceRegistry* registry){
        if(!grid_)return;
        auto wind=asset_.simulation.wind,gravity=asset_.simulation.gravity;
        const auto at=center();
        const auto sample=[&](const char* x,const char* y,const char* z,float3& v){
            return registry&&registry->sample("physis",x,at,v.x)&&
                registry->sample("physis",y,at,v.y)&&registry->sample("physis",z,at,v.z)&&bounded(v,1e4f);
        };
        float3 v{};
        if(asset_.physisWindResponse>0&&sample("wind_x","wind_y","wind_z",v)){
            wind=wind+v*asset_.physisWindResponse;
            wind={std::clamp(wind.x,-100.f,100.f),std::clamp(wind.y,-100.f,100.f),std::clamp(wind.z,-100.f,100.f)};
        }
        if(asset_.physisGravityBlend>0&&sample("gravity_x","gravity_y","gravity_z",v)&&bounded(v,100))
            gravity=gravity+(v-gravity)*asset_.physisGravityBlend;
        grid_->setWind(wind);grid_->setGravity(gravity);
    }
    bool hasImpulse()const{return bool(asset_.impulse);}
    bool published()const{return grid_&&grid_->published();}
    const std::string& error()const{return error_;}
    float3 center()const{
        const auto& c=asset_.simulation;const float half=c.cellSize*float(c.dimension)*.5f;
        return c.origin+float3{half,half,half};
    }
    size_t bytes()const{return (grid_?grid_->stats().allocatedBytes:0)+renderer_.allocatedBytes();}
    GpuGasGrid* grid(){return grid_.get();}
    gfx::TextureHandle draw(gfx::Device& d,const render::PostFrame& f,gfx::TextureHandle color,gfx::TextureHandle depth,uint64_t viewKey=0){
        if(!published())return {};
        if(analytic_)return drawMixed(d,f,color,depth,*analytic_,float(analyticTicks_)/60.f,viewKey);
        Material material;
        const auto& value=liveAppearance_.value();
        if(!composeLiveVolumeMaterial(asset_.material,value,material))return {};
        auto* renderer=renderer_.acquire(viewKey);if(!renderer){error_="Volume view capacity reached";return {};}
        auto out=renderer->draw(d,*grid_,f,color,depth,material,settings_,
                                {value.tint[0],value.tint[1],value.tint[2]});
        if(!out.valid())error_=renderer->error();
        return out;
    }
    gfx::TextureHandle drawMixed(gfx::Device& d,const render::PostFrame& f,gfx::TextureHandle color,gfx::TextureHandle depth,
            const functional::SceneFunctionalAsset& source,float seconds,uint64_t viewKey=0){
        if(!published())return {};
        // Live optical override applies to the shared material; analytic
        // paths carry no embers, so no separate ember tint is needed.
        Material material;
        if(!composeLiveVolumeMaterial(asset_.material,liveAppearance_.value(),material))return {};
        auto* renderer=renderer_.acquire(viewKey);if(!renderer){error_="Volume view capacity reached";return {};}
        auto settings=settings_;settings.filteredContinuousLod=source.filtered;settings.filteredFirstTransition=source.filtered;
        // Independent authored branches add their coefficients. Do not silently
        // gate the analytic effect by gas temperature or alter its transport.
        functional::HybridSettings mix;mix.gasDensity=1;mix.gasEmission=1;mix.functionDensity=1;mix.functionEmission=1;
        mix.heatCoupling=0;mix.flowSeconds=0;mix.maxFlowOffset=0;
        auto out=renderer->drawHybridContinuous(d,*grid_,source.definition,seconds,source.level,f,color,depth,material,settings,mix);
        if(!out.valid())error_=renderer->error();
        return out;
    }
    void retainViews(const std::set<uint64_t>& live){renderer_.retain(live);}
    const RenderSettings& renderSettings()const{return settings_;}
    std::optional<fx::LiveFxTarget> liveAppearanceTarget(const std::string& name) const {
        if(!published()||!liveAppearance_.publication())return {};
        const auto d=asset_.simulation.dimension;
        return fx::LiveFxTarget{-1,liveAppearance_.publication(),liveAppearance_.version(),
                                liveAppearance_.value(),0,name,d*d*d};
    }
    bool publishLiveAppearance(uint64_t publication,uint64_t version,const fx::LiveFxAppearance& value) {
        Material composed;
        return published()&&composeLiveVolumeMaterial(asset_.material,value,composed)&&
               liveAppearance_.publish(publication,version,value);
    }
    const fx::LiveFxAppearance& liveAppearance()const noexcept{return liveAppearance_.value();}
    bool setRenderSettings(const RenderSettings& settings){if(!settings.valid())return false;settings_=settings;return true;}
private:
    std::unique_ptr<GpuGasGrid> grid_;
    std::optional<functional::SceneFunctionalAsset> analytic_;
    uint64_t analyticTicks_=0;
    VolumeViewRenderers renderer_;
    Asset asset_;
    fx::LiveGpuFxAppearanceState liveAppearance_{};
    std::vector<Source> deposits_;
    RenderSettings settings_;
    float3 anchor_{};
    std::string error_;
};
struct SceneHybridDefinition {
    Json graph;
    ParticleVolumeCoupling coupling;
    bool particleDepthAware=false;
};
struct SceneVolumeSource {
    std::string identity,effect;
    uint32_t revision=0;
    float3 anchor{};
    const Asset* asset=nullptr; // borrowed only during synchronize
    const SceneHybridDefinition* hybrid=nullptr;
    float3 direction{0,1,0};
    std::map<std::string,float> parameters;
    float scale=1.f;
    const functional::SceneFunctionalAsset* analytic=nullptr; // borrowed during synchronize
};
// A single scene entry publishes one optical value. Both required render
// contributions must be encoded successfully before preview verification.
// This gate also covers a neutral rollback and an omitted HDR contributor.
struct LiveVolumeAppearanceDrawGate {
    bool gasPending=false,particlesPending=false;
    void begin(bool coupled)noexcept{gasPending=true;particlesPending=coupled;}
    void gasDrawn(bool ok)noexcept{if(ok)gasPending=false;}
    void particlesDrawn(bool ok)noexcept{if(ok)particlesPending=false;}
    bool ready()const noexcept{return !gasPending&&!particlesPending;}
};
// Fixed-anchor, bounded scene presentation pool. Source revision changes
// recreate volume; ordinary moving poses do NOT reset the gas every frame.
class SceneVolumeWorld final {
public:
    static constexpr size_t capacity=4;
    void clear(){entries_.clear();depthTarget_.clear();functional_.clear();functionalRenderer_.shutdown();functionalStats_={};error_.clear();effectErrors_.clear();}
    bool active()const{return !entries_.empty()||functional_.size()!=0;}
    bool renderable()const{if(functional_.size())return true;for(const auto& [id,e]:entries_)if(e.instance->published())return true;return false;}
    bool hasDepthParticles()const{for(const auto& [id,e]:entries_)if(e.particles&&e.particleDepthAware&&!e.failed)return true;return false;}
    const std::string& error()const{return error_;}
    // Latest failure per authored effect name (admission, tick or HDR draw).
    // A later successful draw of that effect removes its entry. Functional
    // batch failures use kFunctionalBatchKey. Hosts must surface these.
    static constexpr const char* kFunctionalBatchKey="(functional batch)";
    const std::map<std::string,std::string>& effectErrors()const{return effectErrors_;}
    size_t size()const{return entries_.size();}
    size_t bytes()const{size_t n=functionalRenderer_.allocatedBytes();for(const auto& [id,e]:entries_)n+=e.instance->bytes();return n;}
    bool registerFunctionalAsset(const std::string& name,const functional::SceneFunctionalAsset& asset){return functional_.registerAsset(name,asset);}
    bool hasFunctionalAsset(const std::string& name)const{return functional_.hasAsset(name);}
    const functional::SceneFunctionalAsset* functionalAsset(const std::string& name)const{return functional_.asset(name);}
    void unregisterFunctionalAsset(const std::string& name){functional_.unregisterAsset(name);}
    bool synchronizeFunctional(const std::vector<functional::SceneFunctionalSource>& rows){
        if(!functional_.synchronize(rows)){error_="Invalid functional scene snapshot";return false;}return true;
    }
    const functional::SceneFunctionalStats& functionalStats()const{return functionalStats_;}
    // Native host config, shared for all admitted functional media.
    bool setFunctionalSettings(const Material& material,const RenderSettings& settings){
        if(!material.valid()||!settings.valid()||settings.screenQualityState||settings.spatialFunctionCulling||
           settings.filteredContinuousLod||settings.filteredFirstTransition)return false;
        functionalMaterial_=material;functionalSettings_=settings;return true;
    }
    void synchronize(gfx::Device& d,const std::vector<SceneVolumeSource>& rows,const fx::SdfResourceReader& reader){
        error_.clear();effectErrors_.clear();std::map<std::string,const SceneVolumeSource*> desired;
        for(const auto& row:rows)if(!row.identity.empty()&&row.asset&&bounded(row.anchor,1e6f)&&between(row.scale,.001f,100.f))desired.emplace(row.identity,&row);
        for(auto it=entries_.begin();it!=entries_.end();){
            auto found=desired.find(it->first);
            if(found==desired.end()||found->second->revision!=it->second.revision||
               found->second->effect!=it->second.effect||found->second->scale!=it->second.scale||
               bool(found->second->analytic)!=it->second.hasAnalytic||
               bool(found->second->hybrid)!=bool(it->second.particles)||
               (found->second->hybrid&&found->second->hybrid->particleDepthAware!=it->second.particleDepthAware))it=entries_.erase(it);
            else {
                if(!it->second.instance->follow(found->second->anchor)){error_="Invalid volume follow transform";it=entries_.erase(it);}
                else ++it;
            }
        }
        size_t attempts=0;
        for(const auto& [id,row]:desired){
            if(entries_.count(id))continue;
            if(attempts++>=capacity){error_="Scene volume admission work limit";break;}
            if(entries_.size()>=capacity){error_="Scene volume capacity reached";break;}
            auto instance=std::make_unique<VolumeInstance>();
            if(row->hybrid&&row->scale!=1.f){error_="Coupled scene particles require unit scale";effectErrors_[row->effect]=error_;continue;}
            if(!instance->init(d,*row->asset,row->anchor,reader,row->scale,row->analytic)){error_=instance->error();effectErrors_[row->effect]=error_;continue;}
            std::unique_ptr<GraphRuntime> particles;
            ParticleVolumeCoupling coupling;
            if(row->hybrid){
                coupling=row->hybrid->coupling;
                GraphRuntimeOptions options;options.preference=ComputePreference::RequireGpu;
                options.gpuProgram=true;options.proceduralBillboards=true;options.sdfReader=reader;
                particles=std::make_unique<GraphRuntime>();
                if(!particles->initGraph(&d,row->hybrid->graph,Json::object(),options)||
                   !particles->dataInterfaceBindings().empty()){
                    error_="Scene hybrid requires a compatible dedicated GPU graph without live data interfaces";effectErrors_[row->effect]=error_;continue;
                }
                bool valid=true;
                for(const auto& [name,value]:row->parameters)
                    if(!particles->setNamedProgramParameter(name,value,false)){valid=false;break;}
                if(!valid||!particles->burstAt(row->anchor,row->direction)){
                    error_="Scene hybrid initial burst rejected";effectErrors_[row->effect]=error_;continue;
                }
            }
            entries_.emplace(id,Entry{row->effect,row->revision,0,std::move(instance),std::move(particles),coupling,false,row->scale,row->hybrid&&row->hybrid->particleDepthAware,bool(row->analytic)});
        }
    }
    // One publication for the gas and its coupled dedicated graph, never
    // separate revisions. No coupling parameter or particle state changes.
    std::vector<fx::LiveFxTarget> liveAppearanceTargets() const {
        std::vector<fx::LiveFxTarget> result;
        for(const auto& [id,e]:entries_)if(auto t=target(e))result.push_back(std::move(*t));
        return result;
    }
    std::optional<fx::LiveFxTarget> liveAppearanceTarget(uint64_t publication) const {
        if(!publication)return {};
        for(const auto& [id,e]:entries_)if(auto t=target(e);t&&t->publication==publication)return t;
        return {};
    }
    bool publishLiveAppearance(uint64_t publication,uint64_t version,const fx::LiveFxAppearance& value) {
        if(!publication||!ComputeParticles::validLiveVolumeAppearance(value))return false;
        for(auto& [id,e]:entries_){
            const auto t=target(e);
            if(!t||t->publication!=publication||t->version!=version)continue;
            if(!e.instance->publishLiveAppearance(publication,version,value))return false;
            e.appearanceDraw.begin(bool(e.particles));return true;
        }
        return false;
    }
    bool liveAppearanceFrameReady()const noexcept{
        for(const auto& [id,e]:entries_)if(!e.appearanceDraw.ready())return false;
        return true;
    }
    // Explicit world-space particle deposit into a named resident volume.
    bool deposit(const std::string& identity,const Source& source){
        auto it=entries_.find(identity);
        return it!=entries_.end()&&it->second.instance->deposit(source);
    }
    // Borrowed GPU view for ordered particle compute; never read back here.
    GpuVolumeView view(const std::string& identity){
        auto it=entries_.find(identity);
        if(it==entries_.end())return {};
        auto* grid=it->second.instance->grid();
        return grid?grid->view():GpuVolumeView{};
    }
    void applyEnvironment(const DataInterfaceRegistry* registry){
        for(auto& [id,e]:entries_)e.instance->applyEnvironment(registry);
    }
    void setView(const fx::SpectraFxView& view){
        for(auto& [id,e]:entries_)if(e.particles)e.particles->setView(view);
    }
    void drawParticles(const fx::FxFog& fog={},render::Renderer3D* renderer=nullptr){
        for(auto& [id,e]:entries_)if(e.particles&&!e.failed&&!e.particleDepthAware){
            const auto& value=e.instance->liveAppearance();
            if(e.appearanceDraw.particlesPending||value!=fx::LiveFxAppearance{}){
                const bool ok=e.particles->drawLiveCoupled(fog,value);
                e.appearanceDraw.particlesDrawn(ok);
                if(!ok&&e.appearanceDraw.particlesPending)error_="Coupled LivePatch particle draw refused";
            }else e.particles->draw(fog,renderer);
        }
    }
    void step(float dt){
        if(!std::isfinite(dt)||dt<0)return;
        functional_.advance(dt);
        for(auto& [id,e]:entries_){
            if(e.failed)continue;
            e.phase=std::min(4.f*kTick,e.phase+std::min(dt,.1f));
            // Initialize a paused instance with an empty field; do not advance time.
            if(!e.instance->published()&&e.phase<kTick)continue;
            for(unsigned ticks=0;ticks<4&&e.phase>=kTick;++ticks){
                if(!e.instance->step()){error_=e.instance->error();effectErrors_[e.effect]=error_;break;}
                if(e.particles&&!e.particles->stepWithVolume(kTick,*e.instance->grid(),e.coupling.drag,e.coupling.deposit)){
                    error_=e.particles->reason();effectErrors_[e.effect]=error_;e.failed=true;break;
                }
                e.phase-=kTick;
            }
        }
    }
    void retainViews(const std::set<uint64_t>& live){functionalRenderer_.retain(live);for(auto& item:entries_)item.second.instance->retainViews(live);}
    gfx::TextureHandle compose(gfx::Device& d,const render::PostFrame& f,gfx::TextureHandle color,gfx::TextureHandle depth,uint64_t viewKey=0){
        std::array<Entry*,capacity> order{};size_t n=0;
        for(auto& [id,e]:entries_)if(e.instance->published())order[n++]=&e;
        const auto distance=[&](Entry* e){auto p=e->instance->center()-f.cameraPos;return render::dot(p,p);};
        // Stable tie order from identity; sequential approximate composition.
        std::stable_sort(order.begin(),order.begin()+n,[&](auto* a,auto* b){return distance(a)>distance(b);});
        auto result=color;
        for(size_t i=0;i<n;++i){
            auto& e=*order[i];
            auto next=e.instance->draw(d,f,result,depth,viewKey);
            e.appearanceDraw.gasDrawn(next.valid());
            if(next.valid()){result=next;effectErrors_.erase(e.effect);}
            else{error_=e.instance->error();if(error_.empty())error_="Volume draw produced no HDR output";effectErrors_[e.effect]=error_;}
        }
        functionalStats_={};
        if(functional_.size()&&f.width>0&&f.height>0){
            functional::SceneFunctionalPlan plan;
            if(functional_.plan(f.viewProj,f.cameraPos,uint32_t(f.width),uint32_t(f.height),
                    functionalSettings_.screenQuality,functionalSettings_.steps,functionalSettings_.shadowSteps,plan)){
                functionalStats_=plan.stats;
                if(plan.count){
                    auto settings=functionalSettings_;
                    // Per-source LOD already resolved by the scheduler.
                    if(settings.screenQuality.enabled)settings.batchMinPrimarySteps=std::max(settings.batchMinPrimarySteps,settings.screenQuality.minSteps);
                    settings.screenQuality.enabled=false;settings.steps=plan.primarySteps;settings.shadowSteps=plan.shadowSteps;
                    const auto sources=plan.sources();
                    auto* renderer=functionalRenderer_.acquire(viewKey);
                    if(renderer){
                        auto next=renderer->drawFunctionalBatch(d,sources.data(),plan.count,f,result,depth,functionalMaterial_,settings);
                        if(next.valid()){result=next;effectErrors_.erase(kFunctionalBatchKey);}
                        else{error_=renderer->error();effectErrors_[kFunctionalBatchKey]=error_;}
                    }else error_="Functional secondary view capacity reached";
                }
            }else{error_="Functional scene plan rejected";effectErrors_[kFunctionalBatchKey]=error_;}
        }
        // Depth-aware particle runtime still uses the primary prepared camera.
        if(!viewKey&&hasDepthParticles()){
            auto particles=depthTarget_.compose(d,f,result,depth,[&](gfx::TextureHandle sampledDepth){
                bool ok=true;
                for(auto& [id,e]:entries_)if(e.particles&&e.particleDepthAware&&!e.failed){
                    const auto& value=e.instance->liveAppearance();
                    const bool edited=e.appearanceDraw.particlesPending||value!=fx::LiveFxAppearance{};
                    // Once the accepted effect naturally expires, keep the
                    // normal empty-draw behavior. A pending preview cannot
                    // claim that an unavailable particle contribution drew.
                    const bool canDraw=e.particles->liveCoupledAppearanceEligible(true);
                    const bool drawn=edited&&(canDraw||e.appearanceDraw.particlesPending)?
                        e.particles->drawLiveCoupledDepth(sampledDepth,value):
                        e.particles->drawWithVolumeDepth(sampledDepth);
                    if(!drawn){error_=e.particles->reason();ok=false;}
                }
                return ok;
            });
            if(particles.valid()){
                result=particles;
                for(auto& [id,e]:entries_)if(e.particles&&e.particleDepthAware&&!e.failed)
                    e.appearanceDraw.particlesDrawn(true);
            }else if(error_.empty())error_=depthTarget_.error();
        }
        return result==color?gfx::TextureHandle{}:result;
    }
private:
    struct Entry{
        std::string effect;uint32_t revision;float phase;
        std::unique_ptr<VolumeInstance> instance;std::unique_ptr<GraphRuntime> particles;
        ParticleVolumeCoupling coupling;bool failed;float scale;bool particleDepthAware;bool hasAnalytic;
        LiveVolumeAppearanceDrawGate appearanceDraw{};
    };
    static std::optional<fx::LiveFxTarget> target(const Entry& e){
        if(e.failed)return {};
        if(e.particles&&!e.particles->liveCoupledAppearanceEligible(e.particleDepthAware))return {};
        auto t=e.instance->liveAppearanceTarget(e.effect);
        if(t&&e.particles)t->name+=" (coupled gas + particles)";
        return t;
    }
    std::map<std::string,Entry> entries_;
    functional::SceneFunctionalScheduler functional_;
    VolumeViewRenderers functionalRenderer_;
    Material functionalMaterial_{};
    RenderSettings functionalSettings_=[](){RenderSettings s;s.screenQuality.enabled=true;return s;}();
    functional::SceneFunctionalStats functionalStats_{};
    spectra::VolumetricParticleDepthTarget depthTarget_;
    std::map<std::string,std::string> effectErrors_;
    std::string error_;
};
}
