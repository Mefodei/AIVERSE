#include <optional>
#include "ClientFx.h"
#include <cstdio>
#include <cstdlib>
#include "engine/fx/FxModelMesh.h"
#include "engine/fx/VfxGraph.h"
#include "engine/fx/SpectraScenePoolEmission.h"
#include "engine/fx/SpectraTerrainCollision.h"
#include "engine/platform/Platform.h"
#include "engine/game/GameCore.h"

namespace aiverse::client {

void ClientFx::init(gfx::Device& dev, const game::Rules& rules) {
    dev_ = &dev;
    rules_ = &rules;
    ps_.setQuality(fx::defaultQualityFor(dev, platform::isTouchDevice()));
    modelView_.setReader([](const std::string& path, std::string& out) { return platform::readContentFile(path, out); });
    ps_.setFileReader([](const std::string& path, std::string& out) { return platform::readContentFile(path, out); });
    textures_.init(dev);
    ps_.setTextureLoader([this](const std::string& name, fx::FxTexture& out) {
        render::TextureRef r = textures_.resolve(name, false);   // linear filtering: particles scale a lot
        if (!r.valid()) return false;
        out = {r.tex, r.u0, r.v0, r.u1, r.v1};
        return true;
    });
    ps_.setMeshLoader([](const std::string& name, fx::FxMesh& out) {   // mesh particles: FBX / OBJ / glTF of the game
        return fx::meshFromModelFile(name, [](const std::string& p, std::string& o) { return platform::readContentFile(p, o); }, out);
    });
    if (!ps_.init(&dev)) std::fprintf(stderr, "fx: %s\n", ps_.lastError().c_str());
    std::string text;
    Json bank;
    if (platform::readContentFile("fx/fx.json", text)) {   // optional: games without effects have none
        try { bank = Json::parse(text); }
        catch (const std::exception& e) { std::fprintf(stderr, "fx/fx.json: %s\n", e.what()); }
    }
    std::string err;
    if (!bridge_.init(ps_, rules, bank, &err)) std::fprintf(stderr, "%s\n", err.c_str());
    for (auto& w : bridge_.warnings()) std::fprintf(stderr, "fx: %s\n", w.c_str());
    // Optional project asset. Without routes.json all existing CPU RTS FX
    // keep their original behavior; there is no implicit GPU migration.
    std::string routesText;
    if(platform::readContentFile("fx/gpu/routes.json",routesText)) {
        fx::SpectraFxGpuRouteAsset::Routes routes;
        fx::SpectraFxGpuBudgetGovernor::Config gpuBudget{};
        std::optional<fx::FxQuality> sceneQuality;
        std::string issue;
        if(!fx::SpectraFxGpuRouteAsset::readText(
                routesText,routes,&issue,&gpuBudget,&sceneQuality))
            std::fprintf(stderr,"SpectraFX GPU routes: %s\n",issue.c_str());
        else if(!routes.empty()) {
            gpuRoutes_=std::move(routes);
            ensureGpuPlayback(dev);
            gpuPlayback_->configureGpuBudget(gpuBudget);
            if(sceneQuality) {
                ps_.setQuality(*sceneQuality);
                gpuPlayback_->setGlobalQuality(*sceneQuality);
            }
            gpuPlayback_->setCpuEncodeProfiling(
                std::getenv("AIVERSE_FX_DEBUG") != nullptr);
            for(const auto& [type,route]:gpuRoutes_)
                if(route.playback.enabled)
                    gpuPlayback_->route(uint32_t(type),route.playback);
        }
    }

}

bool ClientFx::ensureGpuPlayback(gfx::Device& dev) {
    if(gpuPlayback_) return true;
    gpuLibrary_=std::make_unique<fx::SpectraFxGpuEmitterLibrary>(
        [](const std::string& path,std::string& out) {
            return platform::readContentFile(path,out);
        });
    gpuPlayback_=std::make_unique<fx::SpectraFxHybridPlayback>(
        dev,ps_,*gpuLibrary_);
    gpuPlayback_->setGlobalQuality(ps_.quality());
    gpuPlayback_->setForceCpuTwin(std::getenv("AIVERSE_SPECTRAFX_CPU")!=nullptr);
    return true;
}

void ClientFx::configureEntityEffects(const Json& rulesJson, const Json& map) {
    entityRulesJson_=rulesJson;entityMap_=map;entityInputsSet_=true;
    entityLayer_=Json{};entityLayerVersion_=0;   // a new match starts without a live layer
    rebuildEntityEffects(entityLayer_,nullptr,false);
}

bool ClientFx::entityEffectResolves(const std::string& name) {
    if(name.empty()||!dev_) return false;
    ensureGpuPlayback(*dev_);
    return (gpuLibrary_&&gpuLibrary_->load(name).valid)||ps_.effect(name)>=0;
}

bool ClientFx::setEntityEffectsLayer(const Json& block, std::string* why) {
    if(!entityInputsSet_||!dev_){if(why)*why="entity effects are not configured for this match";return false;}
    if(!block.isNull()) {
        fx::SpectraFxEntityTable probe;
        std::string error;
        if(!probe.read(block,&error)){if(why)*why=error;return false;}
        for(const auto& name:probe.effectNames())
            if(!entityEffectResolves(name)){
                if(why)*why="effect '"+name+"' resolves to no fx/gpu/"+name+".gpu.json or fx/"+name+".json";
                return false;
            }
    }
    if(!rebuildEntityEffects(block,why,true)) {
        rebuildEntityEffects(entityLayer_,nullptr,true);   // keep the previous table
        return false;
    }
    entityLayer_=block;
    ++entityLayerVersion_;
    return true;
}

bool ClientFx::rebuildEntityEffects(const Json& layer, std::string* why, bool live) {
    const Json& rulesJson=entityRulesJson_;
    const Json& map=entityMap_;
    fx::SpectraFxEntityTable table;
    std::string error;
    bool ok=true;
    // Inline declarations: types, then their weapons and abilities.
    ok=ok && table.readInline(rulesJson["types"],"type:","id",&error);
    if(rulesJson["types"].isObject())
        for(const auto& [id,type]:rulesJson["types"].members()) {
            (void)id;
            ok=ok && table.readInline(type["weapons"],"weapon:","id",&error);
            ok=ok && table.readInline(type["abilities"],"ability:","id",&error);
        }
    ok=ok && table.read(rulesJson["spectraFx"],&error) && table.read(map["spectraFx"],&error) &&
        table.read(layer,&error);
    if(!ok) std::fprintf(stderr,"SpectraFX entity effects: %s\n",error.c_str());
    if(!ok&&why) *why=error;
    entities_.reset(!live);
    if(!ok || table.empty() || !dev_) {entities_.configure({}, {}, live);return ok;}
    ensureGpuPlayback(*dev_);
    fx::SpectraFxEntityEffects::Backend backend;
    backend.cpu=&ps_;
    backend.isGpuAsset=[this](const std::string& name) {
        return gpuLibrary_ && gpuLibrary_->load(name).valid;
    };
    backend.routeGpu=[this](uint32_t id,const std::string& asset,float seconds) {
        if(!gpuPlayback_) return;
        fx::SpectraFxHybridPlayback::Route route;
        route.asset=asset;
        route.oneShotSeconds=seconds;
        gpuPlayback_->route(id,route);
    };
    entities_.configure(std::move(table),std::move(backend),live);
    std::printf("[spectrafx-entities] %zu selector rules\n",entities_.table().size());
    return true;
}

void ClientFx::presentEntityEffects(Simulation& sim, const game::GameScene& scene, float dt) {
    (void)sim;
    if(!entities_.enabled() || !rules_ || planet_) return;
    const auto& types=rules_->types;
    entities_.beginFrame(dt);
    for(const auto& o:scene.objects) {
        if(!o.entity.valid() || !o.visible || o.blip || o.type>=types.size()) continue;
        const auto& type=types[o.type];
        std::string weapon;
        if(o.isProjectile && o.firerType<types.size() && o.shotWeapon>=0 &&
           size_t(o.shotWeapon)<types[o.firerType].weapons.size())
            weapon=types[o.firerType].weapons[size_t(o.shotWeapon)].id;
        std::vector<std::string> selectors{"*",o.isProjectile?"projectile":type.structure?"structure":"unit",
                                           "type:"+type.id,"player:"+std::to_string(o.owner)};
        if(!weapon.empty()) selectors.push_back("weapon:"+weapon);
        const int rule=entities_.rule(selectors);
        fx::SpectraFxEntityEffects::Pose pose{o.pos,o.facing};
        entities_.entity(o.entity.packed(),rule,pose,o.isProjectile||o.hp>0,o.isProjectile?-1.0f:o.hp);
    }
    if(entityInbox_) {
        for(const auto& ev:entityInbox_->pending) {
            fx::SpectraFxEntityEffects::Pose pose;
            if(!entities_.pose(ev.a,pose)) continue;   // not presented (fog, other body)
            switch(ev.type) {
            case game::kEvDied: entities_.cue(ev.a,"died",pose); break;
            case game::kEvHit: entities_.cue(ev.a,"hit",pose); break;
            case game::kEvAttack:
                entities_.cue(ev.a,"fired",pose);
                // Weapon data: rules types.<t>.weapons[i].spectraFx "on.fired".
                if(ev.unitType>=0 && size_t(ev.unitType)<types.size() && ev.value>=0 &&
                   size_t(ev.value)<types[size_t(ev.unitType)].weapons.size()) {
                    const auto& id=types[size_t(ev.unitType)].weapons[size_t(ev.value)].id;
                    entities_.cueAt(entities_.rule({"weapon:"+id}),"fired",pose);
                }
                break;
            case game::kEvAbility:
                entities_.cue(ev.a,"ability",pose);
                // Ability data: rules types.<t>.abilities[i].spectraFx "on.cast".
                if(ev.unitType>=0 && size_t(ev.unitType)<types.size() && ev.value>=0 &&
                   size_t(ev.value)<types[size_t(ev.unitType)].abilities.size()) {
                    const auto& id=types[size_t(ev.unitType)].abilities[size_t(ev.value)].id;
                    entities_.cueAt(entities_.rule({"ability:"+id}),"cast",pose);
                }
                break;
            default: break;
            }
        }
        entityInbox_->pending.clear();
    }
    entities_.endFrame();
}

void ClientFx::shutdown() {
    entities_.configure({}, {});
    stopMatch();
    gpuPlayback_.reset(); // destroy RHI handles before ParticleSystem/device
    gpuLibrary_.reset();
    gpuRoutes_.clear();
    if (dev_) modelView_.shutdown(*dev_);
    ps_.shutdown();
    textures_.shutdown();
}

void ClientFx::startMatch(Simulation& sim, uint8_t viewer, const game::GameView& view, const game::MapGrid& grid) {
    clearGraphSources();shutdownGraphPool();
    graphSources_.reset();graphSourceAssets_.clear();graphVolumeAssets_.clear();graphHybridDefinitions_.clear();
    for(const auto& name:functionalFileAssets_)graphVolumes_.unregisterFunctionalAsset(name);
    functionalFileAssets_.clear();
    graphVolumetricParticleGraphs_.clear();graphVolumetricParticleDepth_.clear();
    graphView_=&view;graphGrid_=&grid;
    // Read only the published GameView surface during the owner-thread FX
    // update. No capture survives stopMatch, no secondary physics world.
    auto collisions=std::make_shared<fx::SceneCollisionRegistry>();
    collisions->bind(1,fx::makeTerrainSweep([this](render::float3 p,fx::TerrainCollisionSample& s){
        if(planet_) {
            float relief=0;
            return planet_->planetFxTerrain(p,relief,s.clearance,s.up);
        }
        if(!graphView_||!graphGrid_||graphGrid_->sphere()||
           p.x<0||p.z<0||p.x>graphGrid_->w||p.z>graphGrid_->h)return false;
        const float height=graphView_->heightAt(*graphGrid_,p.x,p.z);
        s.clearance=p.y-height;s.up={0,1,0};
        return std::isfinite(s.clearance);
    }));
    ps_.setSceneCollisionRegistry(std::move(collisions));
    ps_.clear();
    bridge_.setHeightFn([&view, &grid](float x, float z) { return view.heightAt(grid, x, z); });
    ps_.setGroundHeight([&view, &grid](float x, float z) { return view.heightAt(grid, x, z); });   // "collision" module
    bridge_.setPlayerColorFn([](int p) { return game::GameView::playerColor(p); });
    bridge_.setProjectilePointFn([&view](Entity e, fx::float3& point) { return view.projectileDrawPoint(e, point); });
    bridge_.setAttackOriginFn([&view](Entity e, fx::float3& pos, fx::float3& dir) { return view.muzzleOf(e, pos, dir); });   // shots leave the model's muzzle
    bridge_.setNodeFn([&view](Entity e,const std::string& node,render::mat4& frame){return view.effectNodeOf(e,node,frame);});
    bridge_.attach(sim, viewer);
    matchView_ = &view;
    scriptEmitters_.clear();
    attached_ = true;
    entities_.reset(true);
    if(entities_.enabled()) {
        entityInbox_=std::make_shared<EntityEventInbox>();
        entityInbox_->active=true;
        collectEntityFxEvents(sim,entityInbox_);
    }
    if(gpuPlayback_ && !gpuRoutes_.empty()) {
        gpuPlayback_->reset();
        gpuInbox_=std::make_shared<GpuEventInbox>();
        gpuInbox_->viewer=viewer;
        gpuInbox_->active=true;
        for(const auto& [type,route]:gpuRoutes_)
            if(route.playback.enabled)
                gpuInbox_->permitted.insert(type);
        // Capture only weak ownership: a stale Simulation must never call
        // into a destroyed ClientFx after match teardown.
        collectGpuFxEvents(sim,gpuInbox_);
    }
}

void ClientFx::stopMatch() {
    clearGraphSources();shutdownGraphPool();
    graphSources_.reset();graphSourceAssets_.clear();graphVolumeAssets_.clear();graphHybridDefinitions_.clear();
    for(const auto& name:functionalFileAssets_)graphVolumes_.unregisterFunctionalAsset(name);
    functionalFileAssets_.clear();
    graphVolumetricParticleGraphs_.clear();graphVolumetricParticleDepth_.clear();
    ps_.setSceneCollisionRegistry({});
    graphView_=nullptr;graphGrid_=nullptr;
    if(entityInbox_) {entityInbox_->active=false;entityInbox_.reset();}
    entities_.reset(true);
    lightBuf_.clear();
    preparedLightsValid_ = false;
    if (attached_) bridge_.detach();
    attached_ = false;
    matchView_ = nullptr;
    scriptEmitters_.clear();
    if(gpuInbox_) {
        gpuInbox_->active=false;
        gpuInbox_->pending.clear();
        gpuInbox_.reset();
    }
    if(gpuPlayback_) gpuPlayback_->reset();
    entities_.flushGpu([](const fx::SpectraFxCue&) {}); // playback reset dropped them
    ps_.clear();
}

void ClientFx::drawChainBeams(render::Renderer3D& renderer, const render::Camera& camera) const {
    for (const auto& link : bridge_.chainLinks()) {
        if (!link.beam) continue;
        // Renderer3D line/triangle submit to the late colour overlay pass,
        // never the conventional or virtual shadow caster pass.
        const auto delta = link.to - link.from;
        auto side = render::cross(delta, camera.eye() - link.from);
        if (render::length(side) < 1e-5f) { renderer.line(link.from, link.to, link.color); continue; }
        side = render::normalize(side) * (.05f * link.scale);
        renderer.triangle(link.from - side, link.to - side, link.to + side, link.color);
        renderer.triangle(link.from - side, link.to + side, link.from + side, link.color);
    }
}

void ClientFx::scriptEffect(const game::ViewRequest& request) {
    using Request = game::ViewRequest;
    const fx::float3 pos{request.x, request.y, request.z};
    if (request.kind == Request::StartFx) {
        const auto handle = ps_.play(request.text, pos, request.direction);
        if (handle.valid()) scriptEmitters_[request.handle] = {handle};
        return;
    }
    auto it = scriptEmitters_.find(request.handle);
    if (it == scriptEmitters_.end()) return;
    auto& emitter = it->second;
    if (request.kind == Request::AttachFx) {
        emitter.holder = request.entity;
        emitter.offset = pos;
        emitter.direction = request.direction;
    } else if (request.kind == Request::MoveFx) {
        emitter.holder = kNullEntity;
        ps_.move(emitter.handle, pos, request.direction);
    } else {
        if (request.kind == Request::KillFx) ps_.kill(emitter.handle);
        else ps_.stop(emitter.handle);
        scriptEmitters_.erase(it);
    }
}

void ClientFx::setPlanetView(const game::GameView* view) {
    if (!view || !view->planetMode()) {
        if (planet_) { clearGraphSources(); ps_.setViewSpace(nullptr); ps_.setUpFunction({}); ps_.setAltitudeFunction({}); bridge_.setPlaceFn({}); }
        planet_ = nullptr;
        return;
    }
    if (!planet_) {
        clearGraphSources();
        // GPU billboards currently use flat world coordinates. Disable them
        // on planet views until the body-local transform API is supported.
        if(gpuPlayback_) gpuPlayback_->reset();
        if(gpuInbox_) gpuInbox_->pending.clear();
        planet_ = view;
        ps_.setUpFunction([](fx::float3 p) { return render::normalize(p); });
        ps_.setAltitudeFunction([this](fx::float3 p) { return planet_->planetFxAltitude(p); });
        bridge_.setPlaceFn([this](fx::float3 sim, float lift, fx::float3& out, fx::float3& up) { return planet_->planetFxPlace(sim, lift, out, up); });
    }
    if (view->planetFxBody() != planetBody_) { clearGraphSources(); ps_.clear(); planetBody_ = view->planetFxBody(); }   // another body: its own space
    space_ = view->planetFxSpace();
    ps_.setViewSpace(&space_);
}

void ClientFx::finishGraphGpuFrame() {
    if(graphPoolOpen_)graphPool_.endPresentationFrame();
    graphPoolOpen_=false;
}
void ClientFx::shutdownGraphPool() {
    finishGraphGpuFrame();
    graphGpuSources_.reset();
    graphGpuMirror_.clear();
    graphPool_.shutdown();
    graphGpuSchemas_.clear();
    graphPoolResetPending_=false;
}
void ClientFx::clearGraphSources() {
    finishGraphGpuFrame();
    graphVolumes_.clear();
    graphVolumetricParticles_.clear();
    if(graphPool_.ready()) {
        graphPool_.discardCollisionChildren();
        graphPool_.setDataInterfaceRegistry(nullptr);
        graphPoolResetPending_=true;
    }
    graphGpuMirror_.clear();
    graphSourcesPrepared_=false;
    if(graphSources_)graphSources_->reset();
    graphSourceMirror_.clear();
    liveFields_.clear();
    graphRegistry_.reset();
    graphSourceHaveTick_=false;
    // Explicit epoch boundary even if replacement sim has the same tick.
    if(++graphSourceEpoch_==0)graphSourceEpoch_=1;
}

std::string ClientFx::graphSourceAsset(const std::string& name,bool allowGpu) {
    if(const auto it=graphSourceAssets_.find(name);it!=graphSourceAssets_.end())return it->second;
    if(!fx::vfxgraph_detail::nameOk(name)||graphSourceAssets_.size()>=256)return {};
    // Cache failures for this match. Graph names use a separate namespace
    // from legacy fx/<name>.json definitions.
    auto [entry,inserted]=graphSourceAssets_.emplace(name,std::string{});
    (void)inserted;
    std::string text;
    try {
        const auto registerFunctional=[&](const spectra::functional::SceneFunctionalAsset& asset){
            if(!graphVolumes_.registerFunctionalAsset(name,asset))throw std::runtime_error("Functional asset registry rejected "+name);
            functionalFileAssets_.insert(name);
        };
        // Explicit native registration wins; then standalone functional asset;
        // graph fallback is only for a missing standalone file.
        if(platform::readContentFile("fx/functional/"+name+".functional.json",text)){
            if(text.size()>512u*1024u)throw std::runtime_error("Functional asset exceeds 512 KiB");
            spectra::functional::SceneFunctionalAsset asset;std::string error;
            if(!spectra::functional::readFunctionalAsset(Json::parse(text),asset,error))throw std::runtime_error(error);
            registerFunctional(asset);return {};
        }
        text.clear();
        if(!platform::readContentFile("fx/graphs/"+name+".vfx.json",text)||text.size()>512u*1024u)return {};
        auto graph=Json::parse(text);
        if(graph.getInt("version")!=2)return {};
        spectra::volume::PresentationGraph compiled;
        std::vector<std::string> errors;
        if(!spectra::volume::compilePresentationGraph(graph,Json::object(),compiled,errors,platform::readContentFile))return {};
        const auto registerBranch=[&](){if(compiled.functionalVolume)registerFunctional(compiled.functionalAsset);};
        if(compiled.functionalVolume&&!compiled.volume&&!compiled.particles){registerBranch();return {};}
        if(compiled.particleMaterial.enabled){
            registerBranch();
            if(compiled.volume){
                graphHybridDefinitions_[name]={std::move(compiled.particleGraph),compiled.coupling,compiled.particleMaterial.depthAware};
                graphVolumeAssets_[name]=std::move(compiled.volumeAsset);
                return {};
            }
            graphVolumetricParticleGraphs_[name]=std::move(compiled.particleGraph);
            graphVolumetricParticleDepth_[name]=compiled.particleMaterial.depthAware;
            return {};
        }
        if(compiled.volume){
            if(!compiled.particles){registerBranch();graphVolumeAssets_[name]=std::move(compiled.volumeAsset);return {};}
            graph=compiled.particleGraph;
        }
        if(compiled.coupling.active()){
            registerBranch();
            graphHybridDefinitions_[name]={graph,compiled.coupling};
            graphVolumeAssets_[name]=std::move(compiled.volumeAsset);
            return {};
        }
        auto& effect=compiled.particleEffect;
        const std::string runtimeName="graph:live:"+name;
        if(ps_.define(runtimeName,effect)<0||
           !graphSources_->bindGraphDataInterfaces(runtimeName,graph,errors))return {};
        registerBranch();
        entry->second=runtimeName;
        if(compiled.volume)graphVolumeAssets_[name]=std::move(compiled.volumeAsset);
        // Explicit pooled birth policy only. Never reinterpret a legacy
        // looping effect, or replace a scaled CPU source with a unit GPU one.
        if(allowGpu && dev_ && spectra::supportsSpectraCompute(*dev_,false)) {
            try {
                spectra::PoolContinuousEmission emission;
                spectra::InstanceParameterTable schema;
                if(spectra::readScenePoolEmission(graph,emission) &&
                   spectra::loadInstanceParameterTable(graph["instanceParameters"],schema,errors) &&
                   spectra::scenePoolDataCoverageCompatible(graph,emission)) {
                    spectra::GraphRuntimeOptions options;
                    options.sdfReader=platform::readContentFile;
                    options.preference=spectra::ComputePreference::RequireGpu;
                    options.routePoolCollisionChildren=true;
                    options.gpuProgram=true;options.gpuIndirect=true;options.proceduralBillboards=true;
                    options.gpuOwnedAllocation=graph.getBool("sceneGpuAllocation",false);
                    // Explicit authored opt-in; GPU eligibility still validates
                    // the whole material graph, otherwise retain CPU effect.
                    options.gpuMaterial=graph.getBool("sceneGpuMaterial",false);
                    options.capacity=16384;
                    const auto& capacity=graph["scenePoolCapacity"];
                    if(!capacity.isNull()) {
                        const auto n=capacity.integer(-1);
                        if(!capacity.isNumber()||capacity.numberLiteral().find_first_of(".eE-")!=std::string::npos||
                           n<1||n>65536)throw std::runtime_error("Invalid scenePoolCapacity");
                        options.capacity=uint32_t(n);
                    }
                    if(spectra::inspectPoolGraphGpuEligibility(effect,options).eligible) {
                        if(!graphPool_.ready()) {
                            spectra::PoolWorldBudgets budgets;
                            budgets.maxGpuGroups=64;budgets.maxGroupCapacity=65536;
                            budgets.maxSources=4096;budgets.maxBurstsPerFrame=4096;
                            if(graphPool_.init(dev_,budgets))
                                graphGpuSources_=std::make_unique<spectra::GpuEcsAttachmentPresenter>(graphPool_);
                        }
                        if(graphGpuSources_&&graphPool_.defineGraph(runtimeName,graph,Json::object(),options)&&
                           graphPool_.isGpuEffect(runtimeName)&&graphGpuSources_->bindEffect(runtimeName,emission))
                            graphGpuSchemas_.emplace(runtimeName,std::move(schema));
                    }
                }
            }catch(const std::exception& ex) {
                std::fprintf(stderr,"SpectraFX pooled graph '%s': %s; CPU retained\n",name.c_str(),ex.what());
            }
        }
        return runtimeName;
    } catch(const std::exception& ex) {
        std::fprintf(stderr,"SpectraFX live graph '%s': %s\n",name.c_str(),ex.what());
        return {};
    }
}

void ClientFx::presentGraphSources(Simulation& sim,const game::GameScene& scene,
                                    const render::Camera& camera,bool allowGpu,bool allowVolumes) {
    if(!attached_) {
        if(graphSourceHaveTick_||graphSourceMirror_.size()||graphVolumes_.active()||graphVolumetricParticles_.active())clearGraphSources();
        return;
    }
    const World& world=sim.world();
    if(graphSourceHaveTick_&&sim.tick()<graphSourceTick_)clearGraphSources();
    if(!graphSources_&&!world.countExisting<lib::mechanics::SpectraSourceComponent>())return;
    if(!graphSources_)graphSources_=std::make_unique<lib::mechanics::SpectraPresentationSystem>(ps_);
    std::vector<lib::mechanics::SpectraSourceSnapshot> rows;
    std::vector<spectra::volume::SceneVolumeSource> volumes;
    std::vector<spectra::functional::SceneFunctionalSource> functionalVolumes;
    std::vector<spectra::SceneVolumetricParticleSource> volumetricParticles;
    size_t examined=0;
    // Do not enumerate hidden authoritative entities to emit effects.
    // The prepared presentation scene already resolved visibility and pose.
    for(const auto& object:scene.objects) {
        if(examined>=4096)break;
        if(!object.entity.valid()||!object.visible||object.blip||!world.alive(object.entity))continue;
        const auto* source=world.tryGetConst<lib::mechanics::SpectraSourceComponent>(object.entity);
        if(!source||!source->enabled||source->effect.empty())continue;
        auto position=object.pos,direction=object.facing;
        if(planet_&&!planet_->planetFxObjectPose(object,position,direction))continue;
        if(!std::isfinite(position.x)||!std::isfinite(position.y)||!std::isfinite(position.z))continue;
        ++examined;
        auto resolved=*source;
        const bool registered=graphVolumes_.hasFunctionalAsset(source->effect);
        // File-loaded mixed definitions also retain the existing graph cache
        // entry, including a possible particle branch. Native-only assets
        // do not need a graph lookup.
        if(!registered||functionalFileAssets_.count(source->effect))
            resolved.effect=graphSourceAsset(source->effect,allowGpu);
        else resolved.effect.clear();
        const auto* analytic=graphVolumes_.functionalAsset(source->effect);
        const bool hasGas=graphVolumeAssets_.count(source->effect)!=0;
        const bool hasParticles=!resolved.effect.empty()||graphVolumetricParticleGraphs_.count(source->effect)||graphHybridDefinitions_.count(source->effect);
        if(analytic&&!hasGas&&allowVolumes&&dev_&&(hasParticles||source->parameters.empty()))
            functionalVolumes.push_back({std::to_string(object.entity.packed()),source->effect,source->revision,position,float(source->scale.toDouble())});
        if(analytic&&!hasGas&&!hasParticles)continue;
        if(allowVolumes&&dev_){
            const auto authored=graphVolumetricParticleGraphs_.find(source->effect);
            if(authored!=graphVolumetricParticleGraphs_.end()){
                spectra::SceneVolumetricParticleSource row;
                row.identity=std::to_string(object.entity.packed());row.effect=source->effect;
                row.revision=source->revision;row.position=position;row.direction=direction;
                row.scale=float(source->scale.toDouble());row.graph=&authored->second;
                row.depthAware=graphVolumetricParticleDepth_.at(source->effect);
                for(const auto& [name,value]:source->parameters)row.parameters.emplace(name,float(value.toDouble()));
                volumetricParticles.push_back(std::move(row));
            }
        }
        if(const auto it=graphVolumeAssets_.find(source->effect);it!=graphVolumeAssets_.end()){
            // Only static, unit-scale flat-map anchors are admitted here.
            if(allowVolumes&&dev_){
                spectra::volume::SceneVolumeSource row;
                row.identity=std::to_string(object.entity.packed());row.effect=source->effect;
                row.revision=source->revision;row.anchor=position;row.asset=&it->second;row.analytic=analytic;
                row.scale=float(source->scale.toDouble());
                if(auto hybrid=graphHybridDefinitions_.find(source->effect);hybrid!=graphHybridDefinitions_.end()){
                    row.hybrid=&hybrid->second;row.direction=direction;
                    for(const auto& [name,value]:source->parameters)row.parameters.emplace(name,float(value.toDouble()));
                }
                volumes.push_back(std::move(row));
            }

        }
        if(resolved.effect.empty())continue;
        rows.push_back({std::to_string(object.entity.packed()),std::move(resolved),position,direction});
    }
    if(allowVolumes&&dev_){
        graphVolumes_.synchronize(*dev_,volumes,platform::readContentFile);
        graphVolumes_.synchronizeFunctional(functionalVolumes);
        graphVolumetricParticles_.synchronize(*dev_,volumetricParticles,platform::readContentFile);
    }
    if(rows.empty()&&volumes.empty()&&volumetricParticles.empty()) {
        graphSources_->setDataInterfaceRegistry(nullptr);
        if(graphPool_.ready())graphPool_.setDataInterfaceRegistry(nullptr);
        liveFields_.clear();graphRegistry_.reset();
    } else {
        // Quantized observer region limits cost and avoids a new capture for
        // every interpolated camera movement in the same committed tick.
        aiverse::world::SpectraFieldRegion region;
        region.spacing=32.f;region.dimensions={9,5,9};
        const auto snap=[](float v){return std::floor(v/32.f)*32.f;};
        const auto target=planet_?space_.inverse().transformPoint(camera.target):camera.target;
        region.origin={snap(target.x)-128.f,snap(target.y)-64.f,snap(target.z)-128.f};
        const Vec3 offset=planet_?game::Surface::anchor(planetBody_):Vec3{};
        const auto geometry=planet_?aiverse::world::SpectraWaterGeometry::Sphere:
                                    aiverse::world::SpectraWaterGeometry::Plane;
        const Real seconds=Real::fromRatio(sim.tick(),std::max<uint32_t>(1,sim.tickRate()));
        const auto registry=liveFields_.publish(world,graphSourceEpoch_,sim.tick(),region,geometry,
            planet_?seconds:Real{},offset,planet_?std::optional<Vec3>(offset):std::nullopt);
        // CPU presenter samples at the exact prepared source pose. Copy only
        // those terrain values; never retain a GameView or grid in a callback.
        struct TerrainValue {float height=0,clearance=0;render::float3 up{0,1,0};};
        using TerrainMap=std::map<std::array<float,3>,TerrainValue>;
        auto terrain=std::make_shared<TerrainMap>();
        for(const auto& row:rows) {
            const auto p=row.position;
            TerrainValue v;
            if(planet_) {
                if(!planet_->planetFxTerrain(p,v.height,v.clearance,v.up))continue;
            } else {
                if(!graphView_||!graphGrid_||graphGrid_->sphere()||
                   p.x<0||p.z<0||p.x>graphGrid_->w||p.z>graphGrid_->h)continue;
                v.height=graphView_->heightAt(*graphGrid_,p.x,p.z);
                v.clearance=p.y-v.height;
                if(!std::isfinite(v.height)||!std::isfinite(v.clearance))continue;
            }
            terrain->emplace(std::array<float,3>{p.x,p.y,p.z},v);
        }
        auto combined=registry?std::make_shared<spectra::DataInterfaceRegistry>(*registry):
                               std::make_shared<spectra::DataInterfaceRegistry>();
        combined->bind("terraweave",[terrain](std::string_view channel,render::float3 p,float& out){
            const auto it=terrain->find({p.x,p.y,p.z});
            if(it==terrain->end())return false;
            const auto& v=it->second;
            if(channel=="height")out=v.height;
            else if(channel=="clearance")out=v.clearance;
            else if(channel=="up_x")out=v.up.x;
            else if(channel=="up_y")out=v.up.y;
            else if(channel=="up_z")out=v.up.z;
            else return false;
            return true;
        });
        graphSources_->setDataInterfaceRegistry(combined.get());
        if(graphPool_.ready())graphPool_.setDataInterfaceRegistry(combined.get());
        graphRegistry_=std::move(combined);
    }
    std::vector<lib::mechanics::SpectraSourceSnapshot> cpuRows,gpuRows;
    for(auto& row:rows) {
        const auto schema=graphGpuSchemas_.find(row.source.effect);
        std::array<float,8> parameters{};
        if(allowGpu && graphPool_.ready()&&!graphPoolResetPending_&&
           !graphPool_.presentationBlocked()&&schema!=graphGpuSchemas_.end()&&
           graphPool_.isGpuEffect(row.source.effect)&&q16(row.source.scale)==q16((1_fx))&&
           lib::mechanics::resolveSpectraSourceParameters(row.source,schema->second,parameters))
            gpuRows.push_back(std::move(row));
        else cpuRows.push_back(std::move(row));
    }
    graphSourceMirror_.sync(cpuRows);
    graphGpuMirror_.sync(gpuRows);
    graphSourceTick_=sim.tick();graphSourceHaveTick_=true;
}

void ClientFx::prepareGraphGpuFrame(Simulation& sim,const game::GameScene& scene,
        const render::Camera& camera,const render::mat4& viewProj,int width,int height,float dt) {
    finishGraphGpuFrame();
    if(graphSourceHaveTick_&&sim.tick()<graphSourceTick_)clearGraphSources();
    const bool allowed=attached_&&!planet_&&ps_.quality()>=fx::FxQuality::Medium;
    if(!allowed&&graphPool_.ready()&&
       (graphGpuMirror_.size()!=0||graphPool_.stats().activeSources!=0||
        graphPool_.stats().gpuParticlesEstimated!=0))graphPoolResetPending_=true;
    if(graphPoolResetPending_&&graphGpuSources_) {
        if(graphGpuSources_->resetForRollback())graphPoolResetPending_=false;
    }
    // Keep the original post-GameView CPU placement on planets.
    if(!allowed){graphVolumes_.clear();graphVolumetricParticles_.clear();}
    if(planet_)return;
    const auto view=fx::SpectraFxView::fromCamera(camera,viewProj,width,height);
    const bool gpu=allowed&&view.valid()&&!graphPoolResetPending_&&!graphPool_.presentationBlocked();
    presentGraphSources(sim,scene,camera,gpu,allowed&&view.valid());
    if(allowed&&view.valid()){graphVolumes_.setView(view);graphVolumes_.applyEnvironment(graphRegistry_.get());graphVolumes_.step(dt);}else graphVolumes_.clear();
    if(allowed&&view.valid())graphVolumetricParticles_.prepare(view,dt);
    else graphVolumetricParticles_.clear();
    graphSourcesPrepared_=true;
    if(!gpu||!graphGpuSources_||!graphPool_.ready())return;
    if(!graphPool_.beginPresentationFrame(view)) {
        graphPoolResetPending_=true;return;
    }
    graphPoolOpen_=true;
    if(!graphGpuSources_->syncCommitted(sim.tick(),graphGpuMirror_.world(),
                                       lib::mechanics::SpectraSourceMirror::resolve)) {
        // Fail closed: a failed source transition must not emit stale
        // hidden sources. Reset before admitting new pooled births.
        graphPoolResetPending_=true;finishGraphGpuFrame();return;
    }
    if(!graphPool_.step(std::clamp(dt,0.f,0.1f))) {
        graphPoolResetPending_=true;finishGraphGpuFrame();
    }
}

void ClientFx::retainVolumeViews(const std::vector<Entity>& views){
    std::set<uint64_t> live;for(auto e:views)if(e.valid())live.insert(e.packed());graphVolumes_.retainViews(live);
}
void ClientFx::contributeVolumes(render::Prisma& prisma,uint64_t viewKey){
    if(!graphVolumes_.renderable()&&!graphVolumes_.hasDepthParticles()&&!graphVolumetricParticles_.hasDepth())return;
    prisma.setSceneHdrContributor([this,viewKey](gfx::Device& d,const render::PostFrame& f,gfx::TextureHandle c,gfx::TextureHandle z){
        const auto volume=graphVolumes_.compose(d,f,c,z,viewKey);
        if(viewKey)return volume;
        const auto particles=graphVolumetricParticles_.composeDepth(d,f,volume.valid()?volume:c,z);
        return particles.valid()?particles:volume;
    });
}

void ClientFx::update(Simulation& sim, const game::GameScene& scene, const render::Camera& cam, const render::mat4& viewProj,
                      int fbW, int fbH, float dt) {
    preparedLightsValid_ = false;
    lightBuf_.clear();
    ps_.setView(cam, viewProj, fbW, fbH);
    // GPU feedback arrives asynchronously at a later beginFrame. Keep
    // presentation sub-effects bounded and submit after current camera setup.
    if(gpuPlayback_ && !planet_) gpuPlayback_->playGpuImpactEffects(32);
    if (attached_ && dt > 0) {
        bridge_.update(sim, &scene.objects.values(), dt);
        bridge_.updateViewAnchors(matchView_->effects());
    }
    for (auto it = scriptEmitters_.begin(); it != scriptEmitters_.end();) {
        auto& emitter = it->second;
        if (!ps_.alive(emitter.handle)) { it = scriptEmitters_.erase(it); continue; }
        if (emitter.holder.valid()) {
            auto holder = std::find_if(scene.objects.begin(), scene.objects.end(), [&](const auto& object) {
                return object.entity == emitter.holder && object.visible;
            });
            if (holder == scene.objects.end()) {
                ps_.stop(emitter.handle);
                it = scriptEmitters_.erase(it);
                continue;
            }
            render::mat4 frame;
            const auto pos = matchView_ && matchView_->effectNodeOf(emitter.holder, "origin", frame)
                ? frame.transformPoint(emitter.offset) : holder->pos + emitter.offset;
            ps_.move(emitter.handle, pos, emitter.direction);
        }
        ++it;
    }
    if (attached_) presentEntityEffects(sim, scene, dt);
    if(!graphSourcesPrepared_)presentGraphSources(sim,scene,cam);
    graphSourcesPrepared_=false;
    if(graphSources_)graphSources_->sync(graphSourceMirror_.world(),lib::mechanics::SpectraSourceMirror::resolve);
    if(graphPoolOpen_&&!graphPoolResetPending_)graphPool_.drainCollisionChildren(ps_);
    ps_.update(dt);
    static const bool dbg = std::getenv("AIVERSE_FX_DEBUG") != nullptr;
    static int frames = 0;
    if(dbg && ++frames%30==0) {
        std::fprintf(stderr,
            "[fx] played %d rejected %d skippedCombat %lld particles %d culled %d drawn %d\n",
            bridge_.played(),bridge_.rejected(),(long long)bridge_.skippedCombatEvents(),ps_.stats().particles,
            ps_.stats().culled,ps_.stats().drawn);
        if(entities_.enabled()) {
            const auto& es=entities_.stats();
            std::fprintf(stderr,
                "[spectrafx-entities] entities=%zu attached=%zu spawned=%llu died=%llu "
                "cues=%llu cpuPlays=%llu gpuPlays=%llu missing=%llu\n",
                es.entities,es.liveAttachments,(unsigned long long)es.spawned,
                (unsigned long long)es.died,(unsigned long long)es.cues,
                (unsigned long long)es.cpuPlays,(unsigned long long)es.gpuPlays,
                (unsigned long long)es.missingEffects);
            if(gpuPlayback_) {
                const auto snap=gpuPlayback_->backendSnapshot();
                std::fprintf(stderr,"[spectrafx-backend] gpu=%zu cpuTwin=%zu cpuEffect=%zu\n",
                             snap.dedicatedGpu,snap.dedicatedCpuTwin,snap.dedicatedCpu);
            }
        }
        if(gpuPlayback_) {
            const auto& budget=gpuPlayback_->gpuBudgetStats();
            std::fprintf(stderr,
                "[spectrafx-gpu] attached=%zu oneShots=%zu pools=%zu "
                "slots=%llu nominalGpuKiB=%llu gpuFrameMs=%.3f "
                "spawnScale=%.3f timingSamples=%llu\n",
                gpuPlayback_->attached(),gpuPlayback_->oneShotCount(),
                gpuPlayback_->sharedPoolCount(),
                static_cast<unsigned long long>(gpuPlayback_->usedGpuSlots()),
                static_cast<unsigned long long>(
                    gpuPlayback_->nominalGpuBytes()/1024),
                double(budget.filteredFrameMs),double(budget.spawnScale),
                static_cast<unsigned long long>(budget.samples));
            const auto& encode=gpuPlayback_->stats();
            if(encode.cpuUpdateSamples||encode.cpuDrawSamples) {
                const auto avgUpdate=encode.cpuUpdateSamples?
                    double(encode.cpuUpdateEncodeUs)/encode.cpuUpdateSamples:0.0;
                const auto avgDraw=encode.cpuDrawSamples?
                    double(encode.cpuDrawEncodeUs)/encode.cpuDrawSamples:0.0;
                std::fprintf(stderr,
                    "[spectrafx-cpu-encode] updateAvgUs=%.2f updatePeakUs=%llu "
                    "drawAvgUs=%.2f drawPeakUs=%llu "
                    "sharedEvo=%llu sharedSort=%llu sharedCompact=%llu "
                    "createErrors=%llu metalCreateErrors=%llu "
                    "gpuCpuRecoveries=%llu\n",
                    avgUpdate,
                    static_cast<unsigned long long>(encode.cpuUpdatePeakUs),
                    avgDraw,
                    static_cast<unsigned long long>(encode.cpuDrawPeakUs),
                    static_cast<unsigned long long>(
                        encode.sharedComputePrograms),
                    static_cast<unsigned long long>(
                        encode.sharedAlphaPrograms),
                    static_cast<unsigned long long>(
                        encode.sharedCompactPrograms),
                    static_cast<unsigned long long>(
                        encode.sharedComputeFailures),
                    static_cast<unsigned long long>(
                        encode.sharedMetalProgramFailures),
                    static_cast<unsigned long long>(
                        encode.gpuRuntimeCpuFallbacks));
            }
            std::fprintf(stderr,
                "[spectrafx-gpu-lifetime] poolRecovered=%llu poolDropped=%llu "
                "poolRenderFaults=%llu queuedPoolRetires=%llu releasedPools=%llu "
                "queuedEmitters=%llu releasedEmitters=%llu "
                "retiringSlots=%llu retiringResources=%zu\n",
                static_cast<unsigned long long>(encode.pooledCpuRecoveries),
                static_cast<unsigned long long>(encode.pooledRecoveryDropped),
                static_cast<unsigned long long>(encode.pooledRenderFaults),
                static_cast<unsigned long long>(encode.pooledResourceRetired),
                static_cast<unsigned long long>(encode.pooledResourceReleased),
                static_cast<unsigned long long>(encode.dedicatedGpuRetired),
                static_cast<unsigned long long>(encode.dedicatedGpuReleased),
                static_cast<unsigned long long>(
                    gpuPlayback_->retiringGpuSlots()),
                gpuPlayback_->retiringGpuResourceCount());
        }
    }
}

void ClientFx::prepareGpuFrame(float dt,const render::Camera& camera) {
    if(!gpuPlayback_ || planet_) return;
    // Called inside Device::beginFrame, before Renderer3D::beginScene:
    // GPU buffers and compute are not touched by Simulation::step().
    // Entity effects queued GPU cues last frame; this is the safe point.
    entities_.flushGpu([this](const fx::SpectraFxCue& cue) {
        gpuPlayback_->dispatch(cue);
    });
    if(gpuInbox_) {
        while(!gpuInbox_->pending.empty()) {
            const auto cue=gpuInbox_->pending.front();
            gpuInbox_->pending.pop_front();
            gpuPlayback_->dispatch(cue);
        }
    }
    // The look direction is required by Metal's back-to-front GPU alpha sort.
    // Planet rendering is gated above and retains the existing CPU effects.
    const render::float3 eye=camera.eye();
    const render::float3 forward=render::normalize(camera.target-eye);
    gpuPlayback_->updateGpu(dt,eye,forward);
}

void ClientFx::renderGpu(const render::mat4& viewProj,
                         const render::Camera& camera) {
    if(!gpuPlayback_ || planet_) return;
    const render::mat4 view=camera.view();
    const render::float3 right{view.at(0,0),view.at(0,1),view.at(0,2)};
    const render::float3 up{view.at(1,0),view.at(1,1),view.at(1,2)};
    gpuPlayback_->renderGpu(viewProj,right,up);
}

void ClientFx::addLights(render::LightSystem& lights) {
    lightBuf_.clear();
    ps_.collectLights(lightBuf_);
    preparedLightsValid_ = true;
    addPreparedLights(lights);
}

void ClientFx::addPreparedLights(render::LightSystem& lights) const {
    if (!preparedLightsValid_) return;
    for (const auto& l : lightBuf_)
        lights.add(planet_ ? space_.transformPoint(l.pos) : l.pos, l.radius, l.color, l.intensity);
}

void ClientFx::render(const render::Lighting& lighting,render::Renderer3D* renderer) {
    ps_.setLightDir(lighting.sunDir);   // shading of mesh particles
    if(renderer)ps_.renderScene(*renderer,{lighting.fogColor,lighting.fogDensity});
    else ps_.render({lighting.fogColor,lighting.fogDensity});
    graphVolumes_.drawParticles({lighting.fogColor,lighting.fogDensity},renderer);
    graphVolumetricParticles_.drawInline({lighting.fogColor,lighting.fogDensity},renderer);
    if(graphPoolOpen_) {
        graphPool_.draw({lighting.fogColor,lighting.fogDensity},renderer);
        finishGraphGpuFrame();
    }
}

void ClientFx::renderPrepared(const render::Camera3D& camera,
                              const render::mat4& viewProj,
                              int width,int height,
                              const render::Lighting& lighting,render::Renderer3D* renderer) {
    // Particles have already advanced exactly once in update(). This path
    // redoes camera-dependent culling/billboards and GPU draw submission only.
    ps_.setView(camera,viewProj,width,height);
    ps_.setLightDir(lighting.sunDir);
    if(renderer)ps_.renderScene(*renderer,{lighting.fogColor,lighting.fogDensity});
    else ps_.render({lighting.fogColor,lighting.fogDensity});
}

} // namespace aiverse::client
