// Map-scoped, frame-budgeted presentation loading. Simulation rules are never filtered.
#include "GameClient.h"
#include "ClientPulse.h"
#include "engine/view/game/GameView.h"
#include <algorithm>
// Build option packaging.targets.web.shaderWarmup (aiversebuild): 0 all, 1 visible, 2 after-first-frame (default all, #427).
#if !defined(AIVERSE_WEB_SHADER_WARMUP)
#define AIVERSE_WEB_SHADER_WARMUP 0
#endif
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <limits>
#include <imgui.h>

namespace aiverse::client {
namespace {
bool warmDuringLoad(float radius) {
#if defined(__EMSCRIPTEN__)
    // A non-streaming Web build also needs to submit programs before the first map draw.
    (void)radius;
    return true;
#else
    return radius > 0;
#endif
}
uint16_t appearanceType(const game::SceneObject& o,const game::Rules& rules) {
    if(!o.isProjectile)return o.modelType();
    return o.firerType<rules.types.size() && rules.types[o.firerType].view.has("projectiles") ?
        o.firerType : game::kNoType;
}
float visibleRadius(const render::Camera& camera) {
    const float w = float(platform::windowWidth()), h = float(platform::windowHeight());
    float radius = 8;
    for (float x : {0.0f, w}) for (float y : {0.0f, h}) {
        render::float3 point;
        if (camera.screenToGround(x,y,w,h,point)) radius = std::max(radius, std::hypot(point.x-camera.target.x,point.z-camera.target.z));
        else return camera.maxDistance * 2; // horizon-facing camera: conservatively prepare the scene
    }
    return radius;
}
}

std::string GameClient::initLabel(int step) const {
    static const char* keys[] = {"loading.rules", "loading.renderer", "loading.view", "loading.effects", "loading.audio", "loading.ui", "loading.ready"};
    return tr(keys[std::clamp(step, 0, 6)]);
}

void GameClient::drawLoadingStatus(gfx::Device& dev, double dt, float progress, const std::string& label) {
    overlay_.newFrame(std::max(dt, 0.001));
    auto* draw = ImGui::GetForegroundDrawList();
    const float w = ImGui::GetIO().DisplaySize.x, h = ImGui::GetIO().DisplaySize.y;
    const auto percent = tr("loading.progress", i18n::Args().num("percent", int(progress * 100 + 0.5f)));
    const float y = h * 0.80f;
    // Clip long resource paths; never let them run outside a narrow phone window.
    draw->PushClipRect({w * 0.06f, y - 4}, {w * 0.94f, h}, true);
    const auto size = ImGui::CalcTextSize(label.c_str());
    draw->AddText({std::max(w * 0.07f, (w - size.x) * 0.5f), y}, IM_COL32(235,235,235,255), label.c_str());
    draw->AddText({(w - ImGui::CalcTextSize(percent.c_str()).x) * 0.5f, y + ImGui::GetTextLineHeight() + 6}, IM_COL32(180,180,180,255), percent.c_str());
    if (platform::hostedView()) {
        draw->AddRectFilled({w*.1f, h*.9f}, {w*.9f, h*.9f+4}, IM_COL32(50,50,50,255));
        draw->AddRectFilled({w*.1f, h*.9f}, {w*(.1f+.8f*progress), h*.9f+4}, IM_COL32(255,120,30,255));
    }
    draw->PopClipRect();
    gfx::PassDesc pass;
    pass.clearColorEnabled = false; pass.clearDepthEnabled = false;
    pass.colorTarget = hostColor_; pass.depthTarget = hostDepth_;
    dev.beginPass(pass);
    overlay_.render();
    dev.endPass();
}

void GameClient::configureLoading() {
    initialAssetRadius_ = 0;
    if (std::getenv("AIVERSE_EAGER_LOADING")) return;
    if (!std::getenv("AIVERSE_FULL_MAP_LOADING")) initialAssetRadius_ = float(manifest_["loading"].getInt("initialRadius", 0));
    if (const char* mode = std::getenv("AIVERSE_STREAM_MODELS"); mode && std::string(mode) == "off") return;
    const auto& spec = manifest_["loading"];
    for (const auto& [id, radius] : spec["typeRadii"].members()) for (auto& type : rules_.types) if(type.id==id) type.view.set("streamingRadius",radius);
    const int64_t initial = spec.getInt("initialModelsPerType", 0);
    if (initial <= 0) return;
    for (const auto& id : spec["streamTypes"].items()) for (auto& type : rules_.types) if (type.id == id.str()) {
        Json streaming = Json::object(); streaming.set("initialModels", Json::number(initial));
        type.view.set("streaming", std::move(streaming));
    }
}

void GameClient::pulseStreaming(size_t pendingVariants) {
    auto* sample = pulse_ ? pulse_->pending() : nullptr;
    if (!sample) return;
    const size_t foreground = mapLoading_ && loadingCursor_ < loadingTypes_.size()
        ? loadingTypes_.size() - loadingCursor_ : 0;
    sample->streaming = pulse::Streaming{backgroundTypes_.size() + foreground,
        pendingVariants, loadingStalls_, view_->textureCache()->gpuCount()};
}

void GameClient::updateBackgroundLoading() {
    if (initialAssetRadius_ > 0) {
        for (const auto& o : scene_->objects) {
            const auto type=appearanceType(o,rules_);
            if(type<rules_.types.size() && !view_->typeLoaded(type) &&
                std::find(backgroundTypes_.begin(), backgroundTypes_.end(), type)==backgroundTypes_.end())
                backgroundTypes_.push_back(type);
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2);
        while (!backgroundTypes_.empty()) {
            if (backgroundType_ < 0) {
                std::vector<float> distance(rules_.types.size(), std::numeric_limits<float>::max());
                for (const auto& o : scene_->objects) {
                    const auto type=appearanceType(o,rules_);
                    if(type<distance.size())distance[type]=std::min(distance[type],assetDistance(o));
                }
                backgroundType_ = *std::min_element(backgroundTypes_.begin(), backgroundTypes_.end(), [&](auto a, auto b) { return distance[a] < distance[b]; });
            }
            const auto type = uint16_t(backgroundType_);
            auto* sample = pulse_ ? pulse_->pending() : nullptr;
            bool prepared = false;
            ClientPulse::measureType(sample, pulse::ResourceKind::Prepare, type,
                [&] { prepared = view_->prepareType(type); });
            if (!prepared) return;
            ClientPulse::measureType(sample, pulse::ResourceKind::Load, type, [&] {
                view_->loadType(type);
                if (typeAssetLoader_) typeAssetLoader_(type);
            });
            backgroundTypes_.erase(std::remove(backgroundTypes_.begin(), backgroundTypes_.end(), type), backgroundTypes_.end());
            backgroundType_ = -1;
            if (backgroundTypes_.empty()) std::printf("[streaming] map types ready tick=%u stalls=%zu textures=%zu gpuTextures=%zu\n",unsigned(sim_->tick()),loadingStalls_,view_->textureCache()->decodedCount(),view_->textureCache()->gpuCount());
            if (std::chrono::steady_clock::now() >= deadline) return;
        }
    }
    const size_t before = view_->pendingModelVariants();
    if (before && !backgroundRemaining_) std::printf("[streaming] background variants queued=%zu\n", before);
    view_->streamModelVariants(2.0);
    const size_t after = view_->pendingModelVariants();
    if (before && !after) std::printf("[streaming] all model variants ready at tick=%u\n", unsigned(sim_->tick()));
    backgroundRemaining_ = after;
    if (pulse_) pulseStreaming(after);
}

float GameClient::assetDistance(const SceneObject& o) const {
    const auto& type = rules_.types[o.isProjectile ? o.firerType : o.modelType()];
    // Include large objects whose centres lie outside the loading ring.
    const float extent = std::max({8.0f, float(type.view["streamingRadius"].toDouble()), .5f * std::hypot(float(type.footprintW), float(type.footprintH))});
    return std::max(0.0f, std::hypot(o.pos.x - cam_.target.x, o.pos.z - cam_.target.z) - extent);
}
float GameClient::assetRadius() const {
    // Initial ring is deliberately wider than the normal camera footprint.
    return std::max(initialAssetRadius_, visibleRadius(cam_) + 12.0f);
}
bool GameClient::ensureLocalAssets() {
    if (initialAssetRadius_ <= 0 || planet()) return false;
    // A sudden camera jump/zoom must show loading rather than holes. Normal movement is prefetched.
    const float requiredRadius = visibleRadius(cam_);
    for (const auto& o : scene_->objects) if (!o.isProjectile && !view_->typeLoaded(o.modelType()) && assetDistance(o) < requiredRadius) {
        ++loadingStalls_;
        std::printf("[streaming] local readiness wait tick=%u type=%u distance=%.2f\n",unsigned(sim_->tick()),unsigned(o.modelType()),assetDistance(o));
        auto* sample = pulse_ ? pulse_->pending() : nullptr;
        if (sample) {
            sample->addEvent("stream_wait");
            char region[32];
            std::snprintf(region, sizeof region, "map.%zu", mapIndex_);
            sample->region = region;
            sample->tick = sim_->tick();
            if (sample->streaming) sample->streaming->stalls = loadingStalls_;
        }
        // Time only the transition to the loading screen. Subsequent
        // preparation and uploads belong to the frames where they run.
        ClientPulse::measureType(sample, pulse::ResourceKind::Wait, o.modelType(),
            [&] { beginMapLoading(); });
        return mapLoading_;
    }
    return false;
}

void GameClient::beginMapLoading() {
    loadingTypes_.clear(); warmingTypes_.clear(); loadingCursor_ = 0;
    firstViewTypes_.assign(rules_.types.size(), false);
    { // read per map load: the client --shader-warmup argument is parsed after init
        const char* env=std::getenv("AIVERSE_SHADER_WARMUP");
        const std::string mode=env?env:"";
        int m=AIVERSE_WEB_SHADER_WARMUP;
        if(mode=="all")m=0;else if(mode=="visible")m=1;else if(mode=="after-first-frame")m=2;
        shaderWarmup_=m==1?ShaderWarmup::Visible:m==2?ShaderWarmup::AfterFirstFrame:ShaderWarmup::All;
    }
    // Include hidden units too. Fog visibility must not decide what is ready for the map.
    backgroundTypes_.clear(); backgroundType_ = -1;
    view_->setStreamingTypes(initialAssetRadius_ > 0 && !planet());
    std::vector<bool> near(rules_.types.size(), false), present(rules_.types.size(), false);
    // The camera is fixed throughout this synchronous scan. Project its four
    // corners once, and only measure an object's distance if it can affect a queue.
    const bool global = bool(planet());
    const float visible = visibleRadius(cam_);
    const float initial = std::max(initialAssetRadius_, visible + 12.0f);
    for (const auto& o : scene_->objects) {
        const auto type=appearanceType(o,rules_);
        if(type>=near.size())continue;
        present[type] = true;
        if (global || initialAssetRadius_ <= 0) near[type] = true;
        if (global) firstViewTypes_[type] = true;
        if (near[type] && firstViewTypes_[type]) continue;
        const float distance = assetDistance(o);
        if (distance <= initial) near[type] = true;
        if (distance <= visible) firstViewTypes_[type] = true;
    }
    sim_->world().each<Unit>([&](Entity, Unit& u) { if (u.type < present.size()) present[u.type] = firstViewTypes_[u.type] = true; });
    // Types from nearby dynamic spawners must be ready before their first simulation tick.
    for (const auto& id : manifest_["loading"]["warmTypes"].items()) for(size_t type=0;type<rules_.types.size();++type)
        if(rules_.types[type].id==id.str()) near[type]=present[type]=firstViewTypes_[type]=true;
    for (size_t type = 0; type < present.size(); ++type) if (present[type]) {
        const bool required=initialAssetRadius_ <= 0 || global || near[type];
        if (!view_->typeLoaded(uint16_t(type))) {
            if (required) loadingTypes_.push_back(uint16_t(type));
            else backgroundTypes_.push_back(uint16_t(type));
        } else if (required && warmDuringLoad(initialAssetRadius_)) {
            // A cancelled loading screen may leave models uploaded but compilation pending.
            queueLoadingWarm(uint16_t(type));
        }
    }
    std::sort(loadingTypes_.begin(), loadingTypes_.end());
    loadingTypes_.erase(std::unique(loadingTypes_.begin(), loadingTypes_.end()), loadingTypes_.end());
    loadingStarted_ = std::chrono::steady_clock::now();
    mapLoading_ = !loadingTypes_.empty() || !warmingTypes_.empty();
    loadingPrimed_ = false;
    std::printf("[streaming] initial=%zu background=%zu radius=%.1f focus=%.1f,%.1f\n",loadingTypes_.size(),backgroundTypes_.size(),initial,cam_.target.x,cam_.target.z);
    if (!mapLoading_) return;
    loadingSplash_.shutdown();
    // The project decides (game.json "splash" / "splash.mapLoading", splash::resolveMapBlock): engine screen,
    // changed, own, or none - then the map loads behind a plain background without labels.
    splash::Choice choice;
    try { choice = splash::resolveMapBlock(manifest_["splash"]); }
    catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); choice.block = splash::defaultBlock(); }
    mapSplashOff_ = choice.off;
    if (!mapSplashOff_) loadingSplash_.init(*dev_, choice.block, [](const std::string& path, std::string& out) { return platform::readContentFile(path, out); });
    std::printf("[loading] map=%s types=%zu/%zu\n", maps_[mapIndex_].file.c_str(), loadingTypes_.size(), rules_.types.size());
}

