#pragma once
// ARCHON structural engineering primitives and STRATA high-poly facade/roof geometry helpers.
// Included by BuildingStructure.h after Mesher, ArchWall, and addBeam3D are declared.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace aiverse::lib::systems::buildingStyleDetail {

// Computes an architectural column grid (number of bays and bay span) within [minBay, maxBay].
inline std::pair<int, float> pgsColumnGrid(float span, float minBay, float maxBay) {
    const float lo = std::max(1.5f, minBay);
    const float hi = std::max(lo, maxBay);
    const float mid = (lo + hi) * 0.5f;
    int bays = std::clamp(static_cast<int>(std::round(span / mid)), 1, 24);
    float bayLen = span / static_cast<float>(bays);
    if (bayLen > hi && bays < 24) {
        ++bays;
        bayLen = span / static_cast<float>(bays);
    } else if (bayLen < lo && bays > 1 && span / static_cast<float>(bays - 1) <= hi * 1.08f) {
        --bays;
        bayLen = span / static_cast<float>(bays);
    }
    return {bays, bayLen};
}

// 3D steel H/I-beam column with bolted anchor baseplate (plus stiffeners & bolts in STRATA mode).
inline void addIBeamColumn(Mesher& mesh, const ArchWall& wall, int steelMat, int plateMat,
                           float u, float y0, float y1, float width, float depth, bool strata) {
    if (steelMat < 0 || y1 - y0 < 0.2f) return;
    const float halfW = width * 0.5f;
    const float flangeT = std::clamp(depth * 0.18f, 0.035f, 0.08f);
    const float webW = std::clamp(width * 0.26f, 0.04f, 0.12f);

    wall.box(mesh, steelMat, u - halfW, y0, -0.02f, u + halfW, y1, flangeT);
    wall.box(mesh, steelMat, u - halfW, y0, depth - flangeT, u + halfW, y1, depth);
    wall.box(mesh, steelMat, u - webW * 0.5f, y0, flangeT - 0.01f,
             u + webW * 0.5f, y1, depth - flangeT + 0.01f);

    const int basePlateMat = plateMat >= 0 ? plateMat : steelMat;
    wall.box(mesh, basePlateMat, u - halfW * 1.38f, y0, -0.03f,
             u + halfW * 1.38f, y0 + 0.08f, depth + 0.10f);
    if (strata) {
        constexpr float kBoltR = 0.035f;
        for (float su : {-halfW * 1.12f, halfW * 1.12f}) {
            for (float sn : {0.06f, depth + 0.04f}) {
                wall.box(mesh, basePlateMat, u + su - kBoltR, y0 + 0.08f, sn - kBoltR,
                         u + su + kBoltR, y0 + 0.15f, sn + kBoltR);
            }
        }
        wall.box(mesh, basePlateMat, u - halfW * 1.25f, y0 + 0.08f, depth * 0.35f,
                 u - halfW * 0.95f, y0 + 0.36f, depth * 0.65f);
        wall.box(mesh, basePlateMat, u + halfW * 0.95f, y0 + 0.08f, depth * 0.35f,
                 u + halfW * 1.25f, y0 + 0.36f, depth * 0.65f);
    }
}

