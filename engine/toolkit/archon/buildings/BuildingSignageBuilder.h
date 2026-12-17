#pragma once
// ARCHON architectural signage builder (facade panels, diagrid crown signs, and rooftop truss billboards).
// Included by BuildingStructure.h after Mesher and addBeam3D are declared.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::lib::systems::buildingSignage {

using buildingStyleDetail::Mesher;
using buildingStyleDetail::addBeam3D;

class BuildingSignageBuilder final {
public:
    // Append a procedural Cyrillic/Latin sign material to a mesh palette.
    // Always call unconditionally across all LODs so LOD material indices match.
    static int appendMaterial(std::vector<StyleMaterial>& materials, Mesher& mesh,
                              const std::string& text, uint32_t seed) {
        StyleMaterial sm;
        sm.id = "sign_board_" + std::to_string(seed & 0xFFFFu);
        sm.color = {1.f, 1.f, 1.f};
        sm.metallic = 0.22f;
        sm.roughness = 0.42f;
        sm.emissive = {0.10f, 0.10f, 0.09f};
        sm.emissiveStrength = 0.45f;
        sm.uvScale = {1.f, 1.f};
        sm.surfaceSeed = seed;
        sm.signText = text;
        const int idx = static_cast<int>(materials.size());
        materials.push_back(std::move(sm));
        mesh.perMaterial.emplace_back();
        return idx;
    }

    // Mount a steel-framed readable sign panel flush on the front (-Z) wall fascia.
    static void addFacadePanel(Mesher& mesh, int signMat, int frameMat,
                               float centerX, float y0, float zWall,
                               float width, float height) {
        if (signMat < 0 || width < 0.8f || height < 0.3f) return;
        const float x0 = centerX - width * 0.5f;
        const float x1 = centerX + width * 0.5f;
        const float y1 = y0 + height;
        constexpr float kDepth = 0.14f;
        const float bz = zWall - kDepth;

        mesh.box(frameMat, x0 - 0.08f, y0 - 0.08f, bz, x1 + 0.08f, y1 + 0.08f, zWall + 0.02f);
        mesh.signQuad(signMat,
                      {x1, y0, bz - 0.015f}, {x0, y0, bz - 0.015f},
                      {x0, y1, bz - 0.015f}, {x1, y1, bz - 0.015f},
                      {0, 0, -1});
    }

    // 3D cantilevered steel-truss rooftop billboard with triangulated rear space-frame & catwalk.
    static void addRooftopTrussBillboard(Mesher& mesh, int signMat, int steelMat,
                                         float centerX, float roofY, float zFront,
                                         float width, float height, bool simplified) {
        if (signMat < 0 || width < 2.0f || height < 0.8f) return;
        const float x0 = centerX - width * 0.5f;
        const float x1 = centerX + width * 0.5f;
        constexpr float kLegH = 1.15f;
        const float y0 = roofY + kLegH;
        const float y1 = y0 + height;
        const float trussD = std::clamp(height * 0.72f, 1.1f, 2.4f);
        const int nBays = std::clamp(static_cast<int>(std::round(width / 2.2f)), 2, 7);

        for (int i = 0; i <= nBays; ++i) {
            const float px = x0 + width * static_cast<float>(i) / static_cast<float>(nBays);
            mesh.box(steelMat, px - 0.06f, roofY, zFront + 0.04f, px + 0.06f, y1 + 0.06f, zFront + 0.16f);
            mesh.box(steelMat, px - 0.05f, roofY, zFront + trussD - 0.05f,
                     px + 0.05f, roofY + 0.12f, zFront + trussD + 0.05f);
            addBeam3D(mesh, steelMat, {px, roofY, zFront + trussD},
                      {px, y1 - 0.08f, zFront + 0.12f}, {1, 0, 0}, 0.08f, 0.08f, 0.02f);
            if (!simplified) {
                addBeam3D(mesh, steelMat, {px, roofY + 0.08f, zFront + 0.10f},
                          {px, y0 + height * 0.48f, zFront + trussD * 0.52f}, {1, 0, 0}, 0.06f, 0.06f, 0.01f);
                addBeam3D(mesh, steelMat, {px, roofY, zFront + trussD},
                          {px, y0 + 0.10f, zFront + 0.12f}, {1, 0, 0}, 0.06f, 0.06f, 0.01f);
            }
        }

        mesh.box(steelMat, x0 - 0.12f, y0 - 0.08f, zFront, x1 + 0.12f, y0 + 0.04f, zFront + 0.20f);
        mesh.box(steelMat, x0 - 0.12f, y1 - 0.04f, zFront, x1 + 0.12f, y1 + 0.08f, zFront + 0.20f);
        if (!simplified) {
            mesh.box(steelMat, x0, roofY + 0.12f, zFront + 0.16f, x1, roofY + 0.18f, zFront + 0.78f);
            for (int i = 0; i < nBays; ++i) {
                const float xa = x0 + width * static_cast<float>(i) / static_cast<float>(nBays);
                const float xb = x0 + width * static_cast<float>(i + 1) / static_cast<float>(nBays);
                addBeam3D(mesh, steelMat, {xa, y0, zFront + 0.14f},
                          {xb, y1, zFront + 0.14f}, {0, 0, 1}, 0.055f, 0.055f, 0.01f);
            }
        }

        mesh.box(steelMat, x0 - 0.06f, y0, zFront - 0.06f, x1 + 0.06f, y1, zFront + 0.08f);
        mesh.signQuad(signMat,
                      {x1, y0, zFront - 0.075f}, {x0, y0, zFront - 0.075f},
                      {x0, y1, zFront - 0.075f}, {x1, y1, zFront - 0.075f},
                      {0, 0, -1});
    }

