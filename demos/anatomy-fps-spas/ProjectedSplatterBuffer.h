#pragma once
// Data-driven TargetVisualStyle (Humanoid/Mech/Spider/Structural) and bounded projected
// exit-wound wall/crate/floor splatter decal buffer reusing engine/render/ImpactMarks.h.

#include "OrganicGoreMeshes.h"
#include "SofArenaLevel.h"
#include "VividEnemyTypes.h"
#include "engine/render/ImpactMarks.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>

namespace aiverse::demo::anatomy_fps {

enum class TargetVisualStyle : uint8_t {
    OrganicBlood = 0,
    MechOilSparks = 1,
    SpiderIchor = 2,
    StructuralDust = 3
};

// Bounded projected splatter decal buffer reusing AIVERSE's canonical render::ImpactMarkBuffer.
// Supports parent IDs (0 = static arena walls/crates/floor; >0 = breakable props cleared on shatter),
// face-edge clamping (zero corner overhang), grazing elongation, and serial depth bias (zero Z-fighting).
class ProjectedSplatterBuffer final {
public:
    static constexpr std::size_t kDefaultCapacity = 256u;

    explicit ProjectedSplatterBuffer(std::size_t capacity = kDefaultCapacity)
        : marks_(capacity) {}

    void clear() {
        marks_.clear();
        metaBySerial_.clear();
    }

    void clearParent(uint32_t parentId) {
        marks_.clearParent(parentId);
        std::map<uint64_t, EntryMeta> kept;
        for (const auto& m : marks_.marks()) {
            if (const auto it = metaBySerial_.find(m.serial); it != metaBySerial_.end()) {
                kept[m.serial] = it->second;
            }
        }
        metaBySerial_ = std::move(kept);
    }

    void projectExitSplatter(const SofArenaLevel& level,
                             render::float3 exitOrigin,
                             render::float3 outgoingDir,
                             TargetVisualStyle style,
                             Random& rng,
                             int rayCount = 2,
                             uint32_t parentId = 0u) {
        using namespace render;
        if (style == TargetVisualStyle::StructuralDust) return;
        const float dirLen = length(outgoingDir);
        if (dirLen < kMinDirLen) return;

        const float3 baseDir = outgoingDir * (1.0f / dirLen);
        const float3 upRef = std::abs(baseDir.y) < kUpAxisThreshold
            ? float3{0.0f, 1.0f, 0.0f}
            : float3{1.0f, 0.0f, 0.0f};
        const float3 sideU = normalize(cross(upRef, baseDir));
        const float3 sideV = cross(baseDir, sideU);

        const int clampedCount = std::clamp(rayCount, 1, kMaxRaysPerShot);
        for (int r = 0; r < clampedCount; ++r) {
            const float3 rayDir = (r == 0)
                ? baseDir
                : jitterRayDirection(baseDir, sideU, sideV, rng);
            const RaySolidHit hit = level.raycastSolids(exitOrigin, rayDir, kMaxProjectDistance);
            if (!hit.hit) continue;

            const float distT = std::clamp(hit.distance / kRadiusDistanceNorm, 0.0f, 1.0f);
            float radius = (kBaseRadius + distT * kDistanceRadiusGain) *
                           (0.85f + static_cast<float>(rng.below(300)) * 0.001f);
            radius = clampRadiusToSolidFace(level, hit.point, hit.normal, radius);
            if (radius < kMinDecalRadius) continue;

            const bool elongated = (std::abs(dot(rayDir, hit.normal)) < kGrazingCosThreshold);
            float spin = static_cast<float>(rng.below(6283)) * 0.001f;
            if (elongated) {
                spin = computeGrazingStreakSpin(rayDir, hit.normal, spin);
            }
            const uint64_t serial = marks_.add(parentId, hit.point, hit.normal, radius, spin);
            metaBySerial_[serial] = {style, elongated};
            pruneMetadataIfOversized(serial);
        }
    }

    void draw(render::Renderer3D& renderer, const OrganicGoreMeshSet& assets) const {
        using namespace render;
        for (const auto& m : marks_.marks()) {
            const auto it = metaBySerial_.find(m.serial);
            const EntryMeta meta = (it != metaBySerial_.end()) ? it->second : EntryMeta{};
            const Model* decalModel = selectDecalModel(assets, meta);
            if (!decalModel) continue;

            // Serial-indexed normal lift prevents Z-fighting across overlapping wall/crate splatters.
            const float lift = kBaseNormalLift + static_cast<float>(m.serial % kLiftBuckets) * kNormalLiftStep;
            ModelDraw drawCmd;
            drawCmd.model = decalModel;
            drawCmd.world = ImpactMarkBuffer::markMatrix(m, lift);
            renderer.drawModel(drawCmd);
        }
    }

