#pragma once
// ARCHON Bridges — Fixed-span Strategy classes:
//   - BeamAndFrameBridgeScheme (Beam, ContinuousBeam, Cantilever, Frame, FrameSuspended)
//   - ArchBridgeScheme         (ArchUnder, ArchThrough)
//   - TrussBridgeScheme        (TrussDeck, TrussThrough)
//   - CableAndSuspensionBridgeScheme (CableStayed, Suspension, Combined)
#include "IBridgeScheme.h"

namespace aiverse::lib::systems::bridgeDetail {

class BeamAndFrameBridgeScheme final : public IBridgeScheme {
public:
    const char* familyName() const noexcept override { return "beam-and-frame"; }

    void build(BridgeBuilder& b) const override {
        switch (b.spec.scheme) {
            case BridgeScheme::Beam: buildBeam(b); break;
            case BridgeScheme::ContinuousBeam: buildContinuousBeam(b); break;
            case BridgeScheme::Cantilever: buildCantilever(b); break;
            case BridgeScheme::Frame:
            case BridgeScheme::FrameSuspended: buildFrame(b); break;
            default: buildBeam(b); break;
        }
    }

private:
    static void buildBeam(BridgeBuilder& b) {
        b.emitFixedDeckAndPiers();
        const float h = b.metrics.baseGirderH;
        b.forEachSpan([&](size_t, float x0, float x1, float, bool) {
            b.emitGirder(x0 + 0.06f, x1 - 0.06f, h, h, h);
        });
    }

    static void buildContinuousBeam(BridgeBuilder& b) {
        b.emitFixedDeckAndPiers();
        const float h = b.metrics.baseGirderH;
        const size_t nJoints = b.metrics.joints.size();
        b.forEachSpan([&](size_t si, float x0, float x1, float, bool) {
            const float h0 = (si == 0) ? h : (h * 1.75f);
            const float h1 = (si + 2 == nJoints) ? h : (h * 1.75f);
            b.emitGirder(x0, x1, h * 0.85f, h0, h1);
        });
    }

    static void buildCantilever(BridgeBuilder& b) {
        b.emitFixedDeckAndPiers();
        const float h = b.metrics.baseGirderH;
        const size_t nJoints = b.metrics.joints.size();
        b.forEachSpan([&](size_t si, float x0, float x1, float sp, bool isMainSpan) {
            if (isMainSpan && nJoints >= 4) {
                const float cLen = sp * 0.30f;
                b.emitGirder(x0, x0 + cLen, h * 0.9f, h * 2.25f, h * 0.95f);
                b.emitGirder(x1 - cLen, x1, h * 0.9f, h * 0.95f, h * 2.25f);
                b.emitGirder(b.spec.material, b.mats.accent, b.mats.steel,
                             x0 + cLen + 0.08f, x1 - cLen - 0.08f, h * 0.82f, h * 0.82f, h * 0.82f);
            } else {
                const float h0 = (si == 0) ? h * 0.95f : h * 2.25f;
                const float h1 = (si + 2 == nJoints) ? h * 0.95f : h * 2.25f;
                b.emitGirder(x0, x1, h * 1.1f, h0, h1);
            }
        });
    }

