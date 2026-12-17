#pragma once
// Shared adapter connecting spline road spans (engine/roads) to the ARCHON engineering
// bridge generator (engine/toolkit/BridgeGenerator.h). Pure CPU math, zero GPU or
// game dependencies; consumed directly by RoadView.cpp and unit tests.
#include "RoadNet.h"
#include "RoadView.h"
#include "engine/toolkit/BridgeGenerator.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>

namespace aiverse::roads {

// Zero-I/O inline architectural material table used when RoadView builds a ARCHON bridge
// directly from RoadEdge::bridge without requiring a separate JSON style file on disk.
inline const aiverse::lib::systems::BuildingStyle& defaultRoadBridgeStyle() {
    using namespace aiverse::lib::systems;
    static const BuildingStyle kStyle = [] {
        BuildingStyle s;
        s.id = "road-bridge-builtin";
        s.name = "RoadView Builtin Bridge Style";
        auto addMat = [&](const char* id, float r, float g, float b, float met, float rough, bool glow = false) {
            StyleMaterial m{};
            m.id = id;
            m.color = {r, g, b};
            m.metallic = met;
            m.roughness = rough;
            if (glow) { m.emissive = {1.0f, 0.92f, 0.72f}; m.emissiveStrength = 2.0f; }
            const int idx = int(s.materials.size());
            s.materials.push_back(m);
            return idx;
        };
        const int iConcrete = addMat("concrete", 0.56f, 0.56f, 0.54f, 0.04f, 0.86f);
        const int iSteel    = addMat("steel",    0.22f, 0.25f, 0.29f, 0.78f, 0.42f);
        const int iAsphalt  = addMat("pad",      0.16f, 0.17f, 0.18f, 0.02f, 0.90f);
        const int iStone    = addMat("stone",    0.52f, 0.50f, 0.46f, 0.02f, 0.92f);
        const int iTimber   = addMat("timber",   0.38f, 0.26f, 0.16f, 0.02f, 0.82f);
        const int iGlow     = addMat("light",    0.95f, 0.90f, 0.72f, 0.05f, 0.25f, true);
        const int iGlass    = addMat("glass",    0.16f, 0.24f, 0.30f, 0.18f, 0.14f);
        s.shell = iConcrete;
        s.interior = iConcrete;
        s.roof = iConcrete;
        s.structure.hull = iConcrete;
        s.structure.plate = iConcrete;
        s.structure.dark = iSteel;
        s.structure.pad = iAsphalt;
        s.structure.glow = iGlow;
        s.facade.groundMaterial = iStone;
        s.facade.timberMaterial = iTimber;
        s.engineering.frameMaterial = iSteel;
        s.engineering.secondaryMaterial = iSteel;
        s.window.glass = iGlass;
        s.window.lit = iGlow;
        return s;
    }();
    return kStyle;
}

inline int mapBridgeStyleMaterialToRoadView(const std::string& matId) {
    if (matId == "steel" || matId == "trim" || matId == "iron") return RoadView::kDark;
    if (matId == "pad" || matId == "asphalt") return RoadView::kAsphalt;
    if (matId == "stone") return RoadView::kCobble;
    if (matId == "timber") return RoadView::kWood;
    if (matId == "light") return RoadView::kGlow;
    if (matId == "glass") return RoadView::kGlass;
    return RoadView::kBridge;
}

inline aiverse::lib::systems::BridgeSpec bridgeSpecForRoadSpan(
    const RoadEdge& edge, float spanLenM, float deckWidthM, float deckHeightM) {
    using namespace aiverse::lib::systems;
    BridgeSpec spec;
    spec.scheme = parseBridgeScheme(edge.bridge.scheme);
    spec.material = parseBridgeMaterial(edge.bridge.material);
    spec.length = std::clamp(spanLenM, 12.f, 320.f);
    spec.width = std::clamp(deckWidthM, 4.f, 36.f);
    spec.deckHeight = std::clamp(deckHeightM, 2.2f, 45.f);
    spec.waterLevel = std::clamp(float(edge.bridge.waterLevel.toDouble()), 0.f, std::max(0.f, spec.deckHeight - 1.0f));
    spec.footingDepth = 1.8f;
    spec.spans = edge.bridge.spans;
    spec.openFraction = std::clamp(float(edge.bridge.openFraction.toDouble()), 0.f, 1.f);
    spec.sidewalks = true;
    spec.streetLamps = true;
    spec.seed = uint64_t(std::max<int32_t>(1, edge.id));
    spec.detail = BuildingDetailMode::Standard;
    return spec;
}

struct RoadBridgeSamplePt {
    render::float3 c{}; // centre on roadway (world units)
    render::float3 t{}; // unit tangent along edge
    render::float3 n{}; // unit right normal
    float y = 0.f;      // roadway height (world units)
};

// Generates ARCHON bridge geometry for one non-tunnel road span [sA, sB] and streams every
// spline-deformed triangle to `emitTri(roadViewMat, a, b, c, ua, ub, uc, hintNormal)`.
// Returns the GeneratedBridge (containing piers/pontoons metadata for NEREID integration).
template <class SampleFn, class EmitTriFn>
inline aiverse::lib::systems::GeneratedBridge emitRoadBridgeSpanGeometry(
    const RoadEdge& edge, float sA, float sB, float cm,
    float cwl, float cwr, float deckWidthM, float deckHeightM,
    SampleFn&& sampleAt, EmitTriFn&& emitTri) {
    using namespace aiverse::lib::systems;
    const float spanLenM = std::max(12.f, (sB - sA) * cm);
    const BridgeSpec spec = bridgeSpecForRoadSpan(edge, spanLenM, deckWidthM, deckHeightM);
    auto br = generateBridge(defaultRoadBridgeStyle(), spec);
    if (!br) return br;

    const float invCm = 1.0f / std::max(0.001f, cm);
    const float centerShift = (cwr - cwl) * 0.5f;
    const float halfW = spec.width * 0.5f;
    const float actualSpanM = std::max(0.01f, (sB - sA) * cm);
    const float scaleX = actualSpanM / spec.length;
    const RoadBridgeSamplePt pStart = sampleAt(sA);
    const RoadBridgeSamplePt pEnd = sampleAt(sB);

    auto mapPosAndNrm = [&](const StyledVertex& sv, render::float3& outPos, render::float3& outNrm) {
        const float distM = sv.pos[0] * scaleX;
        const float latW = (sv.pos[2] - halfW) * invCm + centerShift;
        const float dyW = (sv.pos[1] - br.deckTopY) * invCm;
        RoadBridgeSamplePt P;
        float extM = 0.f;
        if (distM < 0.f) { P = pStart; extM = distM; }
        else if (distM > actualSpanM) { P = pEnd; extM = distM - actualSpanM; }
        else { P = sampleAt(sA + distM * invCm); }
        outPos = P.c + P.t * (extM * invCm) + P.n * latW + render::float3{0.f, dyW, 0.f};
        outNrm = P.t * sv.nrm[0] + render::float3{0.f, sv.nrm[1], 0.f} + P.n * sv.nrm[2];
    };

    const auto& verts = br.structure.mesh.vertices;
    const auto& mats = br.structure.mesh.materials;
    for (const auto& part : br.structure.mesh.parts) {
        if (part.material < 0 || size_t(part.material) >= mats.size()) continue;
        const int rvMat = mapBridgeStyleMaterialToRoadView(mats[size_t(part.material)].id);
        for (size_t k = 0; k + 2 < part.indices.size(); k += 3) {
            const auto& va = verts[part.indices[k]];
            const auto& vb = verts[part.indices[k + 1]];
            const auto& vc = verts[part.indices[k + 2]];
            render::float3 pa, pb, pc, na, nb, nc;
            mapPosAndNrm(va, pa, na);
            mapPosAndNrm(vb, pb, nb);
            mapPosAndNrm(vc, pc, nc);
            const render::float3 hint = na + nb + nc;
            emitTri(rvMat, pa, pb, pc,
                    render::float2{va.uv[0], va.uv[1]},
                    render::float2{vb.uv[0], vb.uv[1]},
                    render::float2{vc.uv[0], vc.uv[1]},
                    hint);
        }
    }
    return br;
}

} // namespace aiverse::roads
