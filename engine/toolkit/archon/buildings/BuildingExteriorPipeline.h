#pragma once
// ARCHON exterior & circulation dressing Pipeline (Chain of Responsibility / Pipeline pattern).
// Each pass has one focused engineering job and runs in order over BuildingExteriorContext.

#include "StructuralExteriorPolicy.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace aiverse::lib::systems::archon {

// Pipeline stage interface (C# equivalent: interface IBuildingExteriorPass).
class IBuildingExteriorPass {
public:
    virtual ~IBuildingExteriorPass() = default;
    virtual void execute(BuildingExteriorContext& ctx) const = 0;
};

// Pass 1: Dress interior Blondel staircases with sloped waist slabs, support columns, and handrails.
class InteriorStairsPass final : public IBuildingExteriorPass {
public:
    void execute(BuildingExteriorContext& ctx) const override {
        for (const auto& stair : ctx.graph.stairs) {
            const int railMat = (stair.material == BuildingStairMaterial::Timber &&
                                 ctx.style.facade.timberMaterial >= 0)
                ? ctx.style.facade.timberMaterial : ctx.steelMat;
            const int slabMat = resolveStairSlabMaterial(ctx, stair.material);

            if (stair.kind == BuildingStairKind::Spiral && stair.radius >= 0.5f) {
                buildSpiralStair(ctx, stair);
            } else if (stair.wellX1 > stair.wellX0 + 0.5f &&
                       stair.wellZ1 > stair.wellZ0 + 0.5f &&
                       ctx.visualDetail < 2) {
                if (stair.kind == BuildingStairKind::Switchback) {
                    buildSwitchbackStair(ctx, stair, slabMat, railMat);
                } else if (stair.kind == BuildingStairKind::PublicU) {
                    buildPublicUStair(ctx, stair, slabMat, railMat);
                } else if (stair.kind == BuildingStairKind::Straight &&
                           (stair.wellZ1 - stair.wellZ0) > 1.0f) {
                    buildStraightStair(ctx, stair, slabMat, railMat);
                }
            }
        }
    }

private:
    using Mesher = buildingStyleDetail::Mesher;
    using P3 = buildingStyleDetail::P3;

    static int resolveStairSlabMaterial(const BuildingExteriorContext& ctx,
                                        BuildingStairMaterial mat) {
        if (mat == BuildingStairMaterial::Concrete && ctx.style.structure.pad >= 0) {
            return ctx.style.structure.pad;
        }
        if (mat == BuildingStairMaterial::Timber && ctx.style.facade.timberMaterial >= 0) {
            return ctx.style.facade.timberMaterial;
        }
        if (mat == BuildingStairMaterial::Stone && ctx.style.facade.groundMaterial >= 0) {
            return ctx.style.facade.groundMaterial;
        }
        return (mat == BuildingStairMaterial::Steel) ? ctx.steelMat : ctx.hullMat;
    }

    static void addSlopedHandrail(Mesher& mesh, int railMat, P3 a, P3 b) {
        constexpr float kRailHeight = 0.96f;
        buildingStyleDetail::addBeam3D(
            mesh, railMat, {a[0], a[1] + kRailHeight, a[2]},
            {b[0], b[1] + kRailHeight, b[2]}, {0, 1, 0}, 0.055f, 0.055f, 0.01f);
        buildingStyleDetail::addBeam3D(
            mesh, railMat, {a[0], a[1] + kRailHeight * 0.52f, a[2]},
            {b[0], b[1] + kRailHeight * 0.52f, b[2]}, {0, 1, 0}, 0.032f, 0.032f, 0.01f);
        const float dist = std::hypot(b[0] - a[0], b[2] - a[2]);
        const int numPosts = std::clamp(static_cast<int>(std::round(dist / 0.35f)), 2, 18);
        for (int i = 0; i <= numPosts; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(numPosts);
            const float px = a[0] + (b[0] - a[0]) * t;
            const float py = a[1] + (b[1] - a[1]) * t;
            const float pz = a[2] + (b[2] - a[2]) * t;
            const float halfW = (i == 0 || i == numPosts) ? 0.038f : 0.020f;
            mesh.box(railMat, px - halfW, py, pz - halfW, px + halfW, py + kRailHeight, pz + halfW);
        }
    }