void GameClient::queueLoadingWarm(uint16_t type) {
    const bool sliced=dev_&&dev_->needsSlicedLoadingShaderWarmup();
    const bool now=!sliced||shaderWarmup_==ShaderWarmup::All||
        (shaderWarmup_==ShaderWarmup::Visible&&type<firstViewTypes_.size()&&firstViewTypes_[type]);
    auto& queue=now?warmingTypes_:postLoadWarmTypes_;
    if(std::find(queue.begin(),queue.end(),type)==queue.end())queue.push_back(type);
}

// After the first map frame: the types queued by queueLoadingWarm, then their pending programs, one link per frame.
void GameClient::framePostLoadWarm(gfx::Device& dev) {
    if(mapLoading_)return;
    if(!postLoadWarming_){
        if(postLoadWarmTypes_.empty())return;
        postLoadWarming_=true;
        std::printf("[loading] shader warmup after first frame: %zu types\n",postLoadWarmTypes_.size());
    }
    dev.beginLoadingShaderWarmup(1);
    if(!postLoadWarmTypes_.empty()){
        view_->warmPipelines(*r3d_,postLoadWarmTypes_.back());
        postLoadWarmTypes_.pop_back();
    }
    if(r3d_->hasPendingModelPipelineJobs())r3d_->pollPendingModelPipelineJobs();
    dev.endLoadingShaderWarmup();
    if(postLoadWarmTypes_.empty()&&!r3d_->hasPendingModelPipelineJobs()){
        postLoadWarming_=false;
        std::printf("[loading] shader warmup after first frame done\n");
    }
}