    static void buildFrame(BridgeBuilder& b) {
        b.emitFixedDeckAndPiers(true);
        const auto& dm = b.metrics;
        const float h = dm.baseGirderH;
        const bool suspended = (b.spec.scheme == BridgeScheme::FrameSuspended);
        b.forEachSpan([&](size_t, float x0, float x1, float sp, bool isMainSpan) {
            const float legSpan = sp * 0.24f;
            const float legW = std::clamp(sp * 0.055f, 0.75f, 1.8f);
            const float footOffset = std::min(legSpan * 0.65f, (dm.yDeck - dm.yBed) * 0.45f);
            for (float lz : {1.0f, dm.W - 1.0f}) {
                addBeam3D(b.m, b.mats.mainStruct, {x0 + 0.6f, dm.yBed, lz},
                          {x0 + footOffset + 0.6f, dm.yDeckBot - h * 0.4f, lz}, {0, 0, 1}, legW, 1.1f, 0.55f);
                addBeam3D(b.m, b.mats.mainStruct, {x1 - 0.6f, dm.yBed, lz},
                          {x1 - footOffset - 0.6f, dm.yDeckBot - h * 0.4f, lz}, {0, 0, 1}, legW, 1.1f, 0.55f);
            }
            const float plinthTop = std::min(dm.yDeckBot - 1.f, b.spec.waterLevel + 0.8f);
            b.m.box(b.mats.mainStruct, x0 + 0.1f, dm.yBed, 0.4f, x0 + 1.2f, plinthTop, dm.W - 0.4f);
            b.m.box(b.mats.mainStruct, x1 - 1.2f, dm.yBed, 0.4f, x1 - 0.1f, plinthTop, dm.W - 0.4f);
            b.recordPier(x0 + 0.6f, 1.2f, dm.yDeckBot, false);
            if (suspended && isMainSpan) {
                const float s0 = x0 + sp * 0.30f, s1 = x1 - sp * 0.30f;
                b.emitGirder(x0, s0, h * 0.95f, h * 1.45f, h * 0.95f);
                b.emitGirder(s1, x1, h * 0.95f, h * 0.95f, h * 1.45f);
                b.emitGirder(b.spec.material, b.mats.accent, b.mats.steel,
                             s0 + 0.08f, s1 - 0.08f, h * 0.78f, h * 0.78f, h * 0.78f);
            } else {
                b.emitGirder(x0, x1, h * 0.85f, h * 1.40f, h * 1.40f);
            }
        });
    }
};

class ArchBridgeScheme final : public IBridgeScheme {
public:
    const char* familyName() const noexcept override { return "arch"; }

    void build(BridgeBuilder& b) const override {
        if (b.spec.scheme == BridgeScheme::ArchThrough) buildArchThrough(b);
        else buildArchUnder(b);
    }

private:
    static void buildArchUnder(BridgeBuilder& b) {
        b.emitFixedDeckAndPiers();
        const auto& dm = b.metrics;
        const bool masonry = (b.spec.material == BridgeMaterialSystem::StoneMasonry);
        b.forEachSpan([&](size_t, float x0, float x1, float sp, bool) {
            const float xm = (x0 + x1) * 0.5f;
            const float springY = std::max(b.spec.waterLevel + 0.35f, dm.yDeckBot - std::min(sp * 0.38f, dm.yDeckBot - 0.6f));
            const float crownY = dm.yDeckBot - 0.55f, rise = std::max(1.0f, crownY - springY);
            const int nSeg = dm.simplified ? 8 : (dm.isStrata ? std::clamp(int(std::round(24.f * dm.strataScale)), 16, 64) : 16);
            const float ringT = std::clamp(sp * 0.048f, 0.45f, 1.35f);
            auto archY = [&](float t) { const float u = 2.f * t - 1.f; return springY + rise * (1.f - u * u); };
            for (int k = 0; k < nSeg; ++k) {
                const float t0 = float(k) / float(nSeg), t1 = float(k + 1) / float(nSeg);
                const float xa = x0 + sp * t0, xb = x0 + sp * t1, ya = archY(t0), yb = archY(t1);
                if (masonry) {
                    std::vector<P3> v0{{xa, ya - ringT, 0.18f}, {xb, yb - ringT, 0.18f}, {xb, yb, 0.18f}, {xa, ya, 0.18f}};
                    auto v1 = v0; for (auto& p : v1) p[2] = dm.W - 0.18f;
                    b.m.prism(b.mats.accent, v0, v1);
                    std::vector<P3> sp0{{xa, ya, 0.22f}, {xb, yb, 0.22f}, {xb, dm.yDeckBot, 0.22f}, {xa, dm.yDeckBot, 0.22f}};
                    auto sp1 = sp0; for (auto& p : sp1) p[2] = dm.W - 0.22f;
                    b.m.prism(b.mats.mainStruct, sp0, sp1);
                    if (!dm.simplified) {
                        for (float fz : {0.06f, dm.W - 0.30f}) {
                            std::vector<P3> b0{{xa, ya - ringT - 0.06f, fz}, {xb, yb - ringT - 0.06f, fz},
                                               {xb, yb + 0.12f, fz}, {xa, ya + 0.12f, fz}};
                            auto b1 = b0; for (auto& p : b1) p[2] += 0.24f;
                            b.m.prism(b.mats.accent, b0, b1);
                        }
                    }
                } else {
                    for (float rz : {0.85f, dm.W - 0.85f}) {
                        std::vector<P3> r0{{xa, ya - ringT, rz - 0.42f}, {xb, yb - ringT, rz - 0.42f},
                                           {xb, yb, rz - 0.42f}, {xa, ya, rz - 0.42f}};
                        auto r1 = r0; for (auto& p : r1) p[2] += 0.84f;
                        b.m.prism(b.mats.mainStruct, r0, r1);
                    }
                    if (!dm.simplified && k > 0 && k < nSeg && (k % 2 == 0) && dm.yDeckBot - ya > 0.5f) {
                        for (float rz : {0.85f, dm.W - 0.85f})
                            b.m.box(b.mats.accent, xa - 0.22f, ya - 0.1f, rz - 0.22f, xa + 0.22f, dm.yDeckBot, rz + 0.22f);
                    }
                }
            }
            if (masonry && !dm.simplified)
                b.m.box(b.mats.accent, xm - 0.32f, crownY - ringT - 0.12f, 0.f, xm + 0.32f, crownY + 0.24f, dm.W);
            if (!masonry) {
                const float h = dm.baseGirderH * 0.7f;
                b.emitGirder(x0, x1, h, h, h);
            }
        });
    }

