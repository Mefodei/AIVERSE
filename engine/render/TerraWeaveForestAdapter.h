// TerraWeave Arbor/Flora -> existing Renderer3D submission path.
// Pure placement transforms are CPU-only. Model GPU upload/release MUST run on
// the owning gfx::Device thread; the caller owns renderer frame/scene lifetime.
// This adapter intentionally creates ONE near model + ONE impostor per species,
// not unique models per tree.
#pragma once
#include <functional>

#include "engine/render/TerraWeaveGrownTreeModel.h"
#include "engine/render/TerraWeaveModelAdapter.h"
#include "engine/render/TerraWeaveRootModel.h"
#include "engine/render/TerraWeaveImpostorAtlas.h"
#include "engine/render/TerraWeaveVertexWind.h"
#include "engine/render/TerraWeaveArborWind.h"
#include "engine/render/SunShadowWindPose.h"
#include "engine/render/SunShadowImpostorSource.h"
#include "engine/world/TerraWeaveWindField.h"
#include "engine/render/Renderer3D.h"
#include "engine/world/TerraWeaveFlora.h"
#include "engine/world/TerraWeavePhenology.h"
#include "engine/world/TerraWeaveWind.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::terraweave {

// Render-origin rebasing in the same centimetre coordinate space as scatter.
// Renderer3D's camera and this origin must be in the same coordinate frame.
struct ForestRenderOriginCm {
    int64_t x = 0, y = 0, z = 0;
};
struct ForestCameraCm {
    int64_t x = 0, z = 0;
};

// Borrowed presentation-only snapshot. The forest owner supplies the complete
// authored occupied chunks independently of camera selection, and a current
// authoritative residency publication. Chunk IDs are scoped to this owner.
// Bounds are conservative render-world metres at origin, including every
// possible representation, wind, lean and placement in an unavailable chunk.
using ForestSunVsmPlacementKey = std::pair<uint32_t,uint64_t>;
struct ForestSunVsmChunkOccupancy {
    uint64_t chunkId=0;
    render::SunVsmWorldBounds bounds{};
    std::vector<ForestSunVsmPlacementKey> placements;
};
struct ForestSunVsmCoverage {
    uint64_t publication=0;
    ForestRenderOriginCm origin{};
    std::vector<ForestSunVsmChunkOccupancy> occupied;
    std::vector<uint64_t> residentChunks;
};
inline constexpr size_t kForestSunVsmMaxChunks=256;
inline constexpr size_t kForestSunVsmMaxOccupancy=65536;

// Validate exact membership, never infer residency from a camera-thinned
// batch list. All resident trees must be submitted exactly once. Unavailable
// chunks are excluded as whole conservative envelopes, not fake casters.
// The caller must obtain currentPublication from the actual owner and advance
// it on occupancy/residency/bounds changes, not from the borrowed snapshot.
inline std::optional<std::vector<render::SunVsmWorldBounds>>
forestSunVsmOmittedBounds(const ForestSunVsmCoverage& coverage,
        uint64_t currentPublication,ForestRenderOriginCm origin,
        const std::vector<FloraBatch>& batches) {
    if(!currentPublication||coverage.publication!=currentPublication||
       coverage.origin.x!=origin.x||coverage.origin.y!=origin.y||coverage.origin.z!=origin.z||
       coverage.occupied.size()>kForestSunVsmMaxChunks||
       coverage.residentChunks.size()>coverage.occupied.size()||batches.size()>512)
        return std::nullopt;
    std::set<uint64_t> resident;
    for(auto id:coverage.residentChunks)
        if(!id||!resident.insert(id).second)return std::nullopt;
    std::set<uint64_t> chunks;
    std::set<ForestSunVsmPlacementKey> authored,expected;
    std::vector<render::SunVsmWorldBounds> omitted;
    for(const auto& chunk:coverage.occupied){
        if(!chunk.chunkId||!chunks.insert(chunk.chunkId).second||
           chunk.placements.empty()||!chunk.bounds.valid()||
           chunk.placements.size()>kForestSunVsmMaxOccupancy-authored.size())
            return std::nullopt;
        const bool available=resident.contains(chunk.chunkId);
        for(const auto& key:chunk.placements){
            if(!key.first||!key.second||!authored.insert(key).second)return std::nullopt;
            if(available){
                if(expected.size()>=512)return std::nullopt;
                expected.insert(key);
            }
        }
        if(!available)omitted.push_back(chunk.bounds);
    }
    for(auto id:resident)if(!chunks.contains(id))return std::nullopt;
    size_t submitted=0;
    for(const auto& batch:batches){
        if(!batch.speciesId||batch.instances.size()>512-submitted)return std::nullopt;
        submitted+=batch.instances.size();
        for(const auto& v:batch.instances)
            if(v.speciesId!=batch.speciesId||expected.erase({v.speciesId,v.key})!=1)
                return std::nullopt;
    }
    if(!expected.empty())return std::nullopt;
    return omitted;
}

enum class ArborTreeGeometry : uint8_t { Auto, PerBranch, Merged };

class ArborForestAdapter {
public:
    // Build a shared procedural geometry prototype off the render thread.
    // Mesh seeds are per species: an individual FoliageInstance varies only
    // in position/yaw/scale, so the GPU can instance identical geometry.
    // Opt-in GPU hierarchical wind (engine/render/WindRig*.h): every near
    // tree sways trunk -> branches -> twigs -> leaves in ONE draw, with masks
    // shared by all species and a WindProfile per species. Replaces the CPU
    // per-branch pose arena and whole-tree lean for near trees; impostors keep
    // the cheap crown wind. Call before the first addPrototype.
    void enableHierarchicalWind(render::wind::WindMaskLibrary masks = {},
                                render::wind::WindProfile defaultProfile = {}) {
        if(!models_.empty())
            throw std::logic_error("TerraWeave hierarchical wind: enable before addPrototype");
        hierarchicalWind_=true;
        windMasks_=std::move(masks);
        windAtlas_=render::wind::WindMaskAtlas::fromLibrary(windMasks_);
        defaultWindProfile_=std::move(defaultProfile);
    }
    bool hierarchicalWind() const {return hierarchicalWind_;}
    void setSpeciesWindProfile(uint32_t speciesId,render::wind::WindProfile profile) {
        if(models_.contains(speciesId))
            throw std::logic_error("TerraWeave species wind profile must precede addPrototype");
        windProfiles_[speciesId]=std::move(profile);
    }
    // Displacement (m) at mask 1 / flex 1 per m/s of wind, before the
    // ForestWindState lean and flex scaling.
    void setHierarchicalWindScale(float metresPerMps) {
        if(!std::isfinite(metresPerMps)||metresPerMps<0||metresPerMps>0.5f)
            throw std::invalid_argument("TerraWeave hierarchical wind scale");
        hierarchicalWindScale_=metresPerMps;
    }

    // Near-tree geometry. PerBranch: one render node per branch with its own
    // screen-size LOD (needed for CPU per-branch wind poses), but one draw
    // per branch node. Merged: whole-tree Full/Reduced/Minimal meshes, one
    // instanced draw per species, tier and material. Auto (default) = Merged
    // when GPU hierarchical wind is on (it bends branches in the shader),
    // otherwise PerBranch. Call before the first addPrototype.
    void setTreeGeometry(ArborTreeGeometry geometry,TreeLodSettings lod={}) {
        if(!models_.empty())
            throw std::logic_error("TerraWeave tree geometry: set before addPrototype");
        treeGeometry_=geometry;
        treeLod_=lod;
    }
    ArborTreeGeometry treeGeometry() const {
        if(treeGeometry_!=ArborTreeGeometry::Auto)return treeGeometry_;
        return hierarchicalWind_?ArborTreeGeometry::Merged:ArborTreeGeometry::PerBranch;
    }

