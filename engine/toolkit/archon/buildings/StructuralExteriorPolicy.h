#pragma once
// ARCHON exterior context and Structural Exterior Policies (Strategy / Policy pattern).
// Each structural system (Steel/RC Frame vs Load-Bearing Masonry) implements IStructuralExteriorPolicy.

#include "../../BuildingStructure.h"
#include "../../BuildingStructureGraph.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace aiverse::lib::systems::archon {

struct BuildingExteriorContext {
    buildingStyleDetail::Mesher& mesh;
    const BuildingStyle& style;
    const FunctionalBuildingRecipe& recipe;
    const BuildingStructureGraph& graph;
    std::vector<BuildingBox>& collisionBoxes;
    int hullMat = 0;
    int trimMat = 0;
    int frameMat = 0;
    int steelMat = 0;
    int signBoardMat = -1;
    uint32_t visualDetail = 0;

    float width() const noexcept { return recipe.width; }
    float depth() const noexcept { return recipe.depth; }
    float coreHeight() const noexcept { return functionalCoreHeight(recipe); }
    float storeyHeight() const noexcept {
        return (coreHeight() - 0.52f) / static_cast<float>(recipe.floors);
    }

    bool isChamfered() const {
        return std::any_of(recipe.cornerChamfers.begin(), recipe.cornerChamfers.end(),
                           [](float cut) { return cut > 0.f; });
    }

    bool isStrataDetail() const noexcept {
        return recipe.detailMode == 1 && visualDetail == 0;
    }

    float strataScale() const noexcept {
        if (!isStrataDetail() || recipe.targetTriangles == 0) return 1.0f;
        const float clamped = static_cast<float>(
            std::clamp(recipe.targetTriangles, 10000u, 2000000u));
        return std::clamp(std::sqrt(clamped / 90000.f), 0.48f, 3.0f);
    }

    bool hitsOpening(int side, float u0, float u1) const {
        for (const auto& socket : graph.sockets) {
            if (socket.kind == BuildingFeatureKind::Stairs ||
                socket.kind == BuildingFeatureKind::Elevator ||
                socket.kind == BuildingFeatureKind::SlidingRoof) {
                continue;
            }
            const int wallSide = (socket.side == BuildingFeatureSide::Front) ? 0
                               : (socket.side == BuildingFeatureSide::Right) ? 1
                               : (socket.side == BuildingFeatureSide::Back)  ? 2 : 3;
            if (wallSide != side) continue;
            const float center = (side == 0 || side == 2) ? socket.x : socket.z;
            if (u1 > center - socket.width * 0.5f - 0.12f &&
                u0 < center + socket.width * 0.5f + 0.12f) {
                return true;
            }
        }
        return false;
    }

    bool isOuterCellOccupied(int side, uint32_t floorIndex, float u) const {
        if (floorIndex >= recipe.floors) return false;
        const float cellW = recipe.width / static_cast<float>(std::max(1u, recipe.roomsX));
        const float cellD = recipe.depth / static_cast<float>(std::max(1u, recipe.roomsZ));
        const float limit = (side == 0 || side == 2) ? recipe.width : recipe.depth;
        const float clamped = std::clamp(u, 0.05f, limit - 0.05f);
        if (side == 0) {
            const int rx = std::clamp(static_cast<int>(clamped / cellW),
                                      0, static_cast<int>(recipe.roomsX) - 1);
            return functionalCell(recipe, rx, 0, floorIndex);
        }
        if (side == 2) {
            const int rx = std::clamp(static_cast<int>(clamped / cellW),
                                      0, static_cast<int>(recipe.roomsX) - 1);
            return functionalCell(recipe, rx, static_cast<int>(recipe.roomsZ) - 1, floorIndex);
        }
        if (side == 1) {
            const int rz = std::clamp(static_cast<int>(clamped / cellD),
                                      0, static_cast<int>(recipe.roomsZ) - 1);
            return functionalCell(recipe, static_cast<int>(recipe.roomsX) - 1, rz, floorIndex);
        }
        const int rz = std::clamp(static_cast<int>(clamped / cellD),
                                  0, static_cast<int>(recipe.roomsZ) - 1);
        return functionalCell(recipe, 0, rz, floorIndex);
    }