void GameClient::frameMapLoading(gfx::Device& dev, double dt) {
    if (netMatch_) { bool advanced = false; updateNet(dt, advanced); if (!mapLoading_) return; }
    const bool sliced=dev.needsSlicedLoadingShaderWarmup();
    // A real WebGL link may still stall for seconds; only one deferred
    // link is admitted per loading frame so the browser can paint between.
    struct LinkBudgetScope {
        gfx::Device& dev;
        bool active;
        ~LinkBudgetScope(){if(active)dev.endLoadingShaderWarmup();}
    } linkBudget{dev,sliced};
    if(sliced)dev.beginLoadingShaderWarmup(1);
    if(sliced&&loadingPrimed_&&r3d_->hasPendingModelPipelineJobs())
        r3d_->pollPendingModelPipelineJobs();
    // First present the label, then perform the work on the next frame. Keep GPU operations
    // on the render thread (also works without pthreads on web).
    if (loadingPrimed_) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(8);
        while (loadingCursor_ < loadingTypes_.size()) {
            const auto type = loadingTypes_[loadingCursor_];
            auto* sample = pulse_ ? pulse_->pending() : nullptr;
            bool prepared = false;
            ClientPulse::measureType(sample, pulse::ResourceKind::Prepare, type,
                [&] { prepared = view_->prepareType(type); });
            if (!prepared) break;
            ++loadingCursor_;
            const auto started = std::chrono::steady_clock::now();
            ClientPulse::measureType(sample, pulse::ResourceKind::Load, type, [&] {
                view_->loadType(type);
                if (warmDuringLoad(initialAssetRadius_)) queueLoadingWarm(type);
                if (typeAssetLoader_) typeAssetLoader_(type);
            });
            if (std::getenv("AIVERSE_LOAD_TRACE")) {
                const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
                std::printf("[loading] type=%u resource=%s ms=%.2f\n", unsigned(type), view_->typeResource(type).c_str(), ms);
            }
            if (std::chrono::steady_clock::now() >= deadline) break;
        }
    }
