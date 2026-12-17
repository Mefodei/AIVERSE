#pragma once
// AIVERSE mesh-fracture: exact-predicate 2D polygon utilities, Eberly hole bridging,
// and deterministic rotating-cursor ear-clipping triangulation.
// Reuses SPATIUM exact_predicates (engine/spatial/Tetrahedralization.h).
// Zero dependency on engine/render.

#include "MeshConnectivity.h"
#include "engine/spatial/Tetrahedralization.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace aiverse::geometry::fracture::cap_detail {

inline constexpr double kOrientFastFilterEps = 3.3306690738754716e-16;
inline constexpr double kSegmentLenSqEps = 1e-24;
inline constexpr double kCoordMatchTol = 1e-11;
inline constexpr double kRayDyEps = 1e-15;
inline constexpr double kRayHitMinOffset = 1e-12;
inline constexpr double kCosTieTol = 1e-12;
inline constexpr double kEarDiagTol = 1e-6;
inline constexpr double kEarDiagTolSq = kEarDiagTol * kEarDiagTol;

struct Pt2 {
    double x = 0.0;
    double y = 0.0;
    SplitVertex sample{};
    detail::PosKey key{};
};

inline int orient2(const Pt2& a, const Pt2& b, const Pt2& c) noexcept {
    const double detL = (b.x - a.x) * (c.y - a.y);
    const double detR = (b.y - a.y) * (c.x - a.x);
    const double det = detL - detR;
    const double err = (std::fabs(detL) + std::fabs(detR)) * kOrientFastFilterEps;
    if (det > err) return 1;
    if (det < -err) return -1;
    const std::array<double, 3> pa{a.x, a.y, 0.0};
    const std::array<double, 3> pb{b.x, b.y, 0.0};
    const std::array<double, 3> pc{c.x, c.y, 0.0};
    return spatial::exact_predicates::orient2dExact(pa, pb, pc, 0, 1);
}

inline double signedArea2(const std::vector<Pt2>& loop) noexcept {
    if (loop.size() < 3u) return 0.0;
    double sum = 0.0;
    const std::size_t n = loop.size();
    for (std::size_t i = 0; i < n; ++i) {
        const auto& a = loop[i];
        const auto& b = loop[(i + 1u) % n];
        sum += a.x * b.y - b.x * a.y;
    }
    return sum;
}

inline bool pointInPolygonStrict(const Pt2& q, const std::vector<Pt2>& poly) noexcept {
    bool inside = false;
    const std::size_t n = poly.size();
    for (std::size_t i = 0, j = n - 1u; i < n; j = i++) {
        const auto& a = poly[j];
        const auto& b = poly[i];
        const bool straddle = ((a.y > q.y) != (b.y > q.y));
        if (!straddle) continue;
        const double xCross = a.x + (q.y - a.y) * (b.x - a.x) / (b.y - a.y);
        if (q.x < xCross) {
            inside = !inside;
        }
    }
    return inside;
}

inline bool pointNearSegment2(const Pt2& p, const Pt2& a, const Pt2& b, double tolSq) noexcept {
    const double abx = b.x - a.x;
    const double aby = b.y - a.y;
    const double len2 = abx * abx + aby * aby;
    if (len2 <= kSegmentLenSqEps) {
        const double dx = p.x - a.x;
        const double dy = p.y - a.y;
        return (dx * dx + dy * dy) <= tolSq;
    }
    const double t = std::clamp(((p.x - a.x) * abx + (p.y - a.y) * aby) / len2, 0.0, 1.0);
    const double qx = a.x + t * abx - p.x;
    const double qy = a.y + t * aby - p.y;
    return (qx * qx + qy * qy) <= tolSq;
}

inline bool pointInTriangleClosed(const Pt2& p, const Pt2& a, const Pt2& b, const Pt2& c) noexcept {
    return orient2(a, b, p) >= 0 && orient2(b, c, p) >= 0 && orient2(c, a, p) >= 0;
}

inline bool sameCoord(const Pt2& a, const Pt2& b) noexcept {
    return a.key == b.key ||
           (std::fabs(a.x - b.x) <= kCoordMatchTol && std::fabs(a.y - b.y) <= kCoordMatchTol);
}

inline std::size_t findRightmostHoleVertex(const std::vector<Pt2>& hole) noexcept {
    std::size_t bestIdx = 0u;
    for (std::size_t i = 1u; i < hole.size(); ++i) {
        if (hole[i].x > hole[bestIdx].x ||
            (hole[i].x == hole[bestIdx].x && hole[i].y < hole[bestIdx].y)) {
            bestIdx = i;
        }
    }
    return bestIdx;
}

