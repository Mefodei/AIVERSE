// Particle effects in the game client: one ParticleSystem + the RTS event bridge, fed from the
// match each frame. Kept in its own file so the client only calls a handful of methods.
#pragma once
#include "engine/view/game/GameViewScript.h"
#ifdef AIVERSE_CLIENT_NO_FX
#include <cstdio>
#include <string>
#include "engine/render/Renderer3D.h"
#include "engine/view/game/GameView.h"
namespace aiverse::render { class Prisma; }
namespace aiverse::client {
class ClientFx {
public:
    void setGpuDeviceLease(render::RenderDeviceLifetime::Lease) {}
    void init(gfx::Device&, const game::Rules&) {}
    void shutdown() {}
    void startMatch(Simulation&, uint8_t, const game::GameView&, const game::MapGrid&) {}
    void configureEntityEffects(const Json&, const Json&) {}
    void stopMatch() {}
    void setPlanetView(const game::GameView*) {}
    void update(Simulation&, const game::GameScene&, const render::Camera&, const render::mat4&, int, int, float) {}
    void drawModels(render::Renderer3D&) {}
    void drawChainBeams(render::Renderer3D&, const render::Camera&) const {}
    void addLights(render::LightSystem&) {}
    void prepareGpuFrame(float, const render::Camera&) {}
    bool prepareGpuLiveAppearanceFrame(){return true;}
    bool gpuLiveAppearanceFrameReady()const{return true;}
    void renderPreparedGraphPool(const render::Lighting&,render::Renderer3D*){}
    void prepareGraphGpuFrame(Simulation&,const game::GameScene&,const render::Camera&,const render::mat4&,int,int,float) {}
    void contributeVolumes(render::Prisma&,uint64_t=0) {}
    void retainVolumeViews(const std::vector<Entity>&) {}
    void renderGpu(const render::mat4&, const render::Camera&) {}
    void render(const render::Lighting&,render::Renderer3D* = nullptr) {}
    void renderPrepared(const render::Camera3D&, const render::mat4&, int, int, const render::Lighting&,render::Renderer3D* = nullptr) {}
    int quality() const { return 0; }
    void setQuality(int) {}
    void scriptEffect(const game::ViewRequest&) {}
    void playEffect(const std::string&, float, float, float) {
        static bool warned = false;
        if (!warned) { warned = true; std::fprintf(stderr, "[fx] effect requested, but this client was built without the fx module\n"); }
    }
    bool hasReactiveGeometry() const { return false; }
    void renderReactive(gfx::Device&, gfx::TextureHandle, int, int) {}
    render::GpuOwnedMemoryStats ownedGpuMemoryStats() const { return {}; }
};
} // namespace aiverse::client
#else
#include "engine/fx/ParticleSystem.h"
#include "engine/fx/SpectraSceneVolumeWorld.h"
#include "engine/fx/SpectraSceneVolumetricParticles.h"
#include "engine/render/Prisma.h"
#include "engine/fx/AnimatedModelEffectView.h"
#include "engine/fx/SpectraFxGpuRoutes.h"
#include "engine/core/SceneRows.h"
#include "ClientFxEvents.h"
#include "engine/fx/SpectraFxEntityEffects.h"
#include <deque>
#include <unordered_map>
#include <memory>
#include <unordered_set>
#include "engine/render/Renderer3D.h"
#include "engine/render/TextureCache.h"
#include "engine/fx/GameFx.h"
#include "engine/world/SpectraLiveFields.h"
#include "libraries/include/aiverselib/mechanics/SpectraSourceMirror.h"
#include "libraries/include/aiverselib/mechanics/SpectraGpuAttachmentEcsAdapter.h"
#include "engine/view/game/GameView.h"