    static void addSlopedWaistSlab(Mesher& mesh, int slabMat, float x0, float x1,
                                   float zA, float yA, float zB, float yB, float thick = 0.22f) {
        if (slabMat < 0 || x1 - x0 < 0.05f || std::abs(zB - zA) < 0.10f) return;
        const std::vector<P3> leftFace{{x0, yA - thick, zA}, {x0, yA + 0.02f, zA},
                                       {x0, yB + 0.02f, zB}, {x0, yB - thick, zB}};
        const std::vector<P3> rightFace{{x1, yA - thick, zA}, {x1, yA + 0.02f, zA},
                                        {x1, yB + 0.02f, zB}, {x1, yB - thick, zB}};
        mesh.prism(slabMat, leftFace, rightFace);
    }

    static void buildSpiralStair(BuildingExteriorContext& ctx, const BuildingStairMetrics& stair) {
        const float colRadius = std::clamp(stair.radius * 0.18f, 0.14f, 0.32f);
        const int colMat = (stair.material == BuildingStairMaterial::Timber &&
                            ctx.style.facade.timberMaterial >= 0)
            ? ctx.style.facade.timberMaterial
            : (stair.material == BuildingStairMaterial::Stone &&
               ctx.style.facade.groundMaterial >= 0)
            ? ctx.style.facade.groundMaterial
            : ctx.steelMat;
        ctx.mesh.cylinder(colMat, {stair.centerX, stair.bottomY, stair.centerZ}, 1,
                          colRadius, stair.topY - stair.bottomY + 0.95f,
                          ctx.visualDetail == 0 ? 14 : 8);
        const float walkRadius = std::max(0.55f, stair.radius * 0.67f);
        const float dTheta = std::clamp(stair.tread / walkRadius, 0.16f, 0.38f);
        const float railRadius = stair.radius - 0.05f;
        for (int j = 0; j + 1 < stair.totalSteps; ++j) {
            const float a0 = static_cast<float>(j) * dTheta;
            const float a1 = static_cast<float>(j + 1) * dTheta;
            const P3 p0{stair.centerX + std::cos(a0) * railRadius,
                        stair.bottomY + stair.riser * static_cast<float>(j + 1) + 0.95f,
                        stair.centerZ + std::sin(a0) * railRadius};
            const P3 p1{stair.centerX + std::cos(a1) * railRadius,
                        stair.bottomY + stair.riser * static_cast<float>(j + 2) + 0.95f,
                        stair.centerZ + std::sin(a1) * railRadius};
            buildingStyleDetail::addBeam3D(ctx.mesh, ctx.steelMat, p0, p1,
                                           {0, 1, 0}, 0.055f, 0.055f, 0.01f);
        }
    }

