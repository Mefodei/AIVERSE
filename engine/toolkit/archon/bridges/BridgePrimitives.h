#pragma once
// ARCHON Bridges — Reusable 3D structural geometry primitives (piers, abutments,
// decks, railings, girders, trusses, cables, rotated prisms).
#include "BridgeTypes.h"

namespace aiverse::lib::systems::bridgeDetail {

using buildingStyleDetail::Mesher;
using buildingStyleDetail::P3;
using buildingStyleDetail::addBeam3D;
using buildingStyleDetail::cutRect;

inline P3 rotX(P3 p, P3 pivot, float rad) {
    const float c = std::cos(rad), s = std::sin(rad), dy = p[1] - pivot[1], dz = p[2] - pivot[2];
    return {p[0], pivot[1] + dy * c - dz * s, pivot[2] + dy * s + dz * c};
}

inline P3 rotZ(P3 p, P3 pivot, float rad) {
    const float c = std::cos(rad), s = std::sin(rad), dx = p[0] - pivot[0], dy = p[1] - pivot[1];
    return {pivot[0] + dx * c - dy * s, pivot[1] + dx * s + dy * c, p[2]};
}

inline P3 rotY(P3 p, P3 pivot, float rad) {
    const float c = std::cos(rad), s = std::sin(rad), dx = p[0] - pivot[0], dz = p[2] - pivot[2];
    return {pivot[0] + dx * c + dz * s, p[1], pivot[2] - dx * s + dz * c};
}

inline void addRotatedBoxZ(Mesher& m, int mat, float x0, float y0, float z0,
                           float x1, float y1, float z1, P3 pivot, float rad) {
    if (mat < 0 || x1 <= x0 || y1 <= y0 || z1 <= z0) return;
    std::vector<P3> a{rotZ({x0, y0, z0}, pivot, rad), rotZ({x1, y0, z0}, pivot, rad),
                      rotZ({x1, y1, z0}, pivot, rad), rotZ({x0, y1, z0}, pivot, rad)};
    std::vector<P3> b{rotZ({x0, y0, z1}, pivot, rad), rotZ({x1, y0, z1}, pivot, rad),
                      rotZ({x1, y1, z1}, pivot, rad), rotZ({x0, y1, z1}, pivot, rad)};
    m.prism(mat, a, b);
}

inline void addRotatedBoxY(Mesher& m, int mat, float x0, float y0, float z0,
                           float x1, float y1, float z1, P3 pivot, float rad) {
    if (mat < 0 || x1 <= x0 || y1 <= y0 || z1 <= z0) return;
    std::vector<P3> a{rotY({x0, y0, z0}, pivot, rad), rotY({x1, y0, z0}, pivot, rad),
                      rotY({x1, y0, z1}, pivot, rad), rotY({x0, y0, z1}, pivot, rad)};
    std::vector<P3> b{rotY({x0, y1, z0}, pivot, rad), rotY({x1, y1, z0}, pivot, rad),
                      rotY({x1, y1, z1}, pivot, rad), rotY({x0, y1, z1}, pivot, rad)};
    m.prism(mat, a, b);
}

inline void addCable3D(Mesher& m, int mat, P3 a, P3 b, float radius, int sides = 6) {
    if (mat < 0 || radius < 0.005f) return;
    const float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len < 0.02f) return;
    const P3 dir{dx / len, dy / len, dz / len};
    const P3 ref = (std::abs(dir[1]) < 0.92f) ? P3{0, 1, 0} : P3{1, 0, 0};
    P3 u{ref[1] * dir[2] - ref[2] * dir[1], ref[2] * dir[0] - ref[0] * dir[2], ref[0] * dir[1] - ref[1] * dir[0]};
    const float ul = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    if (ul < 1e-5f) return;
    u = {u[0] / ul, u[1] / ul, u[2] / ul};
    const P3 v{dir[1] * u[2] - dir[2] * u[1], dir[2] * u[0] - dir[0] * u[2], dir[0] * u[1] - dir[1] * u[0]};
    constexpr float kTwoPi = 6.283185307179586f;
    const int ns = std::clamp(sides, 4, 16);
    std::vector<P3> r0, r1;
    r0.reserve(size_t(ns));
    r1.reserve(size_t(ns));
    for (int i = 0; i < ns; ++i) {
        const float ang = kTwoPi * float(i) / float(ns);
        const float ca = std::cos(ang) * radius, sa = std::sin(ang) * radius;
        const P3 off{u[0] * ca + v[0] * sa, u[1] * ca + v[1] * sa, u[2] * ca + v[2] * sa};
        r0.push_back({a[0] + off[0], a[1] + off[1], a[2] + off[2]});
        r1.push_back({b[0] + off[0], b[1] + off[1], b[2] + off[2]});
    }
    m.prism(mat, r0, r1);
}

