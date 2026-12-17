#pragma once
// Thin demo IRangeTarget adapter for Bay B destructible props (Tempered Glass Pane & Concrete Wall):
// routes damage (applyDamage / applyAreaDamage), chunk breakage, and debris lifecycle through
// SHATTER (engine/destruction/Destruction.h + engine/physics/DestructionDebris.h, contract
// docs/agents/destruction.md), using lib_mesh_fracture as the visual mesh/cap presentation layer.

#include "ArchetypeRigBuilders.h"
#include "DestructiblePropColliderSync.h"
#include <algorithm>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

class DestructiblePropActor final : public IRangeTarget {
public:
    static constexpr uint8_t kMaxVoronoiDepth = 3u;
    static constexpr uint8_t kMaxSliceDepth = 4u;
    static constexpr float kGlassDensity = 2500.0f;
    static constexpr float kConcreteDensity = 2300.0f;

    bool init(gfx::Device& device,
              const SchismMaterialBank& bank,
              SchismPhysicsWorld* physWorld,
              SchismGpuRetirementManager* retireMgr,
              RangeTargetKind kind,
              render::float3 originWorld,
              float yawRad,
              uint64_t seed,
              uint64_t id) {
        id_ = id;
        kind_ = kind;
        originWorld_ = originWorld;
        yawRad_ = yawRad;
        seed_ = seed;
        bank_ = &bank;

        const bool isGlass = (kind_ == RangeTargetKind::GlassPaneProp);
        density_ = isGlass ? kGlassDensity : kConcreteDensity;
        sync_.configure(
            id_, kind_, bank_, physWorld, retireMgr,
            isGlass ? SchismMaterialId::GlassExterior : SchismMaterialId::ConcreteExterior,
            isGlass ? SchismMaterialId::GlassFrostedCap : SchismMaterialId::ConcreteRubbleCap,
            isGlass ? SchismPhysicsMaterial::Glass : SchismPhysicsMaterial::Concrete);
        if (isGlass) frameModel_ = ArchetypeRigBuilders::buildGlassPaneFrameModel(device, bank);

        resetTarget(seed, &device);
        return sync_.warmupModel() != nullptr;
    }

    RangeTargetKind targetKind() const noexcept override { return kind_; }
    uint64_t targetId() const noexcept override { return id_; }
    render::float3 worldPos() const noexcept override { return originWorld_; }
    render::mat4 bodyFrameMatrix() const noexcept override {
        return render::mat4::translate(originWorld_) * render::mat4::rotateY(yawRad_);
    }
    render::mat4 inverseBodyFrameMatrix() const noexcept override {
        return render::mat4::rotateY(-yawRad_) *
               render::mat4::translate({-originWorld_.x, -originWorld_.y, -originWorld_.z});
    }

    const lib::mechanics::AnatomyProfileDef* anatomyProfile() const noexcept override { return nullptr; }
    const lib::mechanics::AnatomyProfileDef* cachedPosedProfile() const noexcept override { return nullptr; }
    lib::mechanics::AnatomyBodyState* anatomyState() noexcept override { return nullptr; }
    const lib::mechanics::AnatomyBodyState* anatomyState() const noexcept override { return nullptr; }

    bool isObliterated() const noexcept override { return anchoredCount() == 0u; }
    bool isDead() const noexcept override { return isObliterated(); }
    bool isRagdollActive() const noexcept override { return dynamicCount() > 0u; }

    std::size_t totalPieceCount() const noexcept { return sync_.pieces().size(); }
    std::size_t anchoredCount() const noexcept {
        std::size_t n = 0u;
        for (const auto& p : sync_.pieces()) if (p.anchored) ++n;
        return n;
    }
    std::size_t dynamicCount() const noexcept {
        std::size_t n = 0u;
        for (const auto& p : sync_.pieces()) if (!p.anchored) ++n;
        return n;
    }
    int fractureEvents() const noexcept { return fractureEvents_; }
    bool hasCapTriangles() const noexcept {
        for (const auto& p : sync_.pieces()) {
            for (uint8_t c : p.shard.mesh.triIsCap) if (c != 0u) return true;
        }
        return false;
    }
    const render::Model* warmupModel() const noexcept { return sync_.warmupModel(); }
    const render::Model* warmupFrameModel() const noexcept { return frameModel_.get(); }

    RangeTargetHudStatus hudStatus() const override {
        RangeTargetHudStatus st;
        st.kind = kind_;
        st.displayName = (kind_ == RangeTargetKind::GlassPaneProp) ? "Tempered Glass Pane" : "Destructible Concrete Wall";
        st.stateTag = (fractureEvents_ == 0) ? "INTACT" : (anchoredCount() == 0u ? "SHATTERED" : "FRACTURED");
        st.woundOrShardCount = sync_.pieces().size();
        st.isProp = true;
        st.isRagdoll = dynamicCount() > 0u;
        st.isDead = isObliterated();
        return st;
    }

