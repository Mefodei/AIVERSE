#pragma once
// ARCHON functional building generator facade.
// Builds an apertured structural shell + enterable interior + collision graph from a
// FunctionalBuildingRecipe and BuildingStyle, delegating dressing stages to the modular
// ARCHON Pipeline & Policy classes under engine/toolkit/archon/buildings/.
// CPU-only; callable by both native Studio and shipping game code.

#include "BuildingInteriorGrammar.h"
#include "BuildingStructure.h"
#include "BuildingStructureGraph.h"
#include "archon/buildings/BuildingExteriorPipeline.h"
#include "archon/buildings/BuildingSolidDresser.h"
#include "archon/buildings/FunctionalRecipeReader.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::lib::systems {

struct BuildingFeatureAnchor {
    BuildingFeatureKind kind = BuildingFeatureKind::PersonnelDoor;
    BuildingFeatureSide side = BuildingFeatureSide::Front;
    uint32_t index = 0;
    uint32_t featureIndex = 0;
    std::string socketId;
    Vec3 outside{}; // ground access point / roof hatch centre
    float width = 0, height = 0, depth = 0, open = 0;
};

struct FunctionalBuildingResult {
    StyledStructure building;
    BuildingStructureGraph graph;
    std::vector<BuildingFeatureAnchor> anchors;
    std::string error;
    explicit operator bool() const noexcept {
        return error.empty() && !building.mesh.vertices.empty();
    }
};

// Portable JSON recipe reader facade (delegates to archon::FunctionalRecipeReader).
inline FunctionalBuildingRecipe readFunctionalBuildingRecipe(
    const Json& json, const std::string& path = "building.features") {
    return archon::FunctionalRecipeReader::read(json, path);
}

inline bool dressFunctionalWall(buildingStyleDetail::Mesher& mesh, const BuildingStyle& style,
                                const BuildingGraphSolid& solid, float W, float D,
                                uint64_t seed, int hull, int trim) {
    return archon::BuildingSolidDresser::dressWallRelief(mesh, style, solid, W, D, seed, hull, trim);
}

inline bool dressFunctionalRoofCell(buildingStyleDetail::Mesher& mesh,
                                    const FunctionalBuildingRecipe& recipe,
                                    const BuildingGraphSolid& solid, int material) {
    return archon::BuildingSolidDresser::dressRoofCell(mesh, recipe, solid, material);
}