// Exposed Pratt/Howe triangular industrial steel roof truss with optional bolted gusset plates.
inline void addGableSteelTruss(Mesher& mesh, int steelMat, int gussetMat, float width, float z,
                               float wallTop, float rise, P3 outward, bool strata, bool simplified) {
    if (steelMat < 0 || width < 3.f || rise < 0.5f) return;
    const float cx = width * 0.5f;
    const float chordW = std::clamp(width * 0.011f, 0.12f, 0.28f);
    constexpr float kDepth = 0.14f;

    addBeam3D(mesh, steelMat, {0.f, wallTop + chordW * 0.5f, z},
              {width, wallTop + chordW * 0.5f, z}, outward, chordW, kDepth);
    addBeam3D(mesh, steelMat, {0.f, wallTop + chordW * 0.5f, z},
              {cx, wallTop + rise, z}, outward, chordW, kDepth);
    addBeam3D(mesh, steelMat, {width, wallTop + chordW * 0.5f, z},
              {cx, wallTop + rise, z}, outward, chordW, kDepth);
    if (simplified) return;

    const int halfPanels = std::clamp(static_cast<int>(std::round(cx / 2.1f)), 2, 6);
    const float webW = chordW * 0.68f;
    const float webD = kDepth * 0.86f;
    auto topY = [&](float x) {
        return wallTop + rise * (1.f - std::abs(x - cx) / std::max(cx, 0.5f));
    };
    const int gMat = gussetMat >= 0 ? gussetMat : steelMat;
    for (int i = 1; i <= halfPanels; ++i) {
        const float xl = cx * static_cast<float>(i) / static_cast<float>(halfPanels);
        const float xr = width - xl;
        const float yB = wallTop + chordW * 0.5f;
        const float yTl = topY(xl);
        const float yTr = topY(xr);
        if (i == halfPanels) {
            addBeam3D(mesh, steelMat, {cx, yB, z}, {cx, wallTop + rise - 0.06f, z},
                      outward, webW, webD);
        } else {
            addBeam3D(mesh, steelMat, {xl, yB, z}, {xl, yTl - 0.05f, z}, outward, webW, webD);
            addBeam3D(mesh, steelMat, {xr, yB, z}, {xr, yTr - 0.05f, z}, outward, webW, webD);
        }
        const float prevXl = cx * static_cast<float>(i - 1) / static_cast<float>(halfPanels);
        const float prevXr = width - prevXl;
        addBeam3D(mesh, steelMat, {prevXl, topY(prevXl), z}, {xl, yB, z},
                  outward, webW * 0.88f, webD * 0.92f);
        addBeam3D(mesh, steelMat, {prevXr, topY(prevXr), z}, {xr, yB, z},
                  outward, webW * 0.88f, webD * 0.92f);
        if (strata) {
            const float gs = chordW * 1.35f;
            const float gz0 = z + (outward[2] < 0 ? -kDepth - 0.025f : 0.0f);
            const float gz1 = z + (outward[2] < 0 ? 0.0f : kDepth + 0.025f);
            mesh.box(gMat, xl - gs * 0.5f, yB - gs * 0.35f, gz0, xl + gs * 0.5f, yB + gs * 0.65f, gz1);
            if (i < halfPanels) {
                mesh.box(gMat, xr - gs * 0.5f, yB - gs * 0.35f, gz0, xr + gs * 0.5f, yB + gs * 0.65f, gz1);
            }
            mesh.box(gMat, xl - gs * 0.45f, yTl - gs * 0.65f, gz0, xl + gs * 0.45f, yTl + gs * 0.25f, gz1);
            if (i < halfPanels) {
                mesh.box(gMat, xr - gs * 0.45f, yTr - gs * 0.65f, gz0, xr + gs * 0.45f, yTr + gs * 0.25f, gz1);
            }
        }
    }
}

// 4-arm stainless steel spider-glazing fitting at curtain glass panel corners.
inline void addSpiderBracket(Mesher& mesh, const ArchWall& wall, int mat,
                             float u, float y, float nGlass, bool strata) {
    if (mat < 0) return;
    constexpr float kHub = 0.045f;
    constexpr float kArm = 0.14f;
    const float n0 = nGlass;
    const float n1 = nGlass + 0.07f;
    wall.box(mesh, mat, u - kHub, y - kHub, n0, u + kHub, y + kHub, n1);
    if (strata) {
        for (float su : {-1.f, 1.f}) {
            for (float sy : {-1.f, 1.f}) {
                wall.beam(mesh, mat, u, y, u + su * kArm, y + sy * kArm, 0.032f, n1);
                wall.box(mesh, mat, u + su * kArm - 0.028f, y + sy * kArm - 0.028f, n0,
                         u + su * kArm + 0.028f, y + sy * kArm + 0.028f, n1 + 0.015f);
            }
        }
    } else {
        wall.box(mesh, mat, u - kArm, y - 0.022f, n1 - 0.025f, u + kArm, y + 0.022f, n1);
        wall.box(mesh, mat, u - 0.022f, y - kArm, n1 - 0.025f, u + 0.022f, y + kArm, n1);
    }
}