    void addBox(int material, float x0, float y0, float z0,
                float x1, float y1, float z1,
                bool collider = true, bool visible = true) {
        if (visible) {
            mesh.box(material, x0, y0, z0, x1, y1, z1);
        }
        if (collider && x1 > x0 && y1 > y0 && z1 > z0) {
            auto toFixed = [](float value) {
                return Real::fromRatio(static_cast<int64_t>(std::llround(double(value) * 1000.0)), 1000);
            };
            collisionBoxes.push_back({
                {toFixed(x0), toFixed(y0), toFixed(z0)},
                {toFixed(x1), toFixed(y1), toFixed(z1)},
            });
        }
    }
};

// Strategy interface for structural facade articulation (C# equivalent: interface IStructuralExteriorPolicy).
class IStructuralExteriorPolicy {
public:
    virtual ~IStructuralExteriorPolicy() = default;
    virtual void apply(BuildingExteriorContext& ctx) const = 0;
};

// Exposed perimeter columns, floor spandrel beams, and drip ledges for Steel / RC / Scrap frames.
class FrameExteriorPolicy final : public IStructuralExteriorPolicy {
public:
    void apply(BuildingExteriorContext& ctx) const override {
        using buildingStyleDetail::ArchWall;
        using buildingStyleDetail::addIBeamColumn;
        using buildingStyleDetail::pgsColumnGrid;

        const float width = ctx.width();
        const float depth = ctx.depth();
        const float coreH = ctx.coreHeight();
        const float storey = ctx.storeyHeight();
        const bool isSteel = (ctx.style.engineering.system == StructuralSystem::SteelFrame);
        const bool isStrata = ctx.isStrataDetail();

        for (int side = 0; side < 4; ++side) {
            const ArchWall wall{side, width, depth, 0.f};
            const float span = wall.span();
            const auto [bays, bayLen] = pgsColumnGrid(
                span, ctx.style.engineering.columnGridMin, ctx.style.engineering.columnGridMax);
            const float colW = std::clamp(ctx.style.engineering.columnBaseSize, 0.30f, 0.68f);
            const float colD = colW * 0.50f;

            for (int c = 0; c <= bays; ++c) {
                const float pu = (c == 0) ? colW * 0.4f
                               : (c == bays) ? (span - colW * 0.4f)
                               : (span * static_cast<float>(c) / static_cast<float>(bays));
                if (c > 0 && c < bays && ctx.hitsOpening(side, pu - colW * 0.5f, pu + colW * 0.5f)) {
                    continue;
                }
                for (uint32_t fl = 0; fl < ctx.recipe.floors; ++fl) {
                    if (!ctx.isOuterCellOccupied(side, fl, pu)) continue;
                    const float yBot = (fl == 0) ? 0.f : (0.24f + storey * static_cast<float>(fl) + 0.24f);
                    const float yTop = (fl + 1 == ctx.recipe.floors)
                        ? coreH
                        : (0.24f + storey * static_cast<float>(fl + 1) + 0.24f);
                    if (isSteel) {
                        addIBeamColumn(ctx.mesh, wall, ctx.frameMat, ctx.steelMat,
                                       pu, yBot, yTop, colW, colD, isStrata);
                    } else {
                        wall.box(ctx.mesh, ctx.frameMat,
                                 pu - colW * 0.5f, yBot, -0.02f,
                                 pu + colW * 0.5f, yTop, colD);
                    }
                }
            }

            const float beamH = std::clamp(
                bayLen / std::max(5.f, ctx.style.engineering.beamSpanRatio), 0.26f, 0.85f);
            const uint32_t numCells = (side == 0 || side == 2) ? ctx.recipe.roomsX : ctx.recipe.roomsZ;
            const float cellSpan = span / static_cast<float>(std::max(1u, numCells));
            for (uint32_t fl = 1; fl <= ctx.recipe.floors; ++fl) {
                const float floorY = (fl == ctx.recipe.floors)
                    ? coreH
                    : (0.24f + storey * static_cast<float>(fl) + 0.24f);
                const float bh = (fl == 1) ? beamH : 0.26f;
                for (uint32_t ci = 0; ci < numCells; ++ci) {
                    const float uMid = (static_cast<float>(ci) + 0.5f) * cellSpan;
                    if (!ctx.isOuterCellOccupied(side, fl - 1, uMid)) continue;
                    const float u0 = static_cast<float>(ci) * cellSpan - (ci == 0 ? colD * 0.4f : 0.f);
                    const float u1 = static_cast<float>(ci + 1) * cellSpan +
                                     (ci + 1 == numCells ? colD * 0.4f : 0.f);
                    wall.box(ctx.mesh, ctx.frameMat, u0, std::max(0.1f, floorY - bh), -0.02f,
                             u1, floorY, colD * 1.12f);
                    wall.box(ctx.mesh, ctx.steelMat, u0, floorY - 0.05f, colD * 1.10f,
                             u1, floorY + 0.02f, colD * 1.18f);
                }
            }
        }
    }
};

