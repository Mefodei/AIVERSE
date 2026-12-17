// Navigation-mesh generation from triangle geometry (NAV stage 2b, docs/nav.md "Generation").
//
// Recast-style pipeline on an exact integer lattice, so the CPU result and its GPU twin
// (GpuNavGeneration.h) agree bit for bit:
//   1. snap      - triangles to an integer lattice (sub steps per column horizontally, cellHeight units
//                  vertically); triangles steeper than the agent slope keep only their solid (area 0).
//   2. raster    - per column the exact y range of every triangle clipped to the column square
//                  (vertices, edge/side crossings, covered corners), merged in triangle order into solid
//                  spans (Recast rcAddSpan rules, area merge within agentClimb).
//   3. filters   - low hanging obstacles, ledges, low height (Recast rules, one column at a time).
//   4. open      - walkable open spans (floor y, clearance h) and area boxes (GenBox: area 0 blocks, e.g.
//                  dynamic obstacles; other values retag the area).
//   5. connect   - first neighbour span reachable with agentHeight headroom and agentClimb step.
//   6. erosion   - agent radius: chamfer distance (2 orthogonal, 3 diagonal) to the nearest unwalkable or
//                  disconnected span; spans closer than 2 * radius become unwalkable. Defined as the unique
//                  fixpoint (CPU Gauss-Seidel, GPU Jacobi give the same values).
//   7. regions   - connected walkable spans of one tile and one area (both ways connected); region id = 1 +
//                  smallest span slot of the region.
//   8. contours  - boundary edges of every region walked like Recast walkContour; each loop is led by its
//                  smallest edge key and simplified (region changes are kept, wall runs Douglas-Peucker with
//                  contourError quarter columns).
//   9. mesh      - nav::Mesh over the walkable spans (rectangles, portals, A*, funnel; off-mesh links via
//                  Mesh::setLinks). Tiles of nav::Mesh equal generation tiles.
// NavMeshBuilder keeps every stage and rebuilds only the windows a change can reach (dynamic obstacles,
// geometry edits); the incremental result equals a fresh build (digest()).
//
// Every stage writes one uint32 array with a fixed layout (GenLayout) shared with the GPU twin.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "engine/core/Fixed.h"
#include "engine/core/Hash.h"
#include "engine/nav/NavMesh.h"

