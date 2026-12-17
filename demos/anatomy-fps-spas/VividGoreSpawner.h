#pragma once
// Persistent floor gore, blood pools, arterial spray, armor shards, severed limbs,
// and character-matched textured sub-chunks for Schism targets.
// Re-exports TargetVisualStyle and ProjectedSplatterBuffer via ProjectedSplatterBuffer.h.

#include "OrganicGoreMeshes.h"
#include "ProjectedSplatterBuffer.h"
#include "SofArenaLevel.h"
#include "VividEnemyTypes.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct VividGoreSpawner final {
    static constexpr std::size_t kDefaultPiecesBudget = 280;
    static constexpr std::size_t kMaxBloodPools = 160;
    static constexpr std::size_t kMaxBloodParticles = 480;
    static constexpr int kArmorShardsPerBurst = 4;
    static constexpr int kSubChunksPerZone = 3;

    // Explicit guard preventing phantom armor shards/sparks when a target has no visible vest equipped.
    static bool shouldEmitArmorShards(bool visibleArmorEquipped, bool armorLayerShattered) noexcept {
        return visibleArmorEquipped && armorLayerShattered;
    }

    static void pushPiece(std::vector<SeveredLimbPiece>& pieces, SeveredLimbPiece&& piece, std::size_t maxPiecesBudget) {
        pieces.push_back(std::move(piece));
        if (pieces.size() > maxPiecesBudget) pieces.erase(pieces.begin());
    }

    static void spawnBloodPool(std::vector<BloodPool>& pools, render::float3 pos, float targetRadius, Random& rng) {
        BloodPool bp;
        bp.pos = pos;
        bp.pos.y = 0.014f + static_cast<float>(pools.size() % 11u) * 0.0005f;
        bp.currentRadius = 0.11f;
        bp.targetRadius = std::clamp(
            targetRadius * (0.82f + static_cast<float>(rng.below(420)) * 0.001f), 0.22f, 0.68f);
        bp.yaw = static_cast<float>(rng.below(6283)) * 0.001f;
        pools.push_back(bp);
        if (pools.size() > kMaxBloodPools) pools.erase(pools.begin());
    }

    static void spawnBloodBurst(render::float3 origin, render::float3 dir, int count,
                                std::vector<BloodParticle>& particles, Random& rng) {
        for (int i = 0; i < count; ++i) {
            BloodParticle p;
            p.pos = origin;
            p.vel = dir * (1.6f + static_cast<float>(rng.below(2400)) * 0.001f) + render::float3{
                randSigned(rng, 1000, 0.0015f),
                0.35f + static_cast<float>(rng.below(1500)) * 0.0009f,
                randSigned(rng, 1000, 0.0015f)};
            p.size = 0.0045f + static_cast<float>(rng.below(60)) * 0.0001f;
            p.maxAge = 0.22f + static_cast<float>(rng.below(240)) * 0.001f;
            particles.push_back(p);
        }
        if (particles.size() > kMaxBloodParticles) {
            particles.erase(particles.begin(),
                            particles.begin() + static_cast<std::ptrdiff_t>(particles.size() - kMaxBloodParticles));
        }
    }

    static void spawnArmorShards(const render::mat4& bodyWorld, std::vector<SeveredLimbPiece>& pieces,
                                 Random& rng, std::size_t maxPiecesBudget = kDefaultPiecesBudget) {
        using namespace render;
        const float3 chestW = bodyWorld.transformPoint({0.0f, 1.32f, 0.14f});
        for (int k = 0; k < kArmorShardsPerBurst; ++k) {
            SeveredLimbPiece shard;
            shard.pieceKind = 2;
            shard.pos = chestW + float3{
                (static_cast<float>(rng.below(201)) - 100.0f) * 0.0012f,
                (static_cast<float>(rng.below(181)) - 120.0f) * 0.0012f,
                0.04f};
            shard.vel = bodyWorld.transformDir({
                randSigned(rng, 1000, 0.0028f),
                0.25f + static_cast<float>(rng.below(750)) * 0.0010f,
                1.6f + static_cast<float>(rng.below(1200)) * 0.0012f});
            shard.angVel = randomAngularVelocity(rng, 0.011f, 0.011f, 0.011f);
            shard.gibScale = {0.052f, 0.016f, 0.048f};
            shard.restRadius = 0.018f;
            shard.hitRadius = 0.07f;
            shard.gibVariant = k % 3;
            pushPiece(pieces, std::move(shard), maxPiecesBudget);
        }
    }

    static void spawnExtraMeatChunks(render::float3 origin, render::float3 baseVel, int count,
                                     std::vector<SeveredLimbPiece>& pieces, Random& rng,
                                     std::size_t maxPiecesBudget = kDefaultPiecesBudget) {
        for (int i = 0; i < count; ++i) {
            SeveredLimbPiece chunk;
            chunk.pieceKind = 1;
            chunk.pos = origin + render::float3{
                (static_cast<float>(rng.below(241)) - 120.0f) * 0.001f,
                (static_cast<float>(rng.below(181)) - 60.0f) * 0.001f,
                (static_cast<float>(rng.below(241)) - 120.0f) * 0.001f};
            chunk.pos.y = std::max(0.14f, chunk.pos.y);
            chunk.vel = baseVel * (0.55f + static_cast<float>(rng.below(600)) * 0.001f) + render::float3{
                randSigned(rng, 1000, 0.0024f),
                0.8f + static_cast<float>(rng.below(1800)) * 0.0012f,
                randSigned(rng, 1000, 0.0024f)};
            chunk.angVel = randomAngularVelocity(rng, 0.013f, 0.013f, 0.013f);
            const float sx = 0.068f + static_cast<float>(rng.below(46)) * 0.001f;
            const float sy = 0.055f + static_cast<float>(rng.below(38)) * 0.001f;
            const float sz = 0.074f + static_cast<float>(rng.below(52)) * 0.001f;
            chunk.gibScale = {sx, sy, sz};
            chunk.restRadius = sy * 0.72f;
            chunk.hitRadius = std::max({sx, sy, sz}) * 1.40f;
            chunk.gibVariant = static_cast<int>(rng.below(3));
            pushPiece(pieces, std::move(chunk), maxPiecesBudget);
        }
    }

    // Spawns a whole detached VIVID limb/head (`pieceKind == 0`) with frozen bone pose.
    static void spawnDetachedLimbPiece(const std::shared_ptr<VividModelBundle>& bundle,
                                       const lib::mechanics::AnatomySeveredFragmentEvent& frag,
                                       const std::map<int64_t, std::vector<int>>& zoneToNodes,
                                       const std::map<int64_t, std::string>& zoneToName,
                                       const std::map<int64_t, int>& zoneToAnchorNode,
                                       const std::vector<render::mat4>& facePose,
                                       const std::vector<int>& nodeMaterials,
                                       const render::Pose& pose, const render::mat4& modelWorld,
                                       render::float3 hitWorld, render::float3 rawVel,
                                       std::vector<SeveredLimbPiece>& pieces, Random& rng,
                                       std::size_t maxPiecesBudget) {
        bool includesHead = false;
        const std::vector<int> detachedNodes = collectDetachedNodes(
            *bundle, frag.includedZones, zoneToNodes, zoneToName, includesHead);
        const render::float3 pivotWorld = computeDetachedPivotWorld(
            *bundle, frag.includedZones, detachedNodes, zoneToAnchorNode, facePose, modelWorld, hitWorld);

        SeveredLimbPiece piece;
        piece.pieceKind = 0;
        piece.bundle = bundle;
        piece.includedZones = frag.includedZones;
        piece.zoneAnchorNodes = zoneToAnchorNode;
        piece.nodeMaterials = nodeMaterials;
        piece.pos = pivotWorld;
        piece.vel = rawVel;
        piece.angVel = randomAngularVelocity(rng, 0.0085f, 0.0065f, 0.0085f);
        piece.includeHair = !bundle->isSkinnedActor && includesHead && (bundle->asset.hair != nullptr);
        piece.cutCapLocalPos = hitWorld - pivotWorld;
        piece.cutCapRadius = includesHead ? 0.068f : 0.056f;
        piece.restRadius = includesHead ? 0.125f : 0.085f;
        piece.hitRadius = includesHead ? 0.22f : 0.24f;

        populateDetachedSkinning(piece, *bundle, detachedNodes, facePose, pose, modelWorld, pivotWorld);
        pushPiece(pieces, std::move(piece), maxPiecesBudget);
    }

    // Spawns character-matched textured sub-chunks (`pieceKind == 3`) when a zone is gibbed.
    static void spawnTexturedGibSubChunks(const std::shared_ptr<VividModelBundle>& bundle,
                                          const lib::mechanics::AnatomySeveredFragmentEvent& frag,
                                          const std::map<int64_t, int>& zoneToAnchorNode,
                                          const std::vector<render::mat4>& facePose,
                                          const render::Pose& pose, const render::mat4& modelWorld,
                                          render::float3 hitWorld, render::float3 rawVel, int maxSubChunks,
                                          std::vector<SeveredLimbPiece>& pieces, Random& rng,
                                          std::size_t maxPiecesBudget) {
        using namespace render;
        if (!bundle || !bundle->isSkinnedActor || !bundle->asset.head) return;
        const auto& mdl = *bundle->asset.head;
        int spawned = 0;
        for (int64_t zid : frag.includedZones) {
            if (spawned >= maxSubChunks) break;
            const auto scIt = bundle->zoneSubChunkNodes.find(zid);
            const auto cenIt = bundle->zoneSubChunkBindCenter.find(zid);
            if (scIt == bundle->zoneSubChunkNodes.end() || cenIt == bundle->zoneSubChunkBindCenter.end()) continue;
            const int anchor = findAnchorNode(zoneToAnchorNode, zid);
            for (int sc = 0; sc < kSubChunksPerZone; ++sc) {
                const auto& nodes = scIt->second[static_cast<std::size_t>(sc)];
                if (nodes.empty()) continue;
                const float3 subWorld = computeSubChunkWorldPos(
                    mdl, facePose, modelWorld, anchor, cenIt->second[static_cast<std::size_t>(sc)], hitWorld, 0.18f);
                const float3 vel = rawVel * (0.65f + static_cast<float>(rng.below(500)) * 0.001f) + float3{
                    randSigned(rng, 1000, 0.0026f),
                    1.0f + static_cast<float>(rng.below(1800)) * 0.0012f,
                    randSigned(rng, 1000, 0.0026f)};
                pushPiece(pieces, buildTexturedSubChunkPiece(
                    bundle, mdl.nodes.size(), {subWorld, vel, randomAngularVelocity(rng, 0.012f, 0.012f, 0.012f), 0.068f, 0.14f, 0.040f},
                    mat4::translate(-subWorld) * modelWorld, facePose, nodes, pose), maxPiecesBudget);
                ++spawned;
            }
        }
    }

    // Shreds a whole detached VividActors limb (`pieceKind == 0`) lying on the floor into
    // 3 character-matched textured sub-chunks (`pieceKind == 3`) + sculpted PBR meat/bone chunks.
    static void shredWholeFloorLimb(const SeveredLimbPiece& limb,
                                    render::float3 blastDir,
                                    std::vector<SeveredLimbPiece>& pieces,
                                    Random& rng,
                                    std::size_t maxPiecesBudget = kDefaultPiecesBudget) {
        using namespace render;
        const int texturedCount = emitShreddedFloorSubChunks(limb, blastDir, pieces, rng, maxPiecesBudget);
        spawnExtraMeatChunks(
            limb.pos + float3{0.0f, 0.06f, 0.0f},
            blastDir * 3.4f + float3{0.0f, 1.9f, 0.0f},
            texturedCount > 0 ? 3 : 5,
            pieces, rng, maxPiecesBudget);
    }