#if defined(__EMSCRIPTEN__)
    if (initialAssetRadius_ <= 0 || sliced) {
        // Submit each type once within the loading budget. Normal draw owns completion
        // and fallback, so a rejected optional variant cannot pin the loading screen.
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(4);
        while (!warmingTypes_.empty() && (!sliced || loadingPrimed_)) {
            view_->warmPipelines(*r3d_, warmingTypes_.back());
            warmingTypes_.pop_back();
            if (std::chrono::steady_clock::now() >= until) break;
        }
    } else
#endif
    warmingTypes_.erase(std::remove_if(warmingTypes_.begin(),warmingTypes_.end(),
        [&](uint16_t type) { return view_->warmPipelines(*r3d_,type); }),warmingTypes_.end());
    // Pending color programs are polled next frame, including those
    // postponed by the link budget. Failed variants are retired by the
    // renderer, never holding the loading screen indefinitely.
    const bool shadersReady=warmingTypes_.empty()&&
        (!sliced||!r3d_->hasPendingModelPipelineJobs());
    if (pulse_ && pulse_->pending() && !pulse_->pending()->streaming)
        pulseStreaming(view_->pendingModelVariants());
    loadingPrimed_ = true;
    const float modelsProgress = loadingTypes_.empty() ? 1.0f :
        (float(loadingCursor_) + view_->typePreparationProgress()) / float(loadingTypes_.size());
    const float p = .9f * std::min(1.0f,modelsProgress) + (shadersReady ? .1f : 0.0f);
    loadingSplash_.setProgress(p);
    loadingSplash_.update(dt, true);
    const bool assetsReady = shadersReady && loadingCursor_ == loadingTypes_.size();