namespace aiverse::nav {

inline constexpr uint8_t kGenNullArea = 0;          // not walkable
inline constexpr uint32_t kGenNone = 0xffffffffu;
inline constexpr uint32_t kGenNoCon = 0xffu;
inline constexpr int32_t kGenLattice = 8192;        // |snapped coordinate| limit (exact 32-bit math)
inline constexpr int32_t kGenSky = 0xffff;          // top of the last span of a column
inline constexpr uint32_t kGenMaxSlots = 32;        // solid spans per column (GenConfig::maxSpans)

struct GenTriangle { Vec3 a, b, c; uint8_t area = 1; };   // area 0: solid only (never walkable)
struct GenBox { Vec3 min, max; uint8_t area = kGenNullArea; };

struct GenConfig {
    Real originX, originY, originZ;               // corner of column (0, 0), height 0
    int32_t width = 0, depth = 0;                  // columns
    Real cell = Real::fromRatio(1, 2);           // column size
    Real cellHeight = Real::fromRatio(1, 4);     // voxel height
    int32_t sub = 4;                               // lattice steps per column (even, 2..16)
    int32_t height = 4096;                         // voxels above originY (<= 8191)
    int32_t agentHeight = 8, agentClimb = 2;       // voxels
    int32_t agentRadius = 1;                       // columns (0: no erosion)
    int32_t slopeRise = 1, slopeRun = 1;           // steepest walkable slope rise/run (1/1 = 45 degrees)
    int32_t tile = 32;                             // regions, contours and mesh rectangles stay in a tile
    uint32_t maxSpans = 16;                        // solid spans per column; more fails the build
    int32_t contourError = 5;                      // contour simplification, quarter columns
    bool filterLowHanging = true, filterLedges = true, filterLowHeight = true;
};

struct AgentClass { int32_t height = 8, climb = 2, radius = 1; };   // generation voxels / columns
inline GenConfig withAgent(GenConfig c, const AgentClass& a) { c.agentHeight = a.height; c.agentClimb = a.climb; c.agentRadius = a.radius; return c; }

struct GenVertex { int32_t x = 0, y = 0, z = 0; };
// Snapped input shared by CPU and GPU: vertices, triangles (a, b, c, walkable area), boxes (lattice).
struct GenInput {
    std::vector<GenVertex> verts;
    std::vector<std::array<uint32_t, 4>> tris;
    std::vector<std::array<int32_t, 8>> boxes;   // x0, y0, z0, x1, y1, z1, area, 0 (inclusive)
};

// Word layout of every stage (CPU vector == GPU buffer). N columns, S = N * K slots, E = 4 * S edges.
struct GenLayout {
    uint64_t width = 0, depth = 0, K = 0;
    uint64_t N() const { return width * depth; }
    uint64_t S() const { return N() * K; }
    uint64_t E() const { return 4 * S(); }
    uint64_t scnt() const { return 0; }                     // solid span count per column
    uint64_t solid() const { return N(); }                  // 2 words per slot: smin | smax << 16, raw area | filtered << 8
    uint64_t ocnt() const { return N() + 2 * S(); }         // open span count per column
    uint64_t open() const { return 2 * N() + 2 * S(); }     // y | h << 16
    uint64_t oarea() const { return 2 * N() + 3 * S(); }
    uint64_t con() const { return 2 * N() + 4 * S(); }      // 4 x 8 bits (0xff none), direction d at bits 8d
    uint64_t farea() const { return 2 * N() + 5 * S(); }    // area after erosion (what regions and the mesh use)
    uint64_t dist(int k) const { return 2 * N() + uint64_t(6 + k) * S(); }
    uint64_t reg(int k) const { return 2 * N() + uint64_t(8 + k) * S(); }
    uint64_t edges() const { return 2 * N() + 10 * S(); }
    uint64_t enext() const { return edges(); }               // next boundary edge of the loop (kGenNone: no edge)
    uint64_t jmp(int k) const { return edges() + uint64_t(1 + 2 * k) * E(); }
    uint64_t lead(int k) const { return edges() + uint64_t(2 + 2 * k) * E(); }   // loop leader (smallest key)
    uint64_t evtx() const { return edges() + 5 * E(); }      // vertex x | z << 16
    uint64_t ey() const { return edges() + 6 * E(); }
    uint64_t enr() const { return edges() + 7 * E(); }       // region across the edge
    uint64_t ekept() const { return edges() + 8 * E(); }     // 1: simplified contour vertex
    uint64_t total() const { return edges() + 9 * E(); }
};

// Rectangle of columns, inclusive.
struct GenWindow {
    int32_t x0 = 0, z0 = 0, x1 = -1, z1 = -1;
    bool empty() const { return x0 > x1 || z0 > z1; }
    GenWindow grow(int32_t r, int32_t w, int32_t d) const {
        if (empty()) return *this;
        return {std::max(0, x0 - r), std::max(0, z0 - r), std::min(w - 1, x1 + r), std::min(d - 1, z1 + r)};
    }
    GenWindow tiles(int32_t t, int32_t w, int32_t d) const {
        if (empty()) return *this;
        return {x0 / t * t, z0 / t * t, std::min(w - 1, (x1 / t + 1) * t - 1), std::min(d - 1, (z1 / t + 1) * t - 1)};
    }
    GenWindow unite(const GenWindow& o) const {
        if (empty()) return o;
        if (o.empty()) return *this;
        return {std::min(x0, o.x0), std::min(z0, o.z0), std::max(x1, o.x1), std::max(z1, o.z1)};
    }
};
// Windows of every stage for a change in `r` (raster: geometry changed; else only areas/boxes).
struct GenWindows { GenWindow raster, filter, open, connect, erode, tiles; };
inline GenWindows genWindows(const GenConfig& c, GenWindow r, bool raster) {
    GenWindows w;
    const int32_t W = c.width, D = c.depth;
    w.raster = raster ? r : GenWindow{};
    w.filter = raster ? r.grow(1, W, D) : GenWindow{};
    w.open = raster ? r.grow(1, W, D) : r;
    w.connect = raster ? r.grow(2, W, D) : GenWindow{};
    // erosion: init looks one column out, values reach radius columns (cost >= 2 per step, capped at 2r).
    const GenWindow changed = raster ? w.connect : w.open;
    w.erode = changed.grow(1 + (c.agentRadius > 0 ? c.agentRadius + 1 : 0), W, D);
    w.tiles = w.erode.grow(1, W, D).tiles(c.tile, W, D);
    return w;
}

namespace gen_detail {
inline int64_t floorDiv(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }   // b > 0
inline int64_t ceilDiv(int64_t a, int64_t b) { return -floorDiv(-a, b); }
inline int64_t roundDiv(int64_t a, int64_t b) { return floorDiv(2 * a + b, 2 * b); }
inline constexpr int kDx[4] = {-1, 0, 1, 0};
inline constexpr int kDz[4] = {0, 1, 0, -1};

// Unsigned 64 x 64 -> 128 compare helper (portable, no __int128).
struct U128 { uint64_t hi = 0, lo = 0; };
inline U128 mul128(uint64_t a, uint64_t b) {
    const uint64_t aL = a & 0xffffffffu, aH = a >> 32, bL = b & 0xffffffffu, bH = b >> 32;
    const uint64_t ll = aL * bL, lh = aL * bH, hl = aH * bL, hh = aH * bH;
    const uint64_t mid = (ll >> 32) + (lh & 0xffffffffu) + (hl & 0xffffffffu);
    return {hh + (lh >> 32) + (hl >> 32) + (mid >> 32), (ll & 0xffffffffu) | (mid << 32)};
}
inline bool le128(U128 a, U128 b) { return a.hi != b.hi ? a.hi < b.hi : a.lo <= b.lo; }

// Exact y range of triangle V clipped to the lattice square [X0, X1] x [Z0, Z1] (inclusive).
inline bool triangleRange(const GenVertex* V, int32_t X0, int32_t X1, int32_t Z0, int32_t Z1, int32_t& lo, int32_t& hi) {
    const int32_t minX = std::min({V[0].x, V[1].x, V[2].x}), maxX = std::max({V[0].x, V[1].x, V[2].x});
    const int32_t minZ = std::min({V[0].z, V[1].z, V[2].z}), maxZ = std::max({V[0].z, V[1].z, V[2].z});
    if (maxX < X0 || minX > X1 || maxZ < Z0 || minZ > Z1) return false;
    int64_t l = INT32_MAX, h = INT32_MIN;
    bool any = false;
    auto take = [&](int64_t a, int64_t b) { l = std::min(l, a); h = std::max(h, b); any = true; };
    for (int k = 0; k < 3; ++k)
        if (V[k].x >= X0 && V[k].x <= X1 && V[k].z >= Z0 && V[k].z <= Z1) take(V[k].y, V[k].y);
    for (int k = 0; k < 3; ++k) {
        const GenVertex& A = V[k];
        const GenVertex& B = V[(k + 1) % 3];
        for (int axis = 0; axis < 2; ++axis) {   // 0: lines x = X0, X1; 1: lines z = Z0, Z1
            const int32_t a = axis ? A.z : A.x, b = axis ? B.z : B.x;
            if (a == b) continue;
            const GenVertex& P = a < b ? A : B;
            const GenVertex& Q = a < b ? B : A;
            const int32_t pu = axis ? P.z : P.x, qu = axis ? Q.z : Q.x;
            const int32_t pv = axis ? P.x : P.z, qv = axis ? Q.x : Q.z;
            const int32_t den = qu - pu;
            const int32_t vlo = axis ? X0 : Z0, vhi = axis ? X1 : Z1;
            for (int side = 0; side < 2; ++side) {
                const int32_t line = axis ? (side ? Z1 : Z0) : (side ? X1 : X0);
                if (line < pu || line > qu) continue;
                const int32_t num = line - pu;
                const int32_t vn = pv * den + (qv - pv) * num;
                if (vn < vlo * den || vn > vhi * den) continue;
                const int32_t yn = P.y * den + (Q.y - P.y) * num;
                take(floorDiv(yn, den), ceilDiv(yn, den));
            }
        }
    }
    const GenVertex &A = V[0], &B = V[1], &C = V[2];
    for (int c = 0; c < 4; ++c) {
        const int32_t px = (c & 1) ? X1 : X0, pz = (c & 2) ? Z1 : Z0;
        int32_t w0 = (C.x - B.x) * (pz - B.z) - (C.z - B.z) * (px - B.x);
        int32_t w1 = (A.x - C.x) * (pz - C.z) - (A.z - C.z) * (px - C.x);
        int32_t w2 = (B.x - A.x) * (pz - A.z) - (B.z - A.z) * (px - A.x);
        int32_t area = w0 + w1 + w2;
        if (area == 0) break;
        if (area < 0) { w0 = -w0; w1 = -w1; w2 = -w2; area = -area; }
        if (w0 < 0 || w1 < 0 || w2 < 0) continue;
        const int64_t num = int64_t(w0) * A.y + int64_t(w1) * B.y + int64_t(w2) * C.y;
        take(floorDiv(num, area), ceilDiv(num, area));
    }
    if (!any) return false;
    lo = int32_t(l); hi = int32_t(h);
    return true;
}

struct SpanCol { uint32_t n = 0; std::array<uint32_t, kGenMaxSlots + 1> smin{}, smax{}, area{}; };
// Recast rcAddSpan: merge overlapping (touching) spans, keep the area of the higher top within mergeThr.
// Returns false on overflow (the first K spans are kept).
inline bool addSpan(SpanCol& c, uint32_t K, uint32_t smin, uint32_t smax, uint32_t area, int32_t mergeThr) {
    SpanCol out;
    uint32_t i = 0;
    for (; i < c.n; ++i) {
        if (c.smax[i] < smin) { out.smin[out.n] = c.smin[i]; out.smax[out.n] = c.smax[i]; out.area[out.n++] = c.area[i]; continue; }
        if (c.smin[i] > smax) break;
        if (c.smin[i] < smin) smin = c.smin[i];
        if (c.smax[i] > smax) smax = c.smax[i];
        if (std::abs(int32_t(smax) - int32_t(c.smax[i])) <= mergeThr) area = std::max(area, c.area[i]);
    }
    out.smin[out.n] = smin; out.smax[out.n] = smax; out.area[out.n++] = area;
    for (; i < c.n; ++i) {
        if (out.n >= kGenMaxSlots + 1) break;
        out.smin[out.n] = c.smin[i]; out.smax[out.n] = c.smax[i]; out.area[out.n++] = c.area[i];
    }
    const bool ok = out.n <= K;
    out.n = std::min(out.n, K);
    c = out;
    return ok;
}
} // namespace gen_detail

inline bool validGenConfig(const GenConfig& c, std::string* err = nullptr) {
    auto fail = [&](const char* m) { if (err) *err = m; return false; };
    if (c.width <= 0 || c.depth <= 0 || c.sub < 2 || c.sub > 16 || (c.sub & 1) || int64_t(c.width) * c.sub > kGenLattice ||
        int64_t(c.depth) * c.sub > kGenLattice)
        return fail("navgen: grid exceeds the exact lattice (width * sub <= 8192, sub even 2..16)");
    if (c.cell <= Real{} || c.cellHeight <= Real{} || c.height < 1 || c.height > kGenLattice - 1) return fail("navgen: invalid cell or height");
    if (c.agentHeight < 1 || c.agentClimb < 0 || c.agentRadius < 0 || c.agentRadius > 64 || c.slopeRise < 0 || c.slopeRun < 1 ||
        c.slopeRise > 4096 || c.slopeRun > 4096)
        return fail("navgen: invalid agent");
    if (c.tile < 4 || c.tile > 1024 || c.maxSpans < 1 || c.maxSpans > kGenMaxSlots || c.contourError < 0 || c.contourError > 4096)
        return fail("navgen: invalid tile, span limit or contour error");
    GenLayout L{uint64_t(c.width), uint64_t(c.depth), c.maxSpans};
    if (L.total() >= (uint64_t(1) << 31)) return fail("navgen: field too large");
    return true;
}

// Snap triangles and boxes to the lattice. Triangles whose lattice box misses the grid are dropped; a
// triangle that reaches it but leaves the exact lattice fails. Slope test: exact integer normal compare.
inline bool snapGeometry(const GenConfig& c, const std::vector<GenTriangle>& tris, const std::vector<GenBox>& boxes, GenInput& out,
                         std::string* err = nullptr) {
    using namespace gen_detail;
    out = {};
    auto lx = [&](Real v, Real o) { return roundDiv((q16(v) - q16(o)) * c.sub, q16(c.cell)); };
    auto ly = [&](Real v) { return roundDiv(q16(v) - q16(c.originY), q16(c.cellHeight)); };
    // ratio of vertical to horizontal lattice units, reduced: hy / hx = p / q
    int64_t p = q16(c.cellHeight) * c.sub, q = q16(c.cell);
    { int64_t a = p, b = q; while (b) { const int64_t t = a % b; a = b; b = t; } p /= a; q /= a; }
    const uint64_t left = uint64_t(p) * uint64_t(p), right = uint64_t(q) * uint64_t(q);
    if (p > (int64_t(1) << 20) || q > (int64_t(1) << 20)) { if (err) *err = "navgen: cell / cellHeight ratio too fine"; return false; }
    const uint64_t L1 = left * uint64_t(c.slopeRun) * uint64_t(c.slopeRun), R1 = right * uint64_t(c.slopeRise) * uint64_t(c.slopeRise);
    const int64_t gx = int64_t(c.width) * c.sub, gz = int64_t(c.depth) * c.sub;
    for (const auto& t : tris) {
        int64_t v[3][3];
        const Vec3* P[3] = {&t.a, &t.b, &t.c};
        for (int k = 0; k < 3; ++k) { v[k][0] = lx(P[k]->x, c.originX); v[k][1] = ly(P[k]->y); v[k][2] = lx(P[k]->z, c.originZ); }
        const int64_t mnx = std::min({v[0][0], v[1][0], v[2][0]}), mxx = std::max({v[0][0], v[1][0], v[2][0]});
        const int64_t mnz = std::min({v[0][2], v[1][2], v[2][2]}), mxz = std::max({v[0][2], v[1][2], v[2][2]});
        const int64_t mny = std::min({v[0][1], v[1][1], v[2][1]}), mxy = std::max({v[0][1], v[1][1], v[2][1]});
        if (mxx < 0 || mnx > gx || mxz < 0 || mnz > gz || mxy < 0 || mny > c.height) continue;
        for (int k = 0; k < 3; ++k)
            for (int a = 0; a < 3; ++a)
                if (v[k][a] < -kGenLattice || v[k][a] > kGenLattice) { if (err) *err = "navgen: triangle leaves the exact lattice"; return false; }
        // normal: (u x w) with u = b - a, w = c - a (lattice units)
        const int64_t ux = v[1][0] - v[0][0], uy = v[1][1] - v[0][1], uz = v[1][2] - v[0][2];
        const int64_t wx = v[2][0] - v[0][0], wy = v[2][1] - v[0][1], wz = v[2][2] - v[0][2];
        const int64_t ny = uz * wx - ux * wz;               // scaled by hx^2
        const int64_t nx = uy * wz - uz * wy, nz = ux * wy - uy * wx;   // scaled by hx * hy
        uint32_t area = t.area;
        if (area != kGenNullArea) {
            // slope <= rise/run  <=>  (nx^2 + nz^2) hy^2 run^2 <= ny^2 hx^2 rise^2  (world units)
            const uint64_t hor = uint64_t(nx * nx) + uint64_t(nz * nz), ver = uint64_t(ny * ny);
            if (ny == 0 || !le128(mul128(hor, L1), mul128(ver, R1))) area = kGenNullArea;
        }
        const uint32_t base = uint32_t(out.verts.size());
        for (int k = 0; k < 3; ++k) out.verts.push_back({int32_t(v[k][0]), int32_t(v[k][1]), int32_t(v[k][2])});
        out.tris.push_back({base, base + 1, base + 2, std::min<uint32_t>(area, 63)});
    }
    for (const auto& b : boxes) {
        std::array<int64_t, 6> v{lx(b.min.x, c.originX), ly(b.min.y), lx(b.min.z, c.originZ), lx(b.max.x, c.originX), ly(b.max.y), lx(b.max.z, c.originZ)};
        for (auto& x : v) x = std::clamp<int64_t>(x, -kGenLattice, kGenLattice);
        out.boxes.push_back({int32_t(v[0]), int32_t(v[1]), int32_t(v[2]), int32_t(v[3]), int32_t(v[4]), int32_t(v[5]), int32_t(std::min<uint32_t>(b.area, 63)), 0});
    }
    return true;
}

// The CPU pipeline over one word vector (layout GenLayout). Window functions recompute their stage
// inside the window from the previous stages; a full build is every window = whole grid.
class GenField {
public:
    GenConfig cfg;
    GenLayout L;
    std::vector<uint32_t> w;

