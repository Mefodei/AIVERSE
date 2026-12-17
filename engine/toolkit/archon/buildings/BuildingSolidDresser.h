#pragma once
// Per-solid material resolution and surface dressing for functional building graph solids.

#include "../../BuildingStructure.h"
#include "../../BuildingStructureGraph.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace aiverse::lib::systems::archon {

class BuildingSolidDresser final {
public:
    using Mesher = buildingStyleDetail::Mesher;
    using P3 = buildingStyleDetail::P3;

    static int resolveMaterial(const BuildingStyle& style,
                               const FunctionalBuildingRecipe& recipe,
                               const BuildingGraphSolid& solid,
                               int hull, int trim, int dark, int ground) {
        const auto& sm = style.structure;
        // An operable window sash is a moving leaf but stays glazing.
        if (solid.part == BuildingGraphPart::DoorLeaf && solid.featureIndex < recipe.features.size() &&
            recipe.features[solid.featureIndex].kind == BuildingFeatureKind::Window) {
            return style.window.glass >= 0 ? style.window.glass : trim;
        }
        auto resolveFeatureMaterial = [&](int fallback) -> int {
            if (solid.featureIndex < recipe.features.size()) {
                const auto& feat = recipe.features[solid.featureIndex];
                if (feat.kind == BuildingFeatureKind::Stairs) {
                    switch (feat.stairMaterial) {
                        case BuildingStairMaterial::Concrete:
                            return sm.pad >= 0 ? sm.pad : hull;
                        case BuildingStairMaterial::Steel:
                            return style.engineering.secondaryMaterial >= 0
                                ? style.engineering.secondaryMaterial : dark;
                        case BuildingStairMaterial::Timber:
                            return style.facade.timberMaterial >= 0
                                ? style.facade.timberMaterial : trim;
                        case BuildingStairMaterial::Stone:
                            return style.facade.groundMaterial >= 0
                                ? style.facade.groundMaterial : hull;
                    }
                }
                if (feat.kind == BuildingFeatureKind::FireEscape ||
                    feat.kind == BuildingFeatureKind::Ladder) {
                    return style.engineering.secondaryMaterial >= 0
                        ? style.engineering.secondaryMaterial : dark;
                }
                if (feat.kind == BuildingFeatureKind::Elevator &&
                    solid.part == BuildingGraphPart::ShaftWall) {
                    if (feat.shaftKind == BuildingElevatorShaftKind::Glass && style.window.glass >= 0) {
                        return style.window.glass;
                    }
                    if (feat.shaftKind == BuildingElevatorShaftKind::SteelFrame) {
                        return dark;
                    }
                    return hull;
                }
            }
            return fallback;
        };

        switch (solid.part) {
            case BuildingGraphPart::Floor:            return ground;
            case BuildingGraphPart::Wall:             return hull;
            case BuildingGraphPart::Trim:             return trim;
            case BuildingGraphPart::DoorLeaf:         return dark;
            case BuildingGraphPart::Roof:             return trim;
            case BuildingGraphPart::RoofPanel:        return dark;
            case BuildingGraphPart::WindowPane:       return style.window.glass >= 0 ? style.window.glass : trim;
            case BuildingGraphPart::Partition:        return style.interior >= 0 ? style.interior : hull;
            case BuildingGraphPart::StairTread:       return resolveFeatureMaterial(sm.plate >= 0 ? sm.plate : hull);
            case BuildingGraphPart::StairLanding:     return resolveFeatureMaterial(sm.pad >= 0 ? sm.pad : trim);
            case BuildingGraphPart::StairStringer:    return resolveFeatureMaterial(dark);
            case BuildingGraphPart::StairRailing:     return resolveFeatureMaterial(dark);
            case BuildingGraphPart::LadderRail:       return resolveFeatureMaterial(dark);
            case BuildingGraphPart::LadderRung:       return resolveFeatureMaterial(trim);
            case BuildingGraphPart::ShaftWall:        return resolveFeatureMaterial(hull);
            case BuildingGraphPart::ElevatorPlatform: return sm.plate >= 0 ? sm.plate : trim;
            case BuildingGraphPart::ElevatorGuide:    return sm.dark >= 0 ? sm.dark : hull;
        }
        return hull;
    }