namespace aiverse::client {

class ClientFx {
public:
    void setGpuDeviceLease(render::RenderDeviceLifetime::Lease lease) {
        modelView_.setGpuDeviceLease(lease);
        ps_.setGpuDeviceLease(std::move(lease));
    }
    void init(gfx::Device& dev, const game::Rules& rules);
    void shutdown();
    void startMatch(Simulation& sim, uint8_t viewer, const game::GameView& view, const game::MapGrid& grid);
    // Data-declared entity effects (shared SpectraFxEntityEffects): rules /
    // map "spectraFx" blocks and inline "spectraFx" on rules types (selector
    // "type:<id>"), their weapons ("weapon:<id>") and abilities
    // ("ability:<id>"). Call before startMatch with the composed rules JSON.
    void configureEntityEffects(const Json& rulesJson, const Json& map);
    const fx::SpectraFxEntityEffects& entityEffects() const { return entities_; }
    // LivePatch Stage 49 (target fx-entities): a live "spectraFx" layer read after the rules and the map, so it
    // overrides them selector by selector. null clears it. Rebuilds the table and restarts the attachments of
    // every presented entity. False (nothing changed) when the block is invalid, names an effect that resolves to
    // no fx/gpu/<name>.gpu.json or fx/<name>.json, or entity effects were never configured for this match.
    bool setEntityEffectsLayer(const Json& block, std::string* why = nullptr);
    const Json& entityEffectsLayer() const { return entityLayer_; }
    uint64_t entityEffectsLayerVersion() const { return entityLayerVersion_; }
    bool entityEffectsConfigured() const { return entityInputsSet_; }
    // Effect names the current table references (rules, map and live layer).
    std::vector<std::string> entityEffectNames() const { return entities_.table().effectNames(); }
    bool entityEffectResolves(const std::string& name);
    // Register native functional definitions before collecting scene sources.
    bool registerFunctionalVolume(const std::string& name,const spectra::functional::SceneFunctionalAsset& asset){return graphVolumes_.registerFunctionalAsset(name,asset);}
    void unregisterFunctionalVolume(const std::string& name){graphVolumes_.unregisterFunctionalAsset(name);}
    bool setFunctionalVolumeSettings(const spectra::volume::Material& material,const spectra::volume::RenderSettings& settings){return graphVolumes_.setFunctionalSettings(material,settings);}
    const spectra::functional::SceneFunctionalStats& functionalVolumeStats()const{return graphVolumes_.functionalStats();}
    void stopMatch();
    // Planet maps: particles in the camera body's local space (GameView::planetFxSpace); call before update().
    void setPlanetView(const game::GameView* view);
    // After Renderer3D::beginScene (needs its viewProj); dt = 0 while paused.
    void update(Simulation& sim, const game::GameScene& scene, const render::Camera& cam, const render::mat4& viewProj,
                int fbW, int fbH, float dt);
    // After update(), before Renderer3D::render(): lights carried by particles ("light" module).
    void drawModels(render::Renderer3D& renderer) { modelView_.submit(*dev_,renderer,ps_); }
    void drawChainBeams(render::Renderer3D& renderer, const render::Camera& camera) const;
    void addLights(render::LightSystem& lights);
    // Replays the particle lights captured during the primary update into a
    // secondary camera light system, without collecting or ticking particles.
    void addPreparedLights(render::LightSystem& lights) const;
    // Opt-in SpectraFX GPU effects: call once before Renderer3D::beginScene,
    // inside beginFrame and outside all GPU render/compute passes.
    void prepareGpuFrame(float dt,const render::Camera& camera);
    bool prepareGpuLiveAppearanceFrame(){return !gpuPlayback_||planet_||gpuPlayback_->prepareLiveAppearanceFrame();}
    bool gpuLiveAppearanceFrameReady()const{return (!gpuPlayback_||planet_||gpuPlayback_->liveAppearanceFrameReady())&&graphVolumes_.liveAppearanceFrameReady()&&graphVolumetricParticles_.liveAppearanceFrameReady()&&graphPool_.liveAppearanceFrameReady()&&graphPoolPreviewReady_;}
    void renderPreparedGraphPool(const render::Lighting& lighting,render::Renderer3D* renderer){
        graphPoolPreviewReady_=!graphPool_.ready()||(!graphPoolResetPending_&&graphPool_.drawPrepared({lighting.fogColor,lighting.fogDensity},renderer));
    }
    void prepareGraphGpuFrame(Simulation& sim,const game::GameScene& scene,
        const render::Camera& camera,const render::mat4& viewProj,int width,int height,float dt);
    // Draw GPU-owned billboards in the still open scene pass, after render().
    void renderGpu(const render::mat4& viewProj, const render::Camera& camera);
    void contributeVolumes(render::Prisma& prisma,uint64_t viewKey=0);
    void retainVolumeViews(const std::vector<Entity>& views);
    // After Renderer3D::render(): draws into the still open main pass.
    void render(const render::Lighting& lighting,render::Renderer3D* renderer=nullptr);
    // Reorient and draw already updated particles for another LENS camera.
    // No bridge.update(), ParticleSystem::update(), sub-emitter processing
    // or time advancement; call inside an active post-geometry render pass.
    void renderPrepared(const render::Camera3D& camera,
                        const render::mat4& viewProj,
                        int width,int height,
                        const render::Lighting& lighting,render::Renderer3D* renderer=nullptr);