private:
    static float randSigned(Random& rng, int halfSpan, float scale) noexcept {
        return (static_cast<float>(rng.below(halfSpan * 2 + 1)) - static_cast<float>(halfSpan)) * scale;
    }

    static render::float3 randomAngularVelocity(Random& rng, float sx, float sy, float sz) noexcept {
        return {randSigned(rng, 1000, sx), randSigned(rng, 1000, sy), randSigned(rng, 1000, sz)};
    }

    static int findAnchorNode(const std::map<int64_t, int>& zoneToAnchorNode, int64_t zid) noexcept {
        const auto it = zoneToAnchorNode.find(zid);
        return (it != zoneToAnchorNode.end()) ? it->second : -1;
    }

    static render::float3 computeSubChunkWorldPos(const render::Model& mdl,
                                                  const std::vector<render::mat4>& nodeMatrices,
                                                  const render::mat4& parentWorld,
                                                  int anchor,
                                                  render::float3 bindCenter,
                                                  render::float3 fallbackWorld,
                                                  float minY) noexcept {
        render::float3 worldPos = fallbackWorld;
        if (anchor >= 0 && static_cast<std::size_t>(anchor) < nodeMatrices.size() &&
            static_cast<std::size_t>(anchor) < mdl.bindWorld.size()) {
            const render::mat4 skinXf =
                parentWorld * nodeMatrices[static_cast<std::size_t>(anchor)] *
                mdl.bindWorld[static_cast<std::size_t>(anchor)].inverse();
            worldPos = skinXf.transformPoint(bindCenter);
        }
        worldPos.y = std::max(minY, worldPos.y);
        return worldPos;
    }

    static int emitShreddedFloorSubChunks(const SeveredLimbPiece& limb,
                                          render::float3 blastDir,
                                          std::vector<SeveredLimbPiece>& pieces,
                                          Random& rng,
                                          std::size_t maxPiecesBudget) {
        using namespace render;
        if (!limb.bundle || !limb.bundle->isSkinnedActor || !limb.bundle->asset.head || limb.includedZones.empty()) {
            return 0;
        }
        const auto& mdl = *limb.bundle->asset.head;
        const mat4 limbWorld = mat4::translate(limb.pos) *
                               mat4::rotateY(limb.rot.y) * mat4::rotateX(limb.rot.x) * mat4::rotateZ(limb.rot.z);
        int count = 0;
        for (int64_t zid : limb.includedZones) {
            if (count >= kSubChunksPerZone) break;
            const auto scIt = limb.bundle->zoneSubChunkNodes.find(zid);
            const auto cenIt = limb.bundle->zoneSubChunkBindCenter.find(zid);
            if (scIt == limb.bundle->zoneSubChunkNodes.end() || cenIt == limb.bundle->zoneSubChunkBindCenter.end()) continue;
            const int anchor = findAnchorNode(limb.zoneAnchorNodes, zid);
            for (int sc = 0; sc < kSubChunksPerZone; ++sc) {
                const auto& nodes = scIt->second[static_cast<std::size_t>(sc)];
                if (nodes.empty()) continue;
                const float3 subWorld = computeSubChunkWorldPos(
                    mdl, limb.localNodeMatrices, limbWorld, anchor, cenIt->second[static_cast<std::size_t>(sc)], limb.pos, 0.10f);
                const float3 vel = blastDir * (2.6f + static_cast<float>(rng.below(1800)) * 0.001f) + float3{
                    randSigned(rng, 1000, 0.0024f),
                    1.5f + static_cast<float>(rng.below(1800)) * 0.0013f,
                    randSigned(rng, 1000, 0.0024f)};
                pushPiece(pieces, buildTexturedSubChunkPiece(
                    limb.bundle, mdl.nodes.size(), {subWorld, vel, randomAngularVelocity(rng, 0.014f, 0.014f, 0.014f), 0.062f, 0.13f, 0.036f},
                    mat4::translate(-subWorld) * limbWorld, limb.localNodeMatrices, nodes, limb.frozenPose), maxPiecesBudget);
                ++count;
            }
        }
        return count;
    }

    static std::vector<int> collectDetachedNodes(const VividModelBundle& bundle,
                                                 const std::vector<int64_t>& includedZones,
                                                 const std::map<int64_t, std::vector<int>>& zoneToNodes,
                                                 const std::map<int64_t, std::string>& zoneToName,
                                                 bool& outIncludesHead) {
        std::vector<int> nodes;
        outIncludesHead = false;
        for (int64_t zid : includedZones) {
            if (const auto nIt = zoneToName.find(zid);
                nIt != zoneToName.end() && nIt->second == "head") {
                outIncludesHead = true;
            }
            const auto& lookup = bundle.isSkinnedActor ? bundle.zoneRenderNodes : zoneToNodes;
            if (const auto it = lookup.find(zid); it != lookup.end()) {
                nodes.insert(nodes.end(), it->second.begin(), it->second.end());
            }
        }
        std::sort(nodes.begin(), nodes.end());
        nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
        return nodes;
    }

    static render::float3 computeDetachedPivotWorld(const VividModelBundle& bundle,
                                                    const std::vector<int64_t>& includedZones,
                                                    const std::vector<int>& detachedNodes,
                                                    const std::map<int64_t, int>& zoneToAnchorNode,
                                                    const std::vector<render::mat4>& facePose,
                                                    const render::mat4& modelWorld,
                                                    render::float3 hitWorld) noexcept {
        using namespace render;
        float3 pivotWorld{0.0f, 0.0f, 0.0f};
        int samples = 0;
        auto accumulateNode = [&](int idx) {
            if (idx >= 0 && static_cast<std::size_t>(idx) < facePose.size()) {
                const mat4 nw = modelWorld * facePose[static_cast<std::size_t>(idx)];
                pivotWorld += nw.transformPoint({0.0f, 0.0f, 0.0f});
                ++samples;
            }
        };
        if (bundle.isSkinnedActor) {
            for (int64_t zid : includedZones) accumulateNode(findAnchorNode(zoneToAnchorNode, zid));
        } else {
            for (int idx : detachedNodes) accumulateNode(idx);
        }
        pivotWorld = (samples > 0) ? (pivotWorld * (1.0f / static_cast<float>(samples))) : hitWorld;
        pivotWorld.y = std::max(0.20f, pivotWorld.y);
        return pivotWorld;
    }

    static void populateDetachedSkinning(SeveredLimbPiece& piece,
                                         const VividModelBundle& bundle,
                                         const std::vector<int>& detachedNodes,
                                         const std::vector<render::mat4>& facePose,
                                         const render::Pose& pose,
                                         const render::mat4& modelWorld,
                                         render::float3 pivotWorld) {
        using namespace render;
        const mat4 recenter = mat4::translate(-pivotWorld) * modelWorld;
        if (bundle.isSkinnedActor) {
            piece.localNodeMatrices.resize(facePose.size());
            for (std::size_t i = 0; i < facePose.size(); ++i) {
                piece.localNodeMatrices[i] = recenter * facePose[i];
            }
            piece.nodeMask.assign(facePose.size(), 0u);
            for (int idx : detachedNodes) {
                if (idx >= 0 && static_cast<std::size_t>(idx) < piece.nodeMask.size()) {
                    piece.nodeMask[static_cast<std::size_t>(idx)] = 1u;
                }
            }
            piece.frozenPose = pose;
            return;
        }
        piece.localNodeMatrices.assign(facePose.size(), mat4::scale({0.0f, 0.0f, 0.0f}));
        for (int idx : detachedNodes) {
            if (idx >= 0 && static_cast<std::size_t>(idx) < facePose.size()) {
                piece.localNodeMatrices[static_cast<std::size_t>(idx)] =
                    recenter * facePose[static_cast<std::size_t>(idx)];
            }
        }
        if (piece.includeHair && bundle.headNodeIndex >= 0 &&
            static_cast<std::size_t>(bundle.headNodeIndex) < facePose.size()) {
            piece.hairLocalMatrix =
                recenter * vivid::humanRigidMatrix(facePose[static_cast<std::size_t>(bundle.headNodeIndex)]);
        }
    }

    struct SubChunkKinematics final {
        render::float3 pos{};
        render::float3 vel{};
        render::float3 angVel{};
        float restRadius = 0.06f;
        float hitRadius = 0.13f;
        float cutCapRadius = 0.036f;
    };

    static SeveredLimbPiece buildTexturedSubChunkPiece(const std::shared_ptr<VividModelBundle>& bundle,
                                                       std::size_t modelNodeCount,
                                                       const SubChunkKinematics& kin,
                                                       const render::mat4& recenter,
                                                       const std::vector<render::mat4>& sourceNodeMatrices,
                                                       const std::vector<int>& subNodes,
                                                       const render::Pose& frozenPose) {
        SeveredLimbPiece sub;
        sub.pieceKind = 3;
        sub.bundle = bundle;
        sub.nodeMaterials.assign(modelNodeCount, -1);
        sub.pos = kin.pos;
        sub.vel = kin.vel;
        sub.angVel = kin.angVel;
        sub.restRadius = kin.restRadius;
        sub.hitRadius = kin.hitRadius;
        sub.cutCapLocalPos = {0.0f, 0.0f, 0.0f};
        sub.cutCapRadius = kin.cutCapRadius;
        sub.localNodeMatrices.resize(sourceNodeMatrices.size());
        for (std::size_t i = 0; i < sourceNodeMatrices.size(); ++i) sub.localNodeMatrices[i] = recenter * sourceNodeMatrices[i];
        sub.nodeMask.assign(sourceNodeMatrices.size(), 0u);
        for (int idx : subNodes) {
            if (idx >= 0 && static_cast<std::size_t>(idx) < sub.nodeMask.size()) sub.nodeMask[static_cast<std::size_t>(idx)] = 1u;
        }
        sub.frozenPose = frozenPose;
        return sub;
    }
};

} // namespace aiverse::demo::anatomy_fps