    // Optional host hook (editor / native presentation): assign textures or
    // material tweaks to each near-tree prototype right after mesh build,
    // before GPU upload. Called once per species, never per instance.
    using PrototypeDecorator=std::function<void(uint32_t speciesId,render::Model& model)>;
    void setPrototypeDecorator(PrototypeDecorator decorator) {decorator_=std::move(decorator);}
    // Far impostor atlas: rasterized from the near tree mesh and textures
    // (default) or the legacy skeleton disk/line silhouette. Before addPrototype.
    void setImpostorFromNearModel(bool on) {impostorFromNearModel_=on;}
    // Override automatic shape selection for subsequently added prototypes.
    void setImpostorContourBands(int bands) {
        if (bands != 0 && bands != 1 && bands != 3 && bands != 8)
            throw std::invalid_argument("expected 0, 1, 3 or 8 tree impostor bands");
        impostorContourBands_ = bands;
    }
    bool impostorFromNearModel() const {return impostorFromNearModel_;}

    void addPrototype(const TreeProfile& profile, uint64_t meshSeed,
                      ArborMeshSettings mesh = {8, true}) {
        if (profile.speciesId == 0 || models_.contains(profile.speciesId))
            throw std::invalid_argument("TerraWeave duplicate/zero forest species");
        std::vector<int32_t> owners;
        // Grown trees are one merged mesh a tier, in every geometry mode.
        const bool merged=treeGeometry()==ArborTreeGeometry::Merged||profile.grownForm;
        std::unique_ptr<render::Model> model;
        if(profile.grownForm) {
            model=makeGrownTreeModel(profile,meshSeed,{},hierarchicalWind_ ? &owners : nullptr);
        } else if(merged) {
            TreeLodSettings settings=treeLod_;
            settings.mesh=mesh;
            model=makeArborTreeLodModel(profile,meshSeed,settings,
                                        hierarchicalWind_ ? &owners : nullptr);
        } else {
            BranchLodSettings settings;
            settings.mesh = mesh;
            model = makeArborBranchLodModel(profile, meshSeed, settings,
                                            hierarchicalWind_ ? &owners : nullptr);
        }
        // BranchLOD nodes and the skeleton use the same ordered seed. Store
        // compact branch origins once per SPECIES, never per cosmetic tree.
        if(decorator_)decorator_(profile.speciesId,*model);
        const TreeSkeleton skeleton=generateTree(profile,meshSeed,TreeLOD::High);
        if(hierarchicalWind_) {
            const auto found=windProfiles_.find(profile.speciesId);
            applyArborWind(*model,skeleton,owners,
                found!=windProfiles_.end()?found->second:defaultWindProfile_,
                windMasks_,*windAtlas_);
        }
        std::vector<render::float3> pivots;
        pivots.reserve(skeleton.branches.size());
        if(mesh.organicBranches&&!profile.grownForm) {
            const auto curves=arbor_detail::branchCurves(skeleton,mesh);
            for(const auto& curve:curves){const auto at=arbor_detail::curveSample(curve,0);
                pivots.push_back({at.x*.01f,at.y*.01f,at.z*.01f});}
        } else for(const TreeBranch& branch:skeleton.branches)
            pivots.push_back({float(branch.x0)*0.01f,
                              float(branch.y0)*0.01f,
                              float(branch.z0)*0.01f});
        // Merged trees have one node: no CPU per-branch pose (GPU rig or
        // whole-tree lean + crown wind instead).
        if(merged) pivots.clear();
        else if(pivots.size()!=model->nodes.size())
            throw std::logic_error("TerraWeave branch pose/skeleton mismatch");
        // Far impostors are baked from the actual near tree (geometry +
        // textures from the decorator), so near and far trees match. Textured
        // bakes use 256x512 view tiles (4096x512 atlas per species).
        ArborImpostorAtlasSettings impostorSettings;
        if(impostorFromNearModel_) impostorSettings.tile={256,512,8};
        impostorSettings.relief=profile.grownForm!=0; // lit in the frame like the near tree, not in the picture
        auto impostor = makeArborImpostorAtlas(profile, meshSeed, impostorSettings);
        if(impostorFromNearModel_)
            bakeArborImpostorFromModel(impostor,*model,impostorSettings);
        const int bands = impostorContourBands_.value_or(impostor.trimBakedLayers ? 1 : 0);
        if (bands) trimArborImpostorCards(impostor, bands);
        if(lumaImpostorCasters_)enableArborImpostorCasters(impostor);
        if(profile.grownForm && leafForm(grownSpecies(profile).leaf).kind!=LeafKind::Needle) { // needles stay in winter
            auto bare=makeBareGrownTreeModel(profile,meshSeed,{},hierarchicalWind_ ? &owners : nullptr);
            if(decorator_)decorator_(profile.speciesId,*bare);
            if(hierarchicalWind_) {
                const auto found=windProfiles_.find(profile.speciesId);
                applyArborWind(*bare,skeleton,owners,
                    found!=windProfiles_.end()?found->second:defaultWindProfile_,
                    windMasks_,*windAtlas_);
            }
            bareModels_.emplace(profile.speciesId,std::move(bare));
        }
        models_.emplace(profile.speciesId, std::move(model));
        billboardMaterials_.emplace(profile.speciesId, std::move(impostor.viewMaterials));
        billboards_.emplace(profile.speciesId, std::move(impostor.model));
        branchPivots_.emplace(profile.speciesId,std::move(pivots));
        evergreen_[profile.speciesId]=treeIsEvergreen(profile);
        prototypeSeeds_[profile.speciesId]=meshSeed;
        if(phenology_!=CanopyPhenology{} || gpuCrownWindActive())
            rebuildPhenologyMaterials();
    }

    // Update presentation materials once per season/environment revision,
    // never once per tree. Call before recording renderer submissions.
    // The same shared models, atlas images and per-species batching survive.
    void setPhenology(CanopyPhenology value) {
        validateCanopyPhenology(value);
        if(value==phenology_)return;
        phenology_=value;
        rebuildPhenologyMaterials();
    }
    const CanopyPhenology& phenology() const {return phenology_;}
    // PHYSIS or native gameplay supplies a bounded, presentation-only wind
    // vector. Stable tick/key controls phase; no tree ECS or GPU buffers.
    void setWind(ForestWindState value) {
        validateForestWind(value);
        const bool wasActive=gpuCrownWindActive();
        wind_=value;
        if(wasActive!=gpuCrownWindActive())
            rebuildPhenologyMaterials(); // shader variant once, not per tick
    }
    const ForestWindState& wind() const {return wind_;}
    // Immutable PHYSIS/game field; never mutate the underlying snapshot
    // after publication to rendering and forest worker owners.
    void setWindField(std::shared_ptr<const ForestWindField> field) {
        if(field)field->validate();
        const bool wasActive=gpuCrownWindActive();
        const bool hasWind=field && field->anyWind();
        windField_=std::move(field);
        fieldHasWind_=hasWind;
        if(wasActive!=gpuCrownWindActive())rebuildPhenologyMaterials();
    }
    std::shared_ptr<const ForestWindField> windField() const {
        return windField_;
    }
    void setPresentationTick(uint64_t tick) {presentationTick_=tick;}
    void setWindTransitionRange(int32_t startCm,int32_t endCm) {
        if(startCm<0 || endCm<=startCm || endCm>100000000)
            throw std::invalid_argument("TerraWeave wind transition range");
        viewTransitionStartCm_=startCm;
        viewTransitionEndCm_=endCm;
    }
    // Bounded per-frame temporary pose arena. 0 disables branch poses,
    // preserving the original low-cost whole-tree lean fallback.
    void setBranchPoseBudgetBytes(size_t bytes) {
        if(bytes>8u*1024u*1024u)
            throw std::invalid_argument("TerraWeave branch pose budget");
        branchPoseBudgetBytes_=bytes;
    }
    size_t branchPoseBudgetBytes() const {return branchPoseBudgetBytes_;}