    static void buildArchThrough(BridgeBuilder& b) {
        b.emitFixedDeckAndPiers();
        const auto& dm = b.metrics;
        const float h = dm.baseGirderH * 0.85f;
        b.forEachSpan([&](size_t, float x0, float x1, float sp, bool) {
            b.emitGirder(x0, x1, h, h, h);
            const float archRise = std::clamp(sp * 0.24f, 4.5f, 22.f);
            const int nSeg = dm.simplified ? 10 : (dm.isStrata ? std::clamp(int(std::round(28.f * dm.strataScale)), 20, 64) : 18);
            const float ribH = std::clamp(sp * 0.025f, 0.45f, 1.3f);
            auto archY = [&](float t) { const float u = 2.f * t - 1.f; return dm.yDeck + archRise * (1.f - u * u); };
            for (int k = 0; k < nSeg; ++k) {
                const float t0 = float(k) / float(nSeg), t1 = float(k + 1) / float(nSeg);
                const float xa = x0 + sp * t0, xb = x0 + sp * t1, ya = archY(t0), yb = archY(t1);
                for (float rz : {0.35f, dm.W - 0.35f})
                    addBeam3D(b.m, b.mats.mainStruct, {xa, ya, rz}, {xb, yb, rz}, {0, 0, 1}, ribH, 0.55f, 0.28f);
                if (!dm.isLod3 && k > 0 && k < nSeg) {
                    for (float rz : {0.35f, dm.W - 0.35f})
                        addCable3D(b.m, b.mats.steel, {xa, ya, rz}, {xa, dm.yDeckBot, rz}, 0.075f, dm.isStrata ? 10 : 6);
                    if (!dm.isLod2 && ya > dm.yDeck + 4.8f && (k % 2 == 0))
                        b.m.box(b.mats.accent, xa - 0.18f, ya - 0.18f, 0.35f, xa + 0.18f, ya + 0.18f, dm.W - 0.35f);
                }
            }
        });
    }
};

class TrussBridgeScheme final : public IBridgeScheme {
public:
    const char* familyName() const noexcept override { return "truss"; }

    void build(BridgeBuilder& b) const override {
        if (b.spec.scheme == BridgeScheme::TrussDeck) buildTrussDeck(b);
        else buildTrussThrough(b);
    }

private:
    static void buildTrussDeck(BridgeBuilder& b) {
        b.emitFixedDeckAndPiers();
        const auto& dm = b.metrics;
        b.forEachSpan([&](size_t, float x0, float x1, float sp, bool) {
            const float trH = std::clamp(sp / 8.5f, 2.6f, 6.5f);
            b.emitTrussWall(b.mats.mainStruct, b.mats.accent, x0 + 0.3f, x1 - 0.3f, dm.yDeckBot - trH, dm.yDeckBot, 0.85f);
            b.emitTrussWall(b.mats.mainStruct, b.mats.accent, x0 + 0.3f, x1 - 0.3f, dm.yDeckBot - trH, dm.yDeckBot, dm.W - 0.85f);
            if (!dm.simplified) {
                const int nCross = std::max(3, int(sp / 5.f));
                for (int ci = 0; ci <= nCross; ++ci) {
                    const float cx = x0 + 0.3f + (sp - 0.6f) * float(ci) / float(nCross);
                    b.m.box(b.mats.accent, cx - 0.14f, dm.yDeckBot - trH - 0.14f, 0.85f,
                            cx + 0.14f, dm.yDeckBot - trH + 0.14f, dm.W - 0.85f);
                    b.m.box(b.mats.accent, cx - 0.14f, dm.yDeckBot - 0.28f, 0.85f,
                            cx + 0.14f, dm.yDeckBot, dm.W - 0.85f);
                }
            }
        });
    }