    int quality() const { return int(ps_.quality()); }
    void setQuality(int q) { ps_.setQuality(fx::FxQuality(q < 0 ? 0 : q > 3 ? 3 : q)); }
    void scriptEffect(const game::ViewRequest& request);
    void playEffect(const std::string& name, float x, float y, float z) { ps_.play(name, {x, y, z}); }
    bool hasReactiveGeometry() const { return ps_.hasReactiveGeometry(); }
    void renderReactive(gfx::Device& dev, gfx::TextureHandle depth, int w, int h) { ps_.renderReactive(dev, depth, w, h); }
    fx::ParticleSystem& particles() { return ps_; }
    const fx::ParticleSystem& particles() const { return ps_; }
    std::vector<fx::LiveFxTarget> gpuLiveAppearanceTargets() const {
        auto result=gpuPlayback_?gpuPlayback_->liveAppearanceTargets():std::vector<fx::LiveFxTarget>{};
        if(!graphPoolResetPending_)for(auto& t:graphPool_.liveAppearanceTargets())result.push_back(std::move(t));
        return result;
    }
    std::optional<fx::LiveFxTarget> gpuLiveAppearanceTarget(uint64_t publication) const {
        if(gpuPlayback_)if(auto t=gpuPlayback_->liveAppearanceTarget(publication))return t;
        return graphPoolResetPending_?std::nullopt:graphPool_.liveAppearanceTarget(publication);
    }
    bool publishGpuLiveAppearance(uint64_t publication,uint64_t version,const fx::LiveFxAppearance& value) {
        if(gpuPlayback_&&gpuPlayback_->publishLiveAppearance(publication,version,value))return true;
        return !graphPoolResetPending_&&graphPool_.publishLiveAppearance(publication,version,value);
    }
    std::vector<fx::LiveFxTarget> volumeLiveAppearanceTargets() const {return graphVolumes_.liveAppearanceTargets();}
    std::optional<fx::LiveFxTarget> volumeLiveAppearanceTarget(uint64_t publication) const {
        return graphVolumes_.liveAppearanceTarget(publication);
    }
    bool publishVolumeLiveAppearance(uint64_t publication,uint64_t version,const fx::LiveFxAppearance& value) {
        return graphVolumes_.publishLiveAppearance(publication,version,value);
    }
    std::vector<fx::LiveFxTarget> volumeParticleLiveAppearanceTargets() const {return graphVolumetricParticles_.liveAppearanceTargets();}
    std::optional<fx::LiveFxTarget> volumeParticleLiveAppearanceTarget(uint64_t publication) const {
        return graphVolumetricParticles_.liveAppearanceTarget(publication);
    }
    bool publishVolumeParticleLiveAppearance(uint64_t publication,uint64_t version,const fx::LiveFxAppearance& value) {
        return graphVolumetricParticles_.publishLiveAppearance(publication,version,value);
    }
    std::vector<fx::LiveGraphEmissionTarget> liveEmissionTargets()const{
        return graphPoolResetPending_?std::vector<fx::LiveGraphEmissionTarget>{}:graphPool_.liveEmissionTargets();
    }
    std::optional<fx::LiveGraphEmissionTarget> liveEmissionTarget(uint64_t publication)const{
        return graphPoolResetPending_?std::nullopt:graphPool_.liveEmissionTarget(publication);
    }
    bool publishLiveEmission(uint64_t publication,uint64_t version,const fx::LiveGraphEmission& value){
        return !graphPoolResetPending_&&graphPool_.publishLiveEmission(publication,version,value);
    }
    std::vector<fx::LiveSpawnEmissionTarget> liveSpawnEmissionTargets()const{
        return gpuPlayback_&&!planet_?gpuPlayback_->liveSpawnEmissionTargets():std::vector<fx::LiveSpawnEmissionTarget>{};
    }
    std::optional<fx::LiveSpawnEmissionTarget> liveSpawnEmissionTarget(uint64_t publication)const{
        return gpuPlayback_&&!planet_?gpuPlayback_->liveSpawnEmissionTarget(publication):std::nullopt;
    }
    bool publishLiveSpawnEmission(uint64_t publication,uint64_t version,const fx::LiveSpawnEmission& value){
        return gpuPlayback_&&!planet_&&gpuPlayback_->publishLiveSpawnEmission(publication,version,value);
    }
    std::vector<spectra::LivePoolProgramTarget> liveProgramTargets()const{
        return graphPoolResetPending_?std::vector<spectra::LivePoolProgramTarget>{}:graphPool_.liveProgramTargets();
    }
    std::optional<spectra::LivePoolProgramTarget> liveProgramTarget(uint64_t publication)const{
        return graphPoolResetPending_?std::nullopt:graphPool_.liveProgramTarget(publication);
    }
    bool publishLiveProgram(uint64_t publication,uint64_t version,const Json& program){
        return !graphPoolResetPending_&&graphPool_.publishLiveProgram(publication,version,program);
    }
    bool rollbackLiveProgram(uint64_t publication,uint64_t version){
        return !graphPoolResetPending_&&graphPool_.rollbackLiveProgram(publication,version);
    }
    std::vector<spectra::LivePoolGraphTarget> liveGraphTargets()const{
        return graphPoolResetPending_?std::vector<spectra::LivePoolGraphTarget>{}:graphPool_.liveGraphTargets();
    }
    std::optional<spectra::LivePoolGraphTarget> liveGraphTarget(uint64_t publication)const{
        return graphPoolResetPending_?std::nullopt:graphPool_.liveGraphTarget(publication);
    }
    bool publishLiveGraph(uint64_t publication,uint64_t version,const Json& graph,const Json& overrides){
        return !graphPoolResetPending_&&graphPool_.publishLiveGraph(publication,version,graph,overrides);
    }
    // This host owns particle GPU buffers/atlas AND separate sprite cache.
    // The particle batches only borrow sprite textures from this cache.
    render::GpuOwnedMemoryStats ownedGpuMemoryStats() const {
        const auto particle = ps_.ownedGpuMemoryStats();
        const auto images = textures_.ownedGpuMemoryStats();
        render::GpuOwnedMemoryStats result=particle;
        result.textureKnownBytes=
            render::GpuOwnedMemoryCounter::saturatingAdd(
                result.textureKnownBytes,images.textureKnownBytes);
        result.bufferKnownBytes=
            render::GpuOwnedMemoryCounter::saturatingAdd(
                result.bufferKnownBytes,images.bufferKnownBytes);
        result.textures+=images.textures;
        result.buffers+=images.buffers;
        result.unknownTextures+=images.unknownTextures;
        result.unknownBuffers+=images.unknownBuffers;
        result.multiVersionBuffers+=images.multiVersionBuffers;
        return result;
    }

private:

    fx::SpectraFxGpuRouteAsset::Routes gpuRoutes_;
    std::unique_ptr<fx::SpectraFxGpuEmitterLibrary> gpuLibrary_;
    std::unique_ptr<fx::SpectraFxHybridPlayback> gpuPlayback_;
    std::shared_ptr<GpuEventInbox> gpuInbox_;

    bool ensureGpuPlayback(gfx::Device& dev);
    void presentEntityEffects(Simulation& sim, const game::GameScene& scene, float dt);
    void presentGraphSources(Simulation& sim,const game::GameScene& scene,const render::Camera& camera,bool allowGpu=false,bool allowVolumes=false);
    void finishGraphGpuFrame();
    void shutdownGraphPool();
    void clearGraphSources();
    std::string graphSourceAsset(const std::string& name,bool allowGpu);
    bool rebuildEntityEffects(const Json& layer, std::string* why, bool live);
    fx::SpectraFxEntityEffects entities_;
    Json entityRulesJson_, entityMap_, entityLayer_;
    uint64_t entityLayerVersion_ = 0;
    bool entityInputsSet_ = false;
    std::shared_ptr<EntityEventInbox> entityInbox_;
    const game::Rules* rules_ = nullptr;
    gfx::Device* dev_ = nullptr;
    fx::AnimatedModelEffectView modelView_;
    fx::ParticleSystem ps_;
    world::SpectraLiveFields liveFields_;
    lib::mechanics::SpectraSourceMirror graphSourceMirror_;
    std::unique_ptr<lib::mechanics::SpectraPresentationSystem> graphSources_;
    std::map<std::string,std::string> graphSourceAssets_;
    std::unordered_set<std::string> functionalFileAssets_;
    std::map<std::string,spectra::volume::Asset> graphVolumeAssets_;
    spectra::volume::SceneVolumeWorld graphVolumes_;
    std::map<std::string,Json> graphVolumetricParticleGraphs_;
    std::map<std::string,bool> graphVolumetricParticleDepth_;
    spectra::SceneVolumetricParticleWorld graphVolumetricParticles_;
    std::map<std::string,spectra::volume::SceneHybridDefinition> graphHybridDefinitions_;
    spectra::GpuPoolWorld graphPool_;
    lib::mechanics::SpectraSourceMirror graphGpuMirror_;
    std::unique_ptr<spectra::GpuEcsAttachmentPresenter> graphGpuSources_;
    std::map<std::string,spectra::InstanceParameterTable> graphGpuSchemas_;
    bool graphPoolOpen_=false,graphPoolResetPending_=false,graphSourcesPrepared_=false;
    bool graphPoolPreviewReady_=true;
    uint64_t graphSourceEpoch_=1;
    uint64_t graphSourceTick_=0;
    bool graphSourceHaveTick_=false;
    game::GameFx bridge_;
    render::TextureCache textures_;   // sprite textures of effects: the same loader (and atlas) as sprites
    bool attached_ = false;
    std::vector<fx::FxPointLight> lightBuf_;
    bool preparedLightsValid_ = false;
    const game::GameView* graphView_=nullptr;
    const game::MapGrid* graphGrid_=nullptr;
    std::shared_ptr<const spectra::DataInterfaceRegistry> graphRegistry_;
    struct ScriptEmitter {
        fx::FxHandle handle;
        Entity holder = kNullEntity;
        fx::float3 offset{}, direction{0, 1, 0};
    };
    view::SceneRows<ScriptEmitter> scriptEmitters_;
    const game::GameView* matchView_ = nullptr;
    const game::GameView* planet_ = nullptr;   // planet maps: the view placing effects (null on flat maps)
    int planetBody_ = -1;
    render::mat4 space_;
};

} // namespace aiverse::client
#endif
