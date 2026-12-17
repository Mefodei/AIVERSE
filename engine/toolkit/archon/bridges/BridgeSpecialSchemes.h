#pragma once
// ARCHON Bridges — Movable & Floating Strategy classes + BridgeSchemeFactory:
//   - MovableBridgeScheme (MovableBascule, MovableLift, MovableSwing)
//   - PontoonBridgeScheme (Pontoon)
//   - BridgeSchemeFactory (Factory pattern mapping BridgeScheme enum -> IBridgeScheme)
#include "BridgeFixedSchemes.h"
#include <memory>

namespace aiverse::lib::systems::bridgeDetail {

class PontoonBridgeScheme final : public IBridgeScheme {
public:
    const char* familyName() const noexcept override { return "pontoon"; }

    void build(BridgeBuilder& b) const override {
        const auto& dm = b.metrics;
        const float wY = std::max(1.2f, b.spec.waterLevel);
        const float rampLen = std::clamp(dm.L * 0.14f, 4.5f, 10.f);
        const float floatX0 = rampLen, floatX1 = dm.L - rampLen;
        const float draft = 0.85f, freeboard = 0.75f;
        const float pBot = wY - draft, pTop = wY + freeboard;
        const int nPont = std::clamp(int(std::round((floatX1 - floatX0) / 5.2f)), 2, 48);
        const float step = (floatX1 - floatX0) / float(nPont);
        const float pontW = std::min(2.6f, step * 0.52f);
        const float pontLen = dm.W + 2.8f;
        const float prow = 1.45f;
        for (int i = 0; i < nPont; ++i) {
            const float px = floatX0 + (float(i) + 0.5f) * step;
            const float hx = pontW * 0.5f;
            std::vector<P3> bot{
                {px - hx, pBot, -1.0f}, {px, pBot + 0.25f, -1.0f - prow}, {px + hx, pBot, -1.0f},
                {px + hx, pBot, dm.W + 1.0f}, {px, pBot + 0.25f, dm.W + 1.0f + prow}, {px - hx, pBot, dm.W + 1.0f}
            };
            std::vector<P3> top{
                {px - hx, pTop, -1.0f}, {px, pTop, -1.0f - prow}, {px + hx, pTop, -1.0f},
                {px + hx, pTop, dm.W + 1.0f}, {px, pTop, dm.W + 1.0f + prow}, {px - hx, pTop, dm.W + 1.0f}
            };
            b.m.prism(b.mats.mainStruct, bot, top);
            b.m.box(b.mats.accent, px - hx - 0.08f, pTop, 0.1f, px + hx + 0.08f, dm.yDeckBot, dm.W - 0.1f);
            if (!dm.simplified && (i % 3 == 0)) {
                b.m.cylinder(b.mats.accent, {px, dm.yBed, -1.0f - prow - 0.45f}, 1, 0.18f,
                             pTop + 1.6f - dm.yBed, dm.isStrata ? 12 : 6);
                b.m.cylinder(b.mats.accent, {px, dm.yBed, dm.W + 1.0f + prow + 0.45f}, 1, 0.18f,
                             pTop + 1.6f - dm.yBed, dm.isStrata ? 12 : 6);
            }
            b.out.pontoons.push_back({px, wY, dm.W * 0.5f, pontLen, pontW, draft, 22.f, draft + freeboard});
            b.addBox(px - hx, pBot, -1.0f, px + hx, pTop, dm.W + 1.0f);
        }
        b.emitDeck(0.f, dm.L);
        b.emitGirder(BridgeMaterialSystem::Steel, b.mats.accent, b.mats.steel, 0.f, dm.L, 0.34f, 0.34f, 0.34f);
        b.emitRailings(0.f, dm.L, dm.yDeck, false);
        b.addBox(0.f, dm.yDeckBot, 0.f, dm.L, dm.yDeck, dm.W);
    }
};

class MovableBridgeScheme final : public IBridgeScheme {
public:
    const char* familyName() const noexcept override { return "movable"; }