    static void buildTrussThrough(BridgeBuilder& b) {
        b.emitFixedDeckAndPiers();
        const auto& dm = b.metrics;
        b.forEachSpan([&](size_t, float x0, float x1, float sp, bool) {
            const float trH = std::clamp(sp / 7.8f, 4.5f, 9.5f);
            b.emitGirder(BridgeMaterialSystem::Steel, b.mats.accent, b.mats.steel, x0, x1, 0.65f, 0.65f, 0.65f);
            b.emitTrussWall(b.mats.mainStruct, b.mats.accent, x0 + 0.3f, x1 - 0.3f, dm.yDeck - 0.25f, dm.yDeck + trH, 0.25f);
            b.emitTrussWall(b.mats.mainStruct, b.mats.accent, x0 + 0.3f, x1 - 0.3f, dm.yDeck - 0.25f, dm.yDeck + trH, dm.W - 0.25f);
            if (!dm.isLod3) {
                const int nTop = std::max(3, int(sp / 5.5f));
                for (int ti = 0; ti <= nTop; ++ti) {
                    const float tx = x0 + 0.3f + (sp - 0.6f) * float(ti) / float(nTop);
                    b.m.box(b.mats.accent, tx - 0.18f, dm.yDeck + trH - 0.18f, 0.25f,
                            tx + 0.18f, dm.yDeck + trH + 0.18f, dm.W - 0.25f);
                    if (!dm.isLod2 && ti < nTop) {
                        const float nx = x0 + 0.3f + (sp - 0.6f) * float(ti + 1) / float(nTop);
                        addBeam3D(b.m, b.mats.steel, {tx, dm.yDeck + trH, 0.35f},
                                  {nx, dm.yDeck + trH, dm.W - 0.35f}, {0, 1, 0}, 0.14f, 0.14f, 0.07f);
                        addBeam3D(b.m, b.mats.steel, {tx, dm.yDeck + trH, dm.W - 0.35f},
                                  {nx, dm.yDeck + trH, 0.35f}, {0, 1, 0}, 0.14f, 0.14f, 0.07f);
                    }
                }
            }
        });
    }
};

class CableAndSuspensionBridgeScheme final : public IBridgeScheme {
public:
    const char* familyName() const noexcept override { return "cable-and-suspension"; }

    void build(BridgeBuilder& b) const override {
        switch (b.spec.scheme) {
            case BridgeScheme::CableStayed: buildCableStayed(b); break;
            case BridgeScheme::Suspension: buildSuspension(b); break;
            default: buildCombined(b); break;
        }
    }

private:
    static void buildCableStayed(BridgeBuilder& b) {
        b.emitFixedDeckAndPiers();
        const auto& dm = b.metrics;
        const float h = dm.baseGirderH * 0.72f;
        b.forEachSpan([&](size_t, float x0, float x1, float, bool) { b.emitGirder(x0, x1, h, h, h); });
        const float pylonTop = dm.yDeck + std::clamp(dm.maxSpan * 0.34f, 10.f, 42.f);
        const float legT = std::clamp(dm.maxSpan * 0.028f, 0.85f, 2.2f);
        for (size_t i = 1; i + 1 < dm.joints.size(); ++i) {
            const float px = dm.joints[i];
            for (float pz : {-0.35f, dm.W + 0.35f}) {
                b.m.box(b.mats.mainStruct, px - legT * 0.5f, dm.yDeckBot - dm.baseGirderH, pz - legT * 0.45f,
                        px + legT * 0.5f, pylonTop, pz + legT * 0.45f);
            }
            b.m.box(b.mats.accent, px - legT * 0.45f, pylonTop - legT * 1.1f, -0.45f,
                    px + legT * 0.45f, pylonTop - legT * 0.2f, dm.W + 0.45f);
            const float midBeamY = dm.yDeck + std::max(5.2f, (pylonTop - dm.yDeck) * 0.45f);
            b.m.box(b.mats.accent, px - legT * 0.40f, midBeamY, -0.45f,
                    px + legT * 0.40f, midBeamY + legT * 0.75f, dm.W + 0.45f);

            const float leftReach = px - dm.joints[i - 1], rightReach = dm.joints[i + 1] - px;
            const int nCables = dm.isLod3 ? 3 : (dm.isLod2 ? 5
                : (dm.isStrata ? std::clamp(int(std::round(11.f * dm.strataScale)), 8, 24) : 9));
            for (int sideDir : {-1, 1}) {
                const float reach = (sideDir < 0 ? leftReach : rightReach) * 0.48f;
                for (int ci = 1; ci <= nCables; ++ci) {
                    const float f = float(ci) / float(nCables);
                    const float ax = px + float(sideDir) * (2.0f + reach * f);
                    if (ax < 0.5f || ax > dm.L - 0.5f) continue;
                    const float ay = pylonTop - 0.8f - (1.f - f) * (pylonTop - dm.yDeck) * 0.36f;
                    for (float pz : {0.18f, dm.W - 0.18f}) {
                        addCable3D(b.m, b.mats.steel, {px, ay, pz}, {ax, dm.yDeck, pz},
                                   dm.isStrata ? 0.095f : 0.085f, dm.isStrata ? 10 : 6);
                    }
                }
            }
        }
    }