// River pier with optional hydrodynamic cutwaters (ледорезы) upstream & downstream.
inline void addBridgePier(Mesher& m, int pierMat, int capMat, float cx, float W, float yBot, float yTop,
                          float thickX, bool cutwater, bool strata, bool simplified, float strataScale,
                          float cutwaterTopY = -1e9f) {
    if (yTop <= yBot + 0.05f) return;
    const float hx = thickX * 0.5f, z0 = 0.45f, z1 = W - 0.45f;
    if (cutwater && !simplified && yTop > yBot + 1.15f) {
        const float nose = std::clamp(thickX * 0.82f, 0.65f, 2.2f);
        const float cwTop = (cutwaterTopY > -1e8f) ? std::clamp(cutwaterTopY, yBot + 0.8f, yTop - 0.32f) : (yTop - 0.32f);
        const bool splitShaft = (cwTop < yTop - 0.75f);
        std::vector<P3> bot{
            {cx - hx, yBot, z0}, {cx, yBot, z0 - nose}, {cx + hx, yBot, z0},
            {cx + hx, yBot, z1}, {cx, yBot, z1 + nose}, {cx - hx, yBot, z1}
        };
        auto top = bot;
        for (auto& p : top) p[1] = cwTop;
        m.prism(pierMat, bot, top);
        const float hoodH = splitShaft ? 0.45f : 0.32f;
        m.prism(capMat,
            {{cx - hx - 0.08f, cwTop, z0 - 0.06f}, {cx, cwTop, z0 - nose - 0.08f}, {cx + hx + 0.08f, cwTop, z0 - 0.06f},
             {cx + hx + 0.08f, cwTop, z1 + 0.06f}, {cx, cwTop, z1 + nose + 0.08f}, {cx - hx - 0.08f, cwTop, z1 + 0.06f}},
            {{cx - hx - 0.04f, cwTop + hoodH, z0}, {cx, cwTop + hoodH, z0 - nose * 0.18f}, {cx + hx + 0.04f, cwTop + hoodH, z0},
             {cx + hx + 0.04f, cwTop + hoodH, z1}, {cx, cwTop + hoodH, z1 + nose * 0.18f}, {cx - hx - 0.04f, cwTop + hoodH, z1}});
        if (splitShaft) {
            m.box(pierMat, cx - hx, cwTop + hoodH - 0.04f, z0, cx + hx, yTop - 0.32f, z1);
            m.box(capMat, cx - hx - 0.16f, yTop - 0.32f, z0 - 0.28f, cx + hx + 0.16f, yTop, z1 + 0.28f);
        }
    } else {
        const float capH = std::min(0.32f, (yTop - yBot) * 0.35f);
        m.box(pierMat, cx - hx, yBot, z0, cx + hx, yTop - capH, z1);
        m.box(capMat, cx - hx - 0.18f, yTop - capH, z0 - 0.35f, cx + hx + 0.18f, yTop, z1 + 0.35f);
    }
    if (strata && yTop - yBot > 1.5f) {
        const float step = std::clamp(0.45f / strataScale, 0.16f, 0.75f);
        const int nB = std::clamp(int((yTop - 0.4f - yBot) / step), 2, 64);
        for (int bi = 0; bi < nB; ++bi) {
            const float by0 = yBot + 0.12f + float(bi) * (yTop - 0.5f - yBot) / float(nB);
            const float bh = step * 0.42f;
            m.box(pierMat, cx - hx - 0.03f, by0, z0 - 0.03f, cx + hx + 0.03f, by0 + bh, z1 + 0.03f);
        }
    }
}