    render::float3 animatedZoneCenterWorld(int64_t) const override {
        for (const auto& p : sync_.pieces()) {
            if (p.anchored) {
                const auto& c = p.shard.props.centroid;
                return bodyFrameMatrix().transformPoint({c[0], c[1], c[2]});
            }
        }
        return originWorld_;
    }

    void resetTarget(uint64_t seed, gfx::Device* device) override {
        seed_ = seed;
        fractureEvents_ = 0;
        sync_.pieces().clear();
        sync_.resetShatterDestructible();

        geometry::fracture::ShardOutput root{};
        root.shardId = 1u;
        root.anchored = true;
        root.mesh = (kind_ == RangeTargetKind::GlassPaneProp)
            ? ArchetypeRigBuilders::buildTemperedGlassPaneSplitMesh()
            : ArchetypeRigBuilders::buildDestructibleWallSplitMesh();
        geometry::fracture::populateShardProperties(root, density_, true, true);

        PropPiece piece;
        piece.shard = std::move(root);
        piece.depth = 0u;
        sync_.addAnchoredPiece(std::move(piece), bodyFrameMatrix());
        if (device && bank_) sync_.rebuildPackedModel(*device, nullptr, inverseBodyFrameMatrix());
    }

    PropRayHit raycastAnchored(render::float3 originWorld, render::float3 dirWorld, float maxDist) const noexcept {
        return sync_.raycastAnchored(bodyFrameMatrix(), inverseBodyFrameMatrix(), originWorld, dirWorld, maxDist);
    }

    PropImpactResult applyBallisticImpact(const PropRayHit& hit, render::float3 shotDirWorld,
                                          float impulseSpeed, gfx::Device& device,
                                          render::Renderer3D* renderer, Random& rng) {
        using namespace geometry::fracture;
        PropImpactResult out;
        auto& pieces = sync_.pieces();
        if (!hit.hit || hit.pieceIndex >= pieces.size() || !bank_) return out;
        out.hit = true;
        out.impactWorld = hit.pointWorld;
        if (pieces[hit.pieceIndex].depth >= kMaxVoronoiDepth) return out;
        if (!sync_.damageChunkViaShatter(hit.pieceIndex, 250)) return out;

        PropPiece target = std::move(pieces[hit.pieceIndex]);
        pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(hit.pieceIndex));

        const render::float3 hitLocal = bodyLocalPointFromWorld(hit.pointWorld);
        const render::float3 dirN = render::normalize(shotDirWorld);
        const VoronoiFractureParams vp = makeVoronoiParams(hitLocal, target.depth, rng);
        const VoronoiFractureResult vr = fractureMeshVoronoi(target.shard.mesh, vp);
        const render::mat4 bodyW = bodyFrameMatrix();

        if (!vr.succeeded || vr.shards.empty()) {
            sync_.promotePieceToDynamic(std::move(target), bodyW, yawRad_, dirN * impulseSpeed, rng);
            out.fractured = true;
            out.newDynamicShards = 1;
        } else {
            out.fractured = true;
            out.newDynamicShards = distributeVoronoiShards(vr.shards, hitLocal, dirN, impulseSpeed, target.depth, bodyW, rng);
        }