    static void buildSwitchbackStair(BuildingExteriorContext& ctx,
                                     const BuildingStairMetrics& stair,
                                     int slabMat, int railMat) {
        const float wellW = stair.wellX1 - stair.wellX0;
        const float midY = (stair.bottomY + stair.topY) * 0.5f;
        const float zLanding = stair.wellZ1 - stair.landingDepth;
        const float zFlightEnd = std::clamp(
            stair.wellZ0 + static_cast<float>(std::max(1, stair.totalSteps / 2)) * stair.tread,
            stair.wellZ0 + 0.8f, zLanding);
        const float lane = (wellW - 0.18f) * 0.5f;

        addSlopedWaistSlab(ctx.mesh, slabMat, stair.wellX0, stair.wellX0 + lane,
                           stair.wellZ0, stair.bottomY, zFlightEnd, midY, 0.22f);
        addSlopedWaistSlab(ctx.mesh, slabMat, stair.wellX1 - lane, stair.wellX1,
                           zFlightEnd, midY, stair.wellZ0, stair.topY, 0.22f);
        ctx.mesh.box(slabMat, stair.wellX0 + 0.02f, stair.bottomY, zLanding,
                     stair.wellX0 + 0.18f, midY - 0.12f, zLanding + 0.16f);
        ctx.mesh.box(slabMat, stair.wellX1 - 0.18f, stair.bottomY, zLanding,
                     stair.wellX1 - 0.02f, midY - 0.12f, zLanding + 0.16f);
        ctx.mesh.box(slabMat, stair.wellX0 + 0.02f, midY - 0.28f, zLanding,
                     stair.wellX1 - 0.02f, midY - 0.12f, zLanding + 0.16f);

        addSlopedHandrail(ctx.mesh, railMat,
                          {stair.wellX0 + lane - 0.03f, stair.bottomY, stair.wellZ0},
                          {stair.wellX0 + lane - 0.03f, midY, zFlightEnd});
        addSlopedHandrail(ctx.mesh, railMat,
                          {stair.wellX1 - lane + 0.03f, midY, zFlightEnd},
                          {stair.wellX1 - lane + 0.03f, stair.topY, stair.wellZ0});
        addSlopedHandrail(ctx.mesh, railMat,
                          {stair.wellX0 + 0.04f, stair.bottomY, stair.wellZ0},
                          {stair.wellX0 + 0.04f, midY, zFlightEnd});
        addSlopedHandrail(ctx.mesh, railMat,
                          {stair.wellX1 - 0.04f, midY, zFlightEnd},
                          {stair.wellX1 - 0.04f, stair.topY, stair.wellZ0});
        buildingStyleDetail::addBeam3D(
            ctx.mesh, railMat,
            {stair.wellX0 + lane - 0.03f, midY + 0.96f, zFlightEnd},
            {stair.wellX1 - lane + 0.03f, midY + 0.96f, zFlightEnd},
            {0, 1, 0}, 0.055f, 0.055f, 0.01f);
    }

    static void buildPublicUStair(BuildingExteriorContext& ctx,
                                  const BuildingStairMetrics& stair,
                                  int slabMat, int railMat) {
        const float wellW = stair.wellX1 - stair.wellX0;
        const float midY = (stair.bottomY + stair.topY) * 0.5f;
        const float zLanding = stair.wellZ1 - stair.landingDepth;
        const float centerW = std::clamp(wellW * 0.38f, 1.5f, 2.8f);
        const float sideW = std::max(1.05f, (wellW - centerW - 0.36f) * 0.5f);

        addSlopedWaistSlab(ctx.mesh, slabMat, stair.centerX - centerW * 0.5f,
                           stair.centerX + centerW * 0.5f, stair.wellZ0, stair.bottomY,
                           zLanding, midY, 0.24f);
        addSlopedWaistSlab(ctx.mesh, slabMat, stair.wellX0, stair.wellX0 + sideW,
                           zLanding, midY, stair.wellZ0, stair.topY, 0.22f);
        addSlopedWaistSlab(ctx.mesh, slabMat, stair.wellX1 - sideW, stair.wellX1,
                           zLanding, midY, stair.wellZ0, stair.topY, 0.22f);

        ctx.mesh.box(slabMat, stair.wellX0 + 0.04f, stair.bottomY, zLanding,
                     stair.wellX0 + 0.24f, midY - 0.16f, zLanding + 0.20f);
        ctx.mesh.box(slabMat, stair.wellX1 - 0.24f, stair.bottomY, zLanding,
                     stair.wellX1 - 0.04f, midY - 0.16f, zLanding + 0.20f);
        ctx.mesh.box(slabMat, stair.wellX0 + 0.04f, midY - 0.32f, zLanding,
                     stair.wellX1 - 0.04f, midY - 0.16f, zLanding + 0.20f);

        addSlopedHandrail(ctx.mesh, railMat,
                          {stair.centerX - centerW * 0.5f + 0.04f, stair.bottomY, stair.wellZ0},
                          {stair.centerX - centerW * 0.5f + 0.04f, midY, zLanding});
        addSlopedHandrail(ctx.mesh, railMat,
                          {stair.centerX + centerW * 0.5f - 0.04f, stair.bottomY, stair.wellZ0},
                          {stair.centerX + centerW * 0.5f - 0.04f, midY, zLanding});
        addSlopedHandrail(ctx.mesh, railMat,
                          {stair.wellX0 + sideW - 0.04f, midY, zLanding},
                          {stair.wellX0 + sideW - 0.04f, stair.topY, stair.wellZ0});
        addSlopedHandrail(ctx.mesh, railMat,
                          {stair.wellX1 - sideW + 0.04f, midY, zLanding},
                          {stair.wellX1 - sideW + 0.04f, stair.topY, stair.wellZ0});
    }