    // Style-specific relief contained inside the graph-owned wall box (max 9 cm recess).
    static bool dressWallRelief(Mesher& mesh, const BuildingStyle& style,
                                const BuildingGraphSolid& solid,
                                float buildingW, float buildingD,
                                uint64_t seed, int hull, int trim) {
        const auto* residence = style.structureKind("residence");
        if (!residence || residence->body == StructureBody::Armour ||
            solid.part != BuildingGraphPart::Wall) {
            return false;
        }
        const auto profile = residence->body;
        constexpr float kEps = 0.001f;
        int side = -1;
        if (solid.z0 < kEps && solid.z1 < 0.37f) side = 0;
        else if (solid.z1 > buildingD - kEps && solid.z0 > buildingD - 0.37f) side = 1;
        else if (solid.x0 < kEps && solid.x1 < 0.37f) side = 2;
        else if (solid.x1 > buildingW - kEps && solid.x0 > buildingW - 0.37f) side = 3;
        if (side < 0) return false;

        const float a = side < 2 ? solid.x0 : solid.z0;
        const float b = side < 2 ? solid.x1 : solid.z1;
        const float span = b - a;
        const float height = solid.y1 - solid.y0;
        const float thickness = side < 2 ? solid.z1 - solid.z0 : solid.x1 - solid.x0;
        if (span < 0.45f || height < 0.35f || thickness < 0.19f) return false;

        const float recess = std::min(0.09f, thickness * 0.25f);
        const int accent = style.panels.accent >= 0 ? style.panels.accent : trim;
        const int face = (hull != style.structure.hull)
            ? hull
            : (style.panels.material >= 0 ? style.panels.material : hull);
        const int frame = style.window.frame >= 0 ? style.window.frame : trim;

        auto emitPiece = [&](int mat, float l, float r, float bottom, float top, float depth) {
            l = std::clamp(l, a, b);
            r = std::clamp(r, a, b);
            bottom = std::clamp(bottom, solid.y0, solid.y1);
            top = std::clamp(top, solid.y0, solid.y1);
            if (r - l < 0.002f || top - bottom < 0.002f) return;
            const float nearD = std::clamp(depth, 0.f, recess - 0.005f);
            const float farD = recess + 0.012f;
            switch (side) {
                case 0:  mesh.box(mat, l, bottom, solid.z0 + nearD, r, top, solid.z0 + farD); break;
                case 1:  mesh.box(mat, l, bottom, solid.z1 - farD, r, top, solid.z1 - nearD); break;
                case 2:  mesh.box(mat, solid.x0 + nearD, bottom, l, solid.x0 + farD, top, r); break;
                default: mesh.box(mat, solid.x1 - farD, bottom, l, solid.x1 - nearD, top, r); break;
            }
        };

        auto core = solid;
        if (side == 0) core.z0 += recess;
        else if (side == 1) core.z1 -= recess;
        else if (side == 2) core.x0 += recess;
        else core.x1 -= recess;
        mesh.box(hull, core.x0, core.y0, core.z0, core.x1, core.y1, core.z1);

        const float edge = std::min(0.12f, span * 0.18f);
        emitPiece(frame, a, a + edge, solid.y0, solid.y1, 0);
        emitPiece(frame, b - edge, b, solid.y0, solid.y1, 0);
        emitPiece(frame, a, b, solid.y0, solid.y0 + edge, 0);
        emitPiece(frame, a, b, solid.y1 - edge, solid.y1, 0);

        const float colStep = (profile == StructureBody::Stacked || profile == StructureBody::Facet)
            ? 1.35f : 2.5f;
        const int cols = std::clamp(static_cast<int>(span / colStep), 1, 24);
        const int rows = std::clamp(static_cast<int>(height / 2.8f), 1, 12);
        Random detail(seed ^ static_cast<uint64_t>(std::llround(a * 1000)) ^
                          static_cast<uint64_t>(side + 1) * 0x9e3779b9ULL,
                      0x666163616465ULL);

        for (int row = 0; row < rows; ++row) {
            for (int col = 0; col < cols; ++col) {
                const float x0 = a + span * col / cols;
                const float x1 = a + span * (col + 1) / cols;
                const float y0 = solid.y0 + height * row / rows;
                const float y1 = solid.y0 + height * (row + 1) / rows;
                const float w = x1 - x0;
                const float ht = y1 - y0;
                const float m = std::min({0.10f, w * 0.13f, ht * 0.13f});
                if (w < 0.22f || ht < 0.22f) continue;

                emitPiece(face, x0 + m, x1 - m, y0 + m, y1 - m, recess * 0.55f);
                emitPiece(frame, x0, x0 + m, y0, y1, 0);
                switch (profile) {
                    case StructureBody::Gable:
                    case StructureBody::Pagoda:
                        emitPiece(frame, x0, x1, y1 - m, y1, 0);
                        if (profile == StructureBody::Pagoda) {
                            emitPiece(accent, x0 + m, x1 - m, y0 + ht * 0.7f, y0 + ht * 0.8f, 0);
                        }
                        break;
                    case StructureBody::Spire:
                    case StructureBody::Pyramid:
                    case StructureBody::Ziggurat:
                        for (int q = 1; q <= 3; ++q) {
                            emitPiece(trim, x0, x1, y0 + ht * q / 4, y0 + ht * q / 4 + m * 0.6f, 0);
                        }
                        if (profile == StructureBody::Spire) {
                            for (int q = 0; q < 4; ++q) {
                                const float half = w * (0.4f - 0.075f * q);
                                const float mid = (x0 + x1) * 0.5f;
                                emitPiece(accent, mid - half, mid + half,
                                          y0 + ht * (0.32f + 0.0325f * q),
                                          y0 + ht * (0.3525f + 0.0325f * q), 0);
                            }
                        }
                        break;
                    case StructureBody::Barrel:
                    case StructureBody::Dome:
                    case StructureBody::Bulb:
                        emitPiece(trim, x0, x1, y0 + ht * 0.46f, y0 + ht * 0.46f + m, 0);
                        if (profile != StructureBody::Barrel) {
                            const float rad = std::min(w, ht) * 0.28f;
                            for (int q = 0; q < 8; ++q) {
                                const float angle = 6.2831853f * q / 8;
                                const float px = (x0 + x1) * 0.5f + rad * std::cos(angle);
                                const float py = (y0 + y1) * 0.5f + rad * std::sin(angle);
                                emitPiece(accent, px - m * 0.5f, px + m * 0.5f,
                                          py - m * 0.5f, py + m * 0.5f, 0);
                            }
                        }
                        break;
                    case StructureBody::Stacked:
                    case StructureBody::Facet:
                    case StructureBody::Flat:
                        emitPiece(trim, x0, x1, y1 - m, y1, 0);
                        if (profile == StructureBody::Stacked && detail.below(3) == 0) {
                            emitPiece(accent, x0 + m, x1 - m, y0 + ht * 0.2f, y0 + ht * 0.35f, 0);
                        }
                        if (profile == StructureBody::Facet) {
                            emitPiece(accent, x0 + w * 0.3f, x0 + w * 0.42f, y0 + m, y1 - m, 0);
                        }
                        break;
                    case StructureBody::Greenhouse:
                    case StructureBody::Terrace:
                        emitPiece(trim, x0, x1, y0 + ht * 0.22f, y0 + ht * 0.22f + m, 0);
                        emitPiece(accent, x0 + w * 0.22f, x1 - w * 0.22f,
                                  y0 + ht * 0.23f, y0 + ht * 0.38f, 0);
                        break;
                    case StructureBody::Shed:
                        if (detail.below(2) == 0) {
                            emitPiece(accent, x0 + m, x1 - m, y0 + ht * 0.45f, y0 + ht * 0.45f + m, 0);
                        }
                        break;
                    default:
                        break;
                }
            }
        }
        return true;
    }