        sync_.rebuildPackedModel(device, renderer, inverseBodyFrameMatrix());
        out.summary = std::string(kind_ == RangeTargetKind::GlassPaneProp ? "Glass Radial Shatter" : "Concrete Voronoi Fracture") +
                      " | dynamicShards=" + std::to_string(out.newDynamicShards) +
                      " | totalPieces=" + std::to_string(pieces.size());
        return out;
    }

    RangePlaneSliceResult applyPlaneSlice(const SlicerPlaneQuery& query, gfx::Device& device, Random& rng) override {
        return applyPlaneSliceWithRenderer(query, device, nullptr, rng);
    }

    RangePlaneSliceResult applyPlaneSliceWithRenderer(const SlicerPlaneQuery& query, gfx::Device& device,
                                                      render::Renderer3D* renderer, Random& rng) {
        using namespace geometry::fracture;
        RangePlaneSliceResult out;
        auto& pieces = sync_.pieces();
        if (!bank_) return out;
        const PropRayHit hit = raycastAnchored(query.origin, query.aimDir, query.maxRangeMeters);
        if (!hit.hit || hit.pieceIndex >= pieces.size()) return out;
        out.hit = true;
        out.impactWorld = hit.pointWorld;
        if (pieces[hit.pieceIndex].depth >= kMaxSliceDepth) return out;
        if (!sync_.damageChunkViaShatter(hit.pieceIndex, 500)) return out;

        PropPiece target = std::move(pieces[hit.pieceIndex]);
        pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(hit.pieceIndex));

        const render::mat4 bodyW = bodyFrameMatrix(), invBody = inverseBodyFrameMatrix();
        const render::float3 ptL = invBody.transformPoint(hit.pointWorld);
        const render::float3 nrmL = render::normalize(invBody.transformDir(query.planeNormal));
        CutPlane plane{{ptL.x, ptL.y, ptL.z}, {nrmL.x, nrmL.y, nrmL.z}};
        CapPolicy cap;
        cap.generateCaps = true; cap.capMaterialSlot = 1u; cap.uvScale = 1.6f; cap.splitDisconnectedIslands = true;

        PlaneSplitResult split = sliceMeshByPlane(target.shard.mesh, plane, cap);
        if (!split.didSplit) {
            sync_.addAnchoredPiece(std::move(target), bodyW);
            return out;
        }
        ++fractureEvents_;
        std::vector<ShardOutput> allHalves;
        for (auto& s : split.positiveShards) allHalves.push_back(std::move(s));
        for (auto& s : split.negativeShards) allHalves.push_back(std::move(s));

        const int dynCreated = promoteSliceHalves(allHalves, target.depth, query, bodyW, rng);
        sync_.rebuildPackedModel(device, renderer, invBody);
        out.sliced = true;
        out.shardsCreated = static_cast<int>(allHalves.size());
        out.summary = std::string("Schism Slicer Plane-Cut (") +
                      (kind_ == RangeTargetKind::GlassPaneProp ? "Glass" : "Concrete Wall") +
                      ") | pieces=" + std::to_string(allHalves.size()) + " | dynamic=" + std::to_string(dynCreated);
        return out;
    }

    int applyBlastImpact(render::float3 blastCenterWorld, float blastRadius,
                         gfx::Device& device, render::Renderer3D* renderer, Random& rng) {
        if (render::length(originWorld_ - blastCenterWorld) > blastRadius + 1.5f) return 0;
        // Route area blast through SHATTER's Load.h applyAreaDamage inbox first.
        const std::vector<std::size_t> broken =
            sync_.applyAreaDamageViaShatter(blastCenterWorld, blastRadius, 500);
        if (broken.empty()) return 0;

        const std::size_t idx = broken.front();
        auto& pieces = sync_.pieces();
        if (idx >= pieces.size() || !bank_ || pieces[idx].depth >= kMaxVoronoiDepth) return 0;

        const auto& c = pieces[idx].shard.props.centroid;
        const render::float3 pW = bodyFrameMatrix().transformPoint({c[0], c[1], c[2]});
        const render::float3 d = pW - blastCenterWorld;
        const float dist = render::length(d);
        const render::float3 dirN = (dist > 1e-4f) ? (d * (1.0f / dist)) : render::float3{0, 1, 0};

        PropPiece target = std::move(pieces[idx]);
        pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(idx));

        const render::float3 hitLocal = bodyLocalPointFromWorld(pW);
        const auto vp = makeVoronoiParams(hitLocal, target.depth, rng);
        const auto vr = geometry::fracture::fractureMeshVoronoi(target.shard.mesh, vp);
        const render::mat4 bodyW = bodyFrameMatrix();
        int dynAdded = 0;
        if (!vr.succeeded || vr.shards.empty()) {
            sync_.promotePieceToDynamic(std::move(target), bodyW, yawRad_, dirN * 5.2f, rng);
            dynAdded = 1;
        } else {
            dynAdded = distributeVoronoiShards(vr.shards, hitLocal, dirN, 5.2f, target.depth, bodyW, rng);
        }
        sync_.rebuildPackedModel(device, renderer, inverseBodyFrameMatrix());
        return dynAdded;
    }

    void update() { sync_.syncDrawTransforms(inverseBodyFrameMatrix()); }

    void draw(render::Renderer3D& renderer) const {
        const render::mat4 bodyW = bodyFrameMatrix();
        if (frameModel_) {
            render::ModelDraw fd;
            fd.model = frameModel_.get();
            fd.world = bodyW;
            renderer.drawModel(fd);
        }
        sync_.drawPacked(renderer, bodyW);
    }

    void drawHitboxes(render::Renderer3D& renderer) const override { sync_.drawHitboxes(renderer, bodyFrameMatrix()); }

    void shutdownGpu(gfx::Device& device) override {
        sync_.shutdownGpu(device);
        if (frameModel_) { render::releaseModel(device, *frameModel_); frameModel_.reset(); }
    }

