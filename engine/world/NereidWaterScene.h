// NEREID: immutable water presentation snapshots with stable per-body GPU residency.
// No gameplay mutation, native game dependencies, or legacy unit ownership.
#pragma once
#include "engine/render/NereidSurfaceResident.h"
#include "engine/render/NereidFlowTexture.h"
#include "engine/mechanics/world/WorldAssets.h"
#include "engine/world/NereidRipples.h"
#include "engine/world/NereidWindField.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <future>
#include <functional>
#include <chrono>
#include <utility>
#include <stdexcept>
#include <vector>

namespace aiverse::world {

// Opt-in: an infinite body drawn by the spectral sea (NereidSeaScene.h) instead of the wave mesh. Presentation only.
struct NereidSpectralWaves {
    bool enabled=false;
    float wind=7.f;             // m/s, mean over the sea; 0: a mirror
    float direction=0.f;        // degrees it blows to: 0 along +X, 90 along +Z
    float swell=1.f;            // 0..2, share of the swell from far storms
    float clarity=-1.f;         // of the water: 0 green coast, 1 blue ocean; below 0: by depth
    float gravity=9.81f;        // m/s2; low gravity: long slow waves
    uint32_t seed=1;
    bool operator==(const NereidSpectralWaves&)const=default;
};

struct NereidSceneSurface {
    // Stable nonzero id supplied by host; 0 means legacy index-based id.
    // Live ECS adapters must supply generation-safe entity id, never a pool index.
    uint64_t id=0;
    lib::nereid::WaterBodyComponent body{};
    lib::nereid::WaterGeometryComponent geometry{};
    bool useGeometry=false;
    lib::nereid::WaterCurrentFieldComponent currentField{};
    bool useCurrentField=false;
    lib::nereid::WaterVortexFieldComponent vortices{};
    bool useVortices=false;
    lib::nereid::WaterSurfaceMeshOptions mesh{};
    lib::nereid::WaterSurfaceStyle style{};
    NereidSpectralWaves waves{};
    // Optional camera-distance LOD; fixed thresholds are presentation-only.
    bool autoLod=false;
    float mediumDistance=120.f, farDistance=400.f;
    float lodHysteresis=12.f;
};

// Strictly presentation-only equality; no hashing of padding or ECS mutation.
inline bool sameNereidSceneSurface(const NereidSceneSurface& a,
                                   const NereidSceneSurface& b) {
    const auto& x=a.body;const auto& y=b.body;
    const auto& m=a.mesh;const auto& n=b.mesh;
    const auto& u=a.style;const auto& v=b.style;
    if(!(a.waves==b.waves))return false;
    if(x.kind!=y.kind || x.footprint!=y.footprint ||
       x.center.x!=y.center.x || x.center.y!=y.center.y ||
       x.center.z!=y.center.z || x.surfaceY!=y.surfaceY ||
       x.bottomY!=y.bottomY || x.halfExtents.x!=y.halfExtents.x ||
       x.halfExtents.y!=y.halfExtents.y || x.radius!=y.radius ||
       x.flow.x!=y.flow.x || x.flow.y!=y.flow.y ||
       x.flow.z!=y.flow.z || x.priority!=y.priority ||
       x.enabled!=y.enabled || a.useGeometry!=b.useGeometry ||
       m.useGrade!=n.useGrade || (m.useGrade&&!lib::nereid::sameWaterRiverGrade(m.grade,n.grade)) ||
       m.lod!=n.lod || m.uvScale!=n.uvScale ||
       m.foamWidth!=n.foamWidth || m.oceanPatchRadius!=n.oceanPatchRadius ||
       m.oceanRings!=n.oceanRings || m.oceanInnerCell!=n.oceanInnerCell ||
       m.oceanInnerCells!=n.oceanInnerCells ||
       m.maxVertices!=n.maxVertices ||
       m.rippleTileGrid!=n.rippleTileGrid ||
       a.autoLod!=b.autoLod ||
       a.mediumDistance!=b.mediumDistance || a.farDistance!=b.farDistance ||
       a.lodHysteresis!=b.lodHysteresis ||
       u.deepR!=v.deepR || u.deepG!=v.deepG || u.deepB!=v.deepB ||
       u.foamR!=v.foamR || u.foamG!=v.foamG || u.foamB!=v.foamB ||
       u.foamStrength!=v.foamStrength ||
       u.refractionStrength!=v.refractionStrength ||
       u.absorption!=v.absorption || u.shoreFoamDepth!=v.shoreFoamDepth ||
       u.depthTint!=v.depthTint ||
       u.underwaterDistortion!=v.underwaterDistortion ||
       u.underwaterScattering!=v.underwaterScattering ||
       u.turbidity!=v.turbidity || u.siltR!=v.siltR || u.siltG!=v.siltG || u.siltB!=v.siltB ||
       u.rapidFoamStrength!=v.rapidFoamStrength ||
       u.rapidFlowThreshold!=v.rapidFlowThreshold ||
       u.rapidNoiseScale!=v.rapidNoiseScale ||
        u.rapidFoamR!=v.rapidFoamR ||
        u.rapidFoamG!=v.rapidFoamG ||
        u.rapidFoamB!=v.rapidFoamB ||
        u.rapidDetail!=v.rapidDetail ||
       u.opacity!=v.opacity ||
       u.specular!=v.specular)return false;
    if(a.useCurrentField!=b.useCurrentField||a.useVortices!=b.useVortices)return false;
    if(a.useCurrentField) {
        const auto& f=a.currentField;const auto& g=b.currentField;
        if(f.enabled!=g.enabled||f.bankFade!=g.bankFade||f.nodes.size()!=g.nodes.size())return false;
        for(size_t i=0;i<f.nodes.size();++i)
            if(f.nodes[i].downstream!=g.nodes[i].downstream||f.nodes[i].lateral!=g.nodes[i].lateral||f.nodes[i].shear!=g.nodes[i].shear)return false;
    }
    if(a.useVortices) {
        const auto& f=a.vortices;const auto& g=b.vortices;
        if(f.enabled!=g.enabled||f.vortices.size()!=g.vortices.size())return false;
        for(size_t i=0;i<f.vortices.size();++i) {
            const auto& p=f.vortices[i];const auto& q=g.vortices[i];
            if(p.center!=q.center||p.radius!=q.radius||p.circulation!=q.circulation||p.radial!=q.radial)return false;
        }
    }
    // Camera coordinates are intentionally excluded: resident ocean patches
    // separately snap their camera anchor to a stable grid.
    if(!a.useGeometry)return true;
    if(a.geometry.enabled!=b.geometry.enabled ||
       a.geometry.kind!=b.geometry.kind ||
       a.geometry.points.size()!=b.geometry.points.size())return false;
    for(size_t i=0;i<a.geometry.points.size();++i) {
        const auto& p=a.geometry.points[i];const auto& q=b.geometry.points[i];
        if(p.x!=q.x || p.z!=q.z || p.halfWidth!=q.halfWidth)return false;
    }
    return true;
}

// Geometry and baked vertex tint determine upload identity. Read-only
// body flow, current/vortex fields, priorities and shader-only style do not.
inline bool sameNereidSceneMeshSource(const NereidSceneSurface& a,
                                     const NereidSceneSurface& b) {
    const auto& x=a.body;const auto& y=b.body;
    const auto& m=a.mesh;const auto& n=b.mesh;
    const auto& u=a.style;const auto& v=b.style;
    if(x.kind!=y.kind || x.footprint!=y.footprint ||
       x.center!=y.center || x.surfaceY!=y.surfaceY ||
       x.bottomY!=y.bottomY || x.halfExtents!=y.halfExtents ||
       x.radius!=y.radius || x.enabled!=y.enabled ||
       a.useGeometry!=b.useGeometry ||
       m.useGrade!=n.useGrade || (m.useGrade&&!lib::nereid::sameWaterRiverGrade(m.grade,n.grade)) ||
       m.lod!=n.lod || m.uvScale!=n.uvScale ||
       m.foamWidth!=n.foamWidth ||
       m.oceanPatchRadius!=n.oceanPatchRadius ||
       m.oceanRings!=n.oceanRings || m.oceanInnerCell!=n.oceanInnerCell ||
       m.oceanInnerCells!=n.oceanInnerCells ||
       m.maxVertices!=n.maxVertices ||
       m.rippleTileGrid!=n.rippleTileGrid ||
       a.autoLod!=b.autoLod ||
       a.mediumDistance!=b.mediumDistance ||
       a.farDistance!=b.farDistance ||
       a.lodHysteresis!=b.lodHysteresis ||
       !render::sameNereidWaterVertexStyle(u,v))return false;
    if(!a.useGeometry)return true;
    if(a.geometry.enabled!=b.geometry.enabled ||
       a.geometry.kind!=b.geometry.kind ||
       a.geometry.points.size()!=b.geometry.points.size())return false;
    for(size_t i=0;i<a.geometry.points.size();++i) {
        const auto& p=a.geometry.points[i];
        const auto& q=b.geometry.points[i];
        if(p.x!=q.x || p.z!=q.z || p.halfWidth!=q.halfWidth)
            return false;
    }
    return true;
}

struct NereidSceneStats {
    size_t visible=0, resident=0, pending=0;
    uint32_t uploadsAttempted=0;
    size_t estimatedBytesAdmitted=0; // legacy metric name: now exact VB+IB array bytes
    size_t preparedBytes=0, budgetDeferred=0;
    size_t discGeomorphUploads=0,discGpuMorphSteps=0;
    size_t oceanFollowResidents=0,oceanFollowMeshUploads=0;
    size_t asyncPreparing=0, asyncDiscarded=0, stagingReservedBytes=0;
    size_t flowBuilds=0,flowUploads=0,flowPending=0,flowKnownBytes=0;
};
// What the last draw() queued: water draw calls and triangles (camera pass).
struct NereidSceneDrawStats {
    size_t surfaces=0,draws=0,triangles=0;
    size_t rippleQueries=0,rippleInspected=0,rippleCandidates=0,rippleSelected=0,rippleIndexedQueries=0,rippleIndexRebuilds=0;
    size_t rippleDeferredQueries=0;
};

class NereidWaterScene final {
    struct Slot {
        NereidSceneSurface source;
        uint64_t revision=0;
        std::unique_ptr<render::NereidSurfaceResident> gpu=
            std::make_unique<render::NereidSurfaceResident>();
        bool visible=true;
        std::optional<render::NereidPreparedSurface> prepared;
        std::optional<lib::nereid::WaterSurfaceLod> selectedLod;
        uint64_t flowRevision=1;
        uint64_t preparedFlowRevision=0,preparedFlowMeshRevision=0,preparedFlowResolverRevision=0;
        double flowAnchorX=0,flowAnchorZ=0;
        double oceanFollowX=0,oceanFollowZ=0;
        bool flowFollowCamera=false;
        std::shared_ptr<const render::NereidFlowTextureVersion> flow;
    };
public:
    static constexpr size_t kMaxSurfaces=64;
    // A single bounded worker avoids concurrent builds of large geometry.
    // Explicit opt-in; synchronous behavior is the default.
    void setAsyncPreparation(bool enabled) {asyncPrepare_=enabled;}
    void setMaxWaterStagingBytes(size_t bytes) {
        if(bytes<1024 || bytes>64u*1024u*1024u)
            throw std::invalid_argument("nereid.scene: invalid CPU staging budget");
        maxStagingBytes_=bytes;
    }
    bool asyncPreparation()const{return asyncPrepare_;}
    size_t maxWaterStagingBytes()const{return maxStagingBytes_;}
    // No GPU operations inside snapshot submission. Removed resources wait
    // in retired_ until the next device-thread update/shutdown.
    void setSurfaces(std::vector<NereidSceneSurface> incoming) {
        if(incoming.size()>kMaxSurfaces)
            throw std::invalid_argument("nereid.scene: too many water surfaces");
        std::map<uint64_t,size_t> seen;
        for(size_t i=0;i<incoming.size();++i) {
            if(incoming[i].id==0)
                incoming[i].id=(uint64_t(1)<<63)|(uint64_t(i)+1);
            if(!seen.emplace(incoming[i].id,i).second)
                throw std::invalid_argument("nereid.scene: duplicate water id");
        }
        retired_.reserve(retired_.size()+slots_.size());
        // Preallocate before moving GPU owners: invalid input never touches
        // the current snapshot, and slots keep identity across reorder.
        std::vector<Slot> next;next.reserve(incoming.size());
        std::map<uint64_t,size_t> oldIds;
        for(size_t i=0;i<slots_.size();++i)oldIds.emplace(slots_[i].source.id,i);
        for(const auto& source:incoming)if(const auto found=oldIds.find(source.id);found!=oldIds.end()) {
            const auto& old=slots_[found->second];
            if(old.flowRevision==UINT64_MAX&&!sameNereidSceneSurface(source,old.source))
                throw std::overflow_error("NEREID flow revision");
        }
        for(auto& source:incoming) {
            Slot slot;
            const auto found=oldIds.find(source.id);
            if(found!=oldIds.end()) {
                auto& old=slots_[found->second];
                slot.gpu=std::move(old.gpu);
                slot.revision=old.revision;
                slot.visible=old.visible;
                slot.prepared=std::move(old.prepared);
                slot.selectedLod=old.selectedLod;
                slot.flowRevision=old.flowRevision;
                if(!sameNereidSceneSurface(source,old.source)) {
                    ++slot.flowRevision;
                }
                slot.flow=std::move(old.flow);
                slot.flowAnchorX=old.flowAnchorX;slot.flowAnchorZ=old.flowAnchorZ;
                slot.oceanFollowX=old.oceanFollowX;slot.oceanFollowZ=old.oceanFollowZ;
                slot.flowFollowCamera=old.flowFollowCamera;
                slot.preparedFlowRevision=old.preparedFlowRevision;
                slot.preparedFlowMeshRevision=old.preparedFlowMeshRevision;
                slot.preparedFlowResolverRevision=old.preparedFlowResolverRevision;
                if(!sameNereidSceneMeshSource(source,old.source)) {
                    // Revisions come from ONE scene-wide monotonic counter
                    // (never a per-slot ++): a removed and re-added id can
                    // then never reuse the revision of a pending async job
                    // and adopt its stale mesh.
                    slot.revision=++nextRevision_;
                    slot.prepared.reset();
                    slot.selectedLod.reset();
                }
            }else slot.revision=++nextRevision_;
            slot.source=std::move(source);
            next.push_back(std::move(slot));
        }
        for(auto& old:slots_)if(old.gpu)retired_.push_back(std::move(old.gpu));
        slots_=std::move(next);
        nextUpload_=0;
    }
    void setMaxUploadsPerFrame(uint32_t count) {
        if(count<1 || count>16)
            throw std::invalid_argument("nereid.scene: upload count must be 1..16");
        maxUploadsPerFrame_=count;
    }
    void setMaxEstimatedUploadBytes(size_t bytes) {
        if(bytes<1024 || bytes>64u*1024u*1024u)
            throw std::invalid_argument("nereid.scene: estimated upload budget out of range");
        maxEstimatedUploadBytes_=bytes;
    }
    // 0 disables distance culling. Uses horizontal source bounds (not
    // a camera frustum); infinite oceans are always eligible.
    // Presentation-only vertical offset of every drawn surface (metres): a game's tide or flood
    // surge from MapWaterLevel, bounded by terrain.water.floodMax. Queries keep the authored surfaceY.
    void setPresentationLift(float metres) {presentationLift_=std::isfinite(metres)?std::clamp(metres,-50.0f,50.0f):0.0f;}
    float presentationLift() const {return presentationLift_;}
    void setVisibilityRange(float metres) {
        if(!std::isfinite(metres)||metres<0 || metres>1000000)
            throw std::invalid_argument("nereid.scene: invalid visibility range");
        visibilityRange_=metres;
    }
    uint32_t maxUploadsPerFrame()const{return maxUploadsPerFrame_;}
    size_t surfaceCount()const{return slots_.size();}
    // Renderer-side flow lookup by the packed WaterBody Entity stored in a
    // presentation ripple event; no ECS pool access or mutable ownership.
    // Read-only surface elevation for visual river-cascade-lake joins.
    // No GPU allocations or authoritative water ECS mutation.
    // Borrowed only until next setSurfaces transaction. Connectors use
    // it synchronously during GPU preparation on the scene thread.
    const NereidSceneSurface* surfaceForId(uint64_t waterId)const {
        if(!waterId)return nullptr;
        for(const auto& slot:slots_)
            if(slot.source.id==waterId && slot.source.body.enabled &&
               lib::nereid::validWaterBody(slot.source.body))
                return &slot.source;
        return nullptr;
    }
    std::optional<Real> surfaceLevelForId(uint64_t waterId)const {
        if(!waterId)return std::nullopt;
        for(const auto& slot:slots_)
            if(slot.source.id==waterId && slot.source.body.enabled &&
               lib::nereid::validWaterBody(slot.source.body))
                return slot.source.body.surfaceY;
        return std::nullopt;
    }
    Vec3 currentForInteractionWater(uint64_t packedWaterId,Vec3 position)const {
        if(packedWaterId==UINT64_MAX)return {};
        const uint64_t stableId=packedWaterId+1;
        for(const auto& slot:slots_)if(slot.source.id==stableId &&
                                         slot.source.body.enabled) {
            const auto& src=slot.source;
            return lib::nereid::waterCurrentWithVortices(
                lib::nereid::gradedWaterBody(src.body,src.mesh.useGrade?&src.mesh.grade:nullptr,position,src.useGeometry?&src.geometry:nullptr),src.useGeometry?&src.geometry:nullptr,
                src.useCurrentField?&src.currentField:nullptr,
                src.useVortices?&src.vortices:nullptr,position);
        }
        return {};
    }
    Vec3 currentForInteractionWater(uint64_t packedWaterId)const {
        return currentForInteractionWater(packedWaterId,{});
    }
    // Read-only presentation visitor; callers must not retain references
    // beyond the next setSurfaces transaction.
    template<class Fn> void forEachSource(Fn&& fn)const {
        for(const auto& slot:slots_)fn(slot.source);
    }
    uint64_t surfaceRevision(uint64_t id)const {
        for(const auto& slot:slots_)if(slot.source.id==id)return slot.revision;
        return 0;
    }
    size_t maxEstimatedUploadBytes()const{return maxEstimatedUploadBytes_;}
    const NereidSceneStats& stats()const{return stats_;}
    const NereidSceneDrawStats& drawStats()const{return drawStats_;}