    void build(BridgeBuilder& b) const override {
        switch (b.spec.scheme) {
            case BridgeScheme::MovableLift: buildLift(b); break;
            case BridgeScheme::MovableSwing: buildSwing(b); break;
            default: buildBascule(b); break;
        }
    }

private:
    static void emitBasculeMachineryPier(BridgeBuilder& b, bool isLeft, float px, float pierW,
                                         float leafH, float pivY, float pitFloorY, float cwCapY) {
        const auto& dm = b.metrics;
        const float p0 = px - pierW * 0.5f, p1 = px + pierW * 0.5f;
        b.emitPier(px, dm.W + 0.9f, pitFloorY, pierW, true, cwCapY);
        b.m.box(b.mats.pier, p0, pitFloorY - 0.05f, -0.45f, p1, dm.yDeck + 0.12f, 0.28f);
        b.m.box(b.mats.pier, p0, pitFloorY - 0.05f, dm.W - 0.28f, p1, dm.yDeck + 0.12f, dm.W + 0.45f);
        b.m.box(b.mats.accent, p0 - 0.06f, dm.yDeck + 0.12f, -0.50f, p1 + 0.06f, dm.yDeck + 0.24f, 0.32f);
        b.m.box(b.mats.accent, p0 - 0.06f, dm.yDeck + 0.12f, dm.W - 0.32f, p1 + 0.06f, dm.yDeck + 0.24f, dm.W + 0.50f);
        const float bulk0 = isLeft ? p0 : (p1 - 0.65f), bulk1 = isLeft ? (p0 + 0.65f) : p1;
        b.m.box(b.mats.pier, bulk0, pitFloorY - 0.05f, 0.28f, bulk1, dm.yDeckBot - 0.02f, dm.W - 0.28f);
        const float front0 = isLeft ? (p1 - 0.55f) : p0, front1 = isLeft ? p1 : (p0 + 0.55f);
        b.m.box(b.mats.pier, front0, pitFloorY - 0.05f, 0.28f, front1,
                std::max(pitFloorY + 0.3f, pivY - leafH - 0.35f), dm.W - 0.28f);
        b.recordPier(px, pierW, dm.yDeck, true);
        if (!dm.isLod3) {
            const float bx0 = px - 1.55f, bx1 = px + 1.55f, bz0 = dm.W + 0.25f, bz1 = dm.W + 2.70f;
            const float pedBot = std::max(cwCapY + 0.52f, pitFloorY - 0.12f);
            const float corbBot = std::max(cwCapY + 0.48f, pedBot - 0.65f);
            if (pedBot - corbBot > 0.08f) {
                b.m.prism(b.mats.pier,
                    {{bx0 + 0.20f, corbBot, bz0}, {bx1 - 0.20f, corbBot, bz0},
                     {bx1 - 0.20f, corbBot, dm.W + 0.55f}, {bx0 + 0.20f, corbBot, dm.W + 0.55f}},
                    {{bx0, pedBot, bz0}, {bx1, pedBot, bz0}, {bx1, pedBot, bz1}, {bx0, pedBot, bz1}});
            }
            b.m.box(b.mats.pier, bx0, pedBot, bz0, bx1, dm.yDeck, bz1);
            b.m.box(b.mats.accent, bx0 - 0.08f, dm.yDeck - 0.28f, bz0 - 0.05f, bx1 + 0.08f, dm.yDeck + 0.08f, bz1 + 0.08f);
            const float tx0 = px - 1.30f, tx1 = px + 1.30f, tz0 = dm.W + 0.40f, tz1 = dm.W + 2.52f;
            const float yFloor = dm.yDeck + 0.08f, ySill = dm.yDeck + 2.75f, yHead = dm.yDeck + 4.58f, yRoof = dm.yDeck + 5.15f;
            b.m.box(b.mats.pier, tx0, yFloor, tz0, tx1, ySill, tz1);
            b.m.box(b.mats.accent, tx0 - 0.06f, ySill - 0.12f, tz0 - 0.06f, tx1 + 0.06f, ySill + 0.02f, tz1 + 0.06f);
            b.m.box(b.mats.pier, tx0, yHead, tz0, tx1, yRoof, tz1);
            b.m.box(b.mats.accent, tx0 - 0.18f, yRoof, tz0 - 0.18f, tx1 + 0.18f, yRoof + 0.42f, tz1 + 0.18f);
            const float cp = 0.32f;
            b.m.box(b.mats.pier, tx0, ySill, tz0, tx0 + cp, yHead, tz0 + cp);
            b.m.box(b.mats.pier, tx1 - cp, ySill, tz0, tx1, yHead, tz0 + cp);
            b.m.box(b.mats.pier, tx0, ySill, tz1 - cp, tx0 + cp, yHead, tz1);
            b.m.box(b.mats.pier, tx1 - cp, ySill, tz1 - cp, tx1, yHead, tz1);
            const float gIn = 0.14f;
            if (b.mats.glass >= 0)
                b.m.box(b.mats.glass, tx0 + gIn, ySill + 0.02f, tz0 + gIn, tx1 - gIn, yHead - 0.02f, tz1 - gIn);
            if (!dm.simplified) {
                const float midH = (ySill + yHead) * 0.54f;
                b.m.box(b.mats.steel, tx0 + gIn - 0.03f, midH - 0.03f, tz0 + gIn - 0.03f,
                        tx1 - gIn + 0.03f, midH + 0.03f, tz1 - gIn + 0.03f);
                b.m.box(b.mats.steel, px - 0.035f, ySill, tz0 + gIn - 0.03f, px + 0.035f, yHead, tz1 - gIn + 0.03f);
                b.m.box(b.mats.steel, tx0 + gIn - 0.03f, ySill, (tz0 + tz1) * 0.5f - 0.035f,
                        tx1 - gIn + 0.03f, yHead, (tz0 + tz1) * 0.5f + 0.035f);
                const float dx0 = px - 0.48f, dx1 = px + 0.48f, dy1 = yFloor + 2.12f;
                b.m.box(b.mats.accent, dx0 - 0.08f, yFloor, tz0 - 0.06f, dx1 + 0.08f, dy1 + 0.08f, tz0 + 0.02f);
                b.m.box(b.mats.steel, dx0, yFloor + 0.04f, tz0 - 0.08f, dx1, dy1, tz0 - 0.01f);
                b.m.box(b.mats.accent, dx1 - 0.16f, yFloor + 0.96f, tz0 - 0.12f, dx1 - 0.06f, yFloor + 1.16f, tz0 - 0.07f);
                const float lx = px + 0.68f, lz = tz1 + 0.12f;
                b.m.box(b.mats.steel, lx - 0.24f, yFloor, lz - 0.03f, lx - 0.18f, yRoof + 0.95f, lz + 0.03f);
                b.m.box(b.mats.steel, lx + 0.18f, yFloor, lz - 0.03f, lx + 0.24f, yRoof + 0.95f, lz + 0.03f);
                for (float ry = yFloor + 0.35f; ry < yRoof + 0.3f; ry += 0.34f)
                    b.m.box(b.mats.steel, lx - 0.20f, ry - 0.02f, lz - 0.025f, lx + 0.20f, ry + 0.02f, lz + 0.025f);
            }
        }
    }