    // Roots are optional visual assets: no mesh or GPU resource exists
    // until a soil snapshot reports exposed tree/shrub roots. Grass has none.
    void setRootProfile(uint32_t speciesId,RootProfile profile) {
        validateRootProfile(profile);
        if(!models_.contains(speciesId))
            throw std::invalid_argument("TerraWeave unregistered root species");
        for(const auto& [key,model]:rootModels_) {
            (void)model;
            if(key.first==speciesId)
                throw std::logic_error(
                    "TerraWeave root profile cannot change after prototype preparation");
        }
        rootProfiles_[speciesId]=profile;
    }
    static uint32_t exposedRootTier(const RootState& state,
                                    RootProfile profile) {
        if(!state.hasVisibleRoots || state.exposedCm==0 ||
           profile.habit==PlantHabit::Grass)return 0;
        const uint64_t numerator=uint64_t(state.exposedCm)*3u+
            profile.depthCm-1u;
        return uint32_t(std::clamp<uint64_t>(
            numerator/std::max(1u,profile.depthCm),1u,3u));
    }
    void setRootStates(const std::vector<RootState>& states) {
        std::map<std::pair<uint32_t,uint64_t>,RootState> next;
        for(const auto& state:states) {
            const auto profile=rootProfile(state.speciesId);
            if(state.habit!=profile.habit ||
               state.habit==PlantHabit::Grass ||
               state.supportPermille>1000u ||
               state.exposedCm>profile.depthCm)
                throw std::invalid_argument("TerraWeave incompatible root state");
            if(!next.emplace(std::make_pair(state.speciesId,state.plantKey),
                             state).second)
                throw std::invalid_argument("TerraWeave duplicate root identity");
        }
        for(const auto& [key,state]:next) {
            const auto profile=rootProfile(key.first);
            const auto tier=exposedRootTier(state,profile);
            if(!tier)continue;
            const auto modelKey=std::make_pair(key.first,tier);
            if(!rootModels_.contains(modelKey))
                rootModels_.emplace(modelKey,makeExposedRootModel(
                    key.first,prototypeSeeds_.at(key.first),profile,tier));
        }
        rootStates_.swap(next);
    }
    size_t generatedRootPrototypes()const{return rootModels_.size();}
    bool pendingRootUploads()const {
        for(const auto& [key,model]:rootModels_) {
            (void)key;
            if(!model->vb.valid() || !model->ib.valid())return true;
        }
        return false;
    }

    size_t prototypeCount() const { return models_.size(); }
    render::Model* prototype(uint32_t speciesId) const {
        const auto it = models_.find(speciesId);
        return it == models_.end() ? nullptr : it->second.get();
    }

    render::Model* billboardPrototype(uint32_t speciesId) const {
        const auto it = billboards_.find(speciesId);
        return it == billboards_.end() ? nullptr : it->second.get();
    }

    uint32_t billboardAzimuthCount(uint32_t speciesId) const {
        const auto it = billboardMaterials_.find(speciesId);
        return it == billboardMaterials_.end() ? 0u :
               static_cast<uint32_t>(it->second.size());
    }

    // Configure before the first upload. The two switches are independent;
    // retaining CPU geometry does not change ordinary LOD selection.
    void configureHostRigidLod(bool retainGeometry,bool explicitTier){
        if(uploadStarted_)throw std::logic_error("TerraWeave forest caster policy after upload");
        retainLumaCasterGeometry_=retainGeometry;hostRigidLod_=explicitTier;
    }
    void configureLumaImpostorCasters(bool enabled){
        if(uploadStarted_||!models_.empty()||(enabled&&!retainLumaCasterGeometry_))
            throw std::logic_error("TerraWeave impostor casters require pre-prototype retained geometry");
        lumaImpostorCasters_=enabled;
    }
    // Prepare/upload once on the render thread. Keep the same adapter alive
    // for every scene frame and releaseModels before destroying the gfx device.
    bool uploadModels(gfx::Device& device) {
        uploadStarted_=true;
        const bool proveWind=hierarchicalWind_&&retainLumaCasterGeometry_&&treeGeometry()==ArborTreeGeometry::Merged;
        const bool proveImpostor=proveWind&&lumaImpostorCasters_;
        std::set<const render::Model*> freshlyUploaded;
        const auto upload = [&](auto& registry,bool proven) {
            for (auto& [id, model] : registry) {
                (void)id;
                if (model->vb.valid() && model->ib.valid()) continue;
                render::prepareModelUpload(*model);
                // VSM wind/impostor proofs certify the model's own VB/IB. Backends with shared
                // indexed MDI (Vulkan) would otherwise move small prototypes and cards into a
                // geometry-pool page, and the proof would be refused there.
                if(proven)model->batching.allowGeometryPool=false;
                if (!render::uploadModel(device, *model,false,true,retainLumaCasterGeometry_)) return false;
                if(proveWind)freshlyUploaded.insert(model.get());
            }
            return true;
        };
        // A finite VSM route borrows the same retained exact upload used
        // by checked Luma geometry. Ordinary forests allocate no proof.
        if(!upload(models_,proveWind)||!upload(bareModels_,false)||!upload(billboards_,proveImpostor)||!upload(rootModels_,false))return false;
        if(proveWind){
            for(const auto& [id,model]:models_){
                const auto old=sunVsmWindSources_.find(id);
                if(old!=sunVsmWindSources_.end()&&old->second.current(device,*model))continue;
                sunVsmWindSources_.erase(id);
                // A revision edit behind an already resident handle is not
                // evidence that the retained CPU geometry was reuploaded.
                if(!freshlyUploaded.contains(model.get()))continue;
                if(auto proof=render::prepareSunVsmPackedWindSource(device,*model))
                    sunVsmWindSources_.emplace(id,std::move(*proof));
            }
        }
        if(proveImpostor)for(const auto& [id,model]:billboards_){
            const auto old=sunVsmImpostorSources_.find(id);
            if(old!=sunVsmImpostorSources_.end()&&old->second.current(device,*model))continue;
            sunVsmImpostorSources_.erase(id);
            if(!freshlyUploaded.contains(model.get()))continue;
            if(auto proof=render::prepareSunVsmImpostorSource(device,*model))
                sunVsmImpostorSources_.emplace(id,std::move(*proof));
        }
        return true;
    }

