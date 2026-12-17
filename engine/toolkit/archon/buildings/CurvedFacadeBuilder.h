#pragma once
// Sculptural curved diagrid spider-glass facade builder:
// sweeping S-curved cantilevered ribbons, faceted glass bays, triangulated steel
// X-diagrid lattice, spider rosette nodes, and slanted entrance portal pylon.
// Included by BuildingStructure.h after Mesher and addBeam3D are declared.

#include <algorithm>
#include <cmath>

namespace aiverse::lib::systems::buildingDiagrid {

using buildingStyleDetail::Mesher;
using buildingStyleDetail::P3;
using buildingStyleDetail::addBeam3D;

struct CurvedFacadeBuilder {
    Mesher& m;
    int ribbonMat = -1;
    int glassMat = -1;
    int steelMat = -1;
    int darkMat = -1;
    float W = 0.f;
    float base = 0.f;
    float wallTop = 0.f;
    float storeyH = 0.f;
    int rows = 0;
    bool isStrata = false;
    bool isLod2 = false;

    float amp() const { return std::min(1.45f, W * 0.055f); }
    float podTop() const { return base + storeyH; }
    float waveZ(float t, float phase) const {
        constexpr float kTwoPi = 6.283185307179586f;
        return -(0.72f + amp() * (0.5f + 0.5f * std::sin(kTwoPi * t + phase)));
    }

    void addCantileveredRibbons(float x0, float x1, float zL0, float zL1,
                                float zU0, float zU1) const {
        constexpr float kRibbonT = 0.58f;
        const float pt = podTop();
        m.prism(ribbonMat,
                {{x0, pt - kRibbonT, zL0}, {x1, pt - kRibbonT, zL1},
                 {x1, pt - kRibbonT, 0.08f}, {x0, pt - kRibbonT, 0.08f}},
                {{x0, pt + 0.12f, zL0 - 0.08f}, {x1, pt + 0.12f, zL1 - 0.08f},
                 {x1, pt + 0.12f, 0.08f}, {x0, pt + 0.12f, 0.08f}});
        m.prism(ribbonMat,
                {{x0, wallTop - 0.18f, zU0}, {x1, wallTop - 0.18f, zU1},
                 {x1, wallTop - 0.18f, 0.08f}, {x0, wallTop - 0.18f, 0.08f}},
                {{x0, wallTop + kRibbonT + 0.15f, zU0 - 0.16f},
                 {x1, wallTop + kRibbonT + 0.15f, zU1 - 0.16f},
                 {x1, wallTop + kRibbonT + 0.15f, 0.08f},
                 {x0, wallTop + kRibbonT + 0.15f, 0.08f}});
    }

    void addGlazingColumn(float x0, float x1, float zL0, float zL1,
                          float zU0, float zU1) const {
        const float pt = podTop();
        const int nVert = std::max(2, rows - 1);
        for (int r = 0; r < nVert; ++r) {
            const float v0 = static_cast<float>(r) / static_cast<float>(nVert);
            const float v1 = static_cast<float>(r + 1) / static_cast<float>(nVert);
            const float yA = pt + 0.08f + (wallTop - 0.14f - (pt + 0.08f)) * v0;
            const float yB = pt + 0.08f + (wallTop - 0.14f - (pt + 0.08f)) * v1;
            const float za0 = zL0 + (zU0 - zL0) * v0 + 0.10f;
            const float za1 = zL1 + (zU1 - zL1) * v0 + 0.10f;
            const float zb0 = zL0 + (zU0 - zL0) * v1 + 0.10f;
            const float zb1 = zL1 + (zU1 - zL1) * v1 + 0.10f;
            m.quad(glassMat, {P3{x1, yA, za1}, P3{x0, yA, za0}, P3{x0, yB, zb0}, P3{x1, yB, zb1}},
                   {0, 0, -1}, true);
            if (!isLod2) {
                const float bm = isStrata ? 0.095f : 0.08f;
                addBeam3D(m, steelMat, {x0, yA, za0 - 0.02f}, {x1, yB, zb1 - 0.02f},
                          {0, 0, -1}, bm, bm, 0.02f);
                addBeam3D(m, steelMat, {x1, yA, za1 - 0.02f}, {x0, yB, zb0 - 0.02f},
                          {0, 0, -1}, bm, bm, 0.02f);
                addBeam3D(m, darkMat, {x0, yA, za0 - 0.01f}, {x1, yA, za1 - 0.01f},
                          {0, 0, -1}, bm * 0.7f, bm * 0.7f, 0.02f);
                const float mx = (x0 + x1) * 0.5f;
                const float my = (yA + yB) * 0.5f;
                const float mz = (za0 + za1 + zb0 + zb1) * 0.25f - 0.045f;
                m.box(steelMat, mx - 0.09f, my - 0.09f, mz - 0.04f,
                      mx + 0.09f, my + 0.09f, mz + 0.04f);
                if (isStrata) {
                    m.box(ribbonMat, mx - 0.04f, my - 0.04f, mz - 0.07f,
                          mx + 0.04f, my + 0.04f, mz);
                }
            }
        }
    }

    void addEntrancePortalPylon() const {
        if (isLod2) return;
        const float px0 = W * 0.76f;
        const float px1 = std::min(W - 0.3f, px0 + std::clamp(W * 0.14f, 2.8f, 4.4f));
        const float zTop = waveZ(0.82f, -0.45f);
        const float zBot = zTop - 0.55f;
        const float pt = podTop();
        m.prism(ribbonMat,
                {{px0, base, zBot}, {px1, base, zBot}, {px1, base, 0.12f}, {px0, base, 0.12f}},
                {{px0, pt + 0.12f, zTop}, {px1, pt + 0.12f, zTop},
                 {px1, pt + 0.12f, 0.12f}, {px0, pt + 0.12f, 0.12f}});
    }

    void build() const {
        if (rows < 2 || wallTop - podTop() < 2.5f) return;
        const int nSeg = isStrata ? 20 : (isLod2 ? 8 : 14);
        for (int i = 0; i < nSeg; ++i) {
            const float t0 = static_cast<float>(i) / static_cast<float>(nSeg);
            const float t1 = static_cast<float>(i + 1) / static_cast<float>(nSeg);
            const float x0 = W * t0;
            const float x1 = W * t1;
            const float zL0 = waveZ(t0, -0.45f);
            const float zL1 = waveZ(t1, -0.45f);
            const float zU0 = waveZ(t0, +0.35f) - 0.30f;
            const float zU1 = waveZ(t1, +0.35f) - 0.30f;
            addCantileveredRibbons(x0, x1, zL0, zL1, zU0, zU1);
            addGlazingColumn(x0, x1, zL0, zL1, zU0, zU1);
        }
        addEntrancePortalPylon();
    }
};

} // namespace aiverse::lib::systems::buildingDiagrid