inline FunctionalBuildingResult generateFunctionalBuilding(
    const BuildingStyle& style, const FunctionalBuildingRecipe& recipe,
    Vec3 origin = {}, uint32_t yaw = 0,
    bool includeInitialLiftPlatform = true,
    bool includeDynamicPanels = true, uint32_t visualDetail = 0) {
    using namespace buildingStyleDetail;
    using archon::BuildingExteriorContext;
    using archon::BuildingExteriorPipeline;
    using archon::BuildingSolidDresser;

    FunctionalBuildingResult result;
    const auto reject = [&](const std::string& why) {
        result.error = why;
        result.building.fitError = why;
        return result;
    };
    if (yaw > 3) return reject("Invalid building yaw (expected 0..3)");
    if (visualDetail > 3) return reject("Invalid building visual detail level");

    auto graph = buildFunctionalStructureGraph(recipe);
    if (!graph) return reject(graph.error);

    const float W = recipe.width;
    const float H = recipe.height;
    const float D = recipe.depth;
    const auto& sm = style.structure;
    const int baseHull = sm.hull >= 0 ? sm.hull : style.shell;
    const int hull = (recipe.pgsExterior && style.facade.groundMaterial >= 0 &&
                      style.engineering.system != StructuralSystem::RcFrame &&
                      style.engineering.system != StructuralSystem::SteelFrame)
        ? style.facade.groundMaterial : baseHull;
    const int trim = sm.plate >= 0 ? sm.plate : hull;
    const int dark = sm.dark >= 0 ? sm.dark : hull;
    const int ground = sm.pad >= 0 ? sm.pad : style.interior;
    if (hull < 0 || ground < 0 || dark < 0) {
        return reject("Style requires hull and floor materials");
    }

    Random rng(recipe.seed, 0x6275696c64ULL);
    result.building.mesh.materials = style.materials;
    if (!style.palettes.empty()) {
        const auto& palette = style.palettes[rng.below(static_cast<uint32_t>(style.palettes.size()))];
        for (const auto& [matIdx, color] : palette) {
            if (matIdx < 0 || static_cast<size_t>(matIdx) >= result.building.mesh.materials.size()) {
                continue;
            }
            auto& mat = result.building.mesh.materials[static_cast<size_t>(matIdx)];
            if (mat.emissive[0] + mat.emissive[1] + mat.emissive[2] > 0) mat.emissive = color;
            else mat.color = color;
        }
    }

    Mesher mesh(result.building.mesh.materials.size());
    const int signBoardMat = !recipe.facadeSign.empty()
        ? buildingSignage::appendMaterial(result.building.mesh.materials, mesh,
                                          recipe.facadeSign,
                                          static_cast<uint32_t>(recipe.seed ^ 0x5194u))
        : -1;
    const int steelMat = style.engineering.secondaryMaterial >= 0
        ? style.engineering.secondaryMaterial : dark;
    const int frameMat = style.engineering.frameMaterial >= 0
        ? style.engineering.frameMaterial : trim;

    BuildingExteriorContext exteriorCtx{
        mesh, style, recipe, graph, result.building.boxes,
        hull, trim, frameMat, steelMat, signBoardMat, visualDetail
    };

    auto recordRoom = [&](const std::string& id, size_t first) {
        if (mesh.v.size() > first) {
            result.building.roomVisualRanges.push_back(
                {id, static_cast<uint32_t>(first), static_cast<uint32_t>(mesh.v.size() - first)});
        }
    };
    auto toFixed = [](float value) {
        return Real::fromRatio(static_cast<int64_t>(std::llround(double(value) * 1000.0)), 1000);
    };

    // 1. Emit graph solids (visual mesh + exact physics AABB colliders).
    for (const auto& solid : graph.solids) {
        if (!includeInitialLiftPlatform && solid.part == BuildingGraphPart::ElevatorPlatform) {
            continue;
        }
        if (!includeDynamicPanels &&
            (solid.part == BuildingGraphPart::DoorLeaf ||
             solid.part == BuildingGraphPart::RoofPanel)) {
            continue;
        }
        const int material = BuildingSolidDresser::resolveMaterial(
            style, recipe, solid, hull, trim, dark, ground);

        if (solid.furnitureIndex < graph.furniture.size()) {
            const auto& item = graph.furniture[solid.furnitureIndex];
            const int finish = style.interior >= 0 ? style.interior : hull;
            const int detail = style.panels.accent >= 0 ? style.panels.accent : trim;
            const float x = solid.x0, y = solid.y0, z = solid.z0;
            const float X = solid.x1, Y = solid.y1, Z = solid.z1;
            const size_t first = mesh.v.size();
            if (visualDetail == 0) {
                buildingInteriorDetail::Form form{mesh, x, y, z, X - x, Y - y, Z - z};
                buildingInteriorDetail::furniture(form, style, item.kind, finish, detail, dark);
            } else if (visualDetail < 3) {
                mesh.box(finish, x, y, z, X, Y, Z);
            }
            recordRoom(item.roomId, first);
            exteriorCtx.addBox(material, x, y, z, X, Y, Z, true, false);
            continue;
        }

        const bool renderedRailing =
            (solid.part == BuildingGraphPart::StairRailing && visualDetail < 2) &&
            BuildingSolidDresser::emitOpenworkStairRailing(mesh, material, solid);
        const bool renderedTrim = BuildingSolidDresser::emitStructuralTrimAndParapet(
            mesh, style, recipe, solid, hull, trim, dark, visualDetail);
        const bool dressed = renderedRailing || renderedTrim || solid.collisionOnly ||
            (!recipe.pgsExterior && visualDetail < 2 && !solid.damageCut &&
             BuildingSolidDresser::dressWallRelief(mesh, style, solid, W, D, recipe.seed, hull, trim)) ||
            BuildingSolidDresser::dressRoofCell(mesh, recipe, solid, style.roof >= 0 ? style.roof : material);
        exteriorCtx.addBox(material, solid.x0, solid.y0, solid.z0,
                           solid.x1, solid.y1, solid.z1, true, !dressed);
    }

    // 2. Run ordered ARCHON exterior & circulation dressing pipeline.
    if (visualDetail < 3) {
        BuildingExteriorPipeline::createDefault().run(exteriorCtx);
    }

    // 3. Emit chamfered visual prisms, interior lights, decor, and socket anchors.
    for (const auto& prism : graph.visualPrisms) {
        std::vector<P3> lower, upper;
        for (const auto& p : prism.polygon) {
            lower.push_back({p[0], prism.y0, p[1]});
            upper.push_back({p[0], prism.y1, p[1]});
        }
        const int material = (prism.part == BuildingGraphPart::Floor)
            ? ground
            : (prism.part == BuildingGraphPart::Roof ? (style.roof >= 0 ? style.roof : trim) : hull);
        mesh.prism(material, lower, upper);
    }

    for (const auto& light : graph.interiorLights) {
        const size_t first = mesh.v.size();
        const int glow = sm.glow >= 0 ? sm.glow : trim;
        if (visualDetail == 0) {
            buildingInteriorDetail::Form form{
                mesh, light.x - 0.22f, light.ceiling - 0.16f, light.z - 0.22f, 0.44f, 0.16f, 0.44f};
            buildingInteriorDetail::fixture(form, style, trim, glow);
        } else if (visualDetail < 3) {
            mesh.box(glow, light.x - 0.22f, light.ceiling - 0.12f, light.z - 0.22f,
                     light.x + 0.22f, light.ceiling, light.z + 0.22f);
        }
        recordRoom(light.roomId, first);
        const auto pos = buildingDetail::turn(
            Vec3{toFixed(light.x), toFixed(light.y), toFixed(light.z)},
            yaw, toFixed(W), toFixed(D)) + origin;
        result.building.lights.push_back({
            light.id,
            {static_cast<float>(pos.x.toDouble()),
             static_cast<float>(pos.y.toDouble()),
             static_cast<float>(pos.z.toDouble())},
            {light.color[0] * style.interiorGrammar.lightTint[0],
             light.color[1] * style.interiorGrammar.lightTint[1],
             light.color[2] * style.interiorGrammar.lightTint[2]},
            light.intensity * style.interiorGrammar.lightGain,
            light.range,
        });
    }

    if (visualDetail == 0) {
        for (const auto& item : graph.interiorDecor) {
            const size_t first = mesh.v.size();
            buildingInteriorDetail::Form form{
                mesh, item.x0, item.y0, item.z0,
                item.x1 - item.x0, item.y1 - item.y0, item.z1 - item.z0};
            buildingInteriorDetail::decor(form, style, trim,
                                          style.panels.accent >= 0 ? style.panels.accent : trim);
            recordRoom(item.roomId, first);
        }
    }

    for (const auto& socket : graph.sockets) {
        BuildingFeatureAnchor anchor;
        anchor.kind = socket.kind;
        anchor.side = socket.side;
        anchor.index = socket.repeatIndex;
        anchor.featureIndex = socket.featureIndex;
        anchor.socketId = socket.id;
        anchor.width = socket.width;
        anchor.height = socket.height;
        anchor.depth = socket.depth;
        anchor.open = socket.open;
        anchor.outside = {toFixed(socket.x), toFixed(socket.y), toFixed(socket.z)};
        result.anchors.push_back(anchor);
        if (socket.floor == 0 &&
            anchor.kind != BuildingFeatureKind::SlidingRoof &&
            anchor.kind != BuildingFeatureKind::Window &&
            anchor.kind != BuildingFeatureKind::Stairs &&
            anchor.kind != BuildingFeatureKind::Elevator &&
            anchor.kind != BuildingFeatureKind::FireEscape &&
            anchor.kind != BuildingFeatureKind::Ladder) {
            result.building.gates.push_back(anchor.outside);
        }
    }
    result.graph = std::move(graph);

    // 4. Apply world yaw rotation and origin offset to vertices, boxes, gates, and anchors.
    const auto ox = static_cast<float>(origin.x.toDouble());
    const auto oy = static_cast<float>(origin.y.toDouble());
    const auto oz = static_cast<float>(origin.z.toDouble());
    bool firstVert = true;
    for (auto& v : mesh.v) {
        const float x = v.pos[0], z = v.pos[2], nx = v.nrm[0], nz = v.nrm[2];
        switch (yaw) {
            case 1: v.pos[0] = D - z; v.pos[2] = x;     v.nrm[0] = -nz; v.nrm[2] = nx;  break;
            case 2: v.pos[0] = W - x; v.pos[2] = D - z; v.nrm[0] = -nx; v.nrm[2] = -nz; break;
            case 3: v.pos[0] = z;     v.pos[2] = W - x; v.nrm[0] = nz;  v.nrm[2] = -nx; break;
            default: break;
        }
        v.pos[0] += ox;
        v.pos[1] += oy;
        v.pos[2] += oz;
        for (int k = 0; k < 3; ++k) {
            if (firstVert || v.pos[k] < result.building.mesh.boundsMin[k]) {
                result.building.mesh.boundsMin[k] = v.pos[k];
            }
            if (firstVert || v.pos[k] > result.building.mesh.boundsMax[k]) {
                result.building.mesh.boundsMax[k] = v.pos[k];
            }
        }
        firstVert = false;
    }

    for (auto& box : result.building.boxes) {
        auto a = buildingDetail::turn(box.min, yaw, toFixed(W), toFixed(D)) + origin;
        auto c = buildingDetail::turn(box.max, yaw, toFixed(W), toFixed(D)) + origin;
        box = {{fxMin(a.x, c.x), fxMin(a.y, c.y), fxMin(a.z, c.z)},
               {fxMax(a.x, c.x), fxMax(a.y, c.y), fxMax(a.z, c.z)}};
    }
    for (auto& gate : result.building.gates) {
        gate = buildingDetail::turn(gate, yaw, toFixed(W), toFixed(D)) + origin;
    }
    for (auto& anchor : result.anchors) {
        anchor.outside = buildingDetail::turn(anchor.outside, yaw, toFixed(W), toFixed(D)) + origin;
    }

    result.building.mesh.vertices = std::move(mesh.v);
    for (size_t i = 0; i < mesh.perMaterial.size(); ++i) {
        if (!mesh.perMaterial[i].empty()) {
            result.building.mesh.parts.push_back({static_cast<int>(i), std::move(mesh.perMaterial[i])});
        }
    }
    result.building.constructionSize = {W, H, D};
    return result;
}