    void releaseModels(gfx::Device& device) {
        sunVsmWindSources_.clear();sunVsmImpostorSources_.clear();
        for (auto& [id, model] : models_) {
            (void)id;
            render::releaseModel(device, *model);
        }
        for (auto& [id, model] : bareModels_) {
            (void)id;
            render::releaseModel(device, *model);
        }
        for (auto& [id, model] : billboards_) {
            (void)id;
            render::releaseModel(device, *model);
        }
        for(auto& [key,model]:rootModels_) {
            (void)key;
            render::releaseModel(device,*model);
        }
    }

    // Does not allocate a per-instance model or a second render pipeline.
    // Use buildFloraBatches(...) for stable filtering, thinning and ordering;
    // Renderer3D selects each branch's geometry LOD by its projected size.
    // Far Impostor batches use one camera-facing alpha-masked full-tree quad
    // with the nearest 4/8/16-view silhouette atlas slice as material override.
    template<class Emit>
    void forEachDraw(const std::vector<FloraBatch>& batches,
                     ForestRenderOriginCm origin, Emit&& emit,
                     std::optional<ForestCameraCm> camera = std::nullopt) const {
        // Renderer3D::drawModel consumes nodeWorld synchronously and copies
        // node transforms into render items. For callbacks collecting draws,
        // pointers stay valid until the next forEachDraw() invocation.
        branchPoseArena_.clear();
        size_t branchPoseBytes=0;
        const auto inside = [](int64_t v) {
            return v >= -kWorldLimitCm && v <= kWorldLimitCm;
        };
        if (!inside(origin.x) || !inside(origin.y) || !inside(origin.z))
            throw std::out_of_range("TerraWeave forest render origin");
        if (camera && (!inside(camera->x) || !inside(camera->z)))
            throw std::out_of_range("TerraWeave forest camera extent");
        const ForestCameraCm macroCamera=camera.value_or(
            ForestCameraCm{origin.x,origin.z});
        const ForestWindState macroWind=sampleForestWindField(
            windField_.get(),macroCamera.x,macroCamera.z,wind_);
        for (const FloraBatch& batch : batches) {
            const render::Model* leafy = batch.lod == TreeLOD::Impostor
                ? billboardPrototype(batch.speciesId)
                : prototype(batch.speciesId);
            if (!leafy) throw std::invalid_argument("TerraWeave unregistered forest species");
            const auto wood = batch.lod == TreeLOD::Impostor ? bareModels_.end() : bareModels_.find(batch.speciesId);
            for (const FoliageInstance& instance : batch.instances) {
                if (instance.speciesId != batch.speciesId ||
                    instance.scalePermille == 0 || instance.scalePermille > 10000 ||
                    instance.yawMilliDegrees >= 360000)
                    throw std::invalid_argument("TerraWeave invalid forest instance");
                if (!inside(instance.xCm) || !inside(instance.zCm) ||
                    !inside(instance.heightCm))
                    throw std::out_of_range("TerraWeave forest instance extent");

                // Subtract in int64 BEFORE converting to float: a floating
                // origin prevents visible jitter in large streamed worlds.
                const render::float3 relative{
                    float(instance.xCm - origin.x) * 0.01f,
                    float(int64_t(instance.heightCm) - origin.y) * 0.01f,
                    float(instance.zCm - origin.z) * 0.01f
                };
                const float yaw = batch.lod == TreeLOD::Impostor
                    ? std::atan2(float((camera ? camera->x : origin.x) - instance.xCm),
                                 float((camera ? camera->z : origin.z) - instance.zCm))
                    : float(instance.yawMilliDegrees) * 0.000017453292519943295f;
                const float scale = float(instance.scalePermille) * 0.001f;
                ForestWindState windAtTree=wind_;
                if(windField_){
                    windAtTree=sampleForestWindField(
                        windField_.get(),instance.xCm,instance.zCm,wind_);
                    const int64_t distance=std::max(
                        std::abs(instance.xCm-macroCamera.x),
                        std::abs(instance.zCm-macroCamera.z));
                    const int64_t start=std::max<int64_t>(
                        0,viewTransitionStartCm_);
                    const int64_t end=std::max<int64_t>(
                        start+1,viewTransitionEndCm_);
                    const uint32_t blend=distance<=start ? 0u :
                        distance>=end ? 1000u :
                        static_cast<uint32_t>(
                            (distance-start)*1000/(end-start));
                    windAtTree=blendForestWind(windAtTree,macroWind,blend);
                }
                const bool localWindActive=windAtTree.maxLeanMilliDegrees>0 &&
                    (windAtTree.xCmPerSec!=0 || windAtTree.zCmPerSec!=0);
                const uint32_t canopyCover=canopyCoverPermille(
                    phenology_,evergreen_.at(batch.speciesId));
                // Both the branch model and the impostor use bark material 0
                // and foliage material 1. Bare deciduous trees submit ONLY
                // bark, eliminating invisible leaf draws in winter. Grown trees
                // have a model of wood with the fine branches that leaves hide.
                const bool bare=canopyCover==0u || instance.foliagePermille==0u;
                const bool woodOnly=bare && wood!=bareModels_.end();
                const render::Model* model=woodOnly ? wood->second.get() : leafy;
                render::ModelDraw draw;
                draw.model = model;
                if(bare && !woodOnly)
                    draw.primitiveMaterialFilter=0;
                const float brightness=0.65f+
                    0.35f*float(std::min(instance.foliagePermille,1000u))*0.001f;
                draw.tint={brightness,brightness,brightness,1.0f};
                if (batch.lod == TreeLOD::Impostor) {
                    const auto& variants =
                        (phenology_==CanopyPhenology{} && !gpuCrownWindActive()) ?
                        billboardMaterials_.at(batch.speciesId) :
                        seasonalBillboardMaterials_.at(batch.speciesId);
                    const uint32_t azimuth = camera
                        ? selectArborImpostorAzimuth(
                            instance.yawMilliDegrees, instance.xCm, instance.zCm,
                            camera->x, camera->z,
                            static_cast<uint32_t>(variants.size()))
                        : 0u;
                    draw.materials = &variants[azimuth]; // stable per-species override
                } else if(!woodOnly && (phenology_!=CanopyPhenology{} ||
                          gpuCrownWindActive())) {
                    draw.materials=&seasonalNearMaterials_.at(batch.speciesId);
                }
                draw.world = render::mat4::translate(relative);
                const bool rigWind=hierarchicalWind_ && batch.lod!=TreeLOD::Impostor;
                if(localWindActive && !rigWind) {
                    const auto lean=forestTreeLean(
                        windAtTree,presentationTick_,
                        instance.key ^ (uint64_t(instance.speciesId)<<32));
                    constexpr float millidegToRadians=0.000017453292519943295f;
                    // Apply lean in WORLD coordinates, before the tree's
                    // local yaw. Rotating around the trunk root avoids
                    // sliding the root point across terrain during sway.
                    draw.world = draw.world *
                        render::mat4::rotateZ(
                            -float(lean.towardX)*millidegToRadians) *
                        render::mat4::rotateX(
                             float(lean.towardZ)*millidegToRadians);
                }
                draw.world = draw.world * render::mat4::rotateY(yaw) *
                             render::mat4::scale({scale, scale, scale});
                // Nearby BranchLOD has independent rigid nodes for trunk
                // and branches. Bend each child around its own stable
                // branch pivot while preserving parent hierarchy. More
                // distant impostors remain on the cheap whole-tree sway.
                if(batch.lod!=TreeLOD::Impostor && !rigWind &&
                   windAtTree.branchFlexPermille>0 &&
                   localWindActive) {
                    const auto& pivots=branchPivots_.at(batch.speciesId);
                    const size_t bytes=model->nodes.size()*
                        sizeof(render::mat4);
                    if(model->nodes.size()>1 &&
                       bytes<=branchPoseBudgetBytes_ &&
                       branchPoseBytes<=branchPoseBudgetBytes_-bytes) {
                        branchPoseArena_.emplace_back();
                        buildBranchWindPose(*model,pivots,instance,
                                            windAtTree,batch.lod,
                                            branchPoseArena_.back());
                        draw.nodeWorld=&branchPoseArena_.back();
                        branchPoseBytes+=bytes;
                    }
                }
                // Namespaced stable per-tree identity; never derive it from
                // the transient index in the GPU instance buffer.
                draw.persistentId = detail::mix64(
                    instance.key ^ (uint64_t(instance.speciesId) << 32) ^
                    0x54eaa75eedc0de11ULL);
                if (draw.persistentId == 0) draw.persistentId = 1;
                draw.flags = render::kDrawStatic;
                // Ray tracing: grass-habit flora is RtSourceClass::Foliage (traced only with
                // Renderer3D::setRayTracingFoliage); trees and shrubs stay General.
                if (const auto habit = rootProfiles_.find(batch.speciesId);
                    habit != rootProfiles_.end() && habit->second.habit == PlantHabit::Grass)
                    draw.flags |= render::kDrawRtFoliage;
                // Merged trees: Terra's FloraView distance tier picks the
                // whole-tree mesh (High=Full, Medium=Reduced, Low=Minimal).
                // The renderer's projected-size metric is too conservative
                // for a whole 20 m tree and would keep it at Full.
                if(batch.lod!=TreeLOD::Impostor && (hostRigidLod_ || (model->nodes.size()==1 &&
                   !model->meshes.empty() && model->meshes[0].lods.size()==2))){
                    draw.lodLevel=batch.lod==TreeLOD::High?0:batch.lod==TreeLOD::Medium?1:2;
                    draw.hostSelectedRigidLod=hostRigidLod_;
                }
                if(rigWind) {
                    // Rig materials always carry a vertex-offset graph. A zero
                    // bound means "unbounded" to Renderer3D (no culling, no
                    // LOD), so calm trees declare a tiny bound; scene wind
                    // (Renderer3D::applyWindRig) widens it when it applies.
                    draw.maxVertexOffsetMetres=0.01f;
                    // One GPU pass bends trunk, branches, twigs and leaves.
                    if(localWindActive) {
                        render::wind::SceneWind sw;
                        sw.x=float(windAtTree.xCmPerSec)*0.01f;
                        sw.z=float(windAtTree.zCmPerSec)*0.01f;
                        sw.gust=float(windAtTree.gustPermille)*0.001f;
                        sw.metresPerMps=hierarchicalWindScale_*
                            (float(windAtTree.maxLeanMilliDegrees)/1500.0f)*
                            (0.25f+0.75f*float(windAtTree.branchFlexPermille)*0.001f)*
                            (batch.lod==TreeLOD::High?1.0f:batch.lod==TreeLOD::Medium?0.8f:0.55f);
                        auto params=render::wind::windRigParamsForDraw(sw,draw.world);
                        constexpr double tau=6.283185307179586;
                        const uint64_t cycle=std::max<uint32_t>(1,windAtTree.cycleTicks);
                        const double stagger=double(detail::mix64(instance.key)%1000u)*0.001*tau;
                        params.phase=float(std::fmod(tau*double(presentationTick_%(cycle*64u))/double(cycle)+stagger,tau*64.0));
                        draw.vertexParameters=render::wind::windRigVertexParameters(params);
                        draw.useVertexParameters=true;
                        draw.maxVertexOffsetMetres=std::min(10.0f,
                            render::wind::windRigMaxOffsetMetres(params)*scale);
                    }
                } else if(gpuCrownWindActive()) {
                    // Bound is also required for leafless bark-only draws:
                    // graph materials remain attached to the model even when
                    // primitiveMaterialFilter suppresses the leaf primitive.
                    draw.maxVertexOffsetMetres=kCanopyGpuWindMaxOffsetMetres;
                }
                if(!rigWind && gpuCrownWindActive() && localWindActive &&
                   canopyCover>0u) {
                    const float tier=batch.lod==TreeLOD::High ? 1.0f :
                                     batch.lod==TreeLOD::Medium ? 0.75f :
                                     batch.lod==TreeLOD::Low ? 0.5f : 0.35f;
                    draw.vertexParameters=canopyWindVertexParameters(
                        windAtTree,presentationTick_,yaw,tier);
                    draw.useVertexParameters=true;
                }
                emit(draw);
                // A tree whose ground was eroded remains at its planting
                // height. Only a precomputed exposed-root tier adds one
                // separate, shared bark model draw; no root mesh is
                // generated or submitted for normal flat-ground plants.
                if(batch.lod!=TreeLOD::Impostor) {
                    const auto id=std::make_pair(instance.speciesId,
                                                 instance.key);
                    if(const auto root=rootStates_.find(id);
                       root!=rootStates_.end()) {
                        const uint32_t tier=exposedRootTier(
                            root->second,rootProfile(instance.speciesId));
                        if(tier) {
                            const auto proto=rootModels_.find(
                                {instance.speciesId,tier});
                            if(proto!=rootModels_.end() &&
                               proto->second->vb.valid() &&
                               proto->second->ib.valid()) {
                                render::ModelDraw exposed;
                                exposed.model=proto->second.get();
                                exposed.world=render::mat4::translate(relative)*
                                    render::mat4::rotateY(yaw)*
                                    render::mat4::scale({scale,scale,scale});
                                exposed.flags=render::kDrawStatic;
                                exposed.persistentId=detail::mix64(
                                    draw.persistentId^0xe91aa6f5bba64271ULL);
                                if(!exposed.persistentId)exposed.persistentId=1;
                                emit(exposed);
                            }
                        }
                    }
                }
            }
        }
    }