    void reset(const GenConfig& c) {
        cfg = c;
        L = {uint64_t(c.width), uint64_t(c.depth), c.maxSpans};
        w.assign(L.total(), 0);
        for (uint64_t e = 0; e < L.E(); ++e) { w[L.enext() + e] = kGenNone; w[L.lead(0) + e] = kGenNone; }
    }
    uint32_t col(int32_t x, int32_t z) const { return uint32_t(z) * uint32_t(cfg.width) + uint32_t(x); }
    uint32_t slot(uint32_t c, uint32_t k) const { return c * uint32_t(L.K) + k; }
    uint32_t openCount(uint32_t c) const { return w[L.ocnt() + c]; }
    uint32_t oy(uint32_t s) const { return w[L.open() + s] & 0xffffu; }
    uint32_t oh(uint32_t s) const { return w[L.open() + s] >> 16; }
    uint32_t area(uint32_t s) const { return w[L.farea() + s]; }   // final (eroded) area
    uint32_t openArea(uint32_t s) const { return w[L.oarea() + s]; }
    uint32_t con(uint32_t s, int d) const { return (w[L.con() + s] >> (8 * d)) & 0xffu; }
    uint32_t region(uint32_t s) const { return w[L.reg(0) + s]; }
    // slot of the neighbour span through connection d (kGenNone: none)
    uint32_t nb(uint32_t s, int d) const {
        const uint32_t k = con(s, d);
        if (k == kGenNoCon) return kGenNone;
        const uint32_t c = s / uint32_t(L.K);
        const int32_t x = int32_t(c % uint32_t(cfg.width)) + gen_detail::kDx[d], z = int32_t(c / uint32_t(cfg.width)) + gen_detail::kDz[d];
        return slot(col(x, z), k);
    }
    bool overflow = false;

