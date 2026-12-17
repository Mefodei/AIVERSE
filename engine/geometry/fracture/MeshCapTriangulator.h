#pragma once
// AIVERSE mesh-fracture: deterministic closed-loop assembly (supporting multiple
// disjoint contours and interior holes) and exact-predicate 2D cap triangulation.
// Delegates 2D polygon geometry, hole bridging, and ear clipping to MeshPolygon2D.h.
// Zero dependency on engine/render.
// GPU-TWIN: exempt — serial topological loop stitching, hole bridging, and exact-predicate ear clipping producing variable-size CPU mesh caps.

#include "MeshPolygon2D.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <utility>
#include <vector>

namespace aiverse::geometry::fracture {

struct CapTriangulationReport {
    uint32_t loopCount = 0;
    uint32_t holeCount = 0;
    uint32_t trianglesAdded = 0;
};

namespace cap_detail {

inline constexpr double kPlaneWeldInvQuant = 100000.0;
inline constexpr float kMinPlaneTolerance = 2e-5f;
inline constexpr double kMinContourArea2 = 1e-14;
inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTwoPi = 6.28318530717958647692;
inline constexpr double kStarWindingTol = 1e-2;
inline constexpr double kMinUvSpan = 1e-6;

struct WeldedPlaneVertices {
    std::vector<uint32_t> vertToPlaneId;
    std::vector<uint32_t> planeIdToSampleVert;
    std::vector<detail::PosKey> planeIdToKey;
};

struct DirectedCapEdge {
    uint32_t from = 0u;
    uint32_t to = 0u;
    bool used = false;
};

struct CapContour {
    std::vector<Pt2> pts;
    double area2 = 0.0;
    std::vector<std::size_t> holes;
};

struct CapUvFrame {
    Vec3f uAxis{};
    Vec3f vAxis{};
    Vec3f uvOrigin{};
    float invSpanU = 1.f;
    float invSpanV = 1.f;
};

inline SplitVertex makeCapVertex(const SplitVertex& src,
                                 const Vec3f& capNormal,
                                 const CapUvFrame& uvFrame,
                                 const CapPolicy& policy) noexcept {
    SplitVertex v = src;
    v.normal = capNormal;
    v.tangent = {uvFrame.uAxis[0], uvFrame.uAxis[1], uvFrame.uAxis[2], 1.f};
    const Vec3f rel = detail::vSub(src.pos, uvFrame.uvOrigin);
    float u = detail::vDot(rel, uvFrame.uAxis);
    float w = detail::vDot(rel, uvFrame.vAxis);
    if (policy.uvMode == CapUvMode::NormalizedBounds) {
        u *= uvFrame.invSpanU;
        w *= uvFrame.invSpanV;
    }
    v.uv = {u * policy.uvScale + policy.uvOffset[0], w * policy.uvScale + policy.uvOffset[1]};
    v.color = policy.capVertexColor;
    if (policy.skinTransfer == SkinWeightTransfer::RigidUnweighted) {
        v.joints = {0, 0, 0, 0};
        v.weights = {0, 0, 0, 0};
    } else if (policy.skinTransfer == SkinWeightTransfer::NearestDominantJoint && src.hasSkinning()) {
        uint8_t bestJ = 0u, bestW = 0u;
        for (int i = 0; i < 4; ++i) {
            if (src.weights[size_t(i)] > bestW) {
                bestW = src.weights[size_t(i)];
                bestJ = src.joints[size_t(i)];
            }
        }
        v.joints = {bestJ, 0, 0, 0};
        v.weights = {bestW > 0u ? uint8_t(255u) : uint8_t(0u), 0, 0, 0};
    }
    v.flags = static_cast<uint8_t>(kSplitVertexCap | kSplitVertexSeam);
    return v;
}

inline WeldedPlaneVertices weldPlaneVertices(const SplitMesh& mesh,
                                             const CutPlane& plane,
                                             float planeTol) {
    WeldedPlaneVertices out{};
    std::vector<std::pair<detail::PosKey, uint32_t>> planeVerts;
    planeVerts.reserve(64u);
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        if (std::fabs(plane.signedDistance(mesh.vertices[i].pos)) <= planeTol) {
            planeVerts.emplace_back(
                detail::makePosKey(mesh.vertices[i].pos, kPlaneWeldInvQuant),
                static_cast<uint32_t>(i));
        }
    }
    if (planeVerts.size() < 3u) {
        return out;
    }
    std::sort(planeVerts.begin(), planeVerts.end());