    // Rotation-independent bound of all original mesh tiers and the actual
    // impostor for the declared local wind ceiling; no second wind solver.
    std::optional<float> sunVsmFiniteSpeciesRadius(const gfx::Device& device,
            uint32_t species,float maxLocalWind) const {
        if(!hierarchicalWind_||!retainLumaCasterGeometry_||!hostRigidLod_||
           treeGeometry()!=ArborTreeGeometry::Merged||!rootStates_.empty()||
           !std::isfinite(maxLocalWind)||maxLocalWind<0||maxLocalWind>1)return {};
        const auto* mesh=prototype(species);
        const auto* card=billboardPrototype(species);
        const auto rig=sunVsmWindSources_.find(species);
        const auto imp=sunVsmImpostorSources_.find(species);
        if(!mesh||!card||rig==sunVsmWindSources_.end()||imp==sunVsmImpostorSources_.end()||
           !rig->second.current(device,*mesh)||!imp->second.current(device,*card)||
           rig->second.levels!=3)return {};
        double radius=0;
        auto include=[&](const render::SunVsmWorldBounds& box){
            const auto absMax=[](float x,float y){return std::max(std::abs(double(x)),std::abs(double(y)));};
            radius=std::max(radius,std::hypot(absMax(box.lo.x,box.hi.x),
                absMax(box.lo.y,box.hi.y),absMax(box.lo.z,box.hi.z)));
        };
        for(int level=0;level<3;++level){
            render::SunVsmWorldBounds box;
            if(!rig->second.bounds(level,rig->second.meshes[size_t(level)],
                    {maxLocalWind,maxLocalWind,0,1},box))return {};
            include(box);
        }
        render::SunVsmWorldBounds box;
        // .35 is the full canopy amplitude before impostor attenuation.
        if(!render::sunVsmCanopyBounds(imp->second.local,{.35f,.35f,0,1},box))return {};
        include(box);
        radius=radius*1.001+.01;
        if(!std::isfinite(radius)||radius>=render::kSunVsmFiniteWorldLimit)return {};
        return std::nextafter(float(radius),std::numeric_limits<float>::infinity());
    }

