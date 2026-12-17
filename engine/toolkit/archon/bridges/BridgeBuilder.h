#pragma once
// ARCHON Bridges — Builder pattern: material palette, span metrics, and BridgeBuilder
// assembly context shared by every IBridgeScheme strategy.
#include "BridgePrimitives.h"
#include <initializer_list>

namespace aiverse::lib::systems::bridgeDetail {

inline float bridgeSpanDepthRatio(BridgeMaterialSystem mat) {
    switch (mat) {
        case BridgeMaterialSystem::RcPrestressed: return 19.f;
        case BridgeMaterialSystem::RcPrecast: return 13.f;
        case BridgeMaterialSystem::Steel: return 15.f;
        case BridgeMaterialSystem::Timber: return 11.f;
        case BridgeMaterialSystem::StoneMasonry: return 12.f;
    }
    return 12.f;
}

inline uint32_t defaultBridgeSpanCount(const BridgeSpec& spec) {
    const float L = spec.length;
    switch (spec.scheme) {
        case BridgeScheme::Beam:
        case BridgeScheme::ContinuousBeam: return uint32_t(std::clamp(int(std::round(L / 18.f)), 1, 10));
        case BridgeScheme::Cantilever:
        case BridgeScheme::FrameSuspended:
        case BridgeScheme::MovableBascule:
        case BridgeScheme::MovableLift: return 3u;
        case BridgeScheme::MovableSwing: return 2u;
        case BridgeScheme::Frame: return uint32_t(std::clamp(int(std::round(L / 22.f)), 1, 6));
        case BridgeScheme::ArchUnder:
            return uint32_t(std::clamp(int(std::round(L / (spec.material == BridgeMaterialSystem::StoneMasonry ? 14.f : 24.f))), 1, 8));
        case BridgeScheme::ArchThrough:
        case BridgeScheme::TrussDeck:
        case BridgeScheme::TrussThrough:
        case BridgeScheme::Combined: return uint32_t(std::clamp(int(std::round(L / 36.f)), 1, 5));
        case BridgeScheme::CableStayed:
        case BridgeScheme::Suspension: return 3u;
        case BridgeScheme::Pontoon: return 1u;
    }
    return 1u;
}

inline std::vector<float> computeBridgeSpanJoints(const BridgeSpec& spec) {
    const float L = spec.length;
    const uint32_t nSpans = std::clamp<uint32_t>(spec.spans == 0 ? defaultBridgeSpanCount(spec) : spec.spans, 1u, 12u);
    const bool wideCenterSpan =
        spec.scheme == BridgeScheme::CableStayed || spec.scheme == BridgeScheme::Suspension ||
        spec.scheme == BridgeScheme::Cantilever || spec.scheme == BridgeScheme::FrameSuspended ||
        spec.scheme == BridgeScheme::MovableBascule || spec.scheme == BridgeScheme::MovableLift;
    if (wideCenterSpan && nSpans == 3) return {0.f, L * 0.22f, L * 0.78f, L};
    std::vector<float> joints;
    joints.reserve(size_t(nSpans) + 1);
    for (uint32_t i = 0; i <= nSpans; ++i) joints.push_back(L * float(i) / float(nSpans));
    return joints;
}

struct BridgeMaterialPalette {
    int hull = 0, plate = 0, dark = 0, pad = 0;
    int concrete = 0, stone = 0, timber = 0, steel = 0, frame = 0, glow = -1;
    int road = 0, walk = 0, pier = 0, mainStruct = 0, accent = 0;
    int glass = -1, hazard = -1;

