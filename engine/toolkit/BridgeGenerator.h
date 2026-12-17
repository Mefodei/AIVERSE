#pragma once
// ARCHON Bridges — Public entry point (Facade over BridgeBuilder + IBridgeScheme Strategy + BridgeSchemeFactory).
//
// Architecture (under engine/toolkit/archon/bridges/):
//   BridgeTypes.h          — BridgeScheme / BridgeMaterialSystem enums, BridgeSpec DTO, JSON & validation
//   BridgePrimitives.h     — Reusable 3D structural mesh emitters (piers, abutments, decks, girders, trusses, cables)
//   BridgeBuilder.h        — Builder pattern holding metrics, materials, colliders, and world transform
//   IBridgeScheme.h        — Strategy interface implemented by each bridge family
//   BridgeFixedSchemes.h   — BeamAndFrame, Arch, Truss, CableAndSuspension strategies
//   BridgeSpecialSchemes.h — Movable (Bascule/Lift/Swing), Pontoon strategies + BridgeSchemeFactory
#include "archon/bridges/BridgeSpecialSchemes.h"

namespace aiverse::lib::systems {

inline GeneratedBridge generateBridge(const BuildingStyle& style, const BridgeSpec& spec,
                                      Vec3 origin = {}, uint32_t yaw = 0) {
    using namespace bridgeDetail;
    GeneratedBridge out;
    if (const char* err = validateBridgeSpec(spec, yaw)) {
        out.error = err;
        return out;
    }

    out.structure.mesh.materials = style.materials;
    if (out.structure.mesh.materials.empty()) {
        out.error = "Bridge style requires materials";
        return out;
    }
    Random rng(spec.seed, 0x627269646765ULL);
    if (!style.palettes.empty()) {
        const auto& palette = style.palettes[rng.below(uint32_t(style.palettes.size()))];
        for (const auto& [matIndex, color] : palette) {
            if (matIndex < 0 || size_t(matIndex) >= out.structure.mesh.materials.size()) continue;
            auto& mat = out.structure.mesh.materials[size_t(matIndex)];
            if (mat.emissive[0] + mat.emissive[1] + mat.emissive[2] > 0) mat.emissive = color;
            else mat.color = color;
        }
    }

    BridgeBuilder builder(style, spec, out);
    builder.emitAbutmentsAndGates();
    const auto scheme = BridgeSchemeFactory::create(spec.scheme);
    scheme->build(builder);
    builder.finalizeWorldTransform(origin, yaw);
    return out;
}

// Unified semantic LOD1..LOD3 chain packed into base.structure.visualLods for BuildingGlbWriter::addSemanticLods().
inline void generateBridgeVisualLods(const BuildingStyle& style, const BridgeSpec& spec,
                                     GeneratedBridge& base, Vec3 origin = {}, uint32_t yaw = 0) {
    if (!base) return;
    base.structure.visualLods.clear();
    size_t previous = base.structure.mesh.triangles();
    constexpr std::array<std::pair<BuildingDetailMode, float>, 3> levels{{
        {BuildingDetailMode::Lod1, 240.f},
        {BuildingDetailMode::Lod2, 110.f},
        {BuildingDetailMode::Lod3, 50.f}
    }};
    uint32_t levelNum = 1;
    for (const auto& [mode, maxPx] : levels) {
        BridgeSpec lodSpec = spec;
        lodSpec.detail = mode;
        lodSpec.targetTriangles = 0;
        auto candidate = generateBridge(style, lodSpec, origin, yaw);
        if (!candidate || !candidate.structure.mesh.triangles() ||
            candidate.structure.mesh.triangles() >= previous ||
            candidate.structure.mesh.materials != base.structure.mesh.materials)
            continue;
        previous = candidate.structure.mesh.triangles();
        base.structure.visualLods.push_back({levelNum++, maxPx, std::move(candidate.structure.mesh)});
    }
}

} // namespace aiverse::lib::systems