    // Global world-space bound before inverse uniform scale. Existing
    // bilerp, border feather and macro blend are convex, apart from integer
    // truncation: at most four truncations per component (six cm/s in norm).
    std::optional<double> sunVsmFiniteWorldWind(const render::wind::SceneWind& scene) const {
        if(!std::isfinite(scene.x)||!std::isfinite(scene.z)||
           !std::isfinite(scene.seconds)||!std::isfinite(scene.gust)||
           !std::isfinite(scene.metresPerMps)||std::abs(scene.x)>1000||
           std::abs(scene.z)>1000||std::abs(scene.metresPerMps)>1)return {};
        double magnitude=std::hypot(double(scene.x),double(scene.z))*std::abs(double(scene.metresPerMps));
        if(wind_.maxLeanMilliDegrees>0){
            double speed=std::hypot(double(wind_.xCmPerSec),double(wind_.zCmPerSec));
            if(windField_){
                // Field is validated and immutable at setWindField().
                for(const auto& v:windField_->samples)
                    speed=std::max(speed,std::hypot(double(v.xCmPerSec),double(v.zCmPerSec)));
                if(speed>0)speed+=6.;
            }
            const double local=speed*.01*
                double(hierarchicalWindScale_)*(double(wind_.maxLeanMilliDegrees)/1500.)*
                (.25+.75*double(wind_.branchFlexPermille)*.001);
            magnitude=std::max(magnitude,local);
        }
        return magnitude*1.002; // float conversion and inverse-scale slack
    }

    // Explicit finite authored placement owner. The caller guarantees that
    // these authored mesh/impostor batches contain EVERY forest caster in the certified world
    // domain (not buildFloraBatches' camera-thinned streaming snapshot).
    // Only the retained, merged, canonical WindRig route is admitted here.
    // Request VSM and a stable full-scene envelope/alpha epoch first.
    // Returns source submission eligibility, not GPU raster/receiver success.
    bool submitSunVsmFinite(render::Renderer3D& renderer,gfx::Device& device,
            const std::vector<FloraBatch>& batches,ForestRenderOriginCm origin,
            bool completeAuthoredPlacements) const {
        // A foreign device cannot authorize (or safely submit) these handles.
        if(!renderer.modelPacketDeviceMatches(device)){
            renderer.rejectSunVsmCasterSource();return false;
        }
        auto fallback=[&](){submit(renderer,batches,origin);return false;};
        if(!renderer.wantsSunVsmCasterSources()||!completeAuthoredPlacements||
           !hierarchicalWind_||!retainLumaCasterGeometry_||
           treeGeometry()!=ArborTreeGeometry::Merged||!rootStates_.empty()||batches.size()>512||
           renderer.windRigDebugView()!=render::wind::WindDebugView::Off)return fallback();
        // Keep bounded draw snapshots; no per-tree geometry, pose or GPU buffer.
        // Never reinterpret camera cards or omitted roots as mesh casters.
        size_t count=0;
        std::set<std::pair<uint32_t,uint64_t>> ids;
        std::map<const render::Model*,const render::SunVsmPackedWindSource*> proofs;
        std::map<const render::Model*,const render::SunVsmImpostorSource*> impostorProofs;
        for(const auto& batch:batches){
            if((batch.lod!=TreeLOD::High&&batch.lod!=TreeLOD::Medium&&batch.lod!=TreeLOD::Low&&batch.lod!=TreeLOD::Impostor)||
               batch.instances.size()>512-count)return fallback();
            if(const auto habit=rootProfiles_.find(batch.speciesId);
               habit!=rootProfiles_.end()&&habit->second.habit==PlantHabit::Grass)return fallback();
            if(!batch.instances.empty()){
                if(batch.lod==TreeLOD::Impostor){
                    const auto proof=sunVsmImpostorSources_.find(batch.speciesId);
                    const auto* model=billboardPrototype(batch.speciesId);
                    if(!model||proof==sunVsmImpostorSources_.end()||!proof->second.current(device,*model))return fallback();
                    impostorProofs.emplace(model,&proof->second);
                }else{
                    const auto proof=sunVsmWindSources_.find(batch.speciesId);
                    const auto* model=prototype(batch.speciesId);
                    if(!model||proof==sunVsmWindSources_.end()||!proof->second.current(device,*model))return fallback();
                    proofs.emplace(model,&proof->second);
                }
            }
            for(const auto& v:batch.instances)
                if(!v.key||!ids.emplace(v.speciesId,v.key).second)return fallback();
            count+=batch.instances.size();
        }
        const auto cameraCm=drawCameraCm(renderer,origin);
        std::vector<render::ModelDraw> original,certified;
        original.reserve(count);certified.reserve(count);
        bool valid=true;
        std::set<uint64_t> persistent;
        size_t animationCasters=0;
        forEachDraw(batches,origin,[&](const render::ModelDraw& d){
            original.push_back(d);
            if(!valid)return;
            if(!d.model||!d.persistentId||!persistent.insert(d.persistentId).second||
               d.nodeWorld||d.vertexOverride.valid()){valid=false;return;}
            if(const auto card=impostorProofs.find(d.model);card!=impostorProofs.end()){
                const auto* proof=card->second;
                if(!d.materials||d.materials->size()!=2||d.lodLevel>0||d.hostSelectedRigidLod||
                   animationCasters>1022||!proof->material(*d.model,(*d.materials)[0],false)||
                   !proof->material(*d.model,(*d.materials)[1],true)||
                   !render::modelCpuFiniteAffine(d.world)){valid=false;return;}
                animationCasters+=2;
                render::ModelDraw out=d;
                // Preserve Flora's actual camera-facing transform and UV
                // override; never turn the card toward the shadow camera.
                // The bark stays rigid. The foliage uses the existing
                // texture-free canopy graph (zero inputs when calm).
                if(!out.useVertexParameters)out.vertexParameters={0,0,0,0};
                out.useVertexParameters=true;
                render::SunVsmWorldBounds bounds;
                if(!render::sunVsmCanopyBounds(proof->local,out.vertexParameters,bounds)){
                    valid=false;return;
                }
                out.flags&=~uint32_t(render::kDrawStatic);
                out.sunVsmStaticCaster=false;out.sunVsmImpostorCaster=true;
                out.sunVsmSourceGeneration=proof->generation;
                out.sunVsmAnimationRevision=proof->generation;
                out.sunVsmAnimationBoundsMin=bounds.lo;out.sunVsmAnimationBoundsMax=bounds.hi;
                certified.push_back(std::move(out));return;
            }
            if(d.lodLevel<0||d.lodLevel>2){valid=false;return;}
            // Match the exact owning prototype and current immutable upload.
            const auto found=proofs.find(d.model);
            if(found==proofs.end()){valid=false;return;}
            const auto* proof=found->second;
            const auto& mats=d.materials?*d.materials:d.model->materials;
            if(mats.size()<d.model->materials.size()){valid=false;return;}
            const auto& node=d.model->nodes[0];
            const int selected=render::hostRigidLodMesh(*d.model,node,d.lodLevel);
            if(selected<0){valid=false;return;}
            const auto& mesh=d.model->meshes[size_t(selected)];
            for(const auto& p:mesh.primitives){
                if(!p.indexCount)continue;
                if(++animationCasters>1024||p.material<0||size_t(p.material)>=mats.size()){
                    valid=false;return;
                }
                const auto& mat=mats[size_t(p.material)];
                const auto current=render::checkedPackedWindRig(device,*d.model,mat);
                if(!current||!proof->rig.same(*current)||mat.vertexColors||mat.transparent||
                   mat.shading!=render::ShadingModel::Pbr||
                   (mat.alpha!=render::AlphaMode::Opaque&&mat.alpha!=render::AlphaMode::Mask)){
                    valid=false;return;
                }
            }
            render::ModelDraw out=d;
            // Precisely mirror Renderer3D::applyWindRig on a calm Flora draw.
            // When no wind owner supplies parameters, zero is the ordinary
            // graph's input. Explicit parameters prevent a second injection.
            if(!out.useVertexParameters){
                out.vertexParameters=render::wind::windRigVertexParameters(
                    render::wind::windRigParamsForDraw(renderer.sceneWind(),out.world));
                out.useVertexParameters=true;
            }
            render::SunVsmWorldBounds bounds;
            if(!proof->bounds(out.lodLevel,selected,out.vertexParameters,bounds)||
               !render::modelCpuFiniteAffine(out.world)){valid=false;return;}
            out.flags&=~uint32_t(render::kDrawStatic);
            out.sunVsmStaticCaster=false;
            // The very same explicit authored tier drives both ordinary
            // raster and VSM. Never let automatic LOD or shadow proxies
            // silently substitute a different mesh while the proof is live.
            out.hostSelectedRigidLod=true;
            if(!render::hostRigidLodDrawAdmitted(out)){valid=false;return;}
            out.sunVsmSourceGeneration=proof->generation;
            // Rig pixels are immutable within this publication; exact wind
            // parameters and world matrices already enter the roster key.
            out.sunVsmAnimationRevision=proof->generation;
            out.sunVsmAnimationBoundsMin=bounds.lo;out.sunVsmAnimationBoundsMax=bounds.hi;
            certified.push_back(std::move(out));
        },cameraCm);
        if(!valid||original.size()!=count||certified.size()!=count){
            renderer.rejectSunVsmCasterSource();
            for(const auto& d:original)renderer.drawModel(d);
            return false;
        }
        for(const auto& d:certified)renderer.drawModel(d);
        return true;
    }