    static void emitBasculeLeaf(BridgeBuilder& b, float px, float deckX0, float deckX1, float ang,
                                float leafH, float pivY, float cwReach) {
        const auto& dm = b.metrics;
        const bool isLeft = (ang >= 0.f);
        const P3 piv{px, pivY, dm.W * 0.5f};
        addRotatedBoxZ(b.m, b.mats.road, deckX0, dm.yDeckBot, 0.32f, deckX1, dm.yDeck, dm.W - 0.32f, piv, ang);
        const float gX0 = isLeft ? (px - cwReach) : deckX0;
        const float gX1 = isLeft ? deckX1 : (px + cwReach);
        addRotatedBoxZ(b.m, b.mats.accent, gX0, dm.yDeckBot - leafH, 0.36f, gX1, dm.yDeckBot, 0.74f, piv, ang);
        addRotatedBoxZ(b.m, b.mats.accent, gX0, dm.yDeckBot - leafH, dm.W - 0.74f, gX1, dm.yDeckBot, dm.W - 0.36f, piv, ang);
        if (!dm.isLod3) {
            const float spanL = std::max(0.5f, deckX1 - deckX0);
            const int nBays = std::clamp(int(std::round(spanL / 2.3f)), 2, 10);
            const float bayL = spanL / float(nBays);
            const float braceY = dm.yDeckBot - leafH * 0.68f;
            const float zA = 0.72f, zB = dm.W - 0.72f;
            for (int bi = 0; bi <= nBays; ++bi) {
                const float fx = deckX0 + float(bi) * bayL;
                addRotatedBoxZ(b.m, b.mats.steel, fx - 0.11f, braceY, zA, fx + 0.11f, dm.yDeckBot - 0.02f, zB, piv, ang);
                if (!dm.simplified && bi < nBays) {
                    const float fxNext = deckX0 + float(bi + 1) * bayL;
                    const P3 p00 = rotZ({fx, braceY + 0.08f, zA}, piv, ang);
                    const P3 p11 = rotZ({fxNext, braceY + 0.08f, zB}, piv, ang);
                    const P3 p01 = rotZ({fx, braceY + 0.08f, zB}, piv, ang);
                    const P3 p10 = rotZ({fxNext, braceY + 0.08f, zA}, piv, ang);
                    const P3 upN = rotZ({piv[0], piv[1] + 1.f, piv[2]}, piv, ang);
                    const P3 nrm{upN[0] - piv[0], upN[1] - piv[1], upN[2] - piv[2]};
                    addBeam3D(b.m, b.mats.steel, p00, p11, nrm, 0.12f, 0.10f, 0.02f);
                    addBeam3D(b.m, b.mats.steel, p01, p10, nrm, 0.12f, 0.10f, 0.02f);
                }
            }
        }
        const float cwX0 = isLeft ? (px - cwReach) : (px + 0.36f);
        const float cwX1 = isLeft ? (px - 0.36f) : (px + cwReach);
        addRotatedBoxZ(b.m, b.mats.steel, cwX0, pivY - leafH * 0.95f, 0.44f, cwX1, pivY + 0.05f, dm.W - 0.44f, piv, ang);
        b.m.cylinder(b.mats.steel, {px, pivY, -0.32f}, 2, 0.30f, dm.W + 0.64f, dm.isStrata ? 14 : 8);
        if (!dm.simplified) {
            addRotatedBoxZ(b.m, b.mats.accent, deckX0, dm.yDeck, 0.34f, deckX1, dm.yDeck + 1.02f, 0.42f, piv, ang);
            addRotatedBoxZ(b.m, b.mats.accent, deckX0, dm.yDeck, dm.W - 0.42f, deckX1, dm.yDeck + 1.02f, dm.W - 0.34f, piv, ang);
        }
    }