// Bank abutment (береговой устой) with wing walls anchoring bridge ends into TerraWeave terrain.
inline void addAbutment(Mesher& m, int mat, int capMat, float xEdge, bool leftEnd, float W,
                        float yBot, float yDeck, bool simplified) {
    const float bodyL = 2.6f, wingL = 3.4f;
    const float x0 = leftEnd ? (xEdge - bodyL) : xEdge;
    const float x1 = leftEnd ? xEdge : (xEdge + bodyL);
    m.box(mat, x0, yBot, -0.35f, x1, yDeck - 0.24f, W + 0.35f);
    m.box(capMat, x0 - 0.08f, yDeck - 0.24f, -0.45f, x1 + 0.08f, yDeck, W + 0.45f);
    if (!simplified) {
        const float wx0 = leftEnd ? (xEdge - bodyL - wingL) : (xEdge + bodyL);
        const float wx1 = leftEnd ? (xEdge - bodyL) : (xEdge + bodyL + wingL);
        const float hLow = yBot + (yDeck - yBot) * 0.32f;
        for (float wz : {-0.35f, W - 0.15f}) {
            std::vector<P3> a{{wx0, yBot, wz}, {wx1, yBot, wz},
                              {wx1, leftEnd ? yDeck : hLow, wz}, {wx0, leftEnd ? hLow : yDeck, wz}};
            auto b = a;
            for (auto& p : b) p[2] += 0.50f;
            m.prism(mat, a, b);
        }
        std::vector<P3> fA{{wx0, yBot, 0.15f}, {wx1, yBot, 0.15f},
                           {wx1, leftEnd ? (yDeck - 0.12f) : hLow, 0.15f},
                           {wx0, leftEnd ? hLow : (yDeck - 0.12f), 0.15f}};
        auto fB = fA;
        for (auto& p : fB) p[2] = W - 0.15f;
        m.prism(capMat, fA, fB);
    }
}

inline void addDeckRailings(Mesher& m, int railMat, int lampMat, int glowMat, float x0, float x1,
                            float W, float yDeck, bool stoneParapet, bool lamps, bool isLod2,
                            bool isLod3, bool strata, float strataScale) {
    if (isLod3 || x1 - x0 < 0.4f) return;
    const float rH = stoneParapet ? 1.08f : 1.05f;
    for (float sz : {0.06f, W - 0.22f}) {
        if (stoneParapet) {
            const float pW = 0.34f, zz = (sz < W * 0.5f) ? 0.f : (W - pW);
            m.box(railMat, x0, yDeck, zz, x1, yDeck + rH - 0.12f, zz + pW);
            m.box(lampMat >= 0 ? lampMat : railMat, x0, yDeck + rH - 0.12f, zz - 0.04f, x1, yDeck + rH, zz + pW + 0.04f);
            if (!isLod2) {
                const int nPil = std::max(2, int(std::round((x1 - x0) / 7.5f)));
                for (int pi = 0; pi <= nPil; ++pi) {
                    const float px = x0 + (x1 - x0) * float(pi) / float(nPil);
                    m.box(railMat, px - 0.26f, yDeck, zz - 0.06f, px + 0.26f, yDeck + rH + 0.14f, zz + pW + 0.06f);
                }
            }
        } else {
            const float zc = (sz < W * 0.5f) ? 0.12f : (W - 0.12f);
            m.box(railMat, x0, yDeck + rH - 0.06f, zc - 0.045f, x1, yDeck + rH, zc + 0.045f);
            m.box(railMat, x0, yDeck + rH * 0.52f - 0.025f, zc - 0.03f, x1, yDeck + rH * 0.52f + 0.025f, zc + 0.03f);
            m.box(railMat, x0, yDeck, zc - 0.05f, x1, yDeck + 0.14f, zc + 0.05f);
            if (!isLod2) {
                const float pStep = strata ? std::clamp(0.45f / strataScale, 0.18f, 0.9f) : 1.65f;
                const int nP = std::clamp(int(std::round((x1 - x0) / pStep)), 2, 320);
                for (int pi = 0; pi <= nP; ++pi) {
                    const float px = x0 + (x1 - x0) * float(pi) / float(nP);
                    m.box(railMat, px - 0.03f, yDeck, zc - 0.035f, px + 0.03f, yDeck + rH, zc + 0.035f);
                }
            }
        }
    }
    if (lamps && !isLod2 && (x1 - x0) >= 10.f) {
        const int nL = std::max(1, int(std::round((x1 - x0) / 14.f)));
        const int poleMat = lampMat >= 0 ? lampMat : railMat;
        for (int li = 1; li <= nL; ++li) {
            const float lx = x0 + (x1 - x0) * (float(li) - 0.5f) / float(nL);
            for (int side = 0; side < 2; ++side) {
                const float lz = side == 0 ? 0.18f : (W - 0.18f);
                const float inward = side == 0 ? 0.75f : -0.75f;
                m.cylinder(poleMat, {lx, yDeck, lz}, 1, 0.065f, 4.6f, strata ? 10 : 6);
                addBeam3D(m, poleMat, {lx, yDeck + 4.45f, lz}, {lx, yDeck + 4.75f, lz + inward},
                          {0, 1, 0}, 0.06f, 0.06f, 0.01f);
                if (glowMat >= 0) {
                    m.box(glowMat, lx - 0.16f, yDeck + 4.66f, lz + inward - 0.12f,
                          lx + 0.16f, yDeck + 4.76f, lz + inward + 0.12f);
                }
            }
        }
    }
}