    // The host first requests VSM with a stable full-scene envelope containing
    // resident AND omitted chunks. It must not derive coverage from batches.
    // Reuse the finite authored draw path and existing renderer exclusions;
    // if anything fails, ordinary submitted geometry is still drawn once.
    bool submitSunVsmCovered(render::Renderer3D& renderer,gfx::Device& device,
            const std::vector<FloraBatch>& batches,ForestRenderOriginCm origin,
            const ForestSunVsmCoverage& coverage,uint64_t currentPublication) const {
        if(!renderer.modelPacketDeviceMatches(device)){
            renderer.rejectSunVsmCasterSource();return false;
        }
        if(!renderer.wantsSunVsmCasterSources()){
            submit(renderer,batches,origin);return false;
        }
        const auto omitted=forestSunVsmOmittedBounds(coverage,currentPublication,origin,batches);
        if(!omitted){submit(renderer,batches,origin);return false;}
        for(const auto& bounds:*omitted)
            if(!renderer.excludeSunVsmCasterSource(bounds.lo,bounds.hi)){
                submit(renderer,batches,origin);return false;
            }
        // Membership has been proved for every resident authored placement;
        // every other occupied chunk has an explicit unavailable-source bound.
        return submitSunVsmFinite(renderer,device,batches,origin,true);
    }

    // Ordinary camera-streamed Flora is not a full-domain certificate.
    // Call after Renderer3D::beginScene and before Renderer3D::render.
    void submit(render::Renderer3D& renderer, const std::vector<FloraBatch>& batches,
                ForestRenderOriginCm origin = {}) const {
        if(renderer.wantsSunVsmCasterSources())renderer.rejectSunVsmCasterSource();
        const auto cameraCm=drawCameraCm(renderer,origin);
        if (renderer.windRigDebugView() != render::wind::WindDebugView::Skeleton) {
            forEachDraw(batches, origin, [&](const render::ModelDraw& draw) {
                renderer.drawModel(draw);
            }, cameraCm);
            return;
        }
        std::map<const render::Model*, std::optional<render::wind::ModelWindRigView>> rigs;
        std::vector<render::wind::WindDebugLine> lines;
        constexpr size_t maxLines = 16384;
        forEachDraw(batches, origin, [&](const render::ModelDraw& draw) {
            if (!draw.model || lines.size() + 4 > maxLines) return;
            auto [it, inserted] = rigs.try_emplace(draw.model);
            if (inserted) it->second = render::wind::findWindRig(*draw.model);
            if (!it->second) return;
            const auto params = render::wind::windRigParamsForDraw(renderer.sceneWind(), draw.world);
            render::wind::windRigDebugLines(*it->second, draw.world, params, lines, 4,
                                             (maxLines - lines.size()) / 4);
        }, cameraCm);
        for (const auto& line : lines)
            renderer.line({line.a.x,line.a.y,line.a.z}, {line.b.x,line.b.y,line.b.z}, line.rgba);
    }

private:
    static ForestCameraCm drawCameraCm(const render::Renderer3D& renderer,ForestRenderOriginCm origin){
        const auto camera = renderer.cameraPos();
        const double relativeXcm = double(camera.x) * 100.0;
        const double relativeZcm = double(camera.z) * 100.0;
        if (!std::isfinite(relativeXcm) || !std::isfinite(relativeZcm) ||
            std::fabs(relativeXcm) > double(kWorldLimitCm) * 2.0 ||
            std::fabs(relativeZcm) > double(kWorldLimitCm) * 2.0)
            throw std::out_of_range("TerraWeave forest camera extent");
        if(origin.x < -kWorldLimitCm||origin.x>kWorldLimitCm||
           origin.z < -kWorldLimitCm||origin.z>kWorldLimitCm)
            throw std::out_of_range("TerraWeave forest origin");
        return {origin.x + static_cast<int64_t>(std::llround(relativeXcm)),
                origin.z + static_cast<int64_t>(std::llround(relativeZcm))};
    }