inline bool findPlusXRayBridgeEdge(const std::vector<Pt2>& outer,
                                   const Pt2& origin,
                                   double& outBestX,
                                   std::size_t& outBestEdge) noexcept {
    outBestX = std::numeric_limits<double>::infinity();
    outBestEdge = 0u;
    bool foundEdge = false;
    const std::size_t n = outer.size();
    for (std::size_t i = 0u; i < n; ++i) {
        const auto& a = outer[i];
        const auto& b = outer[(i + 1u) % n];
        if (!((a.y <= origin.y && b.y > origin.y) || (b.y <= origin.y && a.y > origin.y))) {
            continue;
        }
        const double dy = b.y - a.y;
        if (std::fabs(dy) <= kRayDyEps) continue;
        const double t = (origin.y - a.y) / dy;
        const double ix = a.x + t * (b.x - a.x);
        if (ix >= origin.x - kRayHitMinOffset && ix < outBestX) {
            outBestX = ix;
            outBestEdge = i;
            foundEdge = true;
        }
    }
    return foundEdge;
}

inline std::size_t selectVisibleOuterBridgeVertex(const std::vector<Pt2>& outer,
                                                  const Pt2& holeVertex,
                                                  double intersectX,
                                                  std::size_t bestEdge) noexcept {
    const std::size_t n = outer.size();
    const std::size_t e0 = bestEdge;
    const std::size_t e1 = (bestEdge + 1u) % n;
    std::size_t candidate = (outer[e0].x >= outer[e1].x) ? e0 : e1;

    Pt2 intersectPt{};
    intersectPt.x = intersectX;
    intersectPt.y = holeVertex.y;

    const int triOri = orient2(holeVertex, intersectPt, outer[candidate]);
    if (triOri == 0) {
        return candidate;
    }

    double bestCos = -2.0;
    double bestDist2 = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0u; i < n; ++i) {
        if (i == candidate || sameCoord(outer[i], outer[candidate]) || sameCoord(outer[i], holeVertex)) {
            continue;
        }
        const Pt2& prev = outer[(i + n - 1u) % n];
        const Pt2& next = outer[(i + 1u) % n];
        if (orient2(prev, outer[i], next) >= 0) continue; // Only reflex vertices can block.

        const bool inside = (triOri > 0)
            ? pointInTriangleClosed(outer[i], holeVertex, intersectPt, outer[candidate])
            : pointInTriangleClosed(outer[i], holeVertex, outer[candidate], intersectPt);
        if (!inside) continue;

        const double dx = outer[i].x - holeVertex.x;
        const double dy = outer[i].y - holeVertex.y;
        const double d2 = dx * dx + dy * dy;
        if (d2 <= kSegmentLenSqEps) continue;

        const double cosAng = dx / std::sqrt(d2);
        if (cosAng > bestCos + kCosTieTol ||
            (std::fabs(cosAng - bestCos) <= kCosTieTol && d2 < bestDist2)) {
            bestCos = cosAng;
            bestDist2 = d2;
            candidate = i;
        }
    }
    return candidate;
}

inline std::size_t findClosestOuterVertex(const std::vector<Pt2>& outer,
                                          const Pt2& target) noexcept {
    std::size_t bestIdx = 0u;
    double bestD2 = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0u; i < outer.size(); ++i) {
        const double dx = outer[i].x - target.x;
        const double dy = outer[i].y - target.y;
        const double d2 = dx * dx + dy * dy;
        if (d2 < bestD2) {
            bestD2 = d2;
            bestIdx = i;
        }
    }
    return bestIdx;
}

// Bridges a CW hole loop into a CCW outer loop using Eberly's mutually-visible vertex search
// without adding or removing any original boundary vertices (preserving exact edge parity).
inline std::vector<Pt2> bridgeHoleIntoOuter(const std::vector<Pt2>& outer,
                                            const std::vector<Pt2>& hole) {
    if (outer.size() < 3u || hole.size() < 3u) {
        return outer;
    }
    const std::size_t mIdx = findRightmostHoleVertex(hole);
    const Pt2& holeVertex = hole[mIdx];

    double bestX = 0.0;
    std::size_t bestEdge = 0u;
    const std::size_t bridgeOuterIdx = findPlusXRayBridgeEdge(outer, holeVertex, bestX, bestEdge)
        ? selectVisibleOuterBridgeVertex(outer, holeVertex, bestX, bestEdge)
        : findClosestOuterVertex(outer, holeVertex);

    std::vector<Pt2> merged;
    merged.reserve(outer.size() + hole.size() + 2u);
    for (std::size_t i = 0u; i <= bridgeOuterIdx; ++i) {
        merged.push_back(outer[i]);
    }
    const std::size_t hn = hole.size();
    for (std::size_t k = 0u; k <= hn; ++k) {
        merged.push_back(hole[(mIdx + k) % hn]);
    }
    for (std::size_t i = bridgeOuterIdx; i < outer.size(); ++i) {
        merged.push_back(outer[i]);
    }
    return merged;
}