inline void addBridgeDeck(Mesher& m, int roadMat, int walkMat, int curbMat, float x0, float x1, float W,
                          float yTop, float deckThick, bool sidewalks, bool strata, float strataScale) {
    if (x1 - x0 < 0.1f) return;
    const float walkW = sidewalks ? std::clamp(W * 0.16f, 0.85f, 2.2f) : 0.f;
    m.box(roadMat, x0, yTop - deckThick, 0.f, x1, yTop, W);
    if (sidewalks && walkW > 0.2f) {
        m.box(walkMat, x0, yTop, 0.f, x1, yTop + 0.18f, walkW);
        m.box(walkMat, x0, yTop, W - walkW, x1, yTop + 0.18f, W);
        m.box(curbMat, x0, yTop, walkW - 0.10f, x1, yTop + 0.20f, walkW + 0.02f);
        m.box(curbMat, x0, yTop, W - walkW - 0.02f, x1, yTop + 0.20f, W - walkW + 0.10f);
    }
    if (strata) {
        const float jStep = std::clamp(1.2f / strataScale, 0.35f, 2.0f);
        const int nj = std::clamp(int((x1 - x0) / jStep), 2, 240);
        for (int ji = 1; ji < nj; ++ji) {
            const float jx = x0 + (x1 - x0) * float(ji) / float(nj);
            m.box(curbMat, jx - 0.025f, yTop - 0.01f, 0.f, jx + 0.025f, yTop + 0.015f, W);
        }
    }
}