    static void buildBascule(BridgeBuilder& b) {
        const auto& dm = b.metrics;
        const float xA = dm.joints.size() >= 4 ? dm.joints[1] : dm.L * 0.22f;
        const float xB = dm.joints.size() >= 4 ? dm.joints[dm.joints.size() - 2] : dm.L * 0.78f;
        const float midX = (xA + xB) * 0.5f;
        const float pierW = std::clamp(dm.maxSpan * 0.16f, 3.8f, 5.8f);
        float leafH = std::clamp(dm.maxSpan * 0.048f, 0.75f, 1.65f);
        const float pivY = dm.yDeckBot - 0.32f;
        float cwReach = std::min(pierW * 0.38f, 1.85f);
        const float pitFloorY = std::max(dm.yBed + 0.40f, pivY - cwReach - 1.15f);
        const float maxSwing = std::max(0.55f, pivY - pitFloorY - 0.08f);
        const float swingR = std::hypot(cwReach, leafH * 0.95f);
        if (swingR > maxSwing) {
            const float k = maxSwing / swingR;
            cwReach = std::max(0.45f, cwReach * k);
            leafH = std::max(0.32f, leafH * k);
        }
        const float cwCapY = std::min(pitFloorY - 0.75f, std::max(b.spec.waterLevel + 0.85f, dm.yBed + 1.4f));
        const float pivL = xA + pierW * 0.24f, pivR = xB - pierW * 0.24f;

        emitBasculeMachineryPier(b, true, xA, pierW, leafH, pivY, pitFloorY, cwCapY);
        emitBasculeMachineryPier(b, false, xB, pierW, leafH, pivY, pitFloorY, cwCapY);

        const float appEndL = pivL - 0.08f, appStartR = pivR + 0.08f;
        b.emitApproachSpan(0.f, appEndL);
        b.emitApproachSpan(appStartR, dm.L);

        const float angle = b.spec.openFraction * 1.12f;
        emitBasculeLeaf(b, pivL, pivL + 0.04f, midX - 0.04f, angle, leafH, pivY, cwReach);
        emitBasculeLeaf(b, pivR, midX + 0.04f, pivR - 0.04f, -angle, leafH, pivY, cwReach);

        if (b.out.trafficPassable) {
            b.m.box(b.mats.steel, appEndL - 0.02f, dm.yDeck - 0.04f, 0.32f, pivL + 0.06f, dm.yDeck + 0.01f, dm.W - 0.32f);
            b.m.box(b.mats.steel, pivR - 0.06f, dm.yDeck - 0.04f, 0.32f, appStartR + 0.02f, dm.yDeck + 0.01f, dm.W - 0.32f);
            b.addBox(xA, dm.yDeckBot, 0.f, xB, dm.yDeck, dm.W);
        } else {
            const int barMat = b.mats.hazard >= 0 ? b.mats.hazard : b.mats.accent;
            for (float bx : {xA - pierW * 0.55f, xB + pierW * 0.55f}) {
                b.m.box(barMat, bx - 0.08f, dm.yDeck + 0.85f, 0.4f, bx + 0.08f, dm.yDeck + 1.02f, dm.W - 0.4f);
                b.addBox(bx - 0.15f, dm.yDeck, 0.f, bx + 0.15f, dm.yDeck + 1.4f, dm.W);
            }
            b.out.clearNavigationHeight = std::max(
                b.out.clearNavigationHeight, (midX - pivL) * std::sin(angle) + dm.yDeck - b.spec.waterLevel);
        }
    }