    out.vertToPlaneId.assign(mesh.vertices.size(), UINT32_MAX);
    out.planeIdToSampleVert.reserve(planeVerts.size());
    out.planeIdToKey.reserve(planeVerts.size());
    for (std::size_t i = 0u; i < planeVerts.size(); ++i) {
        if (i == 0u || planeVerts[i].first != planeVerts[i - 1u].first) {
            out.planeIdToKey.push_back(planeVerts[i].first);
            out.planeIdToSampleVert.push_back(planeVerts[i].second);
        }
        out.vertToPlaneId[planeVerts[i].second] =
            static_cast<uint32_t>(out.planeIdToSampleVert.size() - 1u);
    }
    return out;
}

inline std::vector<DirectedCapEdge> extractBoundaryEdges(const SplitMesh& mesh,
                                                         const WeldedPlaneVertices& welded) {
    struct RawEdge {
        uint32_t lo;
        uint32_t hi;
        int8_t dir; // +1 for (lo->hi), -1 for (hi->lo)
    };
    const std::size_t triCount = mesh.triangleCount();
    const std::size_t numPlaneIds = welded.planeIdToSampleVert.size();
    std::vector<RawEdge> rawEdges;
    rawEdges.reserve(numPlaneIds * 4u);

    for (std::size_t t = 0; t < triCount; ++t) {
        const uint32_t p[3] = {
            welded.vertToPlaneId[mesh.indices[3u * t + 0u]],
            welded.vertToPlaneId[mesh.indices[3u * t + 1u]],
            welded.vertToPlaneId[mesh.indices[3u * t + 2u]]
        };
        for (int e = 0; e < 3; ++e) {
            const uint32_t a = p[e];
            const uint32_t b = p[(e + 1) % 3];
            if (a == UINT32_MAX || b == UINT32_MAX || a == b) continue;
            rawEdges.push_back(a < b ? RawEdge{a, b, +1} : RawEdge{b, a, -1});
        }
    }
    if (rawEdges.size() < 3u) {
        return {};
    }
    std::sort(rawEdges.begin(), rawEdges.end(), [](const RawEdge& lhs, const RawEdge& rhs) {
        return lhs.lo != rhs.lo ? lhs.lo < rhs.lo : lhs.hi < rhs.hi;
    });

    // Reduce net balance per undirected pair; unmatched mesh edges become reversed cap edges.
    std::vector<DirectedCapEdge> capEdges;
    capEdges.reserve(numPlaneIds * 2u);
    for (std::size_t i = 0u; i < rawEdges.size();) {
        const uint32_t lo = rawEdges[i].lo;
        const uint32_t hi = rawEdges[i].hi;
        int32_t net = 0;
        while (i < rawEdges.size() && rawEdges[i].lo == lo && rawEdges[i].hi == hi) {
            net += rawEdges[i].dir;
            ++i;
        }
        if (net > 0) {
            for (int32_t c = 0; c < net; ++c) capEdges.push_back({hi, lo, false});
        } else if (net < 0) {
            for (int32_t c = 0; c < -net; ++c) capEdges.push_back({lo, hi, false});
        }
    }
    return capEdges;
}

inline std::vector<Pt2> projectPlaneVertices(const SplitMesh& mesh,
                                             const WeldedPlaneVertices& welded,
                                             const CutPlane& plane,
                                             const Vec3f& uAxis,
                                             const Vec3f& vAxis) {
    const std::size_t numPlaneIds = welded.planeIdToSampleVert.size();
    std::vector<Pt2> pts(numPlaneIds);
    for (std::size_t id = 0u; id < numPlaneIds; ++id) {
        const SplitVertex& sv = mesh.vertices[welded.planeIdToSampleVert[id]];
        const double rx = double(sv.pos[0]) - double(plane.point[0]);
        const double ry = double(sv.pos[1]) - double(plane.point[1]);
        const double rz = double(sv.pos[2]) - double(plane.point[2]);
        pts[id].x = rx * double(uAxis[0]) + ry * double(uAxis[1]) + rz * double(uAxis[2]);
        pts[id].y = rx * double(vAxis[0]) + ry * double(vAxis[1]) + rz * double(vAxis[2]);
        pts[id].sample = sv;
        pts[id].key = welded.planeIdToKey[id];
    }
    return pts;
}

inline std::size_t selectNextLoopEdge(const std::vector<Pt2>& planePts,
                                      const std::vector<DirectedCapEdge>& capEdges,
                                      const std::vector<std::size_t>& outEdges,
                                      uint32_t fromId,
                                      uint32_t nextId,
                                      uint32_t ob,
                                      uint32_t oe) noexcept {
    if (ob == oe) return capEdges.size();
    if (oe - ob == 1u) {
        return capEdges[outEdges[ob]].used ? capEdges.size() : outEdges[ob];
    }
    const Pt2& prevPt = planePts[fromId];
    const Pt2& curPt = planePts[nextId];
    const double inAng = std::atan2(curPt.y - prevPt.y, curPt.x - prevPt.x);
    std::size_t chosen = capEdges.size();
    double bestTurn = 1e30;
    for (uint32_t k = ob; k < oe; ++k) {
        const std::size_t cand = outEdges[k];
        if (capEdges[cand].used) continue;
        const Pt2& toPt = planePts[capEdges[cand].to];
        double turn = std::atan2(toPt.y - curPt.y, toPt.x - curPt.x) - inAng;
        while (turn <= -kPi) turn += kTwoPi;
        while (turn > kPi) turn -= kTwoPi;
        if (turn < bestTurn) {
            bestTurn = turn;
            chosen = cand;
        }
    }
    return chosen;
}

inline std::vector<std::vector<Pt2>> stitchClosedContours(const std::vector<Pt2>& planePts,
                                                          std::vector<DirectedCapEdge>& capEdges) {
    const std::size_t numPlaneIds = planePts.size();
    std::vector<uint32_t> outHead(numPlaneIds + 1u, 0u);
    for (const auto& edge : capEdges) {
        ++outHead[edge.from + 1u];
    }
    for (std::size_t id = 0u; id < numPlaneIds; ++id) {
        outHead[id + 1u] += outHead[id];
    }
    std::vector<uint32_t> outCursor(outHead.begin(), outHead.end());
    std::vector<std::size_t> outEdges(capEdges.size(), 0u);
    for (std::size_t i = 0; i < capEdges.size(); ++i) {
        outEdges[outCursor[capEdges[i].from]++] = i;
    }

    std::vector<std::vector<Pt2>> loops;
    for (std::size_t startIdx = 0; startIdx < capEdges.size(); ++startIdx) {
        if (capEdges[startIdx].used) continue;
        std::vector<Pt2> loop;
        std::size_t curEdge = startIdx;
        const uint32_t startId = capEdges[startIdx].from;
        std::size_t guard = capEdges.size() + 2u;
        bool closed = false;

        while (guard-- > 0u) {
            capEdges[curEdge].used = true;
            const uint32_t fromId = capEdges[curEdge].from;
            const uint32_t nextId = capEdges[curEdge].to;
            loop.push_back(planePts[fromId]);
            if (nextId == startId) {
                closed = true;
                break;
            }
            const std::size_t chosen = selectNextLoopEdge(
                planePts, capEdges, outEdges, fromId, nextId, outHead[nextId], outHead[nextId + 1u]);
            if (chosen == capEdges.size()) break;
            curEdge = chosen;
        }
        if (closed && loop.size() >= 3u) {
            loops.push_back(std::move(loop));
        }
    }
    return loops;
}

inline void partitionContoursAndHoles(std::vector<std::vector<Pt2>>& loops,
                                      std::vector<CapContour>& outers,
                                      std::vector<std::vector<Pt2>>& holes) {
    for (auto& lp : loops) {
        const double a2 = signedArea2(lp);
        if (a2 > kMinContourArea2) {
            outers.push_back({std::move(lp), a2, {}});
        } else if (a2 < -kMinContourArea2) {
            holes.push_back(std::move(lp));
        }
    }
    for (std::size_t h = 0u; h < holes.size(); ++h) {
        std::size_t bestOuter = outers.size();
        double bestArea = std::numeric_limits<double>::infinity();
        for (std::size_t o = 0u; o < outers.size(); ++o) {
            if (outers[o].area2 < bestArea && pointInPolygonStrict(holes[h][0], outers[o].pts)) {
                bestArea = outers[o].area2;
                bestOuter = o;
            }
        }
        if (bestOuter < outers.size()) {
            outers[bestOuter].holes.push_back(h);
        }
    }
}

inline CapUvFrame computeCapUvFrame(const std::vector<CapContour>& outers,
                                    const CutPlane& plane,
                                    const Vec3f& uAxis,
                                    const Vec3f& vAxis,
                                    const CapPolicy& policy) noexcept {
    double minU = std::numeric_limits<double>::infinity();
    double maxU = -std::numeric_limits<double>::infinity();
    double minV = std::numeric_limits<double>::infinity();
    double maxV = -std::numeric_limits<double>::infinity();
    for (const auto& c : outers) {
        for (const auto& p : c.pts) {
            minU = std::min(minU, p.x);
            maxU = std::max(maxU, p.x);
            minV = std::min(minV, p.y);
            maxV = std::max(maxV, p.y);
        }
    }
    CapUvFrame frame{};
    frame.uAxis = uAxis;
    frame.vAxis = vAxis;
    frame.uvOrigin = (policy.uvMode == CapUvMode::PlanarWorld)
        ? Vec3f{0.f, 0.f, 0.f}
        : (policy.uvMode == CapUvMode::NormalizedBounds
               ? detail::vAdd(plane.point,
                              detail::vAdd(detail::vScale(uAxis, float(minU)),
                                           detail::vScale(vAxis, float(minV))))
               : plane.point);
    frame.invSpanU = (maxU > minU + kMinUvSpan) ? float(1.0 / (maxU - minU)) : 1.f;
    frame.invSpanV = (maxV > minV + kMinUvSpan) ? float(1.0 / (maxV - minV)) : 1.f;
    return frame;
}

inline bool tryEmitStarShapedCap(SplitMesh& mesh,
                                 const CapContour& contour,
                                 const Vec3f& capOutwardNormal,
                                 const CapUvFrame& uvFrame,
                                 const CapPolicy& policy,
                                 CapTriangulationReport& report) {
    if (!contour.holes.empty() || contour.pts.size() < 3u) {
        return false;
    }
    const std::size_t m = contour.pts.size();
    double cx = 0.0, cy = 0.0;
    Vec3f cPos{0.f, 0.f, 0.f};
    for (std::size_t i = 0u; i < m; ++i) {
        cx += contour.pts[i].x;
        cy += contour.pts[i].y;
        cPos = detail::vAdd(cPos, contour.pts[i].sample.pos);
    }
    Pt2 centerPt{};
    centerPt.x = cx / double(m);
    centerPt.y = cy / double(m);

    double totalAngle = 0.0;
    for (std::size_t i = 0u; i < m; ++i) {
        const auto& a = contour.pts[i];
        const auto& b = contour.pts[(i + 1u) % m];
        if (orient2(centerPt, a, b) <= 0) return false;
        const double ax = a.x - centerPt.x, ay = a.y - centerPt.y;
        const double bx = b.x - centerPt.x, by = b.y - centerPt.y;
        totalAngle += std::atan2(ax * by - ay * bx, ax * bx + ay * by);
    }
    if (std::fabs(totalAngle - kTwoPi) >= kStarWindingTol) {
        return false;
    }

    SplitVertex centerSample = contour.pts[0].sample;
    centerSample.pos = detail::vScale(cPos, 1.f / float(m));
    const uint32_t centerIdx = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back(makeCapVertex(centerSample, capOutwardNormal, uvFrame, policy));

    const uint32_t baseRing = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.reserve(mesh.vertices.size() + m);
    for (std::size_t i = 0u; i < m; ++i) {
        mesh.vertices.push_back(makeCapVertex(contour.pts[i].sample, capOutwardNormal, uvFrame, policy));
    }
    for (std::size_t i = 0u; i < m; ++i) {
        mesh.indices.push_back(centerIdx);
        mesh.indices.push_back(baseRing + static_cast<uint32_t>(i));
        mesh.indices.push_back(baseRing + static_cast<uint32_t>((i + 1u) % m));
        mesh.triMaterialSlots.push_back(policy.capMaterialSlot);
        mesh.triIsCap.push_back(1u);
        ++report.trianglesAdded;
    }
    return true;
}

inline void emitEarClippedCap(SplitMesh& mesh,
                              CapContour& contour,
                              const std::vector<std::vector<Pt2>>& holes,
                              const Vec3f& capOutwardNormal,
                              const CapUvFrame& uvFrame,
                              const CapPolicy& policy,
                              CapTriangulationReport& report) {
    std::sort(contour.holes.begin(), contour.holes.end(), [&](std::size_t ha, std::size_t hb) {
        auto maxX = [](const std::vector<Pt2>& h) {
            double mx = -std::numeric_limits<double>::infinity();
            for (const auto& p : h) mx = std::max(mx, p.x);
            return mx;
        };
        const double xa = maxX(holes[ha]);
        const double xb = maxX(holes[hb]);
        return xa != xb ? xa > xb : ha < hb;
    });

    std::vector<Pt2> poly = contour.pts;
    for (std::size_t hIdx : contour.holes) {
        poly = bridgeHoleIntoOuter(poly, holes[hIdx]);
    }
    const auto tris = earClipPolygon(poly);
    if (tris.empty()) return;

    std::map<detail::PosKey, uint32_t> capVertMap;
    std::vector<uint32_t> polyToVert(poly.size(), 0u);
    for (std::size_t i = 0u; i < poly.size(); ++i) {
        const auto it = capVertMap.find(poly[i].key);
        if (it != capVertMap.end()) {
            polyToVert[i] = it->second;
            continue;
        }
        const uint32_t newIdx = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back(makeCapVertex(poly[i].sample, capOutwardNormal, uvFrame, policy));
        capVertMap.emplace(poly[i].key, newIdx);
        polyToVert[i] = newIdx;
    }

    for (const auto& tri : tris) {
        const uint32_t i0 = polyToVert[tri[0]];
        const uint32_t i1 = polyToVert[tri[1]];
        const uint32_t i2 = polyToVert[tri[2]];
        if (i0 == i1 || i1 == i2 || i2 == i0) continue;
        mesh.indices.push_back(i0);
        mesh.indices.push_back(i1);
        mesh.indices.push_back(i2);
        mesh.triMaterialSlots.push_back(policy.capMaterialSlot);
        mesh.triIsCap.push_back(1u);
        ++report.trianglesAdded;
    }
}

inline void emitTriangulatedCap(SplitMesh& mesh,
                                std::vector<CapContour>& outers,
                                const std::vector<std::vector<Pt2>>& holes,
                                const Vec3f& capOutwardNormal,
                                const CapUvFrame& uvFrame,
                                const CapPolicy& policy,
                                CapTriangulationReport& report) {
    for (auto& contour : outers) {
        if (!tryEmitStarShapedCap(mesh, contour, capOutwardNormal, uvFrame, policy, report)) {
            emitEarClippedCap(mesh, contour, holes, capOutwardNormal, uvFrame, policy, report);
        }
    }
}

} // namespace cap_detail