private:
    geometry::fracture::VoronoiFractureParams makeVoronoiParams(
        const render::float3& hitLocal, uint8_t depth, Random& rng) {
        using namespace geometry::fracture;
        VoronoiFractureParams vp;
        vp.seed = seed_ + static_cast<uint64_t>(++fractureEvents_) * 131u + rng.below(10000);
        vp.hasImpactFocus = true;
        vp.impactPoint = {hitLocal.x, hitLocal.y, hitLocal.z};
        vp.density = density_;
        vp.computeConvexHulls = true;
        vp.keepBorderAnchored = true;
        vp.capPolicy.generateCaps = true;
        vp.capPolicy.uvScale = 1.4f;
        if (kind_ == RangeTargetKind::GlassPaneProp) {
            vp.style = FractureStyle::RadialGlass;
            vp.radialRings = 3u; vp.radialSpokes = 8u; vp.radialJitter = 0.22f;
            vp.paneThinAxis = 2; vp.anchorBorderMargin = 0.06f;
        } else {
            vp.style = FractureStyle::Voronoi3D;
            vp.cellCount = (depth == 0u) ? 12u : 6u;
            vp.impactConcentration = 0.72f; vp.impactRadius = 0.48f; vp.anchorBorderMargin = 0.12f;
        }
        return vp;
    }

    int distributeVoronoiShards(const std::vector<geometry::fracture::ShardOutput>& shards,
                                const render::float3& hitLocal, const render::float3& dirN,
                                float impulseSpeed, uint8_t parentDepth,
                                const render::mat4& bodyW, Random& rng) {
        const float blowR = (kind_ == RangeTargetKind::GlassPaneProp) ? 0.85f : 0.72f;
        int dynAdded = 0;
        for (const auto& sh : shards) {
            const render::float3 c{sh.props.centroid[0], sh.props.centroid[1], sh.props.centroid[2]};
            const float d = render::length(c - hitLocal);
            const bool keepStatic = sh.anchored && (d > blowR * 0.52f) &&
                (kind_ == RangeTargetKind::ConcreteWallProp ? (sh.props.aabbMin[1] < -0.65f || d > blowR) : (d > blowR * 0.65f));
            PropPiece np;
            np.shard = sh;
            np.depth = static_cast<uint8_t>(parentDepth + 1u);
            if (keepStatic) {
                sync_.addAnchoredPiece(std::move(np), bodyW);
            } else {
                const float falloff = std::clamp(1.25f - d / (blowR * 1.6f), 0.35f, 1.35f);
                const render::float3 vel = dirN * (impulseSpeed * falloff) + render::float3{
                    (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0018f,
                    0.45f + static_cast<float>(rng.below(900)) * 0.0012f,
                    (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0018f
                };
                sync_.promotePieceToDynamic(std::move(np), bodyW, yawRad_, vel, rng);
                ++dynAdded;
            }
        }
        return dynAdded;
    }

    int promoteSliceHalves(std::vector<geometry::fracture::ShardOutput>& halves, uint8_t parentDepth,
                           const SlicerPlaneQuery& query, const render::mat4& bodyW, Random& rng) {
        float minBottomY = std::numeric_limits<float>::max();
        std::size_t lowestIdx = 0u;
        for (std::size_t i = 0; i < halves.size(); ++i) {
            geometry::fracture::populateShardProperties(halves[i], density_, true, true);
            if (halves[i].props.aabbMin[1] < minBottomY) { minBottomY = halves[i].props.aabbMin[1]; lowestIdx = i; }
        }
        int dynCreated = 0;
        for (std::size_t i = 0; i < halves.size(); ++i) {
            PropPiece np;
            np.shard = std::move(halves[i]);
            np.depth = static_cast<uint8_t>(parentDepth + 1u);
            const bool keepAnchored = (i == lowestIdx && halves.size() > 1u && kind_ == RangeTargetKind::ConcreteWallProp);
            if (keepAnchored) {
                sync_.addAnchoredPiece(std::move(np), bodyW);
            } else {
                const float sign = np.shard.positiveSide ? 1.0f : -1.0f;
                const render::float3 kick = query.planeNormal * (sign * query.impulseScale * 0.55f) +
                                            query.aimDir * (query.impulseScale * 0.75f) + render::float3{0.0f, 0.45f, 0.0f};
                sync_.promotePieceToDynamic(std::move(np), bodyW, yawRad_, kick, rng);
                ++dynCreated;
            }
        }
        return dynCreated;
    }

    uint64_t id_ = 0;
    RangeTargetKind kind_ = RangeTargetKind::GlassPaneProp;
    const SchismMaterialBank* bank_ = nullptr;
    float density_ = kGlassDensity;
    render::float3 originWorld_{};
    float yawRad_ = 0.0f;
    uint64_t seed_ = 1u;
    int fractureEvents_ = 0;
    std::unique_ptr<render::Model> frameModel_;
    DestructiblePropColliderSync sync_;
};

} // namespace aiverse::demo::anatomy_fps