    static void buildStraightStair(BuildingExteriorContext& ctx,
                                   const BuildingStairMetrics& stair,
                                   int slabMat, int railMat) {
        addSlopedWaistSlab(ctx.mesh, slabMat, stair.wellX0, stair.wellX1,
                           stair.wellZ0, stair.bottomY, stair.wellZ1, stair.topY, 0.22f);
        addSlopedHandrail(ctx.mesh, railMat,
                          {stair.wellX0 + 0.04f, stair.bottomY, stair.wellZ0},
                          {stair.wellX0 + 0.04f, stair.topY, stair.wellZ1});
        addSlopedHandrail(ctx.mesh, railMat,
                          {stair.wellX1 - 0.04f, stair.bottomY, stair.wellZ0},
                          {stair.wellX1 - 0.04f, stair.topY, stair.wellZ1});
    }
};

// Pass 2: Mount civic facade signage flush onto the frontmost top-floor parapet or frieze.
class FacadeSignagePass final : public IBuildingExteriorPass {
public:
    void execute(BuildingExteriorContext& ctx) const override {
        if (ctx.signBoardMat < 0 || ctx.visualDetail >= 2) return;
        const float width = ctx.width();
        const float depth = ctx.depth();
        const float coreH = ctx.coreHeight();
        const uint32_t topFloor = ctx.recipe.floors > 0 ? (ctx.recipe.floors - 1) : 0;
        const float cellW = width / static_cast<float>(std::max(1u, ctx.recipe.roomsX));
        const float cellD = depth / static_cast<float>(std::max(1u, ctx.recipe.roomsZ));

        float signZ = 0.f;
        float spanX0 = 0.f;
        float spanX1 = width;
        if (!ctx.recipe.floorFootprints.empty()) {
            uint32_t frontRow = ctx.recipe.roomsZ;
            for (uint32_t rz = 0; rz < ctx.recipe.roomsZ && frontRow == ctx.recipe.roomsZ; ++rz) {
                for (uint32_t rx = 0; rx < ctx.recipe.roomsX; ++rx) {
                    if (functionalCell(ctx.recipe, static_cast<int>(rx), static_cast<int>(rz), topFloor)) {
                        frontRow = rz;
                        break;
                    }
                }
            }
            if (frontRow < ctx.recipe.roomsZ) {
                signZ = static_cast<float>(frontRow) * cellD;
                float minX = width;
                float maxX = 0.f;
                for (uint32_t rx = 0; rx < ctx.recipe.roomsX; ++rx) {
                    if (functionalCell(ctx.recipe, static_cast<int>(rx), static_cast<int>(frontRow), topFloor)) {
                        minX = std::min(minX, static_cast<float>(rx) * cellW);
                        maxX = std::max(maxX, static_cast<float>(rx + 1) * cellW);
                    }
                }
                if (maxX > minX + 1.f) {
                    spanX0 = minX;
                    spanX1 = maxX;
                }
            }
        }

        const float availW = std::max(2.5f, spanX1 - spanX0);
        const float signW = std::clamp(availW * 0.42f, 3.0f, std::min(9.5f, availW - 0.6f));
        const float centerX = (spanX0 + spanX1) * 0.5f;
        const bool onParapet = (ctx.recipe.roofProfile == FunctionalRoofProfile::Flat &&
                                ctx.recipe.roofParapet);
        const float signH = onParapet
            ? std::clamp(signW * 0.18f, 0.62f, 0.86f)
            : std::clamp(signW * 0.22f, 0.75f, 1.45f);
        const float signY = onParapet ? (coreH + 0.12f) : std::max(2.75f, coreH - signH - 0.20f);
        buildingSignage::addFacadePanel(ctx.mesh, ctx.signBoardMat, ctx.steelMat,
                                        centerX, signY, signZ, signW, signH);
    }
};