// Vertical corrugated / trapezoidal sheet-metal profile ribs with opening cutouts.
inline void addCorrugatedRibs(Mesher& mesh, const ArchWall& wall, int mat,
                              float u0, float u1, float y0, float y1,
                              float nBase, bool strata,
                              const std::vector<std::array<float, 4>>& holes,
                              float strataScale = 1.f) {
    if (mat < 0 || u1 - u0 < 0.25f || y1 - y0 < 0.25f) return;
    const float sc = strata ? std::clamp(strataScale, 0.45f, 3.2f) : 1.f;
    const float pitch = strata ? std::clamp(0.12f / sc, 0.042f, 0.28f) : 0.62f;
    const float ribW = strata ? (pitch * 0.48f) : 0.06f;
    const float ribD = strata ? 0.038f : 0.026f;
    const float courseH = strata ? std::clamp(1.85f / sc, 0.45f, 3.2f) : 1.85f;
    const int numRibs = std::clamp(static_cast<int>((u1 - u0) / pitch), 1, 640);

    auto emitSpan = [&](float uc, float aY, float bY) {
        if (!strata) {
            wall.box(mesh, mat, uc - ribW * 0.5f, aY, nBase, uc + ribW * 0.5f, bY, nBase + ribD);
            return;
        }
        const int courses = std::clamp(static_cast<int>(std::round((bY - aY) / courseH)), 1, 36);
        const float ch = (bY - aY) / static_cast<float>(courses);
        for (int ci = 0; ci < courses; ++ci) {
            const float cy0 = aY + ch * static_cast<float>(ci);
            const float cy1 = aY + ch * static_cast<float>(ci + 1) - 0.015f;
            if (cy1 - cy0 < 0.06f) continue;
            const float lap = (ci & 1) ? 0.008f : 0.f;
            std::vector<P3> bot{
                wall.pt(uc - ribW * 0.65f, cy0, nBase + lap),
                wall.pt(uc - ribW * 0.32f, cy0, nBase + lap + ribD),
                wall.pt(uc + ribW * 0.32f, cy0, nBase + lap + ribD),
                wall.pt(uc + ribW * 0.65f, cy0, nBase + lap),
            };
            std::vector<P3> top{
                wall.pt(uc - ribW * 0.65f, cy1, nBase + lap),
                wall.pt(uc - ribW * 0.32f, cy1, nBase + lap + ribD),
                wall.pt(uc + ribW * 0.32f, cy1, nBase + lap + ribD),
                wall.pt(uc + ribW * 0.65f, cy1, nBase + lap),
            };
            mesh.prism(mat, bot, top);
            wall.box(mesh, mat, uc - 0.014f, cy0 + 0.06f, nBase + lap + ribD - 0.003f,
                     uc + 0.014f, cy0 + 0.09f, nBase + lap + ribD + 0.014f);
        }
    };

    for (int i = 0; i < numRibs; ++i) {
        const float uc = u0 + (static_cast<float>(i) + 0.5f) * (u1 - u0) / static_cast<float>(numRibs);
        std::vector<std::pair<float, float>> cuts;
        for (const auto& h : holes) {
            if (uc + ribW * 0.5f > h[0] && uc - ribW * 0.5f < h[1]) {
                cuts.push_back({h[2], h[3]});
            }
        }
        std::sort(cuts.begin(), cuts.end());
        float cur = y0;
        for (const auto& c : cuts) {
            if (c.first > cur + 0.08f) emitSpan(uc, cur, std::min(y1, c.first));
            cur = std::max(cur, c.second);
        }
        if (cur < y1 - 0.08f) emitSpan(uc, cur, y1);
    }
}