    // --- stage 2: raster -------------------------------------------------------------------------
    void raster(const GenInput& in, const GenWindow& win) {
        if (win.empty()) return;
        // tile bins keep triangle order
        const int32_t t = cfg.tile;
        const int32_t tx0 = win.x0 / t, tz0 = win.z0 / t, tx1 = win.x1 / t, tz1 = win.z1 / t;
        const int32_t tw = tx1 - tx0 + 1, td = tz1 - tz0 + 1;
        std::vector<std::vector<uint32_t>> bins(size_t(tw) * size_t(td));
        for (uint32_t i = 0; i < in.tris.size(); ++i) {
            const auto& tr = in.tris[i];
            const GenVertex V[3] = {in.verts[tr[0]], in.verts[tr[1]], in.verts[tr[2]]};
            const int32_t mnx = std::min({V[0].x, V[1].x, V[2].x}), mxx = std::max({V[0].x, V[1].x, V[2].x});
            const int32_t mnz = std::min({V[0].z, V[1].z, V[2].z}), mxz = std::max({V[0].z, V[1].z, V[2].z});
            // columns c with c * sub <= max and (c + 1) * sub >= min (closed squares), then their tiles
            using gen_detail::ceilDiv; using gen_detail::floorDiv;
            const int32_t ax = std::max<int32_t>(tx0, int32_t(floorDiv(ceilDiv(mnx, cfg.sub) - 1, t)));
            const int32_t bx = std::min<int32_t>(tx1, int32_t(floorDiv(floorDiv(mxx, cfg.sub), t)));
            const int32_t az = std::max<int32_t>(tz0, int32_t(floorDiv(ceilDiv(mnz, cfg.sub) - 1, t)));
            const int32_t bz = std::min<int32_t>(tz1, int32_t(floorDiv(floorDiv(mxz, cfg.sub), t)));
            for (int32_t z = az; z <= bz; ++z)
                for (int32_t x = ax; x <= bx; ++x) bins[size_t(z - tz0) * size_t(tw) + size_t(x - tx0)].push_back(i);
        }
        for (int32_t z = win.z0; z <= win.z1; ++z)
            for (int32_t x = win.x0; x <= win.x1; ++x) {
                const auto& bin = bins[size_t(z / t - tz0) * size_t(tw) + size_t(x / t - tx0)];
                gen_detail::SpanCol sc;
                const int32_t X0 = x * cfg.sub, Z0 = z * cfg.sub;
                for (uint32_t i : bin) {
                    const auto& tr = in.tris[i];
                    const GenVertex V[3] = {in.verts[tr[0]], in.verts[tr[1]], in.verts[tr[2]]};
                    int32_t lo, hi;
                    if (!gen_detail::triangleRange(V, X0, X0 + cfg.sub, Z0, Z0 + cfg.sub, lo, hi)) continue;
                    if (hi < 0 || lo > cfg.height) continue;
                    if (!gen_detail::addSpan(sc, uint32_t(L.K), uint32_t(std::max(lo, 0)), uint32_t(std::min(hi, cfg.height)), tr[3], cfg.agentClimb))
                        overflow = true;
                }
                const uint32_t c = col(x, z);
                w[L.scnt() + c] = sc.n;
                for (uint32_t k = 0; k < L.K; ++k) {
                    const bool on = k < sc.n;
                    w[L.solid() + 2 * slot(c, k)] = on ? (sc.smin[k] | (sc.smax[k] << 16)) : 0u;
                    w[L.solid() + 2 * slot(c, k) + 1] = on ? (sc.area[k] | (sc.area[k] << 8)) : 0u;
                }
            }
    }
    // --- stage 3: filters (in place; reads neighbour geometry only) ------------------------------
    void filter(const GenWindow& win) {
        if (win.empty()) return;
        const int32_t climb = cfg.agentClimb, hgt = cfg.agentHeight;
        for (int32_t z = win.z0; z <= win.z1; ++z)
            for (int32_t x = win.x0; x <= win.x1; ++x) {
                const uint32_t c = col(x, z), n = w[L.scnt() + c];
                auto smin = [&](uint32_t cc, uint32_t k) { return int32_t(w[L.solid() + 2 * slot(cc, k)] & 0xffffu); };
                auto smax = [&](uint32_t cc, uint32_t k) { return int32_t(w[L.solid() + 2 * slot(cc, k)] >> 16); };
                // filtered area from the raw (rasterized) area: re-filtering a window is idempotent
                std::array<uint32_t, kGenMaxSlots> fa{};
                for (uint32_t k = 0; k < n; ++k) fa[k] = w[L.solid() + 2 * slot(c, k) + 1] & 0xffu;
                auto ar = [&](uint32_t k) -> uint32_t& { return fa[k]; };
                if (cfg.filterLowHanging) {
                    bool prevWalk = false; uint32_t prevArea = 0; int32_t prevMax = 0;
                    for (uint32_t k = 0; k < n; ++k) {
                        const bool walk = ar(k) != kGenNullArea;
                        if (!walk && prevWalk && std::abs(smax(c, k) - prevMax) <= climb) ar(k) = prevArea;
                        prevWalk = walk; prevArea = ar(k); prevMax = smax(c, k);
                    }
                }
                for (uint32_t k = 0; k < n; ++k) {
                    const int32_t bot = smax(c, k), top = k + 1 < n ? smin(c, k + 1) : kGenSky;
                    if (cfg.filterLedges && ar(k) != kGenNullArea) {
                        int32_t minh = kGenSky, asmin = bot, asmax = bot;
                        for (int d = 0; d < 4; ++d) {
                            const int32_t nx = x + gen_detail::kDx[d], nz = z + gen_detail::kDz[d];
                            if (nx < 0 || nz < 0 || nx >= cfg.width || nz >= cfg.depth) { minh = std::min(minh, -climb - bot); continue; }
                            const uint32_t nc = col(nx, nz), nn = w[L.scnt() + nc];
                            int32_t nbot = -climb, ntop = nn ? smin(nc, 0) : kGenSky;
                            if (std::min(top, ntop) - std::max(bot, nbot) > hgt) minh = std::min(minh, nbot - bot);
                            for (uint32_t j = 0; j < nn; ++j) {
                                nbot = smax(nc, j); ntop = j + 1 < nn ? smin(nc, j + 1) : kGenSky;
                                if (std::min(top, ntop) - std::max(bot, nbot) > hgt) {
                                    minh = std::min(minh, nbot - bot);
                                    if (std::abs(nbot - bot) <= climb) { asmin = std::min(asmin, nbot); asmax = std::max(asmax, nbot); }
                                }
                            }
                        }
                        if (minh < -climb || asmax - asmin > climb) ar(k) = kGenNullArea;
                    }
                    if (cfg.filterLowHeight && top - bot < hgt) ar(k) = kGenNullArea;
                }
                for (uint32_t k = 0; k < n; ++k) {
                    uint32_t& word = w[L.solid() + 2 * slot(c, k) + 1];
                    word = (word & 0xffu) | (fa[k] << 8);
                }
            }
    }
    // --- stage 4: open spans and area boxes ------------------------------------------------------
    void openSpans(const GenInput& in, const GenWindow& win) {
        if (win.empty()) return;
        for (int32_t z = win.z0; z <= win.z1; ++z)
            for (int32_t x = win.x0; x <= win.x1; ++x) {
                const uint32_t c = col(x, z), n = w[L.scnt() + c];
                const int32_t cx = x * cfg.sub + cfg.sub / 2, cz = z * cfg.sub + cfg.sub / 2;
                uint32_t m = 0;
                for (uint32_t k = 0; k < n; ++k) {
                    const uint32_t a = w[L.solid() + 2 * slot(c, k) + 1] >> 8;
                    if (a == kGenNullArea) continue;
                    const uint32_t y = w[L.solid() + 2 * slot(c, k)] >> 16;
                    const uint32_t top = k + 1 < n ? (w[L.solid() + 2 * slot(c, k + 1)] & 0xffffu) : uint32_t(kGenSky);
                    uint32_t ar = a;
                    for (const auto& b : in.boxes)
                        if (cx >= b[0] && cx <= b[3] && cz >= b[2] && cz <= b[5] && int32_t(y) >= b[1] && int32_t(y) <= b[4]) ar = uint32_t(b[6]);
                    const uint32_t s = slot(c, m++);
                    w[L.open() + s] = y | (std::min<uint32_t>(top - y, 0xffffu) << 16);
                    w[L.oarea() + s] = ar;
                }
                w[L.ocnt() + c] = m;
                for (uint32_t k = m; k < L.K; ++k) { w[L.open() + slot(c, k)] = 0; w[L.oarea() + slot(c, k)] = 0; }
            }
    }
    // --- stage 5: connections --------------------------------------------------------------------
    void connect(const GenWindow& win) {
        if (win.empty()) return;
        for (int32_t z = win.z0; z <= win.z1; ++z)
            for (int32_t x = win.x0; x <= win.x1; ++x) {
                const uint32_t c = col(x, z);
                for (uint32_t k = 0; k < L.K; ++k) {
                    uint32_t packed = 0xffffffffu;
                    if (k < openCount(c)) {
                        const uint32_t s = slot(c, k);
                        const int32_t y = int32_t(oy(s)), top = y + int32_t(oh(s));
                        for (int d = 0; d < 4; ++d) {
                            const int32_t nx = x + gen_detail::kDx[d], nz = z + gen_detail::kDz[d];
                            if (nx < 0 || nz < 0 || nx >= cfg.width || nz >= cfg.depth) continue;
                            const uint32_t nc = col(nx, nz);
                            for (uint32_t j = 0; j < openCount(nc); ++j) {
                                const uint32_t ns = slot(nc, j);
                                const int32_t ny = int32_t(oy(ns)), ntop = ny + int32_t(oh(ns));
                                if (std::min(top, ntop) - std::max(y, ny) >= cfg.agentHeight && std::abs(ny - y) <= cfg.agentClimb) {
                                    packed = (packed & ~(0xffu << (8 * d))) | (j << (8 * d));
                                    break;
                                }
                            }
                        }
                    }
                    w[L.con() + slot(c, k)] = packed;
                }
            }
    }
    // --- stage 6: erosion ------------------------------------------------------------------------
    uint32_t erodeTarget() const { return uint32_t(2 * cfg.agentRadius); }
    uint32_t relaxDist(uint32_t s, uint32_t cur, uint64_t base) const {
        const uint32_t T = erodeTarget();
        uint32_t best = cur;
        for (int d = 0; d < 4; ++d) {
            const uint32_t n = nb(s, d);
            if (n == kGenNone) continue;
            best = std::min(best, std::min(T, w[base + n] + 2));
            const uint32_t n2 = nb(n, (d + 1) & 3);
            if (n2 != kGenNone) best = std::min(best, std::min(T, w[base + n2] + 3));
        }
        return best;
    }
    void erode(const GenWindow& win) {
        if (win.empty()) return;
        const uint32_t T = erodeTarget();
        if (T == 0) {
            for (int32_t z = win.z0; z <= win.z1; ++z)
                for (int32_t x = win.x0; x <= win.x1; ++x)
                    for (uint32_t k = 0; k < L.K; ++k) w[L.farea() + slot(col(x, z), k)] = w[L.oarea() + slot(col(x, z), k)];
            return;
        }
        for (int32_t z = win.z0; z <= win.z1; ++z)
            for (int32_t x = win.x0; x <= win.x1; ++x) {
                const uint32_t c = col(x, z);
                for (uint32_t k = 0; k < L.K; ++k) {
                    const uint32_t s = slot(c, k);
                    uint32_t d0 = 0;
                    if (k < openCount(c) && openArea(s) != kGenNullArea) {
                        uint32_t nc = 0;
                        for (int d = 0; d < 4; ++d) { const uint32_t n = nb(s, d); if (n != kGenNone && openArea(n) != kGenNullArea) ++nc; }
                        d0 = nc == 4 ? T : 0;
                    }
                    w[L.dist(0) + s] = d0;
                }
            }
        for (bool changed = true; changed;) {
            changed = false;
            for (int32_t z = win.z0; z <= win.z1; ++z)
                for (int32_t x = win.x0; x <= win.x1; ++x) {
                    const uint32_t c = col(x, z);
                    for (uint32_t k = 0; k < openCount(c); ++k) {
                        const uint32_t s = slot(c, k), v = w[L.dist(0) + s];
                        const uint32_t r = relaxDist(s, v, L.dist(0));
                        if (r != v) { w[L.dist(0) + s] = r; changed = true; }
                    }
                }
        }
        for (int32_t z = win.z0; z <= win.z1; ++z)
            for (int32_t x = win.x0; x <= win.x1; ++x) {
                const uint32_t c = col(x, z);
                for (uint32_t k = 0; k < L.K; ++k) {
                    const uint32_t s = slot(c, k);
                    w[L.farea() + s] = w[L.dist(0) + s] < T ? kGenNullArea : w[L.oarea() + s];
                }
            }
    }
    // --- stage 7: regions ------------------------------------------------------------------------
    // Edge of the region graph: walkable, same area, same tile, connected both ways.
    bool sameTile(uint32_t s, uint32_t n) const {
        const uint32_t c = s / uint32_t(L.K), nc = n / uint32_t(L.K);
        const int32_t t = cfg.tile;
        return int32_t(c % uint32_t(cfg.width)) / t == int32_t(nc % uint32_t(cfg.width)) / t &&
               int32_t(c / uint32_t(cfg.width)) / t == int32_t(nc / uint32_t(cfg.width)) / t;
    }
    bool linked(uint32_t s, int d) const {
        const uint32_t n = nb(s, d);
        if (n == kGenNone || area(s) == kGenNullArea || area(n) != area(s) || !sameTile(s, n)) return false;
        return nb(n, (d + 2) & 3) == s;
    }
    void regions(const GenWindow& tiles) {
        if (tiles.empty()) return;
        std::vector<uint32_t> stack;
        for (int32_t z = tiles.z0; z <= tiles.z1; ++z)
            for (int32_t x = tiles.x0; x <= tiles.x1; ++x)
                for (uint32_t k = 0; k < L.K; ++k) w[L.reg(0) + slot(col(x, z), k)] = 0;
        for (int32_t z = tiles.z0; z <= tiles.z1; ++z)
            for (int32_t x = tiles.x0; x <= tiles.x1; ++x) {
                const uint32_t c = col(x, z);
                for (uint32_t k = 0; k < openCount(c); ++k) {
                    const uint32_t s = slot(c, k);
                    if (area(s) == kGenNullArea || w[L.reg(0) + s]) continue;
                    const uint32_t id = s + 1;
                    w[L.reg(0) + s] = id;
                    stack.assign(1, s);
                    while (!stack.empty()) {
                        const uint32_t u = stack.back();
                        stack.pop_back();
                        for (int d = 0; d < 4; ++d)
                            if (linked(u, d)) {
                                const uint32_t v = nb(u, d);
                                if (!w[L.reg(0) + v]) { w[L.reg(0) + v] = id; stack.push_back(v); }
                            }
                    }
                }
            }
    }
    // --- stage 8: contours -----------------------------------------------------------------------
    bool boundary(uint32_t s, int d) const {
        return !linked(s, d) || region(nb(s, d)) != region(s);
    }
    uint32_t nextEdge(uint32_t s, int d) const {
        int dir = (d + 1) & 3;
        uint32_t cur = s;
        for (int step = 0; step < 8; ++step) {
            if (boundary(cur, dir)) return cur * 4 + uint32_t(dir);
            cur = nb(cur, dir);
            dir = (dir + 3) & 3;
        }
        return kGenNone;
    }
    void edgeVertex(uint32_t s, int d, uint32_t& vtx, uint32_t& vy, uint32_t& nr) const {
        const uint32_t c = s / uint32_t(L.K);
        uint32_t px = c % uint32_t(cfg.width), pz = c / uint32_t(cfg.width);
        if (d == 0) pz += 1; else if (d == 1) { px += 1; pz += 1; } else if (d == 2) px += 1;
        uint32_t ch = oy(s);
        const int dp = (d + 1) & 3;
        uint32_t a = nb(s, d);
        if (a != kGenNone) { ch = std::max(ch, oy(a)); const uint32_t b = nb(a, dp); if (b != kGenNone) ch = std::max(ch, oy(b)); }
        a = nb(s, dp);
        if (a != kGenNone) { ch = std::max(ch, oy(a)); const uint32_t b = nb(a, d); if (b != kGenNone) ch = std::max(ch, oy(b)); }
        vtx = px | (pz << 16);
        vy = ch;
        const uint32_t n = nb(s, d);
        nr = n != kGenNone && sameTile(s, n) ? region(n) : 0u;   // other tiles count as walls
    }
    void contours(const GenWindow& tiles) {
        if (tiles.empty()) return;
        std::vector<uint32_t> keys;
        for (int32_t z = tiles.z0; z <= tiles.z1; ++z)
            for (int32_t x = tiles.x0; x <= tiles.x1; ++x) {
                const uint32_t c = col(x, z);
                for (uint32_t k = 0; k < L.K; ++k)
                    for (int d = 0; d < 4; ++d) {
                        const uint32_t s = slot(c, k), e = s * 4 + uint32_t(d);
                        uint32_t nx = kGenNone, vtx = 0, vy = 0, nr = 0;
                        if (k < openCount(c) && region(s) && boundary(s, d)) {
                            nx = nextEdge(s, d);
                            edgeVertex(s, d, vtx, vy, nr);
                        }
                        w[L.enext() + e] = nx;
                        w[L.lead(0) + e] = kGenNone;
                        w[L.evtx() + e] = vtx; w[L.ey() + e] = vy; w[L.enr() + e] = nr; w[L.ekept() + e] = 0;
                        if (nx != kGenNone) keys.push_back(e);
                    }
            }
        std::sort(keys.begin(), keys.end());
        for (uint32_t e : keys) {
            if (w[L.lead(0) + e] != kGenNone) continue;
            uint32_t guard = 0;
            for (uint32_t f = e; w[L.lead(0) + f] == kGenNone && f != kGenNone && guard < uint32_t(L.E()); f = w[L.enext() + f], ++guard)
                w[L.lead(0) + f] = e;
            simplify(e);
        }
    }
    // Recast simplifyContour on the loop led by `e`: kept flags in ekept.
    void simplify(uint32_t lead) {
        const uint64_t NX = L.enext(), KP = L.ekept();
        auto nr = [&](uint32_t e) { return w[L.enr() + e]; };
        auto vx = [&](uint32_t e) { return int32_t(w[L.evtx() + e] & 0xffffu); };
        auto vz = [&](uint32_t e) { return int32_t(w[L.evtx() + e] >> 16); };
        bool anyKept = false;
        uint32_t ll = lead, ur = lead;
        uint32_t e = lead;
        do {
            const uint32_t n = w[NX + e];
            if (nr(e) != nr(n)) { w[KP + e] = 1; anyKept = true; }
            if (vx(e) < vx(ll) || (vx(e) == vx(ll) && vz(e) < vz(ll))) ll = e;
            if (vx(e) > vx(ur) || (vx(e) == vx(ur) && vz(e) > vz(ur))) ur = e;
            e = n;
        } while (e != lead);
        if (!anyKept) { w[KP + ll] = 1; w[KP + ur] = 1; }
        uint32_t start = lead;
        while (!w[KP + start]) start = w[NX + start];
        const int64_t err2 = int64_t(cfg.contourError) * cfg.contourError;
        uint32_t a = start;
        do {
            uint32_t b = w[NX + a];
            while (!w[KP + b]) b = w[NX + b];
            const uint32_t first = w[NX + a];
            bool inserted = false;
            if (nr(first) == 0 && first != b) {
                const int32_t ax = vx(a), az = vz(a), bx = vx(b), bz = vz(b);
                const int32_t dx = bx - ax, dz = bz - az;
                const int64_t len2 = int64_t(dx) * dx + int64_t(dz) * dz;
                int64_t best = -1;
                uint32_t bestE = kGenNone;
                for (uint32_t c = first; c != b; c = w[NX + c]) {
                    int64_t m;
                    if (len2 > 0) { const int32_t cr = dx * (vz(c) - az) - dz * (vx(c) - ax); m = int64_t(4 * cr) * (4 * cr); }
                    else { const int32_t ex = vx(c) - ax, ez = vz(c) - az; m = int64_t(4 * ex) * (4 * ex) + int64_t(4 * ez) * (4 * ez); }
                    if (m > best) { best = m; bestE = c; }
                }
                const int64_t thr = len2 > 0 ? err2 * len2 : err2;
                if (bestE != kGenNone && best > thr) { w[KP + bestE] = 1; inserted = true; }
            }
            if (!inserted) a = b;
        } while (a != start);
    }
};

// Simplified contour of one loop (inspection, debug drawing): column-corner coordinates, voxel height.
struct GenContourVertex { int32_t x = 0, y = 0, z = 0; uint32_t neighborRegion = 0; };
struct GenContour { uint32_t region = 0, area = 0, lead = 0; std::vector<GenContourVertex> raw, simplified; };
inline std::vector<GenContour> genContours(const GenField& f) {
    std::vector<GenContour> out;
    const auto& L = f.L;
    for (uint64_t e = 0; e < L.E(); ++e) {
        if (f.w[L.enext() + e] == kGenNone || f.w[L.lead(0) + e] != e) continue;
        GenContour c;
        c.lead = uint32_t(e);
        const uint32_t s = uint32_t(e / 4);
        c.region = f.region(s);
        c.area = f.area(s);
        uint32_t x = uint32_t(e);
        do {
            GenContourVertex v{int32_t(f.w[L.evtx() + x] & 0xffffu), int32_t(f.w[L.ey() + x]), int32_t(f.w[L.evtx() + x] >> 16), f.w[L.enr() + x]};
            c.raw.push_back(v);
            if (f.w[L.ekept() + x]) c.simplified.push_back(v);
            x = f.w[L.enext() + x];
        } while (x != e);
        out.push_back(std::move(c));
    }
    return out;
}

// nav::Source over the walkable open spans of a field (heights in world units, symmetric link test).
class GenSource final {
public:
    explicit GenSource(const GenField& f) : f_(f) {}
    void spans(int32_t x, int32_t z, std::vector<Span>& out) const {
        const uint32_t c = f_.col(x, z);
        for (uint32_t k = 0; k < f_.openCount(c); ++k) {
            const uint32_t s = f_.slot(c, k);
            if (f_.area(s) == kGenNullArea) continue;
            out.push_back({f_.cfg.originY + f_.cfg.cellHeight * int64_t(f_.oy(s)), uint16_t(f_.area(s))});
        }
    }
    bool link(int32_t x0, int32_t z0, uint32_t i, int32_t x1, int32_t z1, uint32_t j) const {
        const uint32_t a = walkable(f_.col(x0, z0), i), b = walkable(f_.col(x1, z1), j);
        if (a == kGenNone || b == kGenNone) return false;
        const int32_t ya = int32_t(f_.oy(a)), yb = int32_t(f_.oy(b));
        const int32_t top = std::min(ya + int32_t(f_.oh(a)), yb + int32_t(f_.oh(b)));
        return top - std::max(ya, yb) >= f_.cfg.agentHeight && std::abs(ya - yb) <= f_.cfg.agentClimb;
    }
private:
    uint32_t walkable(uint32_t c, uint32_t i) const {
        for (uint32_t k = 0; k < f_.openCount(c); ++k) {
            const uint32_t s = f_.slot(c, k);
            if (f_.area(s) == kGenNullArea) continue;
            if (i-- == 0) return s;
        }
        return kGenNone;
    }
    const GenField& f_;
};

inline Config genMeshConfig(const GenConfig& c) {
    Config m;
    m.width = c.width; m.depth = c.depth; m.originX = c.originX; m.originZ = c.originZ; m.cell = c.cell; m.tile = c.tile; m.flat = false;
    return m;
}

struct GenTelemetry { uint32_t rasterColumns = 0, erodedColumns = 0, tiles = 0; };

// Generation + tiled rebuild. Geometry and boxes are owned here; obstacles are boxes with ids.
class NavMeshBuilder {
public:
    bool build(const GenConfig& c, std::vector<GenTriangle> tris, std::vector<GenBox> areas = {}, std::string* err = nullptr) {
        if (!validGenConfig(c, err)) return false;
        cfg_ = c; tris_ = std::move(tris); areas_ = std::move(areas); obstacles_.clear();
        if (!snap(err)) return false;
        field_.reset(c);
        const GenWindow all{0, 0, c.width - 1, c.depth - 1};
        if (!run(genWindows(c, all, true), err)) return false;
        built_ = mesh_.build(GenSource(field_), genMeshConfig(c), err);
        return built_;
    }
    // Dynamic obstacles: area boxes applied after the static ones (area 0 blocks). Rebuild on update().
    uint32_t addObstacle(const GenBox& b) { const uint32_t id = nextId_++; obstacles_.push_back({id, b}); dirtyBox(b); return id; }
    bool moveObstacle(uint32_t id, const GenBox& b) {
        for (auto& o : obstacles_) if (o.first == id) { dirtyBox(o.second); o.second = b; dirtyBox(b); return true; }
        return false;
    }
    bool removeObstacle(uint32_t id) {
        for (size_t i = 0; i < obstacles_.size(); ++i)
            if (obstacles_[i].first == id) { dirtyBox(obstacles_[i].second); obstacles_.erase(obstacles_.begin() + long(i)); return true; }
        return false;
    }
    // Geometry edit: replace the triangle list; `changed` covers the columns any old or new triangle touched.
    void setTriangles(std::vector<GenTriangle> tris, const GenWindow& changed) {
        tris_ = std::move(tris);
        geometryDirty_ = geometryDirty_.unite(changed.grow(0, cfg_.width, cfg_.depth));
        boxDirty_ = boxDirty_.unite(changed);
    }
    bool pending() const { return !boxDirty_.empty() || !geometryDirty_.empty(); }
    bool update(std::string* err = nullptr) {
        if (!built_ || !pending()) return true;
        if (!snap(err)) return false;
        GenWindows ws = genWindows(cfg_, geometryDirty_, true);
        const GenWindows wb = genWindows(cfg_, boxDirty_, false);
        if (geometryDirty_.empty()) ws = wb;
        else {
            ws.open = ws.open.unite(wb.open); ws.erode = ws.erode.unite(wb.erode); ws.tiles = ws.tiles.unite(wb.tiles);
        }
        if (!run(ws, err)) return false;
        const GenWindow m = ws.erode.grow(1, cfg_.width, cfg_.depth);
        mesh_.markDirty(m.x0, m.z0, m.x1, m.z1);
        geometryDirty_ = boxDirty_ = {};
        return mesh_.refresh(GenSource(field_), err);
    }
    const Mesh& mesh() const { return mesh_; }
    Mesh& mesh() { return mesh_; }
    const GenField& field() const { return field_; }
    const GenInput& input() const { return input_; }
    const GenConfig& config() const { return cfg_; }
    const GenTelemetry& telemetry() const { return tel_; }
    const GenWindows& lastWindows() const { return last_; }   // windows of the last build / update (GPU twin input)
    std::vector<GenContour> contours() const { return genContours(field_); }
    // Digest of every published stage and the mesh (incremental == fresh build).
    uint64_t digest() const { return genDigest(field_) ^ (mesh_.digest() * 0x9e3779b97f4a7c15ull); }
    static uint64_t genDigest(const GenField& f) {
        Hasher h;
        const auto& L = f.L;
        auto range = [&](uint64_t a, uint64_t n) { for (uint64_t i = 0; i < n; ++i) h.u32(f.w[a + i]); };
        range(0, L.dist(0));   // solid, open, connections, final areas
        range(L.reg(0), L.S());
        range(L.enext(), L.E());
        range(L.lead(0), L.E());
        range(L.evtx(), 4 * L.E());
        return h.value();
    }
private:
    void dirtyBox(const GenBox& b) {
        const auto cx = [&](Real v, Real o) { return int32_t(gen_detail::floorDiv(q16(v) - q16(o), q16(cfg_.cell))); };
        GenWindow r{cx(b.min.x, cfg_.originX) - 1, cx(b.min.z, cfg_.originZ) - 1, cx(b.max.x, cfg_.originX) + 1, cx(b.max.z, cfg_.originZ) + 1};
        r = r.grow(0, cfg_.width, cfg_.depth);
        r.x0 = std::max(r.x0, 0); r.z0 = std::max(r.z0, 0);
        boxDirty_ = boxDirty_.unite(r);
    }
    bool snap(std::string* err) {
        std::vector<GenBox> boxes = areas_;
        for (const auto& o : obstacles_) boxes.push_back(o.second);
        return snapGeometry(cfg_, tris_, boxes, input_, err);
    }
    bool run(const GenWindows& ws, std::string* err) {
        last_ = ws;
        field_.overflow = false;
        field_.raster(input_, ws.raster);
        if (field_.overflow) { if (err) *err = "navgen: too many solid spans in a column (GenConfig::maxSpans)"; return false; }
        field_.filter(ws.filter);
        field_.openSpans(input_, ws.open);
        field_.connect(ws.connect);
        field_.erode(ws.erode);
        field_.regions(ws.tiles);
        field_.contours(ws.tiles);
        auto cols = [](const GenWindow& w) { return w.empty() ? 0u : uint32_t((w.x1 - w.x0 + 1) * (w.z1 - w.z0 + 1)); };
        tel_.rasterColumns = cols(ws.raster);
        tel_.erodedColumns = cols(ws.erode);
        tel_.tiles = ws.tiles.empty() ? 0u : uint32_t(((ws.tiles.x1 - ws.tiles.x0) / cfg_.tile + 1) * ((ws.tiles.z1 - ws.tiles.z0) / cfg_.tile + 1));
        return true;
    }
    GenConfig cfg_;
    std::vector<GenTriangle> tris_;
    std::vector<GenBox> areas_;
    std::vector<std::pair<uint32_t, GenBox>> obstacles_;
    uint32_t nextId_ = 1;
    GenInput input_;
    GenField field_;
    Mesh mesh_;
    bool built_ = false;
    GenWindow boxDirty_, geometryDirty_;
    GenTelemetry tel_;
    GenWindows last_;
};

} // namespace aiverse::nav