    // Conservative upper bound based on maxVertices; the existing mesh
    // builder uses 32-bit indices and 3 vertices per triangle at most.
    // This caps scheduling demand, NOT actual graphics driver allocations.
    static size_t estimatedUploadBytes(const NereidSceneSurface& s) {
        const size_t count=s.mesh.maxVertices;
        return count*(sizeof(render::MeshVertex)+6*sizeof(uint32_t));
    }
    static bool visibleFrom(const NereidSceneSurface& s,const Vec3* observer,
                            float distance) {
        if(!s.body.enabled)return false;
        if(!observer || distance<=0)return true;
        if((!s.useGeometry || !s.geometry.enabled) &&
           s.body.footprint==lib::nereid::WaterFootprint::Infinite)
            return true;
        double minX=0,maxX=0,minZ=0,maxZ=0;
        if(s.useGeometry && s.geometry.enabled) {
            if(s.geometry.points.empty())return false;
            minX=maxX=s.geometry.points.front().x.toDouble();
            minZ=maxZ=s.geometry.points.front().z.toDouble();
            for(const auto& p:s.geometry.points) {
                const double width=s.geometry.kind==lib::nereid::WaterGeometryKind::RiverSpline
                    ?p.halfWidth.toDouble():0.0;
                const double x=p.x.toDouble(),z=p.z.toDouble();
                minX=std::min(minX,x-width);maxX=std::max(maxX,x+width);
                minZ=std::min(minZ,z-width);maxZ=std::max(maxZ,z+width);
            }
        }else{
            const double x=s.body.center.x.toDouble(),z=s.body.center.z.toDouble();
            const double hx=s.body.footprint==lib::nereid::WaterFootprint::Box
                ?s.body.halfExtents.x.toDouble():s.body.radius.toDouble();
            const double hz=s.body.footprint==lib::nereid::WaterFootprint::Box
                ?s.body.halfExtents.y.toDouble():s.body.radius.toDouble();
            minX=x-hx;maxX=x+hx;minZ=z-hz;maxZ=z+hz;
        }
        const double x=observer->x.toDouble(),z=observer->z.toDouble();
        const double dx=std::max({minX-x,0.0,x-maxX});
        const double dz=std::max({minZ-z,0.0,z-maxZ});
        return dx*dx+dz*dz<=double(distance)*double(distance);
    }
    static lib::nereid::WaterSurfaceLod selectedLod(
            const NereidSceneSurface& s,const Vec3* observer,
            std::optional<lib::nereid::WaterSurfaceLod> previous=std::nullopt,float governorScale=1.f) {
        using L=lib::nereid::WaterSurfaceLod;
        if(!s.autoLod || !observer)return s.mesh.lod;
        if(!s.useGeometry && s.body.footprint==lib::nereid::WaterFootprint::Infinite)
            return s.mesh.lod;
        // For authored polygon/rivers the body center is not necessarily
        // meaningful; use the geometry's X/Z bounding rectangle instead.
        double cx=s.body.center.x.toDouble(),cz=s.body.center.z.toDouble();
        if(s.useGeometry && s.geometry.enabled && !s.geometry.points.empty()) {
            double loX=s.geometry.points.front().x.toDouble();
            double hiX=loX;
            double loZ=s.geometry.points.front().z.toDouble();
            double hiZ=loZ;
            for(const auto& p:s.geometry.points) {
                const double width=s.geometry.kind==lib::nereid::WaterGeometryKind::RiverSpline
                    ?p.halfWidth.toDouble():0.0;
                loX=std::min(loX,p.x.toDouble()-width);
                hiX=std::max(hiX,p.x.toDouble()+width);
                loZ=std::min(loZ,p.z.toDouble()-width);
                hiZ=std::max(hiZ,p.z.toDouble()+width);
            }
            cx=std::clamp(observer->x.toDouble(),loX,hiX);
            cz=std::clamp(observer->z.toDouble(),loZ,hiZ);
        }
        const double dx=cx-observer->x.toDouble();
        const double dz=cz-observer->z.toDouble();
        const auto fixed=[](double v){return fromQ16(int64_t(std::llround(v*kQ16One)));};
        const Vec3 point{fixed(cx),{},fixed(cz)};
        const Real height=s.body.surfaceY+(s.mesh.useGrade?lib::nereid::waterGradeOffset(s.mesh.grade,point):0_fx);
        const double dy=height.toDouble()-observer->y.toDouble();
        const double sq=dx*dx+dy*dy+dz*dz;
        // Schmitt trigger around each boundary avoids uploads while the
        // camera jitters within a narrow range. From Far, require crossing
        // the lower threshold; from Near, require crossing the upper one.
        const double d=std::sqrt(sq);
        const double scale=d<=24.0||!std::isfinite(governorScale)?1.0:double(std::clamp(governorScale,.55f,1.f));
        const double h=s.lodHysteresis*scale;
        const double mid=double(s.mediumDistance)*scale,far=double(s.farDistance)*scale;
        if(previous==L::Near) {
            if(d<=mid+h)return L::Near;
            return d>far+h?L::Far:L::Medium;
        }
        if(previous==L::Far) {
            if(d>=far-h)return L::Far;
            return d<mid-h?L::Near:L::Medium;
        }
        if(previous==L::Medium) {
            if(d<mid-h)return L::Near;
            if(d>far+h)return L::Far;
            return L::Medium;
        }
        if(d>far)return L::Far;
        if(d>mid)return L::Medium;
        return L::Near;
    }
    struct PendingCpuJob {
        uint64_t id=0;
        render::NereidSurfaceKey key{};
        size_t reservation=0;
        std::future<std::optional<render::NereidPreparedSurface>> future;
    };
    // Poll without waiting. A result is adopted only when identity + full
    // presentation key still match; rollback/reorder/LOD changes discard it.
    size_t retainedPreparedBytes()const {
        size_t total=0;
        for(const auto& slot:slots_)
            if(slot.prepared) {
                const auto bytes=slot.prepared->bufferBytes;
                if(bytes>SIZE_MAX-total)return SIZE_MAX;
                total+=bytes;
            }
        return total;
    }
    void pollPreparation() {
        if(!pendingJob_)return;
        if(pendingJob_->future.wait_for(std::chrono::seconds(0))!=
           std::future_status::ready)return;
        std::optional<render::NereidPreparedSurface> prepared;
        try{prepared=pendingJob_->future.get();}
        catch(...) {prepared.reset();}
        if(prepared) {
            bool accepted=false;
            for(auto& slot:slots_)if(slot.source.id==pendingJob_->id) {
                if(slot.revision==prepared->key.sourceRevision &&
                   render::sameNereidSurfaceUploadKey(prepared->key,pendingJob_->key) &&
                   prepared->bufferBytes<=maxStagingBytes_ &&
                   retainedPreparedBytes()<=maxStagingBytes_-prepared->bufferBytes) {
                    slot.prepared=std::move(prepared);
                    accepted=true;
                }
                break;
            }
            if(!accepted)++asyncDiscarded_;
        }else ++asyncDiscarded_;
        pendingJob_.reset();
    }
    static size_t maxCpuReservation(const NereidSceneSurface& source) {
        // Safe cap under NereidWaterSurfaceMesh maxVertices and its
        // subdivided triangle topology, including retained CPU geometry.
        const size_t n=source.mesh.maxVertices;
        return n*(sizeof(lib::nereid::WaterSurfaceVertex)+
                  6*sizeof(uint32_t));
    }
    static void applyWaterMeshBasis(
            lib::nereid::WaterSurfaceMeshOptions& opts,
            const NereidSceneSurface& source) {
        opts.originY=source.body.surfaceY.toDouble();
        // Use a stable near-body world anchor, not an absolute position cast
        // to float. Read-only presentation geometry, no gameplay changes.
        if(source.useGeometry && source.geometry.enabled &&
           !source.geometry.points.empty()) {
            opts.originX=source.geometry.points.front().x.toDouble();
            opts.originZ=source.geometry.points.front().z.toDouble();
        }else if(source.body.footprint==lib::nereid::WaterFootprint::Infinite) {
            opts.originX=render::nereidOceanPatch64(
                opts.preciseCamera?opts.cameraX64:double(opts.cameraX),opts);
            opts.originZ=render::nereidOceanPatch64(
                opts.preciseCamera?opts.cameraZ64:double(opts.cameraZ),opts);
        }else{
            opts.originX=source.body.center.x.toDouble();
            opts.originZ=source.body.center.z.toDouble();
        }
    }
    // Shared residency: host chooses one tier before preparing geometry.
    void setWaterTier(render::NereidWaterTier tier){waterBudget_=render::nereidWaterBudget(tier);}
    // While the spectral sea draws, its surfaces keep no mesh and queue no draw; queries and flow stay.
    void setSpectralDrawn(bool drawn){spectralDrawn_=drawn;}
    void setWaterBudget(const render::NereidWaterBudget& budget){waterBudget_=budget;}
    void setDiscGeomorphEnabled(bool enabled){discGeomorphEnabled_=enabled;}
    void setDiscGpuGeomorphEnabled(bool enabled){discGpuGeomorphEnabled_=enabled;}
    void setOceanFollowCameraEnabled(bool enabled){oceanFollowCameraEnabled_=enabled;}
    void update(gfx::Device& device,const Vec3* observer=nullptr,
            const std::function<Vec3(uint64_t,Vec3,Vec3)>& resolveFlow={},
            uint64_t flowResolverRevision=0) {
        flowTextures_.collect(device);
        observer_=observer?std::optional<Vec3>(*observer):std::nullopt;
        for(auto& old:retired_)old->release(device);
        retired_.clear();
        pollPreparation();
        stats_={};
        stats_.asyncDiscarded=asyncDiscarded_;
        stats_.asyncPreparing=pendingJob_?1:0;
        stats_.stagingReservedBytes=pendingJob_?pendingJob_->reservation:0;
        if(slots_.empty()){nextUpload_=0;return;}
        for(auto& slot:slots_) {
            slot.visible=visibleFrom(slot.source,observer,visibilityRange_)&&!(spectralDrawn_&&slot.source.waves.enabled);
            if(observer){slot.oceanFollowX=observer->x.toDouble();slot.oceanFollowZ=observer->z.toDouble();}
            if(slot.visible)++stats_.visible;
            if(!slot.source.body.enabled) {
                slot.flow.reset();
                slot.gpu->release(device);
                slot.prepared.reset();
            }
        }
        const size_t start=nextUpload_%slots_.size();
        for(size_t scanned=0;scanned<slots_.size();++scanned) {
            const size_t i=(start+scanned)%slots_.size();
            auto& slot=slots_[i];
            if(!slot.visible)continue;
            auto opts=slot.source.mesh;
            opts.lod=selectedLod(slot.source,observer,slot.selectedLod,waterBudget_.lodDistanceScale);
            slot.selectedLod=opts.lod; // hysteresis tracks requested, not transient LOD
            opts.discGeomorphStep=0;
            uint8_t gpuDiscStep=0;
            // Keep normal paths for fixed LOD, authored geometry, grades,
            // ocean rings, insufficient subdivision budget and source edits.
            if((discGeomorphEnabled_||discGpuGeomorphEnabled_)&&slot.source.autoLod&&observer&&
                slot.source.body.footprint==lib::nereid::WaterFootprint::Disc&&
                (!slot.source.useGeometry||!slot.source.geometry.enabled)&&
                !opts.useGrade&&opts.maxVertices>=lib::nereid::kDiscGeomorphMinVertices&&
                slot.gpu->resident()&&slot.gpu->key().sourceRevision==slot.revision){
                const auto& key=slot.gpu->key();
                const auto residentStep=std::max(key.discGeomorphStep,slot.gpu->gpuDiscStep());
                const auto next=lib::nereid::nextDiscGeomorphLod(key.lod,residentStep,opts.lod);
                opts.lod=next.lod;
                if(discGpuGeomorphEnabled_)gpuDiscStep=next.step;
                else opts.discGeomorphStep=next.step;
            }
            if(observer) {
                opts.cameraX64=observer->x.toDouble();
                opts.cameraZ64=observer->z.toDouble();
                opts.preciseCamera=true;
                opts.cameraX=float(opts.cameraX64);
                opts.cameraZ=float(opts.cameraZ64);
            }
            const auto* geometry=slot.source.useGeometry?&slot.source.geometry:nullptr;
            const bool ringOcean=(!geometry||!geometry->enabled)&&
                slot.source.body.footprint==lib::nereid::WaterFootprint::Infinite;
            opts.oceanFollowCamera=oceanFollowCameraEnabled_&&observer&&ringOcean&&opts.oceanRings&&!opts.useGrade;
            applyWaterMeshBasis(opts,slot.source);
            opts=render::nereidOceanTemplateOptions(opts,ringOcean);
            if(!slot.gpu->needsUpdate(slot.source.body,geometry,
                                      slot.revision,opts,slot.source.style)) {
                slot.gpu->setDrawStyle(slot.source.style);
                if(slot.gpu->setGpuDiscStep(gpuDiscStep))++stats_.discGpuMorphSteps;
                slot.prepared.reset();continue;
            }
            ++stats_.pending;
            // A changed camera-relative patch/LOD invalidates staged CPU data.
            const bool infinite=(!geometry || !geometry->enabled) &&
                slot.source.body.footprint==lib::nereid::WaterFootprint::Infinite;
            const auto expected=render::makeNereidSurfaceKey(
                slot.revision,infinite,opts,slot.source.style);
            if(slot.prepared &&
               !render::sameNereidSurfaceUploadKey(slot.prepared->key,expected))
                slot.prepared.reset();
            if(stats_.uploadsAttempted>=maxUploadsPerFrame_)continue;
            if(!slot.prepared) {
#ifndef __EMSCRIPTEN__
                if(asyncPrepare_) {
                    if(pendingJob_)continue;
                    const size_t reservation=maxCpuReservation(slot.source);
                    const size_t retained=retainedPreparedBytes();
                    if(reservation>maxStagingBytes_ ||
                       retained>maxStagingBytes_-reservation) {
                        ++stats_.budgetDeferred;continue;
                    }
                    // Capture immutable copies; worker must never touch
                    // live ECS/WorldScene/GPU pointers.
                    const auto bodyCopy=slot.source.body;
                    const auto geometryCopy=slot.source.geometry;
                    const bool useGeometry=slot.source.useGeometry;
                    const auto styleCopy=slot.source.style;
                    const auto revision=slot.revision;
                    auto future=std::async(std::launch::async,
                        [bodyCopy,geometryCopy,useGeometry,revision,opts,styleCopy] {
                            return render::NereidSurfaceResident::prepare(
                                bodyCopy,useGeometry?&geometryCopy:nullptr,
                                revision,opts,styleCopy);
                        });
                    pendingJob_.emplace(PendingCpuJob{
                        slot.source.id,expected,reservation,std::move(future)});
                    stats_.asyncPreparing=1;
                    stats_.stagingReservedBytes=reservation;
                    nextUpload_=(i+1)%slots_.size();
                    continue;
                }
#endif
                const size_t retained=retainedPreparedBytes();
                const size_t reservation=maxCpuReservation(slot.source);
                if(reservation>maxStagingBytes_ ||
                   retained>maxStagingBytes_-reservation) {
                    ++stats_.budgetDeferred;continue;
                }
                slot.prepared=render::NereidSurfaceResident::prepare(
                    slot.source.body,geometry,slot.revision,opts,slot.source.style);
                if(slot.prepared && slot.prepared->bufferBytes>
                    maxStagingBytes_-retained)slot.prepared.reset();
                if(!slot.prepared) {
                    ++stats_.uploadsAttempted; // failed geometry still counts as an attempt
                    nextUpload_=(i+1)%slots_.size();
                    continue;
                }
            }
            const size_t bytes=slot.prepared->bufferBytes;
            stats_.preparedBytes+=bytes;
            // Strict per-frame byte budget. Oversize surfaces remain deferred:
            // caller must raise the budget or choose a lower LOD.
            if(bytes>maxEstimatedUploadBytes_ ||
               bytes>maxEstimatedUploadBytes_-stats_.estimatedBytesAdmitted) {
                ++stats_.budgetDeferred;
                continue;
            }
            ++stats_.uploadsAttempted;
            stats_.estimatedBytesAdmitted+=bytes;
            const auto result=slot.gpu->uploadPrepared(device,*slot.prepared);
            if(result==render::NereidSurfaceUpdate::Uploaded&&slot.prepared->key.oceanFollowCamera)
                ++stats_.oceanFollowMeshUploads;
            if(result==render::NereidSurfaceUpdate::Uploaded&&slot.prepared->key.discGeomorphStep)
                ++stats_.discGeomorphUploads;
            if(result!=render::NereidSurfaceUpdate::Failed) {
                // An async mesh may carry old draw-only parameters, but
                // identical baked vertex tint (checked via upload key).
                slot.gpu->setDrawStyle(slot.source.style);
                if(slot.gpu->setGpuDiscStep(gpuDiscStep))++stats_.discGpuMorphSteps;
                slot.prepared.reset();
            }
            nextUpload_=(i+1)%slots_.size();
        }
        for(size_t offset=0,count=slots_.size(),start=nextFlow_;offset<count;++offset) {
            const size_t index=(start+offset)%count;
            auto& slot=slots_[index];
            if(slot.gpu->resident())++stats_.resident;
            if(!slot.visible||!slot.gpu->resident())continue;
            const auto& source=slot.source;
            const auto& basis=slot.gpu->key();
            if(basis.sourceRevision!=slot.revision){++stats_.flowPending;continue;}
            const bool infinite=(!source.useGeometry||!source.geometry.enabled)&&
                source.body.footprint==lib::nereid::WaterFootprint::Infinite;
            // Flow maps keep their own snapped WORLD anchor, independent
            // of the canonical zero-centered mesh. Padding covers movement
            // over a full snap cell without forcing a per-frame field upload.
            const bool follow=basis.oceanFollowCamera;
            if(follow)++stats_.oceanFollowResidents;
            const double step=follow?double(basis.oceanInnerCell)*basis.oceanInnerCells*.5:0.0;
            const double anchorX=follow?lib::nereid::oceanRingCentre(slot.oceanFollowX,step):(infinite?basis.originX:0);
            const double anchorZ=follow?lib::nereid::oceanRingCentre(slot.oceanFollowZ,step):(infinite?basis.originZ:0);
            if(slot.flow&&slot.preparedFlowRevision==slot.flowRevision&&
               slot.preparedFlowMeshRevision==slot.revision&&
               slot.flow->resolvedTransfer==bool(resolveFlow)&&
               (!resolveFlow||(flowResolverRevision&&slot.preparedFlowResolverRevision==flowResolverRevision))&&
               slot.flowAnchorX==anchorX&&slot.flowAnchorZ==anchorZ&&slot.flowFollowCamera==follow)continue;
            if(stats_.flowBuilds>=maxUploadsPerFrame_){++stats_.flowPending;continue;}
            ++stats_.flowBuilds;nextFlow_=(index+1)%count;
            NereidFlowMapOptions options;
            if(infinite) {
                const double radius=render::nereidOceanHalfExtent(source.mesh)+(follow?step*.5:0.0);
                const double centreX=render::nereidOceanMeshCentre64(anchorX,source.mesh);
                const double centreZ=render::nereidOceanMeshCentre64(anchorZ,source.mesh);
                options.infinitePatch=NereidFlowBounds{centreX-radius,centreZ-radius,centreX+radius,centreZ+radius};
            }
            NereidFlowMapSource flowSource{source.body,source.useGeometry?&source.geometry:nullptr,
                source.mesh.useGrade?&source.mesh.grade:nullptr,
                source.useCurrentField?&source.currentField:nullptr,
                source.useVortices?&source.vortices:nullptr,
                source.style.rapidFoamStrength,source.style.rapidFlowThreshold,{}};
            if(resolveFlow)flowSource.resolve=[&](Vec3 position,Vec3 ordinary){return resolveFlow(source.id,position,ordinary);};
            const auto map=buildNereidFlowMap(flowSource,options);
            bool created=false;
            auto replacement=flowTextures_.upload(device,map,slot.flowRevision,slot.revision,
                bool(resolveFlow),slot.flow,&created);
            if(replacement) {
                slot.flow=std::move(replacement);slot.flowAnchorX=anchorX;slot.flowAnchorZ=anchorZ;
                slot.flowFollowCamera=follow;
                slot.preparedFlowRevision=slot.flowRevision;slot.preparedFlowMeshRevision=slot.revision;
                slot.preparedFlowResolverRevision=flowResolverRevision;
                if(created)++stats_.flowUploads;
            }else ++stats_.flowPending;
        }
        stats_.flowKnownBytes=flowTextures_.knownBytes(device);
        stats_.stagingReservedBytes=retainedPreparedBytes()+
            (pendingJob_?pendingJob_->reservation:0);
    }
    void draw(render::Renderer3D& renderer,Cell origin,int cellSize,
              const NereidRippleField* ripples=nullptr,
              const NereidVisualWindField* windField=nullptr,
              std::function<Vec3(uint64_t,Vec3,Vec3)> transferFlow={})const {
        const double worldOriginX=double(origin.x)*double(cellSize);
        const double worldOriginZ=double(origin.z)*double(cellSize);
        const double worldOriginY=double(origin.y)*double(cellSize);
        drawStats_={};
        const auto& viewBudget=renderer.nereidWaterGovernorBudget();
        const auto rippleSource=ripples&&renderer.nereidRippleSelectionRequested()?
            ripples->selectionSource(worldOriginX,worldOriginZ):std::shared_ptr<const render::NereidRippleSelectionSource>{};
        const auto recordRippleQuery=[&](){
            if(!ripples)return;
            const auto& q=ripples->lastQueryStats();
            ++drawStats_.rippleQueries;
            drawStats_.rippleInspected+=q.inspected;
            drawStats_.rippleCandidates+=q.exactCandidates;
            drawStats_.rippleSelected+=q.selected;
            drawStats_.rippleIndexedQueries+=q.indexed;
            drawStats_.rippleIndexRebuilds+=q.rebuild;
        };
        for(const auto& slot:slots_) {
            if(!slot.visible || !slot.gpu->resident())continue;
            ++drawStats_.surfaces;
            const auto& basis=slot.gpu->key();
            // Legacy external confluence callbacks remain on their established
            // path until supplied to field preparation; never drop that input.
            const bool follow=basis.oceanFollowCamera;
            const double offsetX=follow?slot.oceanFollowX:0.0,offsetZ=follow?slot.oceanFollowZ:0.0;
            const double step=follow?double(basis.oceanInnerCell)*basis.oceanInnerCells*.5:0.0;
            const bool matchingFlow=slot.flowFollowCamera==follow&&(!follow||
                (slot.flowAnchorX==lib::nereid::oceanRingCentre(offsetX,step)&&
                 slot.flowAnchorZ==lib::nereid::oceanRingCentre(offsetZ,step)));
            const auto flowBinding=slot.flow&&matchingFlow&&(!transferFlow||slot.flow->resolvedTransfer)&&
                slot.preparedFlowMeshRevision==basis.sourceRevision?
                slot.flow->binding(worldOriginX,worldOriginZ):render::NereidFlowBinding{};
            const auto transform=render::mat4::translate({
                float(basis.originX+offsetX-worldOriginX),
                float(basis.originY-worldOriginY)+presentationLift_,
                float(basis.originZ+offsetZ-worldOriginZ)});
            // A resident, matching flow texture already resolves current
            // and whitewater per fragment. Do not repeat fixed-point field
            // queries for every tile just to upload unused fallback values.
            // Keep the existing CPU sample when the texture is unavailable.
            const auto whitewaterAt=[&](double x,double z) {
                const auto& style=slot.source.style;
                return flowBinding.hydraulicsOrSample(style.rapidNoiseScale,[&] {
                    const auto fixed=[](double value) {
                        const double bounded=std::clamp(value,-1e10,1e10);
                        return fromQ16(int64_t(std::llround(
                            bounded*kQ16One)));
                    };
                    const Vec3 position{
                        fixed(x),
                        slot.source.body.surfaceY-Real::fromRatio(1,10),
                        fixed(z)};
                    const auto& source=slot.source;
                    const Vec3 ordinary=lib::nereid::waterCurrentWithVortices(
                        lib::nereid::gradedWaterBody(source.body,source.mesh.useGrade?&source.mesh.grade:nullptr,position,source.useGeometry?&source.geometry:nullptr),source.useGeometry?&source.geometry:nullptr,
                        source.useCurrentField?&source.currentField:nullptr,
                        source.useVortices?&source.vortices:nullptr,position);
                    const Vec3 current=transferFlow?
                        transferFlow(source.id,position,ordinary):ordinary;
                    const double vx=std::clamp(current.x.toDouble(),-1000.0,1000.0);
                    const double vz=std::clamp(current.z.toDouble(),-1000.0,1000.0);
                    const double speed=std::hypot(vx,vz);
                    const float intensity=std::clamp(
                        float((speed-double(style.rapidFlowThreshold))*0.35)*
                        style.rapidFoamStrength,0.f,1.f);
                    return render::float4{float(vx),float(vz),intensity,
                                          style.rapidNoiseScale};
                });
            };

            if(!slot.gpu->tiles().empty()) {
                // One shared VB/IB, disjoint index ranges. Outer-ring sectors
                // share their original whole-ring material inputs; evaluate
                // ripple selection, wind and fallback current once per group.
                NereidRippleShaderPacket packet{};
                render::NereidRippleSelectionQuery selection{};
                render::float4 wind{},whitewater{};
                bool sampled=false;
                for(const auto& residentTile:slot.gpu->tiles()) {
                    const auto tile=follow?lib::nereid::translatedOceanTile(residentTile,offsetX,offsetZ):residentTile;
                    if(tile.indexCount){++drawStats_.draws;drawStats_.triangles+=tile.indexCount/3;}
                    if(!tile.materialSampleContinues || !sampled) {
                        const auto rippleBudget=observer_?render::nereidDistantRipplePresentationBudget(viewBudget,observer_->x.toDouble(),observer_->z.toDouble(),
                            tile.minX,tile.maxX,tile.minZ,tile.maxZ):render::NereidRipplePresentationBudget{};
                        const size_t maxPacket=rippleBudget.count;
                        // GPU selection returns source indices, not weighted amplitudes.
                        // A fractional rank uses the exact CPU packet path; integer
                        // endpoints retain the existing deferred GPU selection.
                        selection=rippleSource&&!rippleBudget.fading()?ripples->selectionQuery(rippleSource,slot.source.id,worldOriginX,worldOriginZ,
                            tile.minX,tile.maxX,tile.minZ,tile.maxZ,maxPacket):render::NereidRippleSelectionQuery{};
                        selection.deferred=selection.canDefer()&&slot.source.style.opacity<0.99f;
                        if(selection.deferred){
                            packet={};++drawStats_.rippleDeferredQueries;
                        }else{
                            packet=ripples?ripples->shaderPacketForTile(
                                slot.source.id,worldOriginX,worldOriginZ,
                                tile.minX,tile.maxX,tile.minZ,tile.maxZ,maxPacket):NereidRippleShaderPacket{};
                            if(rippleBudget.fading())
                                packet.rings[maxPacket-1].w*=rippleBudget.lastWeight;
                            recordRippleQuery();
                        }
                        wind=windField?windField->sample(tile.centerX,tile.centerZ).shaderUniform():
                            render::float4{};
                        whitewater=whitewaterAt(tile.centerX,tile.centerZ);
                        sampled=true;
                    }
                    slot.gpu->drawTile(renderer,transform,residentTile,
                                       packet.rings,packet.shapes,wind,
                                       whitewater,flowBinding,selection);
                }
            }else{
                NereidRippleShaderPacket packet{};
                if(ripples) {
                    const double targetX=observer_?observer_->x.toDouble():basis.originX;
                    const double targetZ=observer_?observer_->z.toDouble():basis.originZ;
                    packet=ripples->shaderPacket(
                        slot.source.id,worldOriginX,worldOriginZ,targetX,targetZ);
                    recordRippleQuery();
                }
                const double windX=observer_?observer_->x.toDouble():basis.originX;
                const double windZ=observer_?observer_->z.toDouble():basis.originZ;
                const render::float4 wind=windField?
                    windField->sample(windX,windZ).shaderUniform():
                    render::float4{};
                // Never choose the whole surface's fallback current from the
                // camera. A field-less draw has one stable source reference.
                double referenceX=slot.source.body.center.x.toDouble();
                double referenceZ=slot.source.body.center.z.toDouble();
                if(slot.source.useGeometry&&!slot.source.geometry.points.empty()) {
                    const auto& p=slot.source.geometry.points[slot.source.geometry.points.size()/2];
                    referenceX=p.x.toDouble();referenceZ=p.z.toDouble();
                }
                const auto whitewater=whitewaterAt(referenceX,referenceZ);
                ++drawStats_.draws;drawStats_.triangles+=slot.gpu->indexCount()/3;
                slot.gpu->draw(renderer,transform,
                               packet.rings,packet.shapes,wind,whitewater,flowBinding);
            }
        }
    }
    void shutdown(gfx::Device& device) {
        (void)flowTextures_.shutdown(device);
        // Shutdown is an explicit synchronization barrier; never abandon a
        // worker that owns copied inputs before device/scene destruction.
        if(pendingJob_) {
            pendingJob_->future.wait();
            pendingJob_.reset();
        }
        for(auto& slot:slots_)slot.gpu->release(device);
        for(auto& slot:retired_)slot->release(device);
        retired_.clear();
        stats_={};
        nextUpload_=0;
    }
    size_t visibleSurfaceCount()const {
        size_t count=0;
        for(const auto& slot:slots_)
            if(slot.visible && slot.gpu->resident())++count;
        return count;
    }
private:
    render::NereidWaterBudget waterBudget_{};
    bool discGeomorphEnabled_=false,discGpuGeomorphEnabled_=false,oceanFollowCameraEnabled_=false;
    render::NereidFlowTextureCache flowTextures_;
    size_t nextFlow_=0;
    bool spectralDrawn_=false;
    std::vector<Slot> slots_;
    std::vector<std::unique_ptr<render::NereidSurfaceResident>> retired_;
    uint64_t nextRevision_=0;
    uint32_t maxUploadsPerFrame_=2;
    size_t maxEstimatedUploadBytes_=8u*1024u*1024u;
    float visibilityRange_=0;
    float presentationLift_=0;
    size_t nextUpload_=0;
    NereidSceneStats stats_{};
    mutable NereidSceneDrawStats drawStats_{};
    bool asyncPrepare_=false;
    size_t maxStagingBytes_=16u*1024u*1024u;
    std::optional<PendingCpuJob> pendingJob_;
    size_t asyncDiscarded_=0;
    std::optional<Vec3> observer_;
};
} // namespace aiverse::world