// STRATA high-poly: individual staggered overlapping 3D roof tiles on a sloped roof plane.
inline void addStrataRoofTiles(Mesher& mesh, int tileMat,
                               float xLow, float yLow, float xHigh, float yHigh,
                               float z0, float z1, uint64_t seed, float strataScale = 1.f) {
    if (tileMat < 0) return;
    const float dx = xHigh - xLow;
    const float dy = yHigh - yLow;
    const float slopeLen = std::hypot(dx, dy);
    const float spanZ = z1 - z0;
    if (slopeLen < 0.5f || spanZ < 0.5f) return;

    const float ux = dx / slopeLen;
    const float uy = dy / slopeLen;
    float nx = -uy;
    float ny = ux;
    if (ny < 0.f) {
        nx = -nx;
        ny = -ny;
    }

    const float sc = std::clamp(strataScale, 0.45f, 3.2f);
    const float coursePitch = std::clamp(0.28f / sc, 0.08f, 0.55f);
    const float tileW = std::clamp(0.22f / sc, 0.065f, 0.45f);
    const int nCourses = std::clamp(static_cast<int>(std::round(slopeLen / coursePitch)), 3, 240);
    const int nCols = std::clamp(static_cast<int>(std::round(spanZ / tileW)), 3, 320);
    const float cStep = slopeLen / static_cast<float>(nCourses);
    const float wStep = spanZ / static_cast<float>(nCols);
    constexpr float kTileThick = 0.026f;
    constexpr float kLipLift = 0.020f;

    auto ptSlope = [&](float s, float nOff, float z) -> P3 {
        return {xLow + ux * s + nx * nOff, yLow + uy * s + ny * nOff, z};
    };

    for (int c = 0; c < nCourses; ++c) {
        const float s0 = cStep * static_cast<float>(c);
        const float s1 = std::min(slopeLen, s0 + cStep * 1.08f);
        const float stagger = (c & 1) ? wStep * 0.5f : 0.f;
        for (int col = 0; col < nCols; ++col) {
            const float tz0 = z0 + wStep * static_cast<float>(col) + stagger;
            if (tz0 >= z1 - 0.02f) continue;
            const float tz1 = std::min(tz0 + wStep - 0.012f, z1);
            if (tz1 - tz0 < 0.05f) continue;

            const uint32_t h = buildingSurfacePixelHash(static_cast<uint32_t>(seed ^ 0x51a7u), col, c);
            const float jitter = static_cast<float>(static_cast<int>(h & 15u) - 7) * 0.0012f;
            const float lift0 = 0.008f + kLipLift + jitter;
            const float lift1 = 0.004f + jitter;
            const float tMid = (tz0 + tz1) * 0.5f;

            std::vector<P3> r0{
                ptSlope(s0, lift0 - kTileThick, tz0),
                ptSlope(s0, lift0 - kTileThick, tz1),
                ptSlope(s0, lift0, tz1),
                ptSlope(s0, lift0 + 0.012f, tMid),
                ptSlope(s0, lift0, tz0),
            };
            std::vector<P3> r1{
                ptSlope(s1, lift1 - kTileThick, tz0),
                ptSlope(s1, lift1 - kTileThick, tz1),
                ptSlope(s1, lift1, tz1),
                ptSlope(s1, lift1 + 0.008f, tMid),
                ptSlope(s1, lift1, tz0),
            };
            mesh.prism(tileMat, r0, r1);
        }
    }
}

// STRATA high-poly: individual staggered 3D ashlar stone courses on a masonry wall face.
inline void addStrataStoneCourses(Mesher& mesh, const ArchWall& wall, int stoneMat,
                                  float u0, float u1, float y0, float y1,
                                  const std::vector<std::array<float, 4>>& holes,
                                  uint64_t seed, float strataScale = 1.f) {
    if (stoneMat < 0 || u1 - u0 < 0.4f || y1 - y0 < 0.3f) return;
    const float sc = std::clamp(strataScale, 0.45f, 3.2f);
    const float courseH = std::clamp(0.29f / sc, 0.085f, 0.55f);
    const float blockW = std::clamp(0.54f / sc, 0.16f, 0.95f);
    const float gap = std::clamp(0.018f / std::sqrt(sc), 0.008f, 0.025f);
    const int rows = std::clamp(static_cast<int>(std::round((y1 - y0) / courseH)), 2, 180);
    const float rH = (y1 - y0) / static_cast<float>(rows);

    for (int r = 0; r < rows; ++r) {
        const float by0 = y0 + rH * static_cast<float>(r) + gap * 0.5f;
        const float by1 = y0 + rH * static_cast<float>(r + 1) - gap * 0.5f;
        const float stagger = (r & 1) ? blockW * 0.5f : 0.f;
        const int cols = std::clamp(static_cast<int>(std::ceil((u1 - u0 + stagger) / blockW)), 1, 220);
        for (int c = 0; c < cols; ++c) {
            const float bu0 = std::max(u0, u0 + blockW * static_cast<float>(c) - stagger + gap * 0.5f);
            const float bu1 = std::min(u1, u0 + blockW * static_cast<float>(c + 1) - stagger - gap * 0.5f);
            if (bu1 - bu0 < 0.12f) continue;

            bool blocked = false;
            for (const auto& h : holes) {
                if (bu1 > h[0] && bu0 < h[1] && by1 > h[2] && by0 < h[3]) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) continue;

            const uint32_t hash = buildingSurfacePixelHash(
                static_cast<uint32_t>(seed ^ 0x8a2fu), c + wall.side * 131, r);
            const float proud = 0.018f + static_cast<float>(hash & 31u) * 0.00095f;
            wall.box(mesh, stoneMat, bu0, by0, -0.005f, bu1, by1, proud);
        }
    }
}