    RootProfile rootProfile(uint32_t speciesId)const {
        if(const auto it=rootProfiles_.find(speciesId);
           it!=rootProfiles_.end())return it->second;
        return defaultRootProfile(PlantHabit::Tree);
    }
    bool gpuCrownWindActive() const {
        return wind_.branchFlexPermille>0 &&
               wind_.maxLeanMilliDegrees>0 &&
               ((wind_.xCmPerSec!=0 || wind_.zCmPerSec!=0) ||
                fieldHasWind_);
    }
    // All Arbor branch geometry is authored in model-space centimetres
    // converted to metres, not re-centered around a local branch origin.
    // Therefore compose cumulative model-space transforms around each
    // branch's presentation start pivot; children inherit their parent's pose.
    void buildBranchWindPose(
            const render::Model& model,
            const std::vector<render::float3>& pivots,
            const FoliageInstance& instance,const ForestWindState& wind,
            TreeLOD lod,std::vector<render::mat4>& pose) const {
        pose.resize(model.nodes.size());
        constexpr float milliRadians=0.000017453292519943295f;
        // Soften articulated sway as distance tiers approach impostor LOD;
        // the far static HLOD then receives only low-cost root motion.
        const float lodScale=lod==TreeLOD::High ? 1.0f :
                             lod==TreeLOD::Medium ? 0.65f : 0.25f;
        const float flex=float(wind.branchFlexPermille)*0.001f*lodScale;
        const uint64_t treeKey=instance.key ^
            (uint64_t(instance.speciesId)<<32);
        for(int nodeIndex:model.order){
            const size_t n=static_cast<size_t>(nodeIndex);
            const int parent=model.nodes[n].parent;
            const render::mat4 parentPose=parent>=0 ?
                pose[size_t(parent)] : render::mat4::identity();
            if(n==0 || n>=pivots.size()) {
                pose[n]=parentPose; // keep trunk stable under root sway
                continue;
            }
            const uint64_t phaseKey=detail::mix64(treeKey ^
                detail::mix64(uint64_t(n)+0x4252414e43485744ULL));
            const auto lean=forestTreeLean(
                wind,presentationTick_,phaseKey);
            const auto pivot=pivots[n];
            const render::float3 neg{-pivot.x,-pivot.y,-pivot.z};
            const render::mat4 bend=
                render::mat4::translate(pivot) *
                render::mat4::rotateZ(
                    -float(lean.towardX)*milliRadians*flex) *
                render::mat4::rotateX(
                     float(lean.towardZ)*milliRadians*flex) *
                render::mat4::translate(neg);
            pose[n]=parentPose*bend;
        }
    }
    void rebuildPhenologyMaterials() {
        seasonalNearMaterials_.clear();
        seasonalBillboardMaterials_.clear();
        if(phenology_==CanopyPhenology{} && !gpuCrownWindActive())return;
        const auto tint=[this](render::Material& m,uint32_t coverage) {
            m.baseColor.x=std::clamp(m.baseColor.x*
                (float(phenology_.tintRPermille)*0.001f),0.0f,1.0f);
            m.baseColor.y=std::clamp(m.baseColor.y*
                (float(phenology_.tintGPermille)*0.001f),0.0f,1.0f);
            m.baseColor.z=std::clamp(m.baseColor.z*
                (float(phenology_.tintBPermille)*0.001f),0.0f,1.0f);
            if(coverage<1000u){
                m.baseColor.w*=float(coverage)*0.001f;
                m.alpha=render::AlphaMode::Blend;
                m.transparent=true;
                m.castShadow=false; // do not cast fully opaque summer leaf shadows
            }
        };
        for(const auto& [id,model]:models_) {
            auto materials=model->materials;
            if(materials.size()>1) {
                tint(materials[1],canopyCoverPermille(
                    phenology_,evergreen_.at(id)));
                // Rigged near trees keep their hierarchical wind graph.
                if(gpuCrownWindActive() && !hierarchicalWind_)
                    materials[1].shaderGraph=canopyWindGraph();
            }
            seasonalNearMaterials_.emplace(id,std::move(materials));
        }
        // The impostor atlas now has two disjoint pages in ONE GPU image:
        // bark material 0 is never tinted/faded, foliage material 1 is
        // seasonally adjusted. Per-azimuth override vectors remain stable
        // across frame submissions, with no per-instance materials.
        for(const auto& [id,variants]:billboardMaterials_) {
            auto seasonal=variants;
            const uint32_t coverage=canopyCoverPermille(
                phenology_,evergreen_.at(id));
            for(auto& materials:seasonal) {
                if(materials.size()!=2)
                    throw std::logic_error("TerraWeave impostor material slots");
                tint(materials[1],coverage);
                if(gpuCrownWindActive())
                    materials[1].shaderGraph=canopyWindGraph();
            }
            seasonalBillboardMaterials_.emplace(id,std::move(seasonal));
        }
    }
    CanopyPhenology phenology_{};
    ForestWindState wind_{};
    std::shared_ptr<const ForestWindField> windField_;
    bool fieldHasWind_=false;
    // Native scene config can set these to the Flora medium-to-cull band.
    // Defaults match the existing forest view; no field = no blend overhead.
    int32_t viewTransitionStartCm_=9000;
    int32_t viewTransitionEndCm_=24000;
    uint64_t presentationTick_=0;
    size_t branchPoseBudgetBytes_=4u*1024u*1024u;
    // Stable deque element addresses for ModelDraw::nodeWorld borrowed
    // pointers, valid until the next forEachDraw call on this adapter.
    mutable std::deque<std::vector<render::mat4>> branchPoseArena_;
    std::map<uint32_t,std::vector<render::float3>> branchPivots_;
    std::map<uint32_t,bool> evergreen_;
    std::map<uint32_t,uint64_t> prototypeSeeds_;
    PrototypeDecorator decorator_;
    bool impostorFromNearModel_=true;
    std::optional<int> impostorContourBands_;
    ArborTreeGeometry treeGeometry_=ArborTreeGeometry::Auto;
    TreeLodSettings treeLod_;
    bool hierarchicalWind_=false;
    bool retainLumaCasterGeometry_=false,hostRigidLod_=false,uploadStarted_=false;
    bool lumaImpostorCasters_=false;
    float hierarchicalWindScale_=0.035f;
    render::wind::WindMaskLibrary windMasks_;
    std::shared_ptr<render::wind::WindMaskAtlas> windAtlas_;
    render::wind::WindProfile defaultWindProfile_;
    std::map<uint32_t,render::wind::WindProfile> windProfiles_;
    std::map<uint32_t,RootProfile> rootProfiles_;
    std::map<std::pair<uint32_t,uint64_t>,RootState> rootStates_;
    std::map<std::pair<uint32_t,uint32_t>,
             std::unique_ptr<render::Model>> rootModels_;
    std::map<uint32_t,std::vector<render::Material>> seasonalNearMaterials_;
    std::map<uint32_t,std::vector<std::vector<render::Material>>> seasonalBillboardMaterials_;
    std::map<uint32_t,render::SunVsmPackedWindSource> sunVsmWindSources_;
    std::map<uint32_t,render::SunVsmImpostorSource> sunVsmImpostorSources_;
    std::map<uint32_t, std::unique_ptr<render::Model>> models_;
    std::map<uint32_t, std::unique_ptr<render::Model>> bareModels_; // grown trees without leaves
    std::map<uint32_t, std::unique_ptr<render::Model>> billboards_;
    // Lifetime of these vectors covers all queued ModelDraws until render().
    // Distinct views have distinct UV transforms; GPU texture stays shared.
    std::map<uint32_t, std::vector<std::vector<render::Material>>> billboardMaterials_;
};

} // namespace aiverse::terraweave