// Pass 3: Dress exterior fire escapes (stringers, guardrails, diagonal brackets) and ladders.
class ExteriorAccessPass final : public IBuildingExteriorPass {
public:
    void execute(BuildingExteriorContext& ctx) const override {
        using P3 = buildingStyleDetail::P3;
        const float width = ctx.width();
        const float depth = ctx.depth();

        for (const auto& access : ctx.graph.exteriorAccess) {
            const int side = static_cast<int>(access.side);
            const P3 outward = (side == 0) ? P3{0, 0, -1}
                             : (side == 1) ? P3{0, 0, 1}
                             : (side == 2) ? P3{-1, 0, 0} : P3{1, 0, 0};
            const float wallCoord = (side == 0) ? 0.f
                                  : (side == 1) ? depth
                                  : (side == 2) ? 0.f : width;

            if (access.kind == BuildingFeatureKind::FireEscape) {
                const P3 sideOff = (side < 2) ? P3{0, 0, access.width * 0.44f}
                                              : P3{access.width * 0.44f, 0, 0};
                buildingStyleDetail::addBeam3D(
                    ctx.mesh, ctx.steelMat,
                    {access.entryX - sideOff[0], access.entryY, access.entryZ - sideOff[2]},
                    {access.exitX - sideOff[0], access.exitY, access.exitZ - sideOff[2]},
                    outward, 0.12f, 0.06f, 0.01f);
                buildingStyleDetail::addBeam3D(
                    ctx.mesh, ctx.steelMat,
                    {access.entryX + sideOff[0], access.entryY, access.entryZ + sideOff[2]},
                    {access.exitX + sideOff[0], access.exitY, access.exitZ + sideOff[2]},
                    outward, 0.12f, 0.06f, 0.01f);
                buildingStyleDetail::addBeam3D(
                    ctx.mesh, ctx.steelMat,
                    {access.entryX + sideOff[0], access.entryY + 0.96f, access.entryZ + sideOff[2]},
                    {access.exitX + sideOff[0], access.exitY + 0.96f, access.exitZ + sideOff[2]},
                    outward, 0.045f, 0.045f, 0.01f);
                const P3 bracketTop{access.exitX, access.exitY - 0.12f, access.exitZ};
                const P3 bracketWall = (side < 2)
                    ? P3{access.exitX, access.exitY - 1.05f, wallCoord}
                    : P3{wallCoord, access.exitY - 1.05f, access.exitZ};
                buildingStyleDetail::addBeam3D(
                    ctx.mesh, ctx.steelMat, bracketWall, bracketTop, {0, 1, 0}, 0.08f, 0.08f, 0.01f);
            } else if (access.kind == BuildingFeatureKind::Ladder) {
                for (float y = 0.9f; y < access.exitY; y += 1.8f) {
                    for (float sign : {-1.f, 1.f}) {
                        const float offset = sign * (access.width * 0.5f - 0.025f);
                        const P3 a = (side < 2) ? P3{access.entryX + offset, y, wallCoord}
                                                : P3{wallCoord, y, access.entryZ + offset};
                        const P3 b = (side < 2)
                            ? P3{access.entryX + offset, y, wallCoord + outward[2] * 0.24f}
                            : P3{wallCoord + outward[0] * 0.24f, y, access.entryZ + offset};
                        buildingStyleDetail::addBeam3D(
                            ctx.mesh, ctx.steelMat, a, b, {0, 1, 0}, 0.04f, 0.04f, 0.01f);
                    }
                }
            }
        }
    }
};

// Pass 4: Subgrade footings below y=0 (chamfered prism, pile grid, or perimeter strip/slab).
class SubgradeFootingPass final : public IBuildingExteriorPass {
public:
    void execute(BuildingExteriorContext& ctx) const override {
        if (!ctx.recipe.pgsExterior && ctx.recipe.footingDepth <= 0.01f) return;
        const float effFooting = std::clamp(
            ctx.recipe.footingDepth > 0.f ? ctx.recipe.footingDepth : ctx.style.foundation.footingDepth,
            0.f, 8.f);
        if (effFooting <= 0.01f) return;

        const int footMat = ctx.style.foundation.material >= 0
            ? ctx.style.foundation.material
            : (ctx.style.structure.pad >= 0 ? ctx.style.structure.pad : ctx.hullMat);
        const int capMat = ctx.style.foundation.capMaterial >= 0
            ? ctx.style.foundation.capMaterial : footMat;

        if (ctx.isChamfered() && ctx.graph.footprintPolygon.size() >= 3) {
            buildChamferedFooting(ctx, effFooting, footMat, capMat);
        } else if (ctx.style.foundation.kind == FoundationKind::Piles) {
            buildPileFooting(ctx, effFooting, footMat);
        } else {
            buildStripFooting(ctx, effFooting, footMat, capMat);
        }
    }

private:
    using P3 = buildingStyleDetail::P3;