// STRATA high-poly: 3D corrugated roof sheets on a sloped roof plane.
inline void addStrataCorrugatedRoof(Mesher& mesh, int mat,
                                    float xLow, float yLow, float xHigh, float yHigh,
                                    float z0, float z1, float strataScale = 1.f) {
    if (mat < 0) return;
    const float dx = xHigh - xLow;
    const float dy = yHigh - yLow;
    const float slopeLen = std::hypot(dx, dy);
    const float spanZ = z1 - z0;
    if (slopeLen < 0.5f || spanZ < 0.5f) return;

    const float ux = dx / slopeLen;
    const float uy = dy / slopeLen;
    float nx = -uy;
    float ny = ux;
    if (ny < 0.f) {
        nx = -nx;
        ny = -ny;
    }

    const float sc = std::clamp(strataScale, 0.45f, 3.2f);
    const float pitch = std::clamp(0.13f / sc, 0.045f, 0.28f);
    constexpr float kRibD = 0.036f;
    const int nRibs = std::clamp(static_cast<int>(std::round(spanZ / pitch)), 4, 520);
    const int courses = std::clamp(
        static_cast<int>(std::round(slopeLen / std::clamp(2.0f / sc, 0.45f, 3.2f))), 2, 40);
    const float step = spanZ / static_cast<float>(nRibs);
    const float cStep = slopeLen / static_cast<float>(courses);

    auto ptSlope = [&](float s, float nOff, float z) -> P3 {
        return {xLow + ux * s + nx * nOff, yLow + uy * s + ny * nOff, z};
    };

    for (int c = 0; c < courses; ++c) {
        const float s0 = cStep * static_cast<float>(c);
        const float s1 = std::min(slopeLen, s0 + cStep + 0.04f);
        const float lap = 0.008f * static_cast<float>(c & 1);
        for (int i = 0; i < nRibs; ++i) {
            const float zc = z0 + (static_cast<float>(i) + 0.5f) * step;
            const float hw = step * 0.32f;
            const float tw = step * 0.16f;
            std::vector<P3> r0{
                ptSlope(s0, lap, zc - hw), ptSlope(s0, lap + kRibD, zc - tw),
                ptSlope(s0, lap + kRibD, zc + tw), ptSlope(s0, lap, zc + hw),
            };
            std::vector<P3> r1{
                ptSlope(s1, lap, zc - hw), ptSlope(s1, lap + kRibD, zc - tw),
                ptSlope(s1, lap + kRibD, zc + tw), ptSlope(s1, lap, zc + hw),
            };
            mesh.prism(mat, r0, r1);
        }
    }
}