    static void buildSuspension(BridgeBuilder& b) {
        b.emitFixedDeckAndPiers();
        const auto& dm = b.metrics;
        const float stiffH = std::clamp(dm.maxSpan * 0.038f, 1.4f, 3.2f);
        b.forEachSpan([&](size_t, float x0, float x1, float, bool) {
            b.emitTrussWall(b.mats.mainStruct, b.mats.accent, x0, x1, dm.yDeckBot - stiffH, dm.yDeckBot, 0.45f);
            b.emitTrussWall(b.mats.mainStruct, b.mats.accent, x0, x1, dm.yDeckBot - stiffH, dm.yDeckBot, dm.W - 0.45f);
        });
        const bool customTowers = (dm.joints.size() < 4);
        const float xA = customTowers ? (dm.L * 0.22f) : dm.joints[1];
        const float xB = customTowers ? (dm.L * 0.78f) : dm.joints[dm.joints.size() - 2];
        const float mainL = xB - xA;
        if (customTowers) {
            const float pTop = std::max(dm.yBed + 1.0f, b.fixedPierTopY());
            const float pierThick = std::clamp(mainL * 0.065f, 1.2f, 3.4f);
            const bool useCutwater = (b.spec.waterLevel > 0.05f || b.spec.material == BridgeMaterialSystem::StoneMasonry);
            for (float px : {xA, xB}) { b.emitPier(px, dm.W, pTop, pierThick, useCutwater); b.recordPier(px, pierThick, pTop, useCutwater); }
        }
        const float towerTop = dm.yDeck + std::clamp(mainL * 0.26f, 10.f, 38.f);
        const float legT = std::clamp(mainL * 0.025f, 0.95f, 2.4f);
        b.m.box(b.mats.pier, -4.2f, dm.yBed, -1.2f, 0.5f, dm.yDeck + 2.2f, dm.W + 1.2f);
        b.m.box(b.mats.pier, dm.L - 0.5f, dm.yBed, -1.2f, dm.L + 4.2f, dm.yDeck + 2.2f, dm.W + 1.2f);
        for (float px : {xA, xB}) {
            for (float pz : {-0.35f, dm.W + 0.35f}) {
                b.m.box(b.mats.mainStruct, px - legT * 0.5f, dm.yDeckBot - dm.baseGirderH, pz - legT * 0.45f,
                        px + legT * 0.5f, towerTop, pz + legT * 0.45f);
            }
            for (float frac : {0.48f, 0.78f, 0.96f}) {
                const float cy = dm.yDeck + (towerTop - dm.yDeck) * frac;
                b.m.box(b.mats.accent, px - legT * 0.42f, cy - legT * 0.45f, -0.45f,
                        px + legT * 0.42f, cy + legT * 0.45f, dm.W + 0.45f);
            }
        }
        const float sag = std::clamp((towerTop - dm.yDeck) * 0.84f, 4.f, 30.f);
        const int nSeg = dm.simplified ? 10 : (dm.isStrata ? std::clamp(int(std::round(28.f * dm.strataScale)), 20, 64) : 20);
        const float cableR = std::clamp(mainL * 0.0055f, 0.18f, 0.48f);
        auto evalCable = [&](float x) -> float {
            if (x <= xA) {
                const float t = std::clamp(x / std::max(1.f, xA), 0.f, 1.f);
                return (dm.yDeck + 1.6f) + (towerTop - dm.yDeck - 1.6f) * t * t;
            }
            if (x >= xB) {
                const float t = std::clamp((dm.L - x) / std::max(1.f, dm.L - xB), 0.f, 1.f);
                return (dm.yDeck + 1.6f) + (towerTop - dm.yDeck - 1.6f) * t * t;
            }
            const float u = 2.f * (x - xA) / std::max(1.f, mainL) - 1.f;
            return (towerTop - sag) + sag * u * u;
        };
        const int totalSegs = nSeg * 2;
        for (int k = 0; k < totalSegs; ++k) {
            const float xa = dm.L * float(k) / float(totalSegs), xb = dm.L * float(k + 1) / float(totalSegs);
            const float ya = evalCable(xa), yb = evalCable(xb);
            for (float pz : {0.18f, dm.W - 0.18f}) {
                addCable3D(b.m, b.mats.accent, {xa, ya, pz}, {xb, yb, pz}, cableR, dm.isStrata ? 12 : 6);
                if (!dm.isLod3 && k > 0 && k < totalSegs && ya > dm.yDeck + 0.8f &&
                    std::abs(xa - xA) > 1.5f && std::abs(xa - xB) > 1.5f) {
                    addCable3D(b.m, b.mats.steel, {xa, ya, pz}, {xa, dm.yDeckBot, pz}, 0.06f, dm.isStrata ? 8 : 4);
                }
            }
        }
    }