    std::size_t count() const noexcept { return marks_.marks().size(); }

private:
    static constexpr float kMinDirLen = 1e-4f;
    static constexpr float kUpAxisThreshold = 0.90f;
    static constexpr int kMaxRaysPerShot = 3;
    static constexpr float kMaxProjectDistance = 4.2f;
    static constexpr float kRadiusDistanceNorm = 3.2f;
    static constexpr float kBaseRadius = 0.14f;
    static constexpr float kDistanceRadiusGain = 0.24f;
    static constexpr float kMinDecalRadius = 0.045f;
    static constexpr float kGrazingCosThreshold = 0.72f;
    static constexpr float kBaseNormalLift = 0.0045f;
    static constexpr float kNormalLiftStep = 0.00045f;
    static constexpr uint64_t kLiftBuckets = 16u;
    static constexpr std::size_t kMetadataSlack = 16u;
    static constexpr float kSolidFaceEps = 0.03f;
    static constexpr float kFaceEdgeMarginScale = 0.90f;

    struct EntryMeta final {
        TargetVisualStyle style = TargetVisualStyle::OrganicBlood;
        bool elongated = false;
    };

    static render::float3 jitterRayDirection(render::float3 baseDir,
                                             render::float3 sideU,
                                             render::float3 sideV,
                                             Random& rng) noexcept {
        const float jx = (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.00018f;
        const float jy = (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.00018f - 0.05f;
        return render::normalize(baseDir + sideU * jx + sideV * jy);
    }

    static float computeGrazingStreakSpin(render::float3 rayDir,
                                          render::float3 hitNormal,
                                          float fallbackSpin) noexcept {
        using namespace render;
        const float3 y = hitNormal;
        const float3 helper = std::abs(y.y) < 0.95f ? float3{0.0f, 1.0f, 0.0f} : float3{1.0f, 0.0f, 0.0f};
        const float3 x = normalize(cross(helper, y));
        const float3 z = cross(x, y);
        const float3 proj = rayDir - y * dot(rayDir, y);
        return (length(proj) > kMinDirLen) ? std::atan2(dot(proj, x), dot(proj, z)) : fallbackSpin;
    }

    static const render::Model* selectDecalModel(const OrganicGoreMeshSet& assets,
                                                 const EntryMeta& meta) noexcept {
        if (meta.style == TargetVisualStyle::MechOilSparks) {
            return assets.mechOilSplatModel.get();
        }
        if (meta.style == TargetVisualStyle::SpiderIchor) {
            return assets.spiderIchorSplatModel.get();
        }
        if (meta.elongated && assets.wallBloodStreakModel) {
            return assets.wallBloodStreakModel.get();
        }
        return assets.wallBloodBurstModel.get();
    }

    void pruneMetadataIfOversized(uint64_t latestSerial) {
        if (metaBySerial_.size() <= marks_.capacity() + kMetadataSlack) {
            return;
        }
        const uint64_t oldestKeep = latestSerial > marks_.capacity()
            ? (latestSerial - marks_.capacity())
            : 0u;
        std::erase_if(metaBySerial_, [oldestKeep](const auto& kv) {
            return kv.first < oldestKeep;
        });
    }

    // Clamps decal radius to the nearest edge of the struck SolidBox face so splatters
    // never float off crate corners or narrow concrete barrier edges.
    static float clampRadiusToSolidFace(const SofArenaLevel& level,
                                        render::float3 pt,
                                        render::float3 nrm,
                                        float desiredRadius) noexcept {
        if (nrm.y > 0.9f && pt.y < 0.05f) {
            return desiredRadius;
        }
        for (const auto& box : level.solids()) {
            if (pt.x < box.minPt.x - kSolidFaceEps || pt.x > box.maxPt.x + kSolidFaceEps ||
                pt.y < box.minPt.y - kSolidFaceEps || pt.y > box.maxPt.y + kSolidFaceEps ||
                pt.z < box.minPt.z - kSolidFaceEps || pt.z > box.maxPt.z + kSolidFaceEps) {
                continue;
            }
            float marginU = desiredRadius;
            float marginV = desiredRadius;
            if (std::abs(nrm.x) > 0.5f) {
                marginU = std::min(pt.y - box.minPt.y, box.maxPt.y - pt.y);
                marginV = std::min(pt.z - box.minPt.z, box.maxPt.z - pt.z);
            } else if (std::abs(nrm.z) > 0.5f) {
                marginU = std::min(pt.x - box.minPt.x, box.maxPt.x - pt.x);
                marginV = std::min(pt.y - box.minPt.y, box.maxPt.y - pt.y);
            } else {
                marginU = std::min(pt.x - box.minPt.x, box.maxPt.x - pt.x);
                marginV = std::min(pt.z - box.minPt.z, box.maxPt.z - pt.z);
            }
            return std::min(desiredRadius, std::max(0.0f, std::min(marginU, marginV) * kFaceEdgeMarginScale));
        }
        return desiredRadius;
    }

    render::ImpactMarkBuffer marks_;
    std::map<uint64_t, EntryMeta> metaBySerial_;
};

} // namespace aiverse::demo::anatomy_fps