    static bool dressRoofCell(Mesher& mesh, const FunctionalBuildingRecipe& recipe,
                              const BuildingGraphSolid& solid, int material) {
        const auto profile = recipe.roofProfile;
        if (solid.part != BuildingGraphPart::Roof ||
            profile == FunctionalRoofProfile::Flat ||
            profile == FunctionalRoofProfile::Terrace ||
            profile == FunctionalRoofProfile::Pagoda ||
            solid.y0 < functionalCoreHeight(recipe) - 0.0001f) {
            return false;
        }
        auto topCorner = [&](float x, float z) -> P3 {
            const float f = functionalRoofFraction(profile,
                                                   x * 2.f / recipe.width - 1.f,
                                                   z * 2.f / recipe.depth - 1.f);
            return {x, std::clamp(solid.y0 + f * recipe.roofRise, solid.y0, solid.y1), z};
        };
        const std::array<P3, 4> base = {
            P3{solid.x0, solid.y0, solid.z0},
            P3{solid.x1, solid.y0, solid.z0},
            P3{solid.x1, solid.y0, solid.z1},
            P3{solid.x0, solid.y0, solid.z1},
        };
        std::array<P3, 4> top = {
            topCorner(solid.x0, solid.z0),
            topCorner(solid.x1, solid.z0),
            topCorner(solid.x1, solid.z1),
            topCorner(solid.x0, solid.z1),
        };
        if (solid.roofTop[0] >= 0.f) {
            for (size_t i = 0; i < top.size(); ++i) {
                top[i][1] = std::clamp(solid.roofTop[i], solid.y0, solid.y1);
            }
        }
        mesh.poly(material, {top[0], top[1], top[2]}, {0, 1, 0});
        mesh.poly(material, {top[0], top[2], top[3]}, {0, 1, 0});
        const std::array<P3, 4> outward = {
            P3{0, 0, -1}, P3{1, 0, 0}, P3{0, 0, 1}, P3{-1, 0, 0},
        };
        for (int i = 0; i < 4; ++i) {
            const int j = (i + 1) % 4;
            mesh.poly(material, {base[i], base[j], top[j], top[i]}, outward[i]);
        }
        return true;
    }