inline void addBridgeTrussWall(Mesher& m, int steelMat, int gussetMat, float x0, float x1,
                               float yBot, float yTop, float zPos, bool strata, bool simplified,
                               float strataScale) {
    const float L = x1 - x0, H = yTop - yBot;
    if (L < 1.f || H < 0.5f) return;
    const float chord = std::clamp(H * 0.075f, 0.18f, 0.44f);
    const float web = chord * 0.66f;
    const P3 n{0, 0, 1};
    m.box(steelMat, x0, yBot - chord * 0.5f, zPos - chord * 0.5f, x1, yBot + chord * 0.5f, zPos + chord * 0.5f);
    m.box(steelMat, x0, yTop - chord * 0.5f, zPos - chord * 0.5f, x1, yTop + chord * 0.5f, zPos + chord * 0.5f);
    if (simplified) return;
    const int panels = std::clamp(int(std::round(L / std::max(2.2f, H * 0.95f))), 2, 28);
    const float pL = L / float(panels);
    for (int i = 0; i <= panels; ++i) {
        const float px = x0 + pL * float(i);
        m.box(steelMat, px - web * 0.5f, yBot, zPos - web * 0.5f, px + web * 0.5f, yTop, zPos + web * 0.5f);
        if (strata) {
            const float gs = chord * 1.55f;
            m.box(gussetMat, px - gs * 0.5f, yBot - gs * 0.35f, zPos - chord * 0.56f,
                  px + gs * 0.5f, yBot + gs * 0.65f, zPos + chord * 0.56f);
            m.box(gussetMat, px - gs * 0.5f, yTop - gs * 0.65f, zPos - chord * 0.56f,
                  px + gs * 0.5f, yTop + gs * 0.35f, zPos + chord * 0.56f);
            const int nr = std::clamp(int(std::round(3.f * strataScale)), 2, 8);
            for (int ri = 0; ri < nr; ++ri) {
                const float rx = px - gs * 0.35f + gs * 0.70f * float(ri) / float(std::max(1, nr - 1));
                m.box(gussetMat, rx - 0.018f, yBot + 0.04f, zPos - chord * 0.60f,
                      rx + 0.018f, yBot + 0.08f, zPos + chord * 0.60f);
                m.box(gussetMat, rx - 0.018f, yTop - 0.08f, zPos - chord * 0.60f,
                      rx + 0.018f, yTop - 0.04f, zPos + chord * 0.60f);
            }
        }
        if (i < panels) {
            const float nx = x0 + pL * float(i + 1);
            const bool rising = (i < panels / 2);
            if (rising) addBeam3D(m, steelMat, {px, yBot, zPos}, {nx, yTop, zPos}, n, web * 0.88f, web * 0.88f, web * 0.44f);
            else addBeam3D(m, steelMat, {px, yTop, zPos}, {nx, yBot, zPos}, n, web * 0.88f, web * 0.88f, web * 0.44f);
            if (strata) {
                addBeam3D(m, steelMat, {px, rising ? yTop : yBot, zPos}, {nx, rising ? yBot : yTop, zPos},
                          n, web * 0.42f, web * 0.42f, web * 0.21f);
            }
        }
    }
}