    static void mountOnStructure(Mesher& mesh, int signMat, int frameMat,
                                 float width, float padH, float hullH,
                                 bool effBillboard, bool effDiagrid,
                                 StructureBody body, bool isLod2) {
        if (signMat < 0) return;
        const float signW = std::clamp(width * 0.42f, 3.4f, 11.0f);
        const float signH = std::clamp(signW * 0.24f, 0.95f, 2.45f);
        if (effBillboard && body == StructureBody::Flat) {
            addRooftopTrussBillboard(mesh, signMat, frameMat, width * 0.5f,
                                     padH + hullH + 0.25f, 0.35f, signW, signH, isLod2);
        } else if (effDiagrid) {
            const float amp = std::min(1.45f, width * 0.055f);
            const float sW = std::clamp(width * 0.36f, 4.6f, 9.2f);
            constexpr float kSignH = 1.20f;
            const float cx = width * 0.48f;
            const float yBase = padH + hullH + 0.78f;
            const float zFace = -(0.72f + amp * 0.56f + 0.26f);
            addFacadePanel(mesh, signMat, frameMat, cx, yBase, zFace, sW, kSignH);
            for (float px : {cx - sW * 0.42f, cx, cx + sW * 0.42f}) {
                mesh.box(frameMat, px - 0.055f, padH + hullH + 0.42f, zFace - 0.06f,
                         px + 0.055f, yBase + 0.02f, zFace + 0.05f);
                addBeam3D(mesh, frameMat, {px, padH + hullH + 0.68f, 0.12f},
                          {px, yBase + kSignH * 0.72f, zFace + 0.02f}, {1, 0, 0}, 0.06f, 0.06f, 0.01f);
            }
        } else {
            const float signY = std::max(padH + 2.65f, padH + hullH - signH - 0.35f);
            addFacadePanel(mesh, signMat, frameMat, width * 0.5f, signY, 0.f, signW, signH);
        }
    }
};

// Free-function facades for existing call sites.
inline int appendMaterial(std::vector<StyleMaterial>& mats, Mesher& m,
                          const std::string& text, uint32_t seed) {
    return BuildingSignageBuilder::appendMaterial(mats, m, text, seed);
}
inline void addFacadePanel(Mesher& m, int signMat, int frameMat,
                           float cx, float y0, float zWall, float width, float height) {
    BuildingSignageBuilder::addFacadePanel(m, signMat, frameMat, cx, y0, zWall, width, height);
}
inline void addRooftopTrussBillboard(Mesher& m, int signMat, int steelMat,
                                     float cx, float roofY, float zFront,
                                     float width, float height, bool simplified) {
    BuildingSignageBuilder::addRooftopTrussBillboard(
        m, signMat, steelMat, cx, roofY, zFront, width, height, simplified);
}
inline void mountOnStructure(Mesher& m, int signMat, int frameMat,
                             float W, float padH, float Hh,
                             bool effBillboard, bool effDiagrid,
                             StructureBody body, bool isLod2) {
    BuildingSignageBuilder::mountOnStructure(
        m, signMat, frameMat, W, padH, Hh, effBillboard, effDiagrid, body, isLod2);
}

} // namespace aiverse::lib::systems::buildingSignage