    // Openwork tubular handrails + mid-rail + vertical balusters inside the exact collider box.
    static bool emitOpenworkStairRailing(Mesher& mesh, int material,
                                         const BuildingGraphSolid& solid) {
        const float dx = solid.x1 - solid.x0;
        const float dy = solid.y1 - solid.y0;
        const float dz = solid.z1 - solid.z0;
        if (dy < 0.55f || !((dx > 0.35f && dz <= 0.14f) || (dz > 0.35f && dx <= 0.14f))) {
            return false;
        }
        const bool alongX = (dx >= dz);
        const float length = alongX ? dx : dz;
        constexpr float kRailThickness = 0.045f;
        mesh.box(material, solid.x0, solid.y1 - kRailThickness, solid.z0,
                 solid.x1, solid.y1, solid.z1);
        const float midY = (solid.y0 + solid.y1) * 0.5f;
        mesh.box(material, solid.x0, midY - kRailThickness * 0.4f, solid.z0,
                 solid.x1, midY + kRailThickness * 0.4f, solid.z1);
        mesh.box(material, solid.x0, solid.y0, solid.z0,
                 solid.x1, solid.y0 + 0.07f, solid.z1);
        const int numPosts = std::clamp(static_cast<int>(std::round(length / 0.26f)), 2, 40);
        for (int i = 0; i <= numPosts; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(numPosts);
            if (alongX) {
                const float px = solid.x0 + t * (dx - kRailThickness);
                mesh.box(material, px, solid.y0, solid.z0, px + kRailThickness, solid.y1, solid.z1);
            } else {
                const float pz = solid.z0 + t * (dz - kRailThickness);
                mesh.box(material, solid.x0, solid.y0, pz, solid.x1, solid.y1, pz + kRailThickness);
            }
        }
        return true;
    }

    // Proud window/door casing trim (+2.8cm, no Z-fighting) and roof parapet with coping cap.
    static bool emitStructuralTrimAndParapet(Mesher& mesh, const BuildingStyle& style,
                                             const FunctionalBuildingRecipe& recipe,
                                             const BuildingGraphSolid& solid,
                                             int hull, int trim, int dark,
                                             uint32_t visualDetail) {
        if (!recipe.pgsExterior || solid.part != BuildingGraphPart::Trim || visualDetail >= 2) {
            return false;
        }
        if (solid.featureIndex >= recipe.features.size()) {
            const int parapetMat = style.roofStyle.parapetMaterial >= 0
                ? style.roofStyle.parapetMaterial : hull;
            const int copingMat = style.roofStyle.copingMaterial >= 0
                ? style.roofStyle.copingMaterial : trim;
            constexpr float kCapH = 0.08f;
            constexpr float kOverhang = 0.045f;
            const float bodyTop = std::max(solid.y0 + 0.05f, solid.y1 - kCapH);
            mesh.box(parapetMat, solid.x0, solid.y0, solid.z0, solid.x1, bodyTop, solid.z1);
            mesh.box(copingMat, solid.x0 - kOverhang, bodyTop, solid.z0 - kOverhang,
                     solid.x1 + kOverhang, solid.y1 + 0.02f, solid.z1 + kOverhang);
            return true;
        }

        const int casingMat = style.window.frame >= 0 ? style.window.frame : dark;
        constexpr float kEps = 0.005f;
        constexpr float kProtrusion = 0.028f;
        float x0 = solid.x0, x1 = solid.x1, z0 = solid.z0, z1 = solid.z1;
        if (z0 < kEps && z1 < 0.40f) {
            z0 -= kProtrusion;
            z1 += 0.012f;
        } else if (z1 > recipe.depth - kEps && z0 > recipe.depth - 0.40f) {
            z1 += kProtrusion;
            z0 -= 0.012f;
        } else if (x0 < kEps && x1 < 0.40f) {
            x0 -= kProtrusion;
            x1 += 0.012f;
        } else if (x1 > recipe.width - kEps && x0 > recipe.width - 0.40f) {
            x1 += kProtrusion;
            x0 -= 0.012f;
        }
        mesh.box(casingMat, x0, solid.y0, z0, x1, solid.y1, z1);
        return true;
    }
};

} // namespace aiverse::lib::systems::archon
