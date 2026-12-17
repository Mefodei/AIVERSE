#pragma once
// Bone-anchored PBR wound patch, recessed cavity pocket, upright torso ribcage,
// and limb fracture bone-splinter overlay renderer for VividWoundDeformer.

#include "VividEnemyTypes.h"
#include "engine/render/Renderer3D.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct VividWoundOverlayRenderer final {
    static constexpr float kNormalMinLen = 1e-4f;
    static constexpr float kUpAxisThreshold = 0.92f;
    static constexpr float kCavityInset = 0.004f;
    static constexpr float kCavityWidthScale = 1.05f;
    static constexpr float kCavityDepthScale = 1.15f;
    static constexpr float kCavityDepthMin = 0.022f;
    static constexpr float kCavityDepthMax = 0.058f;
    static constexpr int64_t kChestCavityZoneId = 3;
    static constexpr int64_t kLimbZoneMinId = 5;
    static constexpr float kRibUpMinLen = 0.10f;
    static constexpr float kRibFlatMinLen = 0.18f;
    static constexpr float kRibInset = 0.008f;
    static constexpr float kRibRefRadius = 0.095f;
    static constexpr float kRibScaleMin = 0.34f;
    static constexpr float kRibScaleMax = 0.62f;
    static constexpr float kFractureBoneInset = 0.007f;
    static constexpr float kFractureBonePitchRad = 1.18f;
    static constexpr float kDecalOutset = 0.0045f;

    static render::mat4 orientFromZAxis(render::float3 pos, render::float3 zAxis) noexcept {
        using namespace render;
        const float3 z = normalize(zAxis);
        const float3 upRef = std::abs(z.y) < kUpAxisThreshold
            ? float3{0.0f, 1.0f, 0.0f}
            : float3{1.0f, 0.0f, 0.0f};
        const float3 x = normalize(cross(upRef, z));
        const float3 y = cross(z, x);
        mat4 m = mat4::identity();
        m.m[0] = x.x; m.m[1] = x.y; m.m[2] = x.z;  m.m[3] = 0.0f;
        m.m[4] = y.x; m.m[5] = y.y; m.m[6] = y.z;  m.m[7] = 0.0f;
        m.m[8] = z.x; m.m[9] = z.y; m.m[10] = z.z; m.m[11] = 0.0f;
        m.m[12] = pos.x; m.m[13] = pos.y; m.m[14] = pos.z; m.m[15] = 1.0f;
        return m;
    }

    static render::mat4 computeAnchorSkinTransform(const render::Model& model,
                                                   const std::vector<render::mat4>& facePose,
                                                   const render::mat4& modelWorld,
                                                   int anchorNodeIdx) noexcept {
        if (anchorNodeIdx < 0) {
            return modelWorld;
        }
        const auto idx = static_cast<std::size_t>(anchorNodeIdx);
        if (idx >= facePose.size() || idx >= model.bindWorld.size()) {
            return modelWorld;
        }
        return modelWorld * facePose[idx] * model.bindWorld[idx].inverse();
    }

    // Seats exposed ribs strictly upright along spine_03's vertical axis (flattening z
    // orthogonal to spineUp eliminates diagonal roll on sloped pectoral/collar normals)
    // and recessed behind the cutout edge so ribs never float outside clothing.
    static render::mat4 buildUprightRibBasis(const render::mat4& skinXf,
                                             render::float3 worldPos,
                                             render::float3 worldNormal) noexcept {
        using namespace render;
        const float3 rawUp = normalize(skinXf.transformDir({0.0f, 1.0f, 0.0f}));
        const float3 safeUp = length(rawUp) > kRibUpMinLen ? rawUp : float3{0.0f, 1.0f, 0.0f};
        float3 zFlat = worldNormal - safeUp * dot(worldNormal, safeUp);
        if (length(zFlat) < kRibFlatMinLen) {
            const float3 torsoFwd = skinXf.transformDir({0.0f, 0.0f, 1.0f});
            zFlat = torsoFwd - safeUp * dot(torsoFwd, safeUp);
        }
        const float3 z = normalize(length(zFlat) > kRibUpMinLen ? zFlat : float3{0.0f, 0.0f, 1.0f});
        const float3 x = normalize(cross(safeUp, z));
        const float3 y = cross(z, x);

        mat4 basis = mat4::identity();
        basis.m[0] = x.x; basis.m[1] = x.y; basis.m[2] = x.z;
        basis.m[4] = y.x; basis.m[5] = y.y; basis.m[6] = y.z;
        basis.m[8] = z.x; basis.m[9] = z.y; basis.m[10] = z.z;
        const float3 ribPos = worldPos - z * kRibInset;
        basis.m[12] = ribPos.x; basis.m[13] = ribPos.y; basis.m[14] = ribPos.z;
        return basis;
    }

    static void drawCavityAndRibOverlays(render::Renderer3D& renderer,
                                         const ActiveWoundPatch& patch,
                                         const render::mat4& skinXf,
                                         render::float3 worldPos,
                                         render::float3 worldNormal,
                                         const EnemyOverlayMeshes& overlays) {
        using namespace render;
        ModelDraw cavDraw;
        cavDraw.model = overlays.cavityPlugModel;
        const float cavDepth = std::clamp(
            patch.radiusMeters * kCavityDepthScale, kCavityDepthMin, kCavityDepthMax);
        cavDraw.world = orientFromZAxis(worldPos - worldNormal * kCavityInset, worldNormal) *
                        mat4::scale({patch.radiusMeters * kCavityWidthScale,
                                     patch.radiusMeters * kCavityWidthScale,
                                     cavDepth});
        renderer.drawModel(cavDraw);

        if (patch.zoneId == kChestCavityZoneId && !patch.isExit && overlays.exposedRibsModel) {
            ModelDraw ribDraw;
            ribDraw.model = overlays.exposedRibsModel;
            const float ribScale = std::clamp(
                patch.radiusMeters / kRibRefRadius, kRibScaleMin, kRibScaleMax);
            ribDraw.world = buildUprightRibBasis(skinXf, worldPos, worldNormal) *
                            mat4::scale({ribScale, ribScale, ribScale});
            renderer.drawModel(ribDraw);
        }

        if (patch.isFracture && patch.zoneId >= kLimbZoneMinId && overlays.stumpBoneModel) {
            ModelDraw boneDraw;
            boneDraw.model = overlays.stumpBoneModel;
            boneDraw.world = orientFromZAxis(worldPos - worldNormal * kFractureBoneInset, worldNormal) *
                             mat4::rotateX(kFractureBonePitchRad) *
                             mat4::scale({0.011f, 0.042f, 0.011f});
            renderer.drawModel(boneDraw);
        }
    }

    static void drawWoundDecalPatch(render::Renderer3D& renderer,
                                    const ActiveWoundPatch& patch,
                                    render::float3 worldPos,
                                    render::float3 worldNormal,
                                    const EnemyOverlayMeshes& overlays) {
        using namespace render;
        const Model* decal = patch.isExit
            ? (overlays.exitWoundModel ? overlays.exitWoundModel : overlays.bulletHoleModel)
            : overlays.bulletHoleModel;
        if (!decal) {
            return;
        }
        ModelDraw holeDraw;
        holeDraw.model = decal;
        holeDraw.world = orientFromZAxis(worldPos + worldNormal * kDecalOutset, worldNormal) *
                         mat4::scale({patch.radiusMeters, patch.radiusMeters, patch.radiusMeters});
        renderer.drawModel(holeDraw);
    }

    static void drawAllPatches(render::Renderer3D& renderer,
                               const std::vector<ActiveWoundPatch>& patches,
                               const VividModelBundle& bundle,
                               const lib::mechanics::AnatomyBodyState& anatomy,
                               const std::vector<render::mat4>& facePose,
                               const render::mat4& modelWorld,
                               const EnemyOverlayMeshes& overlays) {
        using namespace render;
        if (patches.empty() || !bundle.asset.head) {
            return;
        }
        const auto& model = *bundle.asset.head;
        for (const auto& patch : patches) {
            const auto stIt = anatomy.zones.find(patch.zoneId);
            if (stIt == anatomy.zones.end() || !stIt->second.isAlive()) {
                continue;
            }
            const mat4 skinXf = computeAnchorSkinTransform(
                model, facePose, modelWorld, patch.anchorNodeIdx);
            const float3 worldPos = skinXf.transformPoint(patch.bindLocalPos);
            float3 worldNormal = normalize(skinXf.transformDir(patch.bindLocalNormal));
            if (length(worldNormal) < kNormalMinLen) {
                worldNormal = {0.0f, 0.0f, 1.0f};
            }
            if (patch.isCavity && overlays.cavityPlugModel) {
                drawCavityAndRibOverlays(renderer, patch, skinXf, worldPos, worldNormal, overlays);
            } else {
                drawWoundDecalPatch(renderer, patch, worldPos, worldNormal, overlays);
            }
        }
    }
};

} // namespace aiverse::demo::anatomy_fps