    static void buildCombined(BridgeBuilder& b) {
        b.emitFixedDeckAndPiers();
        const auto& dm = b.metrics;
        b.forEachSpan([&](size_t, float x0, float x1, float sp, bool) {
            const float trH = std::clamp(sp * 0.055f, 1.6f, 3.2f);
            b.emitTrussWall(b.mats.accent, b.mats.steel, x0 + 0.2f, x1 - 0.2f, dm.yDeckBot - trH, dm.yDeckBot, 0.55f);
            b.emitTrussWall(b.mats.accent, b.mats.steel, x0 + 0.2f, x1 - 0.2f, dm.yDeckBot - trH, dm.yDeckBot, dm.W - 0.55f);
            const float archRise = std::clamp(sp * 0.26f, 5.f, 24.f);
            const int nSeg = dm.simplified ? 10 : (dm.isStrata ? 28 : 18);
            auto archY = [&](float t) { const float u = 2.f * t - 1.f; return dm.yDeck + archRise * (1.f - u * u); };
            for (int k = 0; k < nSeg; ++k) {
                const float t0 = float(k) / float(nSeg), t1 = float(k + 1) / float(nSeg);
                const float xa = x0 + sp * t0, xb = x0 + sp * t1, ya = archY(t0), yb = archY(t1);
                for (float rz : {0.35f, dm.W - 0.35f})
                    addBeam3D(b.m, b.mats.mainStruct, {xa, ya, rz}, {xb, yb, rz}, {0, 0, 1}, 0.65f, 0.50f, 0.25f);
                if (!dm.isLod3 && k > 0 && k < nSeg) {
                    const float xDeckAnchor = x0 + sp * std::clamp(t0 + (t0 < 0.5f ? 0.05f : -0.05f), 0.05f, 0.95f);
                    for (float rz : {0.35f, dm.W - 0.35f}) {
                        addCable3D(b.m, b.mats.steel, {xa, ya, rz}, {xa, dm.yDeckBot, rz}, 0.07f, dm.isStrata ? 10 : 6);
                        if (!dm.isLod2) addCable3D(b.m, b.mats.steel, {xa, ya, rz}, {xDeckAnchor, dm.yDeckBot, rz}, 0.055f, 6);
                    }
                    if (!dm.isLod2 && ya > dm.yDeck + 5.0f && (k % 2 == 0))
                        b.m.box(b.mats.accent, xa - 0.16f, ya - 0.16f, 0.35f, xa + 0.16f, ya + 0.16f, dm.W - 0.35f);
                }
            }
        });
    }
};

} // namespace aiverse::lib::systems::bridgeDetail