    static void buildChamferedFooting(BuildingExteriorContext& ctx, float depth,
                                      int footMat, int capMat) {
        const float out = std::max(0.14f, ctx.style.foundation.out);
        const float cx = ctx.width() * 0.5f;
        const float cz = ctx.depth() * 0.5f;
        std::vector<P3> bot, top, capBot, capTop;
        for (const auto& pt : ctx.graph.footprintPolygon) {
            const float dx = pt[0] - cx;
            const float dz = pt[1] - cz;
            const float len = std::max(0.01f, std::hypot(dx, dz));
            const float ex = pt[0] + dx / len * out;
            const float ez = pt[1] + dz / len * out;
            const float ex2 = pt[0] + dx / len * (out + 0.06f);
            const float ez2 = pt[1] + dz / len * (out + 0.06f);
            bot.push_back({ex, -depth, ez});
            top.push_back({ex, 0.04f, ez});
            capBot.push_back({ex2, -0.08f, ez2});
            capTop.push_back({ex2, 0.06f, ez2});
        }
        ctx.mesh.prism(footMat, bot, top);
        ctx.mesh.prism(capMat, capBot, capTop);
        ctx.addBox(footMat, 0.f, -depth, 0.f, ctx.width(), 0.f, ctx.depth(), true, false);
    }

    static void buildPileFooting(BuildingExteriorContext& ctx, float depth, int footMat) {
        const int nx = buildingStyleDetail::pgsColumnGrid(
            ctx.width(), ctx.style.engineering.columnGridMin, ctx.style.engineering.columnGridMax).first;
        const int nz = buildingStyleDetail::pgsColumnGrid(
            ctx.depth(), ctx.style.engineering.columnGridMin, ctx.style.engineering.columnGridMax).first;
        const float radius = std::clamp(ctx.style.foundation.pileRadius, 0.14f, 0.55f);
        for (int ix = 0; ix <= nx; ++ix) {
            for (int iz = 0; iz <= nz; ++iz) {
                if (ix > 0 && ix < nx && iz > 0 && iz < nz && ctx.visualDetail >= 2) continue;
                const float px = radius + (ctx.width() - 2 * radius) * static_cast<float>(ix) / static_cast<float>(nx);
                const float pz = radius + (ctx.depth() - 2 * radius) * static_cast<float>(iz) / static_cast<float>(nz);
                ctx.mesh.cylinder(footMat, {px, -depth, pz}, 1, radius, depth + 0.06f,
                                  ctx.visualDetail == 0 ? 12 : 6);
            }
        }
        ctx.addBox(footMat, 0.f, -depth, 0.f, ctx.width(), 0.f, ctx.depth(), true, false);
    }

    static void buildStripFooting(BuildingExteriorContext& ctx, float depth,
                                  int footMat, int capMat) {
        const float out = std::max(0.18f, ctx.style.foundation.out);
        ctx.addBox(footMat, -out, -depth, -out, ctx.width() + out, 0.04f, ctx.depth() + out, true, true);
        ctx.mesh.box(capMat, -out - 0.06f, -0.08f, -out - 0.06f,
                     ctx.width() + out + 0.06f, 0.06f, ctx.depth() + out + 0.06f);
    }
};