    static void buildLift(BridgeBuilder& b) {
        const auto& dm = b.metrics;
        const float xA = dm.joints.size() >= 4 ? dm.joints[1] : dm.L * 0.22f;
        const float xB = dm.joints.size() >= 4 ? dm.joints[dm.joints.size() - 2] : dm.L * 0.78f;
        const float pierW = std::clamp(dm.maxSpan * 0.10f, 2.2f, 3.8f);
        const float liftClear = std::clamp(b.spec.liftClearance, 4.f, 30.f);
        const float liftH = b.spec.openFraction * liftClear;
        const float trussH = std::clamp(dm.maxSpan / 7.5f, 3.6f, 8.5f);
        const float towerTop = dm.yDeck + liftClear + trussH + 3.5f;
        for (float px : {xA, xB}) {
            b.emitPier(px, dm.W, dm.yDeckBot, pierW, true);
            b.recordPier(px, pierW, dm.yDeckBot, true);
            const float tx0 = px - 1.2f, tx1 = px + 1.2f;
            for (float tz : {-0.35f, dm.W + 0.35f}) {
                b.m.box(b.mats.accent, tx0, dm.yDeckBot, tz - 0.28f, tx0 + 0.48f, towerTop, tz + 0.28f);
                b.m.box(b.mats.accent, tx1 - 0.48f, dm.yDeckBot, tz - 0.28f, tx1, towerTop, tz + 0.28f);
                if (!dm.simplified) {
                    const int nBr = std::max(3, int((towerTop - dm.yDeck) / 4.0f));
                    for (int bi = 0; bi < nBr; ++bi) {
                        const float by0 = dm.yDeck + float(bi) * (towerTop - dm.yDeck) / float(nBr);
                        const float by1 = dm.yDeck + float(bi + 1) * (towerTop - dm.yDeck) / float(nBr);
                        addBeam3D(b.m, b.mats.steel, {tx0 + 0.24f, by0, tz}, {tx1 - 0.24f, by1, tz}, {0, 0, 1}, 0.16f, 0.16f, 0.08f);
                        addBeam3D(b.m, b.mats.steel, {tx1 - 0.24f, by0, tz}, {tx0 + 0.24f, by1, tz}, {0, 0, 1}, 0.16f, 0.16f, 0.08f);
                    }
                }
            }
            b.m.box(b.mats.mainStruct, tx0 - 0.2f, towerTop - 1.6f, -0.6f, tx1 + 0.2f, towerTop, dm.W + 0.6f);
            const float cwY = towerTop - 4.5f - liftH;
            b.m.box(b.mats.steel, px - 0.75f, cwY - 1.6f, 0.6f, px + 0.75f, cwY + 1.6f, dm.W - 0.6f);
            for (float tz : {0.35f, dm.W - 0.35f}) {
                addCable3D(b.m, b.mats.steel, {px, towerTop - 1.0f, tz}, {px, dm.yDeck + liftH + trussH, tz},
                           0.075f, dm.isStrata ? 10 : 6);
            }
        }
        b.emitApproachSpan(0.f, xA);
        b.emitApproachSpan(xB, dm.L);

        const float sy = dm.yDeck + liftH;
        b.emitDeck(xA + 0.15f, xB - 0.15f, sy);
        b.emitTrussWall(b.mats.accent, b.mats.steel, xA + 0.2f, xB - 0.2f, sy - 0.3f, sy + trussH, 0.22f);
        b.emitTrussWall(b.mats.accent, b.mats.steel, xA + 0.2f, xB - 0.2f, sy - 0.3f, sy + trussH, dm.W - 0.22f);
        if (!dm.isLod3) {
            const int nTop = std::max(2, int((xB - xA) / 6.f));
            for (int ti = 0; ti <= nTop; ++ti) {
                const float tx = xA + 0.2f + (xB - xA - 0.4f) * float(ti) / float(nTop);
                b.m.box(b.mats.accent, tx - 0.18f, sy + trussH - 0.18f, 0.22f,
                        tx + 0.18f, sy + trussH + 0.18f, dm.W - 0.22f);
            }
        }
        if (b.out.trafficPassable) b.addBox(xA, dm.yDeckBot, 0.f, xB, dm.yDeck, dm.W);
        else b.out.clearNavigationHeight = std::max(0.f, sy - dm.deckThick - b.spec.waterLevel);
    }