// Load-bearing brick/stone masonry: water-table plinth, roofline stone cornice, and corner quoins.
class MasonryExteriorPolicy final : public IStructuralExteriorPolicy {
public:
    void apply(BuildingExteriorContext& ctx) const override {
        using buildingStyleDetail::ArchWall;

        const float width = ctx.width();
        const float depth = ctx.depth();
        const float coreH = ctx.coreHeight();
        const float storey = ctx.storeyHeight();
        const int stoneMat = ctx.style.foundation.material >= 0
            ? ctx.style.foundation.material
            : (ctx.style.facade.quoinMaterial >= 0 ? ctx.style.facade.quoinMaterial : ctx.hullMat);
        const int corniceMat = ctx.style.foundation.capMaterial >= 0
            ? ctx.style.foundation.capMaterial : stoneMat;

        for (int side = 0; side < 4; ++side) {
            const ArchWall wall{side, width, depth, 0.f};
            const float span = wall.span();
            const uint32_t numCells = (side == 0 || side == 2) ? ctx.recipe.roomsX : ctx.recipe.roomsZ;
            const float cellSpan = span / static_cast<float>(std::max(1u, numCells));
            for (uint32_t ci = 0; ci < numCells; ++ci) {
                const float uMid = (static_cast<float>(ci) + 0.5f) * cellSpan;
                const float u0 = static_cast<float>(ci) * cellSpan;
                const float u1 = static_cast<float>(ci + 1) * cellSpan;
                if (ctx.isOuterCellOccupied(side, 0, uMid) && !ctx.hitsOpening(side, u0 + 0.1f, u1 - 0.1f)) {
                    wall.box(ctx.mesh, stoneMat, u0, 0.f, -0.01f, u1, 0.44f, 0.06f);
                }
                if (ctx.isOuterCellOccupied(side, ctx.recipe.floors - 1, uMid)) {
                    wall.box(ctx.mesh, corniceMat, u0 - 0.04f, std::max(0.5f, coreH - 0.22f),
                             -0.01f, u1 + 0.04f, coreH, 0.10f);
                }
            }
            if (ctx.style.facade.quoins) {
                constexpr float kQuoinH = 0.40f;
                int row = 0;
                for (float y = 0.44f; y + kQuoinH < coreH - 0.24f; y += kQuoinH + 0.03f, ++row) {
                    const float quoinW = (row % 2 == 0) ? 0.52f : 0.34f;
                    const uint32_t fl = std::min(
                        ctx.recipe.floors - 1,
                        static_cast<uint32_t>(y / std::max(1.f, storey)));
                    if (ctx.isOuterCellOccupied(side, fl, 0.2f)) {
                        wall.box(ctx.mesh, stoneMat, 0.f, y, -0.01f, quoinW, y + kQuoinH, 0.055f);
                    }
                    if (ctx.isOuterCellOccupied(side, fl, span - 0.2f)) {
                        wall.box(ctx.mesh, stoneMat, span - quoinW, y, -0.01f, span, y + kQuoinH, 0.055f);
                    }
                }
            }
        }
    }
};

// No-op policy for chamfered footprints or non-framed structural systems.
class NullExteriorPolicy final : public IStructuralExteriorPolicy {
public:
    void apply(BuildingExteriorContext&) const override {}
};

class StructuralExteriorPolicyFactory final {
public:
    static std::unique_ptr<IStructuralExteriorPolicy> create(StructuralSystem system,
                                                             bool isChamfered) {
        if (isChamfered) {
            return std::make_unique<NullExteriorPolicy>();
        }
        if (system == StructuralSystem::SteelFrame ||
            system == StructuralSystem::RcFrame ||
            system == StructuralSystem::ScrapFrame) {
            return std::make_unique<FrameExteriorPolicy>();
        }
        if (system == StructuralSystem::Masonry || system == StructuralSystem::None) {
            return std::make_unique<MasonryExteriorPolicy>();
        }
        return std::make_unique<NullExteriorPolicy>();
    }
};

} // namespace aiverse::lib::systems::archon