// Extracts every unmatched directed boundary edge on `plane` from `mesh`, stitches them into
// closed 2D contours/holes, triangulates them, and appends cap triangles directly into `mesh`.
// `capOutwardNormal` must be `+plane.normal` for the negative half and `-plane.normal` for the
// positive half. Automatically handles coplanar faces, concave L-shapes, and hollow holes.
inline CapTriangulationReport capOpenPlaneBoundary(SplitMesh& mesh,
                                                   const CutPlane& plane,
                                                   const Vec3f& capOutwardNormal,
                                                   const CapPolicy& policy,
                                                   float planeEps = 1e-4f) {
    CapTriangulationReport report{};
    if (!policy.generateCaps || mesh.empty()) {
        return report;
    }

    const std::size_t triCount = mesh.triangleCount();
    const float planeTol = std::max(planeEps, cap_detail::kMinPlaneTolerance);
    const auto welded = cap_detail::weldPlaneVertices(mesh, plane, planeTol);
    if (welded.planeIdToSampleVert.size() < 3u) {
        return report;
    }

    auto capEdges = cap_detail::extractBoundaryEdges(mesh, welded);
    if (capEdges.size() < 3u) {
        return report;
    }

    Vec3f uAxis{}, vAxis{};
    detail::buildOrthonormalBasis(capOutwardNormal, uAxis, vAxis);
    const auto planePts = cap_detail::projectPlaneVertices(mesh, welded, plane, uAxis, vAxis);
    auto loops = cap_detail::stitchClosedContours(planePts, capEdges);
    if (loops.empty()) {
        return report;
    }

    std::vector<cap_detail::CapContour> outers;
    std::vector<std::vector<cap_detail::Pt2>> holes;
    cap_detail::partitionContoursAndHoles(loops, outers, holes);
    report.loopCount = static_cast<uint32_t>(outers.size() + holes.size());
    report.holeCount = static_cast<uint32_t>(holes.size());
    if (outers.empty()) {
        return report;
    }

    const auto uvFrame = cap_detail::computeCapUvFrame(outers, plane, uAxis, vAxis, policy);
    if (mesh.triMaterialSlots.size() < triCount) {
        mesh.triMaterialSlots.resize(triCount, 0u);
    }
    if (mesh.triIsCap.size() < triCount) {
        mesh.triIsCap.resize(triCount, 0u);
    }

    cap_detail::emitTriangulatedCap(mesh, outers, holes, capOutwardNormal, uvFrame, policy, report);
    return report;
}

} // namespace aiverse::geometry::fracture