inline void generateFunctionalBuildingVisualLods(
    const BuildingStyle& style, const FunctionalBuildingRecipe& recipe,
    FunctionalBuildingResult& base, Vec3 origin = {}, uint32_t yaw = 0,
    bool includeInitialLiftPlatform = true, bool includeDynamicPanels = true) {
    if (!base) return;
    base.building.visualLods.clear();
    size_t previous = base.building.mesh.triangles();
    size_t vertices = base.building.mesh.vertices.size();
    size_t triangles = previous;
    constexpr std::array<float, 3> kThresholds{220.f, 100.f, 45.f};
    for (uint32_t level = 1; level <= 3; ++level) {
        auto candidate = generateFunctionalBuilding(
            style, recipe, origin, yaw, includeInitialLiftPlatform, includeDynamicPanels, level);
        if (!candidate || candidate.building.boxes != base.building.boxes ||
            candidate.building.mesh.materials != base.building.mesh.materials ||
            candidate.anchors.size() != base.anchors.size()) {
            continue;
        }
        auto& mesh = candidate.building.mesh;
        if (mesh.triangles() >= previous ||
            vertices + mesh.vertices.size() > 400000u ||
            triangles + mesh.triangles() > 450000u) {
            continue;
        }
        previous = mesh.triangles();
        vertices += mesh.vertices.size();
        triangles += previous;
        base.building.visualLods.push_back({level, kThresholds[level - 1], std::move(mesh)});
    }
}

} // namespace aiverse::lib::systems