inline void addSpanGirder(Mesher& m, BridgeMaterialSystem matSys, int mainMat, int secMat,
                          float x0, float x1, float W, float yDeckBot, float hMid, float hEnd0, float hEnd1,
                          bool strata, bool simplified, float strataScale) {
    const float L = x1 - x0;
    if (L < 0.4f) return;
    const int segs = (std::abs(hEnd0 - hMid) > 0.05f || std::abs(hEnd1 - hMid) > 0.05f)
                         ? (simplified ? 4 : (strata ? 24 : 10))
                         : 1;
    auto depthAt = [&](float t) -> float {
        if (t < 0.5f) {
            const float u = 1.f - t * 2.f;
            return hMid + (hEnd0 - hMid) * u * u;
        }
        const float u = (t - 0.5f) * 2.f;
        return hMid + (hEnd1 - hMid) * u * u;
    };
    if (matSys == BridgeMaterialSystem::RcPrestressed) {
        const float topW = W * 0.76f, botW = W * 0.48f, cz = W * 0.5f;
        for (int i = 0; i < segs; ++i) {
            const float t0 = float(i) / float(segs), t1 = float(i + 1) / float(segs);
            const float xa = x0 + L * t0, xb = x0 + L * t1;
            const float ha = depthAt(t0), hb = depthAt(t1);
            std::vector<P3> r0{{xa, yDeckBot - ha, cz - botW * 0.5f}, {xa, yDeckBot - ha, cz + botW * 0.5f},
                               {xa, yDeckBot, cz + topW * 0.5f}, {xa, yDeckBot, cz - topW * 0.5f}};
            std::vector<P3> r1{{xb, yDeckBot - hb, cz - botW * 0.5f}, {xb, yDeckBot - hb, cz + botW * 0.5f},
                               {xb, yDeckBot, cz + topW * 0.5f}, {xb, yDeckBot, cz - topW * 0.5f}};
            m.prism(mainMat, r0, r1);
        }
    } else if (matSys == BridgeMaterialSystem::RcPrecast) {
        const int nBeams = std::clamp(int(std::round(W / 2.2f)), 2, 10);
        const float bw = 0.42f;
        for (int bi = 0; bi < nBeams; ++bi) {
            const float bz = 0.9f + (W - 1.8f) * float(bi) / float(std::max(1, nBeams - 1));
            for (int i = 0; i < segs; ++i) {
                const float t0 = float(i) / float(segs), t1 = float(i + 1) / float(segs);
                const float xa = x0 + L * t0, xb = x0 + L * t1;
                const float ha = depthAt(t0), hb = depthAt(t1);
                std::vector<P3> r0{{xa, yDeckBot - ha, bz - bw * 0.5f}, {xa, yDeckBot - ha, bz + bw * 0.5f},
                                   {xa, yDeckBot, bz + bw * 0.5f}, {xa, yDeckBot, bz - bw * 0.5f}};
                std::vector<P3> r1{{xb, yDeckBot - hb, bz - bw * 0.5f}, {xb, yDeckBot - hb, bz + bw * 0.5f},
                                   {xb, yDeckBot, bz + bw * 0.5f}, {xb, yDeckBot, bz - bw * 0.5f}};
                m.prism(mainMat, r0, r1);
            }
            if (!simplified) {
                m.box(secMat, x0 + 0.12f, yDeckBot - hEnd0 - 0.16f, bz - 0.30f, x0 + 0.70f, yDeckBot - hEnd0, bz + 0.30f);
                m.box(secMat, x1 - 0.70f, yDeckBot - hEnd1 - 0.16f, bz - 0.30f, x1 - 0.12f, yDeckBot - hEnd1, bz + 0.30f);
            }
        }
    } else if (matSys == BridgeMaterialSystem::Timber) {
        const int nBeams = std::clamp(int(std::round(W / 1.35f)), 3, 12);
        for (int bi = 0; bi < nBeams; ++bi) {
            const float bz = 0.55f + (W - 1.1f) * float(bi) / float(std::max(1, nBeams - 1));
            m.box(mainMat, x0, yDeckBot - hMid, bz - 0.16f, x1, yDeckBot, bz + 0.16f);
        }
    } else {
        const int nGirders = std::clamp(int(std::round(W / 3.0f)), 2, 8);
        for (int gi = 0; gi < nGirders; ++gi) {
            const float gz = 0.85f + (W - 1.7f) * float(gi) / float(std::max(1, nGirders - 1));
            for (int i = 0; i < segs; ++i) {
                const float t0 = float(i) / float(segs), t1 = float(i + 1) / float(segs);
                const float xa = x0 + L * t0, xb = x0 + L * t1;
                const float ha = depthAt(t0), hb = depthAt(t1);
                std::vector<P3> w0{{xa, yDeckBot - ha, gz - 0.09f}, {xa, yDeckBot - ha, gz + 0.09f},
                                   {xa, yDeckBot, gz + 0.09f}, {xa, yDeckBot, gz - 0.09f}};
                std::vector<P3> w1{{xb, yDeckBot - hb, gz - 0.09f}, {xb, yDeckBot - hb, gz + 0.09f},
                                   {xb, yDeckBot, gz + 0.09f}, {xb, yDeckBot, gz - 0.09f}};
                m.prism(mainMat, w0, w1);
                std::vector<P3> f0{{xa, yDeckBot - ha - 0.08f, gz - 0.30f}, {xa, yDeckBot - ha - 0.08f, gz + 0.30f},
                                   {xa, yDeckBot - ha + 0.04f, gz + 0.30f}, {xa, yDeckBot - ha + 0.04f, gz - 0.30f}};
                std::vector<P3> f1{{xb, yDeckBot - hb - 0.08f, gz - 0.30f}, {xb, yDeckBot - hb - 0.08f, gz + 0.30f},
                                   {xb, yDeckBot - hb + 0.04f, gz + 0.30f}, {xb, yDeckBot - hb + 0.04f, gz - 0.30f}};
                m.prism(secMat, f0, f1);
            }
            if (!simplified) {
                const float sStep = strata ? std::clamp(1.1f / strataScale, 0.40f, 1.8f) : 3.2f;
                const int ns = std::clamp(int(L / sStep), 2, 120);
                for (int si = 1; si < ns; ++si) {
                    const float t = float(si) / float(ns), sx = x0 + L * t, sh = depthAt(t);
                    m.box(secMat, sx - 0.04f, yDeckBot - sh, gz - 0.24f, sx + 0.04f, yDeckBot, gz + 0.24f);
                }
            }
        }
    }
}

} // namespace aiverse::lib::systems::bridgeDetail