inline bool isPolygonEar(const std::vector<Pt2>& poly,
                         const std::vector<std::size_t>& ring,
                         std::size_t pos,
                         bool allowCollinear) noexcept {
    const std::size_t m = ring.size();
    const std::size_t iPrev = ring[(pos + m - 1u) % m];
    const std::size_t iCurr = ring[pos];
    const std::size_t iNext = ring[(pos + 1u) % m];
    const Pt2& a = poly[iPrev];
    const Pt2& b = poly[iCurr];
    const Pt2& c = poly[iNext];
    const int o = orient2(a, b, c);
    if (allowCollinear ? (o < 0) : (o <= 0)) {
        return false;
    }
    if (o <= 0) {
        return true;
    }

    const double minX = std::min({a.x, b.x, c.x}) - kEarDiagTol;
    const double maxX = std::max({a.x, b.x, c.x}) + kEarDiagTol;
    const double minY = std::min({a.y, b.y, c.y}) - kEarDiagTol;
    const double maxY = std::max({a.y, b.y, c.y}) + kEarDiagTol;
    for (std::size_t k = 0u; k < m; ++k) {
        const std::size_t idx = ring[k];
        if (idx == iPrev || idx == iCurr || idx == iNext) continue;
        const Pt2& q = poly[idx];
        if (q.x < minX || q.x > maxX || q.y < minY || q.y > maxY) continue;
        if (sameCoord(q, a) || sameCoord(q, b) || sameCoord(q, c)) continue;
        if (pointInTriangleClosed(q, a, b, c) || pointNearSegment2(q, c, a, kEarDiagTolSq)) {
            return false;
        }
    }
    return true;
}

inline bool peelConvexEar(const std::vector<Pt2>& poly,
                          std::vector<std::size_t>& ring,
                          std::size_t& cursor,
                          std::vector<std::array<std::size_t, 3>>& tris) {
    const std::size_t m = ring.size();
    for (std::size_t step = 0u; step < m; ++step) {
        const std::size_t pos = (cursor + step) % m;
        if (!isPolygonEar(poly, ring, pos, false)) continue;
        tris.push_back({ring[(pos + m - 1u) % m], ring[pos], ring[(pos + 1u) % m]});
        ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(pos));
        cursor = ring.empty() ? 0u : (pos % ring.size());
        return true;
    }
    return false;
}

inline bool peelCollinearOrFallbackEar(const std::vector<Pt2>& poly,
                                       std::vector<std::size_t>& ring,
                                       std::size_t& cursor,
                                       std::vector<std::array<std::size_t, 3>>& tris) {
    const std::size_t m = ring.size();
    for (std::size_t pos = 0u; pos < m; ++pos) {
        if (!isPolygonEar(poly, ring, pos, true)) continue;
        const std::size_t ia = ring[(pos + m - 1u) % m];
        const std::size_t ib = ring[pos];
        const std::size_t ic = ring[(pos + 1u) % m];
        if (orient2(poly[ia], poly[ib], poly[ic]) > 0) {
            tris.push_back({ia, ib, ic});
        }
        ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(pos));
        cursor = ring.empty() ? 0u : (pos % ring.size());
        return true;
    }
    for (std::size_t pos = 0u; pos < m; ++pos) {
        const std::size_t ia = ring[(pos + m - 1u) % m];
        const std::size_t ib = ring[pos];
        const std::size_t ic = ring[(pos + 1u) % m];
        if (orient2(poly[ia], poly[ib], poly[ic]) <= 0) continue;
        tris.push_back({ia, ib, ic});
        ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(pos));
        cursor = ring.empty() ? 0u : (pos % ring.size());
        return true;
    }
    return false;
}

// Deterministic exact-predicate ear clipping for a CCW simple polygon (allowing bridge
// duplicate coordinates and collinear boundary vertices without ever dropping boundary verts).
inline std::vector<std::array<std::size_t, 3>> earClipPolygon(const std::vector<Pt2>& poly) {
    std::vector<std::array<std::size_t, 3>> tris;
    if (poly.size() < 3u) return tris;

    std::vector<std::size_t> ring(poly.size());
    for (std::size_t i = 0u; i < poly.size(); ++i) ring[i] = i;
    tris.reserve(poly.size() - 2u);

    std::size_t guard = ring.size() * 4u + 16u;
    std::size_t cursor = 0u;
    while (ring.size() > 3u && guard-- > 0u) {
        if (peelConvexEar(poly, ring, cursor, tris)) continue;
        if (peelCollinearOrFallbackEar(poly, ring, cursor, tris)) continue;
        break;
    }
    if (ring.size() == 3u && orient2(poly[ring[0]], poly[ring[1]], poly[ring[2]]) > 0) {
        tris.push_back({ring[0], ring[1], ring[2]});
    }
    return tris;
}

} // namespace aiverse::geometry::fracture::cap_detail