    static BridgeMaterialPalette resolve(const BuildingStyle& st,
                                         const std::vector<StyleMaterial>& materials,
                                         BridgeMaterialSystem matSys) {
        auto findMat = [&](std::initializer_list<const char*> names, int fallback) -> int {
            for (const char* nm : names) {
                for (size_t i = 0; i < materials.size(); ++i)
                    if (materials[i].id == nm) return int(i);
            }
            return fallback;
        };
        const auto& sm = st.structure;
        BridgeMaterialPalette p;
        p.hull = sm.hull >= 0 ? sm.hull : std::max(0, st.shell);
        p.plate = sm.plate >= 0 ? sm.plate : p.hull;
        p.dark = sm.dark >= 0 ? sm.dark : p.hull;
        p.pad = sm.pad >= 0 ? sm.pad : p.hull;
        p.concrete = findMat({"concrete", "plinth", "base", "stone", "pad"}, p.pad);
        p.stone = st.facade.groundMaterial >= 0 ? st.facade.groundMaterial : p.concrete;
        p.timber = st.facade.timberMaterial >= 0 ? st.facade.timberMaterial : p.plate;
        p.steel = findMat({"steel", "trim", "iron", "frame"},
                          st.engineering.secondaryMaterial >= 0 ? st.engineering.secondaryMaterial : p.dark);
        p.frame = st.engineering.frameMaterial >= 0 ? st.engineering.frameMaterial : p.plate;
        p.glow = sm.glow >= 0 ? sm.glow : (st.window.lit >= 0 ? st.window.lit : -1);
        p.road = p.pad;
        p.walk = p.concrete;
        p.pier = matSys == BridgeMaterialSystem::StoneMasonry ? p.stone
               : matSys == BridgeMaterialSystem::Timber ? p.timber : p.concrete;
        p.mainStruct = matSys == BridgeMaterialSystem::StoneMasonry ? p.stone
                     : matSys == BridgeMaterialSystem::Timber ? p.timber
                     : matSys == BridgeMaterialSystem::Steel ? p.steel : p.concrete;
        p.accent = matSys == BridgeMaterialSystem::StoneMasonry ? p.frame
                 : matSys == BridgeMaterialSystem::Timber ? p.dark : p.steel;
        p.glass = st.window.glass;
        p.hazard = st.hazard.material;
        return p;
    }
};

struct BridgeMetrics {
    float L = 0.f, W = 0.f, yBed = 0.f, deckThick = 0.36f, yDeck = 0.f, yDeckBot = 0.f;
    float maxSpan = 0.f, baseGirderH = 0.f, strataScale = 1.f;
    bool isStrata = false, isLod2 = false, isLod3 = false, simplified = false;
    bool stoneParapet = false, movable = false;
    std::vector<float> joints;

    static BridgeMetrics compute(const BridgeSpec& spec) {
        BridgeMetrics dm;
        dm.isStrata = spec.detail == BuildingDetailMode::Strata;
        dm.isLod2 = spec.detail == BuildingDetailMode::Lod2;
        dm.isLod3 = spec.detail == BuildingDetailMode::Lod3;
        dm.simplified = dm.isLod2 || dm.isLod3;
        dm.strataScale = dm.isStrata
            ? (spec.targetTriangles > 0
                   ? std::clamp(std::sqrt(float(std::clamp(spec.targetTriangles, 15000u, 2000000u)) / 75000.f), 0.50f, 3.2f)
                   : 1.0f)
            : 1.0f;
        dm.L = spec.length;
        dm.W = spec.width;
        dm.yBed = -spec.footingDepth;
        dm.deckThick = 0.36f;
        dm.yDeck = (spec.scheme == BridgeScheme::Pontoon) ? (std::max(1.2f, spec.waterLevel) + 1.10f) : spec.deckHeight;
        dm.yDeckBot = dm.yDeck - dm.deckThick;
        dm.joints = computeBridgeSpanJoints(spec);
        for (size_t i = 0; i + 1 < dm.joints.size(); ++i)
            dm.maxSpan = std::max(dm.maxSpan, dm.joints[i + 1] - dm.joints[i]);
        const float maxGirderClear = std::max(0.45f, (dm.yDeckBot - dm.yBed) - 0.35f);
        dm.baseGirderH = std::clamp(dm.maxSpan / bridgeSpanDepthRatio(spec.material), 0.45f, std::min(2.6f, maxGirderClear));
        dm.stoneParapet = (spec.material == BridgeMaterialSystem::StoneMasonry);
        dm.movable = (spec.scheme == BridgeScheme::MovableBascule ||
                      spec.scheme == BridgeScheme::MovableLift ||
                      spec.scheme == BridgeScheme::MovableSwing);
        return dm;
    }
};

// Builder pattern: holds shared dimensions, materials, mesh output, and high-level
// structural emitters used by all IBridgeScheme strategies.
class BridgeBuilder {
public:
    const BridgeSpec& spec;
    const BridgeMaterialPalette mats;
    const BridgeMetrics metrics;
    Mesher m;
    GeneratedBridge& out;

    BridgeBuilder(const BuildingStyle& st, const BridgeSpec& s, GeneratedBridge& result)
        : spec(s),
          mats(BridgeMaterialPalette::resolve(st, result.structure.mesh.materials, s.material)),
          metrics(BridgeMetrics::compute(s)),
          m(result.structure.mesh.materials.size()),
          out(result) {
        out.deckTopY = metrics.yDeck;
        out.structure.constructionSize = {metrics.L, metrics.yDeck, metrics.W};
        out.mainSpan = metrics.maxSpan;
        out.girderDepth = metrics.baseGirderH;
        out.clearNavigationHeight = std::max(0.f, metrics.yDeckBot - metrics.baseGirderH - spec.waterLevel);
        out.trafficPassable = (!metrics.movable || spec.openFraction < 0.05f);
    }