// Pass 5: Structural facade articulation (via IStructuralExteriorPolicy), elevator penthouses,
// and STRATA 3D pitched roof tiles/corrugation.
class StructuralShellPass final : public IBuildingExteriorPass {
public:
    void execute(BuildingExteriorContext& ctx) const override {
        if (!ctx.recipe.pgsExterior || ctx.visualDetail >= 2) return;

        auto policy = StructuralExteriorPolicyFactory::create(
            ctx.style.engineering.system, ctx.isChamfered());
        policy->apply(ctx);

        addElevatorPenthouses(ctx);
        addStrataPitchedRoof(ctx);
    }

private:
    static void addElevatorPenthouses(BuildingExteriorContext& ctx) {
        const float coreH = ctx.coreHeight();
        for (const auto& feat : ctx.recipe.features) {
            if (feat.kind != BuildingFeatureKind::Elevator ||
                feat.shaftKind == BuildingElevatorShaftKind::Open) {
                continue;
            }
            for (const auto& sock : ctx.graph.sockets) {
                if (sock.kind == BuildingFeatureKind::Elevator && sock.repeatIndex == 0) {
                    const float mx0 = sock.x - feat.width * 0.5f - 0.18f;
                    const float mx1 = sock.x + feat.width * 0.5f + 0.18f;
                    const float mz0 = sock.z - feat.depth * 0.5f - 0.18f;
                    const float mz1 = sock.z + feat.depth * 0.5f + 0.18f;
                    ctx.mesh.box(ctx.hullMat, mx0, coreH, mz0, mx1, coreH + 2.1f, mz1);
                    ctx.mesh.box(ctx.frameMat, mx0 - 0.18f, coreH + 2.1f, mz0 - 0.18f,
                                 mx1 + 0.18f, coreH + 2.32f, mz1 + 0.18f);
                    break;
                }
            }
        }
    }

    static void addStrataPitchedRoof(BuildingExteriorContext& ctx) {
        if (!ctx.isStrataDetail() ||
            ctx.recipe.roofProfile != FunctionalRoofProfile::Gable ||
            ctx.recipe.roofRise <= 0.4f) {
            return;
        }
        const int roofMat = ctx.style.roof >= 0 ? ctx.style.roof : ctx.trimMat;
        const bool isShingle = (roofMat >= 0 &&
                                static_cast<size_t>(roofMat) < ctx.style.materials.size() &&
                                ctx.style.materials[static_cast<size_t>(roofMat)].surfacePattern == "shingles");
        const float coreH = ctx.coreHeight();
        const float scale = ctx.strataScale();
        if (isShingle) {
            buildingStyleDetail::addStrataRoofTiles(
                ctx.mesh, roofMat, 0.f, coreH, ctx.width() * 0.5f,
                coreH + ctx.recipe.roofRise, 0.f, ctx.depth(), ctx.recipe.seed, scale);
            buildingStyleDetail::addStrataRoofTiles(
                ctx.mesh, roofMat, ctx.width(), coreH, ctx.width() * 0.5f,
                coreH + ctx.recipe.roofRise, 0.f, ctx.depth(), ctx.recipe.seed ^ 0x33u, scale);
        } else {
            buildingStyleDetail::addStrataCorrugatedRoof(
                ctx.mesh, roofMat, 0.f, coreH, ctx.width() * 0.5f,
                coreH + ctx.recipe.roofRise, 0.f, ctx.depth(), scale);
            buildingStyleDetail::addStrataCorrugatedRoof(
                ctx.mesh, roofMat, ctx.width(), coreH, ctx.width() * 0.5f,
                coreH + ctx.recipe.roofRise, 0.f, ctx.depth(), scale);
        }
    }
};

// Ordered pipeline running exterior and circulation dressing passes.
class BuildingExteriorPipeline final {
public:
    void addPass(std::unique_ptr<IBuildingExteriorPass> pass) {
        passes_.push_back(std::move(pass));
    }

    void run(BuildingExteriorContext& ctx) const {
        for (const auto& pass : passes_) {
            pass->execute(ctx);
        }
    }

    static BuildingExteriorPipeline createDefault() {
        BuildingExteriorPipeline pipeline;
        pipeline.addPass(std::make_unique<InteriorStairsPass>());
        pipeline.addPass(std::make_unique<FacadeSignagePass>());
        pipeline.addPass(std::make_unique<ExteriorAccessPass>());
        pipeline.addPass(std::make_unique<SubgradeFootingPass>());
        pipeline.addPass(std::make_unique<StructuralShellPass>());
        return pipeline;
    }

private:
    std::vector<std::unique_ptr<IBuildingExteriorPass>> passes_;
};

} // namespace aiverse::lib::systems::archon