    static void buildSwing(BridgeBuilder& b) {
        const auto& dm = b.metrics;
        const float midX = dm.L * 0.5f, pivotR = std::clamp(dm.W * 0.48f, 2.8f, 6.5f);
        b.m.cylinder(b.mats.pier, {midX, dm.yBed, dm.W * 0.5f}, 1, pivotR,
                     dm.yDeckBot - 0.6f - dm.yBed, dm.isStrata ? 28 : 16);
        b.m.cylinder(b.mats.accent, {midX, dm.yDeckBot - 0.6f, dm.W * 0.5f}, 1, pivotR * 0.86f,
                     0.55f, dm.isStrata ? 28 : 16);
        b.recordPier(midX, pivotR * 2.f, dm.yDeckBot, false);

        const float swingL = dm.L * 0.64f, sX0 = midX - swingL * 0.5f, sX1 = midX + swingL * 0.5f;
        b.emitApproachSpan(0.f, sX0);
        b.emitApproachSpan(sX1, dm.L);

        const float rotRad = b.spec.openFraction * 1.46f;
        const P3 piv{midX, dm.yDeck, dm.W * 0.5f};
        const float trH = std::clamp(swingL * 0.14f, 3.2f, 7.5f);
        addRotatedBoxY(b.m, b.mats.road, sX0 + 0.1f, dm.yDeckBot, 0.f, sX1 - 0.1f, dm.yDeck, dm.W, piv, rotRad);
        for (float sz : {0.25f, dm.W - 0.25f}) {
            addRotatedBoxY(b.m, b.mats.accent, sX0 + 0.2f, dm.yDeck - 0.2f, sz - 0.18f,
                           sX1 - 0.2f, dm.yDeck + 0.2f, sz + 0.18f, piv, rotRad);
            addRotatedBoxY(b.m, b.mats.accent, midX - swingL * 0.28f, dm.yDeck + trH - 0.2f, sz - 0.18f,
                           midX + swingL * 0.28f, dm.yDeck + trH + 0.2f, sz + 0.18f, piv, rotRad);
            const P3 a0 = rotY({sX0 + 0.3f, dm.yDeck, sz}, piv, rotRad);
            const P3 a1 = rotY({midX - swingL * 0.28f, dm.yDeck + trH, sz}, piv, rotRad);
            const P3 b0 = rotY({sX1 - 0.3f, dm.yDeck, sz}, piv, rotRad);
            const P3 b1 = rotY({midX + swingL * 0.28f, dm.yDeck + trH, sz}, piv, rotRad);
            addBeam3D(b.m, b.mats.accent, a0, a1, {0, 1, 0}, 0.28f, 0.28f, 0.14f);
            addBeam3D(b.m, b.mats.accent, b0, b1, {0, 1, 0}, 0.28f, 0.28f, 0.14f);
            for (int pi = -3; pi <= 3; ++pi) {
                const float vx = midX + float(pi) * (swingL * 0.09f);
                addRotatedBoxY(b.m, b.mats.steel, vx - 0.12f, dm.yDeck, sz - 0.12f,
                               vx + 0.12f, dm.yDeck + trH, sz + 0.12f, piv, rotRad);
            }
        }
        if (b.out.trafficPassable) b.addBox(sX0, dm.yDeckBot, 0.f, sX1, dm.yDeck, dm.W);
        else b.out.clearNavigationHeight = 60.f;
    }
};

// Factory pattern: resolves any of the 16 BridgeScheme values to its concrete Strategy class.
class BridgeSchemeFactory {
public:
    static std::unique_ptr<IBridgeScheme> create(BridgeScheme scheme) {
        switch (scheme) {
            case BridgeScheme::Beam:
            case BridgeScheme::ContinuousBeam:
            case BridgeScheme::Cantilever:
            case BridgeScheme::Frame:
            case BridgeScheme::FrameSuspended:
                return std::make_unique<BeamAndFrameBridgeScheme>();
            case BridgeScheme::ArchUnder:
            case BridgeScheme::ArchThrough:
                return std::make_unique<ArchBridgeScheme>();
            case BridgeScheme::TrussDeck:
            case BridgeScheme::TrussThrough:
                return std::make_unique<TrussBridgeScheme>();
            case BridgeScheme::CableStayed:
            case BridgeScheme::Suspension:
            case BridgeScheme::Combined:
                return std::make_unique<CableAndSuspensionBridgeScheme>();
            case BridgeScheme::MovableBascule:
            case BridgeScheme::MovableLift:
            case BridgeScheme::MovableSwing:
                return std::make_unique<MovableBridgeScheme>();
            case BridgeScheme::Pontoon:
                return std::make_unique<PontoonBridgeScheme>();
        }
        return std::make_unique<BeamAndFrameBridgeScheme>();
    }
};

} // namespace aiverse::lib::systems::bridgeDetail