#if defined(__EMSCRIPTEN__)
    // Do not schedule more browser frames solely to ease the progress bar.
    if (assetsReady && !mapSplashOff_) loadingSplash_.finishProgress();
#endif
    if (platform::hostedView()) {
        gfx::PassDesc pass; pass.colorTarget = hostColor_; pass.depthTarget = hostDepth_;
        dev.beginPass(pass); dev.endPass();
    } else if (mapSplashOff_) {
        gfx::PassDesc pass; pass.clearColor[0] = pass.clearColor[1] = pass.clearColor[2] = 0; dev.beginPass(pass); dev.endPass();
    } else loadingSplash_.draw(dev, 1, true, platform::dpiScale());
    const auto label = loadingCursor_ < loadingTypes_.size()
        ? tr("loading.resource", i18n::Args().str("name", (view_->preparingResource().empty() ? view_->typeResource(loadingTypes_[loadingCursor_]) : view_->preparingResource()))) : tr(shadersReady ? "loading.ready" : "loading.shaders");
    if (!mapSplashOff_) drawLoadingStatus(dev, dt, loadingSplash_.shownProgress(), label);
    if (assetsReady && (mapSplashOff_ || (loadingSplash_.imagesLoaded() && loadingSplash_.shownProgress() >= 0.98f))) {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - loadingStarted_).count();
        std::printf("[loading] map assets ready in %.1f ms (%zu types)\n", ms, loadingTypes_.size());
        loadingSplash_.shutdown();
        mapLoading_ = false; mapJustLoaded_ = true;
    }
}

} // namespace aiverse::client