// Salvage/wasteland wall cladding: overlapping tilted corrugated scrap sheets on timber/pipe framing.
inline void addScrapWallCladding(Mesher& mesh, const ArchWall& wall,
                                 const std::array<int, 4>& mats, int frameMat,
                                 float u0, float u1, float y0, float y1,
                                 const std::vector<std::array<float, 4>>& holes,
                                 float irregularity, bool strata, bool simplified,
                                 Random& rng, float strataScale = 1.f) {
    const float span = u1 - u0;
    const float height = y1 - y0;
    if (span < 0.5f || height < 0.5f) return;

    const int cols = std::clamp(static_cast<int>(std::round(span / 2.15f)), 2, 18);
    const int rows = std::clamp(static_cast<int>(std::round(height / 1.65f)), 1, 10);
    const float cw = span / static_cast<float>(cols);
    const float rh = height / static_cast<float>(rows);

    for (int c = 0; c <= cols; ++c) {
        const float pu = u0 + cw * static_cast<float>(c);
        const float pw = 0.12f + 0.04f * static_cast<float>(rng.unit().toDouble());
        wall.box(mesh, frameMat, pu - pw * 0.5f, y0, -0.02f, pu + pw * 0.5f, y1, 0.11f);
    }
    for (int r = 0; r <= rows; ++r) {
        const float py = y0 + rh * static_cast<float>(r);
        wall.box(mesh, frameMat, u0, py - 0.06f, -0.02f, u1, py + 0.06f, 0.09f);
    }
    if (!simplified) {
        for (int c = 0; c < cols; c += 2) {
            const float pu0 = u0 + cw * static_cast<float>(c) + 0.06f;
            const float pu1 = u0 + cw * static_cast<float>(c + 1) - 0.06f;
            bool blocked = false;
            for (const auto& hl : holes) {
                if (pu1 > hl[0] && pu0 < hl[1] && y1 > hl[2] && y0 < hl[3]) {
                    blocked = true;
                    break;
                }
            }
            if (!blocked) {
                wall.beam(mesh, frameMat, pu0, y0 + 0.1f, pu1, y1 - 0.1f, 0.09f, 0.10f);
            }
        }
    }

    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            const float su0 = u0 + cw * static_cast<float>(c) - 0.04f;
            const float su1 = u0 + cw * static_cast<float>(c + 1) + 0.04f;
            const float sy0 = y0 + rh * static_cast<float>(r) - 0.03f;
            const float sy1 = y0 + rh * static_cast<float>(r + 1) + 0.03f;
            bool blocked = false;
            for (const auto& hl : holes) {
                if (su1 > hl[0] + 0.05f && su0 < hl[1] - 0.05f &&
                    sy1 > hl[2] + 0.05f && sy0 < hl[3] - 0.05f) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) continue;

            const int mat = mats[static_cast<size_t>(rng.below(4))];
            const float nOff = 0.025f + 0.048f * static_cast<float>(rng.unit().toDouble()) *
                                            std::max(0.25f, irregularity);
            const float tiltY = (static_cast<float>(rng.unit().toDouble()) - 0.5f) * 0.16f * irregularity;
            const float tiltU = (static_cast<float>(rng.unit().toDouble()) - 0.5f) * 0.08f * irregularity;
            constexpr float kThick = 0.026f;

            std::vector<P3> back{
                wall.pt(su0 + tiltU, sy0 - tiltY, nOff),
                wall.pt(su1 + tiltU, sy0 + tiltY, nOff),
                wall.pt(su1 - tiltU, sy1 + tiltY, nOff),
                wall.pt(su0 - tiltU, sy1 - tiltY, nOff),
            };
            std::vector<P3> front{
                wall.pt(su0 + tiltU, sy0 - tiltY, nOff + kThick),
                wall.pt(su1 + tiltU, sy0 + tiltY, nOff + kThick),
                wall.pt(su1 - tiltU, sy1 + tiltY, nOff + kThick),
                wall.pt(su0 - tiltU, sy1 - tiltY, nOff + kThick),
            };
            mesh.prism(mat, back, front);

            if (!simplified) {
                const float sc = strata ? std::clamp(strataScale, 0.45f, 3.2f) : 1.f;
                const float ribPitch = strata ? std::clamp(0.16f / sc, 0.052f, 0.34f) : 0.42f;
                const int nRibs = std::clamp(static_cast<int>((su1 - su0) / ribPitch), 2, 48);
                const float ribD = strata ? 0.036f : 0.022f;
                for (int ri = 0; ri < nRibs; ++ri) {
                    const float t = (static_cast<float>(ri) + 0.5f) / static_cast<float>(nRibs);
                    const float ru = su0 + (su1 - su0) * t;
                    const float ryLo = sy0 + tiltY * (2.f * t - 1.f);
                    const float ryHi = sy1 + tiltY * (2.f * t - 1.f);
                    const float rw = strata ? (ribPitch * 0.28f) : 0.032f;
                    wall.box(mesh, mat, ru - rw, ryLo + 0.02f, nOff + kThick - 0.004f,
                             ru + rw, ryHi - 0.02f, nOff + kThick + ribD);
                    if (strata && sc > 1.15f) {
                        for (float rvY : {ryLo + 0.12f, ryHi - 0.12f}) {
                            wall.box(mesh, frameMat, ru - 0.015f, rvY - 0.015f,
                                     nOff + kThick + ribD - 0.003f,
                                     ru + 0.015f, rvY + 0.015f, nOff + kThick + ribD + 0.014f);
                        }
                    }
                }
            }
        }
    }
}

} // namespace aiverse::lib::systems::buildingStyleDetail