    void addBox(float x0, float y0, float z0, float x1, float y1, float z1) {
        if (x1 <= x0 || y1 <= y0 || z1 <= z0) return;
        out.structure.boxes.push_back({{toFixedMm(x0), toFixedMm(y0), toFixedMm(z0)},
                                       {toFixedMm(x1), toFixedMm(y1), toFixedMm(z1)}});
    }

    void recordPier(float px, float thickX, float topY, bool cutwater) {
        const bool inW = (spec.waterLevel > 0.05f && metrics.yBed < spec.waterLevel && topY > spec.waterLevel);
        out.piers.push_back({px, metrics.W * 0.5f, metrics.yBed, topY, thickX, metrics.W, inW, cutwater});
        addBox(px - thickX * 0.5f, metrics.yBed, 0.45f, px + thickX * 0.5f, topY, metrics.W - 0.45f);
    }

    void emitPier(float cx, float pierSpanW, float yTop, float thickX, bool cutwater, float cutwaterTopY = -1e9f) {
        addBridgePier(m, mats.pier, mats.accent, cx, pierSpanW, metrics.yBed, yTop, thickX, cutwater,
                      metrics.isStrata, metrics.simplified, metrics.strataScale, cutwaterTopY);
    }

    void emitDeck(float x0, float x1, float yTop) {
        addBridgeDeck(m, mats.road, mats.walk, mats.accent, x0, x1, metrics.W, yTop, metrics.deckThick,
                      spec.sidewalks, metrics.isStrata, metrics.strataScale);
    }
    void emitDeck(float x0, float x1) { emitDeck(x0, x1, metrics.yDeck); }

    void emitRailings(float x0, float x1, float yTop, bool parapet) {
        addDeckRailings(m, mats.accent, mats.steel, mats.glow, x0, x1, metrics.W, yTop, parapet,
                        spec.streetLamps, metrics.isLod2, metrics.isLod3, metrics.isStrata, metrics.strataScale);
    }
    void emitRailings(float x0, float x1) { emitRailings(x0, x1, metrics.yDeck, metrics.stoneParapet); }

    void emitGirder(BridgeMaterialSystem matSys, int mainM, int secM,
                    float x0, float x1, float hMid, float hEnd0, float hEnd1) {
        addSpanGirder(m, matSys, mainM, secM, x0, x1, metrics.W, metrics.yDeckBot, hMid, hEnd0, hEnd1,
                      metrics.isStrata, metrics.simplified, metrics.strataScale);
    }
    void emitGirder(float x0, float x1, float hMid, float hEnd0, float hEnd1) {
        emitGirder(spec.material, mats.mainStruct, mats.accent, x0, x1, hMid, hEnd0, hEnd1);
    }

    void emitTrussWall(int mainM, int gussetM, float x0, float x1, float yBot, float yTop, float zPos) {
        addBridgeTrussWall(m, mainM, gussetM, x0, x1, yBot, yTop, zPos,
                           metrics.isStrata, metrics.simplified, metrics.strataScale);
    }

    void emitApproachSpan(float x0, float x1) {
        emitDeck(x0, x1);
        emitGirder(x0, x1, metrics.baseGirderH, metrics.baseGirderH, metrics.baseGirderH);
        emitRailings(x0, x1);
        addBox(x0, metrics.yDeckBot, 0.f, x1, metrics.yDeck, metrics.W);
    }

    void emitAbutmentsAndGates() {
        out.structure.gates.push_back({toFixedMm(-1.5f), toFixedMm(metrics.yDeck), toFixedMm(metrics.W * 0.5f)});
        out.structure.gates.push_back({toFixedMm(metrics.L + 1.5f), toFixedMm(metrics.yDeck), toFixedMm(metrics.W * 0.5f)});
        addAbutment(m, mats.pier, mats.accent, 0.f, true, metrics.W, metrics.yBed, metrics.yDeck, metrics.simplified);
        addAbutment(m, mats.pier, mats.accent, metrics.L, false, metrics.W, metrics.yBed, metrics.yDeck, metrics.simplified);
        addBox(-2.6f, metrics.yBed, -0.35f, 0.f, metrics.yDeck, metrics.W + 0.35f);
        addBox(metrics.L, metrics.yBed, -0.35f, metrics.L + 2.6f, metrics.yDeck, metrics.W + 0.35f);
    }

    float fixedPierTopY() const {
        if (spec.scheme == BridgeScheme::TrussDeck)
            return metrics.yDeckBot - std::clamp(metrics.maxSpan / 8.5f, 2.6f, 6.5f);
        if (spec.scheme == BridgeScheme::ContinuousBeam || spec.scheme == BridgeScheme::Cantilever)
            return metrics.yDeckBot - metrics.baseGirderH * 1.75f;
        return metrics.yDeckBot - metrics.baseGirderH;
    }

    void emitFixedDeckAndPiers(bool customPiers = false) {
        emitDeck(0.f, metrics.L);
        emitRailings(0.f, metrics.L);
        addBox(0.f, metrics.yDeckBot, 0.f, metrics.L, metrics.yDeck, metrics.W);
        addBox(0.f, metrics.yDeck, 0.f, metrics.L, metrics.yDeck + 1.05f, 0.25f);
        addBox(0.f, metrics.yDeck, metrics.W - 0.25f, metrics.L, metrics.yDeck + 1.05f, metrics.W);
        if (customPiers) return;
        const float pTop = std::max(metrics.yBed + 1.0f, fixedPierTopY());
        const float pierThick = std::clamp(metrics.maxSpan * 0.065f, 1.2f, 3.4f);
        const bool useCutwater = (spec.waterLevel > 0.05f || spec.material == BridgeMaterialSystem::StoneMasonry);
        for (size_t i = 1; i + 1 < metrics.joints.size(); ++i) {
            const float px = metrics.joints[i];
            emitPier(px, metrics.W, pTop, pierThick, useCutwater);
            recordPier(px, pierThick, pTop, useCutwater);
        }
    }

    template <class Fn>
    void forEachSpan(Fn&& fn) const {
        for (size_t si = 0; si + 1 < metrics.joints.size(); ++si) {
            const float x0 = metrics.joints[si], x1 = metrics.joints[si + 1], sp = x1 - x0;
            const bool isMainSpan = (sp >= metrics.maxSpan * 0.85f);
            fn(si, x0, x1, sp, isMainSpan);
        }
    }

    void finalizeWorldTransform(Vec3 origin, uint32_t yaw) {
        const float ox = float(origin.x.toDouble()), oy = float(origin.y.toDouble()), oz = float(origin.z.toDouble());
        bool first = true;
        for (auto& s : m.v) {
            const float x = s.pos[0], z = s.pos[2], nx = s.nrm[0], nz = s.nrm[2];
            switch (yaw) {
                case 1: s.pos[0] = metrics.W - z; s.pos[2] = x; s.nrm[0] = -nz; s.nrm[2] = nx; break;
                case 2: s.pos[0] = metrics.L - x; s.pos[2] = metrics.W - z; s.nrm[0] = -nx; s.nrm[2] = -nz; break;
                case 3: s.pos[0] = z; s.pos[2] = metrics.L - x; s.nrm[0] = nz; s.nrm[2] = -nx; break;
                default: break;
            }
            s.pos[0] += ox; s.pos[1] += oy; s.pos[2] += oz;
            for (int q = 0; q < 3; ++q) {
                if (first || s.pos[q] < out.structure.mesh.boundsMin[q]) out.structure.mesh.boundsMin[q] = s.pos[q];
                if (first || s.pos[q] > out.structure.mesh.boundsMax[q]) out.structure.mesh.boundsMax[q] = s.pos[q];
            }
            first = false;
        }
        const auto Lf = toFixedMm(metrics.L);
        const auto Wf = toFixedMm(metrics.W);
        for (auto& b : out.structure.boxes) {
            auto p = buildingDetail::turn(b.min, yaw, Lf, Wf) + origin;
            auto q = buildingDetail::turn(b.max, yaw, Lf, Wf) + origin;
            b = {{fxMin(p.x, q.x), fxMin(p.y, q.y), fxMin(p.z, q.z)},
                 {fxMax(p.x, q.x), fxMax(p.y, q.y), fxMax(p.z, q.z)}};
        }
        for (auto& gp : out.structure.gates) gp = buildingDetail::turn(gp, yaw, Lf, Wf) + origin;
        out.structure.mesh.vertices = std::move(m.v);
        for (size_t i = 0; i < m.perMaterial.size(); ++i)
            if (!m.perMaterial[i].empty()) out.structure.mesh.parts.push_back({int(i), std::move(m.perMaterial[i])});
    }
};

} // namespace aiverse::lib::systems::bridgeDetail
