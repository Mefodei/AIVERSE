#include "engine/nav/MapGrid.h"
#include "engine/nav/BestFirstSearch.h"
#include "engine/nav/GridLineOfSight.h"
#include "engine/gameplay/ConstructionGrid.h"
#include "../../engine/sim/CommonComponents.h"
#include <algorithm>
#include <climits>
#include <cstdlib>
#include <queue>

namespace aiverse::game {

uint8_t cellFlagsFromChar(char c) {
    switch (c) {
        case '~': return kCellWater;
        case '#': return 0;
        case ',': return uint8_t(kCellGround | kCellNoBuild);
        case '=': return uint8_t(kCellGround | kCellWater | kCellNoBuild);
        case '/': return uint8_t(kCellGround | kCellRamp | kCellNoBuild);
        case 'R': return uint8_t(kCellGround | kCellRock);
        case '+': return uint8_t(kCellGround | kCellRoad);
        default: return kCellGround;
    }
}

bool applyCornersFile(Json& map, const ContentReader& read, std::string* err) {
    // planet maps: every body's terrain.cornersFile (6 faces x (N+1)^2 int16 LE)
    if (Json* world = map.find("world"); world && world->isObject())
        if (Json* bodies = world->find("bodies"); bodies && bodies->isArray())
            for (size_t i = 0; i < bodies->size(); ++i) {
                Json* t = bodies->at(i).find("terrain");
                if (!t || !t->isObject() || !t->has("cornersFile") || t->has("cornersBlob")) continue;
                const std::string file = t->getStr("cornersFile");
                std::string bytes;
                if (file.empty() || !read(file, bytes)) { if (err) *err = "map world body '" + bodies->at(i).getStr("id") + "' terrain.cornersFile: cannot read '" + file + "'"; return false; }
                t->set("cornersBlob", Json::string(std::move(bytes)));
            }
    Json* terrain = map.find("terrain");
    if (!terrain || !terrain->isObject() || !terrain->has("cornersFile") || terrain->has("cornersBlob")) return true;
    const std::string file = terrain->getStr("cornersFile");
    std::string bytes;
    if (file.empty() || !read(file, bytes)) { if (err) *err = "map terrain.cornersFile: cannot read '" + file + "'"; return false; }
    terrain->set("cornersBlob", Json::string(std::move(bytes)));
    return true;
}

std::string encodeCorners(const std::vector<int16_t>& c) {
    std::string out(c.size() * 2, '\0');
    for (size_t i = 0; i < c.size(); ++i) { out[2 * i] = char(uint16_t(c[i]) & 0xff); out[2 * i + 1] = char(uint16_t(c[i]) >> 8); }
    return out;
}

bool decodeCorners(const Json& terrain, int w, int h, std::vector<int16_t>& out, std::string* err) {
    const std::string file = terrain.getStr("cornersFile");
    if (!terrain["cornersBlob"].isString()) { if (err) *err = "map terrain.cornersFile '" + file + "' was not loaded (applyCornersFile)"; return false; }
    const std::string& b = terrain["cornersBlob"].str();
    const size_t n = size_t(w + 1) * size_t(h + 1);
    if (b.size() != n * 2) {
        if (err) *err = "map terrain.cornersFile '" + file + "': expected " + std::to_string(n * 2) + " bytes ((w+1)*(h+1) int16), got " + std::to_string(b.size());
        return false;
    }
    out.resize(n);
    for (size_t i = 0; i < n; ++i) out[i] = int16_t(uint16_t(uint8_t(b[2 * i])) | uint16_t(uint8_t(b[2 * i + 1])) << 8);
    return true;
}

void MapGrid::init(int width, int h_) {
    w = width; h = h_;
    const size_t n = size_t(w * h);
    flags.assign(n, kCellGround);
    level.assign(n, 0);
    height.assign(n, 0);
    corner.clear();
    hf = false;
    slope.clear();
    blocked.assign(n, 0);
    creep.assign(n, 0);
    fieldRes.assign(n, -1);
    fieldAmt.assign(n, Real{});
    region.assign(n, -1);
    dig.assign(n, 0);
    digHp.assign(n, Real{});
    digMark.assign(n, 0);
    territory.assign(n, 0);
    wall.assign(n, 0);
    room.assign(n, -1);
    clearance.assign(n, 0);
    clearanceDirty = true;
    soft.assign(n, 0);
    softCells.clear();
}

namespace {
int64_t isqrt64(int64_t v) {  // floor(sqrt(v)), integer only
    if (v <= 0) return 0;
    int64_t r = 0, bit = int64_t(1) << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}
} // namespace

uint16_t MapGrid::slopeUnits(Real rise) {
    int64_t v = q16(rise) >> (kQ16FracBits - 8);
    return uint16_t(std::clamp<int64_t>(v, 0, 65535));
}

void MapGrid::enableHeightfield(Real levelHeight) {
    stepMasksReset();
    hf = true;
    slope.assign(size_t(w * h), 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int64_t a = corner[size_t(cornerIndex(x, y))], b = corner[size_t(cornerIndex(x + 1, y))];
            const int64_t c = corner[size_t(cornerIndex(x, y + 1))], d = corner[size_t(cornerIndex(x + 1, y + 1))];
            // steepness = max(gradient length, steepest edge): a twisted cell has no gradient but steep edges
            const int64_t gx = (b - a) + (d - c), gz = (c - a) + (d - b);       // 2x gradient, 1/16 units
            int64_t s = isqrt64((gx * gx + gz * gz) * 256 * 256 / 4) / 16;      // 1/256 units per cell
            for (int64_t e : {b - a, d - c, c - a, d - b}) s = std::max(s, (e < 0 ? -e : e) * 16);
            slope[size_t(index(x, y))] = uint16_t(std::min<int64_t>(s, 65535));
            Real hc = cellHeight(x, y);
            int lv = levelHeight > Real{} ? int((hc / levelHeight).floorInt()) : 0;
            level[size_t(index(x, y))] = int8_t(std::clamp(lv, 0, 9));
        }
    clearanceDirty = true;
}

Real MapGrid::cellHeight(int x, int y) const {
    if (corner.empty() || !inside(x, y)) return Real{};
    int64_t s = int64_t(corner[size_t(cornerIndex(x, y))]) + corner[size_t(cornerIndex(x + 1, y))] +
                corner[size_t(cornerIndex(x, y + 1))] + corner[size_t(cornerIndex(x + 1, y + 1))];
    return fromQ16(s << (kQ16FracBits - 6)); // sum / 4 / 16
}

Real MapGrid::surfaceHeight(Real x, Real z) const {
    if (corner.empty() || w == 0) return Real{};
    const int64_t one = int64_t(1) << kQ16FracBits;
    int64_t rx = std::clamp<int64_t>(q16(x), 0, int64_t(w) * one), rz = std::clamp<int64_t>(q16(z), 0, int64_t(h) * one);
    int cx = int(rx >> kQ16FracBits), cz = int(rz >> kQ16FracBits);
    int64_t fx = rx & (one - 1), fz = rz & (one - 1);
    if (cx >= w) { cx = w - 1; fx = one; }
    if (cz >= h) { cz = h - 1; fz = one; }
    const int64_t a = corner[size_t(cornerIndex(cx, cz))], b = corner[size_t(cornerIndex(cx + 1, cz))];
    const int64_t c = corner[size_t(cornerIndex(cx, cz + 1))], d = corner[size_t(cornerIndex(cx + 1, cz + 1))];
    const int64_t top = a * (one - fx) + b * fx, bot = c * (one - fx) + d * fx;   // corner * 2^16
    const int64_t v = (top >> 4) * (one - fz) + (bot >> 4) * fz;                  // corner * 2^28
    return fromQ16(v >> (28 - kQ16FracBits + 4));                     // / 16 units
}

Vec3 MapGrid::gradient(Real x, Real z) const {
    if (corner.empty() || w == 0) return {};
    int cx = std::clamp(int(x.floorInt()), 0, w - 1), cz = std::clamp(int(z.floorInt()), 0, h - 1);
    const int64_t a = corner[size_t(cornerIndex(cx, cz))], b = corner[size_t(cornerIndex(cx + 1, cz))];
    const int64_t c = corner[size_t(cornerIndex(cx, cz + 1))], d = corner[size_t(cornerIndex(cx + 1, cz + 1))];
    // (diff sum / 2) / 16 units per cell
    return {fromQ16(((b - a) + (d - c)) << (kQ16FracBits - 5)), Real{}, fromQ16(((c - a) + (d - b)) << (kQ16FracBits - 5))};
}

int MapGrid::clearanceFor(Real radius) {
    // a cell is 1 wide: bodies up to 0.5 fit anywhere, every further half cell needs one more free ring
    if (radius <= Real::fromRatio(1, 2)) return 0;
    return std::min(3, int(((radius - Real::fromRatio(1, 2)) * 2 + fromQ16(65535)).floorInt()));
}

void MapGrid::updateClearance() {
    if (surf) { updateClearanceSphere(); return; }
    clearanceDirty = false;
    const size_t n = size_t(w * h);
    clearance.assign(n, 3);
    std::vector<int> q;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            size_t i = size_t(index(x, y));
            if (!(flags[i] & kCellGround) || blocked[i] || (hf && slope[i] > slopeLimit[0])) { clearance[i] = 0; q.push_back(int(i)); }
            else if (x == 0 || y == 0 || x == w - 1 || y == h - 1) { clearance[i] = 1; q.push_back(int(i)); }
        }
    for (size_t qi = 0; qi < q.size(); ++qi) {
        int c = q[qi], x = c % w, y = c / w;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                if (!inside(x + dx, y + dy)) continue;
                size_t ni = size_t(index(x + dx, y + dy));
                if (clearance[ni] > clearance[size_t(c)] + 1) { clearance[ni] = uint8_t(clearance[size_t(c)] + 1); q.push_back(int(ni)); }
            }
    }
}

bool MapGrid::lineOk(int x, int y) const {
    int i = index(x, y);
    if (i == pathEndA_ || i == pathEndB_) return true;
    if (pathSoft_ && soft[size_t(i)]) return false;
    if (pathClear_ > 0 && clearance[size_t(i)] < pathClear_) return false;
    return true;
}

bool MapGrid::passable(int x, int y, uint8_t layer) const {
    if (!inside(x, y)) return false;
    const size_t i = size_t(index(x, y));
    if (layer & 2 /*air*/) return !airSolid || (flags[i] & (kCellGround | kCellWater)) != 0;   // dungeons: rock has no sky above it
    if (blocked[i]) return false;
    if (layer & 4 /*naval*/) { if (flags[i] & kCellWater) return true; if (!(layer & 1)) return false; }   // ground | naval: amphibious
    const bool ok = (layer & 8 /*sand only*/) ? (flags[i] & kCellGround) && !(flags[i] & (kCellRock | kCellRamp)) : (flags[i] & kCellGround) != 0;
    return ok && (!hf || slope[i] <= slopeLimitFor(layer)); // heightfield: too steep for this body
}

bool MapGrid::canStep(int x0, int y0, int x1, int y1, uint8_t layer) const {
    if (!passable(x1, y1, layer)) return false;
    if ((layer & 2) || hf) return true;  // heightfield: slopes (in passable) replace cliffs and ramps
    const size_t a = size_t(index(x0, y0)), b = size_t(index(x1, y1));
    int la = level[a], lb = level[b];
    if (la == lb) return true;
    // different levels: only through a ramp, one level at a time
    if (std::abs(la - lb) > 1) return false;
    return (flags[a] & kCellRamp) || (flags[b] & kCellRamp);
}

void MapGrid::block(int x0, int y0, int fw, int fh, int delta) {
    ++flowStamp_;   // flow fields revalidate (FlowField.cpp)
    navDirty(x0 - 1, y0 - 1, x0 + fw, y0 + fh);   // the cells and their links to the ring around them
    for (int y = y0; y < y0 + fh; ++y) for (int x = x0; x < x0 + fw; ++x) if (inside(x, y)) flowTouch(index(x, y));
    for (int y = y0; y < y0 + fh; ++y)
        for (int x = x0; x < x0 + fw; ++x)
            if (inside(x, y)) { auto& b = blocked[size_t(index(x, y))]; b = uint16_t(int(b) + delta); }
    // clearance is capped at 3, so only cells within 3 of the footprint change: patch them (same values as a
    // full recompute) instead of a whole-map pass on the next path query
    if (surf) clearanceDirty = true; // planet cells: rows are not geometric neighbours across seams
    else if (!clearanceDirty && clearance.size() == flags.size()) updateClearanceRect(x0 - 3, y0 - 3, x0 + fw + 2, y0 + fh + 2);
    else clearanceDirty = true;
    if (surf)
        for (int y = y0; y < y0 + fh; ++y)
            for (int x = x0; x < x0 + fw; ++x) if (inside(x, y)) markSphereDirty(index(x, y));
    for (auto& G : hpa_)
        for (int cy = std::max(0, y0) / HpaGraph::kC; cy <= std::min(h - 1, y0 + fh - 1) / HpaGraph::kC && cy < G.ch; ++cy)
            for (int cx = std::max(0, x0) / HpaGraph::kC; cx <= std::min(w - 1, x0 + fw - 1) / HpaGraph::kC && cx < G.cw; ++cx) {
                G.dirty[size_t(cy * G.cw + cx)] = 1; G.anyDirty = true;
            }
}

void MapGrid::cellChanged(int x, int y) {
    if(pathTelemetryEnabled_&&inside(x,y)){
        if(pathTelemetry_.cellInvalidations!=UINT64_MAX)++pathTelemetry_.cellInvalidations;
        auto& ids=pathTelemetry_.recentCellIds;
        if(ids.size()==128)ids.erase(ids.begin());
        ids.push_back(index(x,y));
    }
    clearanceDirty = true;
    navDirty(x - 1, y - 1, x + 1, y + 1);
    ++flowStamp_;
    if (inside(x, y)) flowTouch(index(x, y));
    if (surf && inside(x, y)) markSphereDirty(index(x, y));
    for (auto& G : hpa_)
        if (inside(x, y)) { G.dirty[size_t((y / HpaGraph::kC) * G.cw + x / HpaGraph::kC)] = 1; G.anyDirty = true; }
}

void MapGrid::updateClearanceRect(int x0, int y0, int x1, int y1) {
    x0 = std::max(0, x0); y0 = std::max(0, y0); x1 = std::min(w - 1, x1); y1 = std::min(h - 1, y1);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            int v = 3; // multi-source Chebyshev distance: solid cells count 0, map-edge cells 1 (as updateClearance)
            for (int dy = -3; dy <= 3; ++dy)
                for (int dx = -3; dx <= 3; ++dx) {
                    int nx = x + dx, ny = y + dy;
                    if (!inside(nx, ny)) continue;
                    size_t i = size_t(index(nx, ny));
                    int d = std::max(std::abs(dx), std::abs(dy));
                    if (!(flags[i] & kCellGround) || blocked[i] || (hf && slope[i] > slopeLimit[0])) v = std::min(v, d);
                    else if (nx == 0 || ny == 0 || nx == w - 1 || ny == h - 1) v = std::min(v, d + 1);
                }
            clearance[size_t(index(x, y))] = uint8_t(v);
        }
}

bool MapGrid::areaBuildable(int x0, int y0, int fw, int fh) const {
    if (!inside(x0, y0) || fw < 1 || fh < 1 || fw > w - x0 || fh > h - y0) return false;
    const int lv = level[size_t(index(x0, y0))];
    const auto inspect = [&](lib::gameplay::Cell cell) {
        const size_t i = size_t(index(int(cell.x), int(cell.z)));
        const bool open = !blocked[i] && (flags[i] & kCellGround) && !(flags[i] & kCellNoBuild)
            && (hf || level[i] == lv) && !(fieldRes[i] >= 0 && fieldAmt[i] > Real{});
        return lib::gameplay::CellInfo{open, 0, hf ? slope[i] : 0};
    };
    // Padded searches can be larger than one placement. Keep a common base level.
    for (int64_t y = 0; y < fh; y += 256)
        for (int64_t x = 0; x < fw; x += 256) {
            const lib::gameplay::Placement area{x0 + x, y0 + y, std::min<int64_t>(256, fw - x),
                std::min<int64_t>(256, fh - y), 0, 0, buildLimit};
            if (!lib::gameplay::checkPlacement(area, inspect)) return false;
        }
    return true;
}

bool MapGrid::nearestPassable(int& x, int& y, uint8_t layer, int radius) const {
    if (passable(x, y, layer)) return true;
    if (surf) { // rings across face seams
        if (!inside(x, y)) return false;
        const int c0 = index(x, y);
        for (int r = 1; r <= radius; ++r)
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    if (std::abs(dx) != r && std::abs(dy) != r) continue;
                    const int c = surf->offset(c0, dx, dy);
                    if (c >= 0 && passable(c % w, c / w, layer)) { x = c % w; y = c / w; return true; }
                }
        return false;
    }
    for (int r = 1; r <= radius; ++r)
        for (int dy = -r; dy <= r; ++dy)
            for (int dx = -r; dx <= r; ++dx) {
                if (std::abs(dx) != r && std::abs(dy) != r) continue;
                if (passable(x + dx, y + dy, layer)) { x += dx; y += dy; return true; }
            }
    return false;
}

bool MapGrid::lineWalkable(int x0, int y0, int x1, int y1, uint8_t layer) const {
    // Supercover-ish Bresenham (SPATIUM gridLineWalk): also test the side cells on diagonal steps so paths do not
    // clip corners; every continuous route through a diagonal's 2x2 block must be legal (cliff corners).
    return nav::gridLineWalk(x0, y0, x1, y1,
        [&](int x, int y) { return passable(x, y, layer); },
        [&](int x, int y) { return lineOk(x, y); },
        [&](int ax, int ay, int bx, int by) { return canStep(ax, ay, bx, by, layer); });
}

bool MapGrid::findPath(Vec3 from, Vec3 to, uint8_t layer, std::vector<Vec3>& out, int maxNodes, int clear, bool useSoft) {
    MapPathJob j;
    j.from = from; j.to = to; j.layer = layer; j.maxNodes = maxNodes; j.clear = clear; j.soft = useSoft;
    if (!beginPath(j, &cellSearch_)) stepPath(j, SIZE_MAX);
    out = std::move(j.out);
    return j.found;
}

const uint8_t* MapGrid::stepMasksFor(uint8_t layer) const {
    const size_t n = size_t(w) * size_t(h);
    if (!n || flags.size() != n || level.size() != n || blocked.size() != n || (hf && slope.size() != n)) return nullptr;
    if (surf && (!surf->tab || surf->tab->nb.size() != n * 8)) return nullptr;
    const StepMaskKey key{pathEpoch_, w, h, hf, airSolid, true, surf ? static_cast<const void*>(surf->tab.get()) : nullptr};
    if (!(key == stepMaskKey_)) { stepMasks_.clear(); stepMaskKey_ = key; }
    const uint16_t limit = slopeLimitFor(layer);
    StepMaskCache* c = nullptr;
    for (auto& e : stepMasks_) if (e.layer == layer && e.slopeLimit == limit) { c = &e; break; }
    if (surf) return sphereStepMasksFor(c, layer, limit);
    int x0 = 0, y0 = 0, x1 = w - 1, y1 = h - 1;
    if (!c) {
        c = &stepMasks_.emplace_back();
        c->layer = layer; c->slopeLimit = limit;
        c->pass.assign(n, 0); c->ramp.assign(n, 0); c->mask.assign(n, 0);
    } else {
        if (c->dx0 > c->dx1) return c->mask.data();
        x0 = std::max(0, c->dx0); y0 = std::max(0, c->dy0); x1 = std::min(w - 1, c->dx1); y1 = std::min(h - 1, c->dy1);
    }
    c->dx0 = 0; c->dx1 = -1;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const size_t i = size_t(y) * size_t(w) + size_t(x);
            c->pass[i] = passable(x, y, layer) ? 0xFF : 0;
            c->ramp[i] = (flags[i] & kCellRamp) ? 0xFF : 0;
        }
    const nav::GridStepPlanes planes{w, h, c->pass.data(), level.data(), c->ramp.data(), !(layer & 2) && !hf};
    nav::gridStepMasks(planes, c->mask.data(), x0, y0, x1, y1);
    return c->mask.data();
}

// Sphere grids: the masks of astarSphere (bit k = canMoveDir(c, k)), see stepMasksFor.
const uint8_t* MapGrid::sphereStepMasksFor(StepMaskCache* c, uint8_t layer, uint16_t limit) const {
    const size_t n = size_t(w) * size_t(h);
    auto planesAt = [&](size_t i) {
        c->pass[i] = passable(int(i % size_t(w)), int(i / size_t(w)), layer) ? 0xFF : 0;
        c->ramp[i] = (flags[i] & kCellRamp) ? 0xFF : 0;
    };
    if (!c) {
        c = &stepMasks_.emplace_back();
        c->layer = layer; c->slopeLimit = limit; c->full = true;
        c->pass.assign(n, 0); c->ramp.assign(n, 0); c->mask.assign(n, 0);
    }
    const nav::SphereStepPlanes planes{int(n), surf->tab->nb.data(), c->pass.data(), level.data(), c->ramp.data(), !(layer & 2) && !hf};
    if (c->full) {
        for (size_t i = 0; i < n; ++i) planesAt(i);
        nav::sphereStepMasks(planes, c->mask.data(), 0, int(n));
    } else if (!c->dirtyCells.empty()) {
        for (int32_t d : c->dirtyCells) planesAt(size_t(d));
        // a mask reads its cell and its 8 neighbours: two rings cover neighbour tables that are not symmetric at
        // cube corners
        auto redo = [&](int cell) { if (cell >= 0) c->mask[size_t(cell)] = nav::sphereStepMaskRef(planes, cell); };
        for (int32_t d : c->dirtyCells) {
            redo(d);
            for (int k = 0; k < 8; ++k) {
                const int a = surf->neighbor(d, k);
                if (a < 0) continue;
                redo(a);
                for (int j = 0; j < 8; ++j) redo(surf->neighbor(a, j));
            }
        }
    }
    c->full = false;
    c->dirtyCells.clear();
    return c->mask.data();
}

// The steps of the flat grid's A* (pathClear_ / pathSoft_ / pathEndB_ of the search in progress).
template <class Relax>
void MapGrid::flatSteps(int cur, uint8_t layer, Relax&& relax) const {
    const int cx = cur % w, cy = cur / w;
    const uint8_t* masks = stepMasksFor(layer);   // the same canStep tests, precomputed (GridStepMasks.h)
    for (int k = 0; k < 8; ++k) {
        const int nx = cx + nav::kCellDx[k], ny = cy + nav::kCellDy[k];
        if (masks) {
            if (!((masks[size_t(cur)] >> k) & 1u)) continue;
        } else {
            if (!canStep(cx, cy, nx, ny, layer)) continue;
            if (k >= 4 && (!canStep(cx, cy, nx, cy, layer) || !canStep(cx, cy, cx, ny, layer) ||
                           !canStep(nx, cy, nx, ny, layer) || !canStep(cx, ny, nx, ny, layer))) continue; // no corner cutting
        }
        const int ni = index(nx, ny);
        uint32_t c = k >= 4 ? 14u : 10u;
        if (pathClear_ > 0 && clearance[size_t(ni)] < pathClear_) c += 30u * uint32_t(pathClear_ - clearance[size_t(ni)]); // tight spot for a big body
        if (pathSoft_ && soft[size_t(ni)] && ni != pathEndB_) c += 25u;                                                // route around occupied soft cells
        relax(ni, c);
    }
}

// findPath in two parts: beginPath runs everything up to the plain A* stage (straight lines, navigation mesh,
// composite, HPA*, planets) and starts that stage; stepPath continues it with a budget of settled cells, then pulls
// the string. findPath is beginPath + one unbounded stepPath.
bool MapGrid::beginPath(MapPathJob& j, nav::CellSearchScratch* scratch) {
    struct Timed { MapGrid& g; int64_t t0; ~Timed() { if (g.clockNs) g.pathNs += g.clockNs() - t0; } } timed{*this, clockNs ? clockNs() : 0};
    const Vec3 from = j.from, to = j.to;
    const uint8_t layer = j.layer;
    const int maxNodes = j.maxNodes;
    int clear = j.clear;
    std::vector<Vec3>& out = j.out;
    j.found = false;
    j.scratch = scratch ? scratch : &j.ownScratch;
    out.clear();
    if (surf) { j.found = findPathSphere(from, to, layer, out, maxNodes, clear, j.soft); return true; }
    if ((layer & 2) && !airSolid) { out.push_back(to); j.found = true; return true; } // air: straight line (rock-bound fliers search like walkers)
    int sx = cellX(from.x), sy = cellY(from.z), gx = cellX(to.x), gy = cellY(to.z);
    if (!inside(sx, sy) || w == 0) return true;
    if (!passable(sx, sy, layer)) nearestPassable(sx, sy, layer, 3);
    if (!(layer & 1)) clear = 0;   // clearance is computed for ground cells
    if (clear > 0 && clearanceDirty) updateClearance();
    pathClear_ = clear;
    pathSoft_ = j.soft && soft.size() == flags.size();
    pathEndA_ = index(sx, sy);
    pathEndB_ = inside(gx, gy) ? index(gx, gy) : -1;
    struct Reset { MapGrid* g; ~Reset() { g->pathClear_ = 0; g->pathSoft_ = false; g->pathEndA_ = g->pathEndB_ = -1; } } reset{this};
    j.sx = sx; j.sy = sy; j.gx = gx; j.gy = gy;
    j.pathClear = pathClear_; j.pathSoft = pathSoft_; j.endA = pathEndA_; j.endB = pathEndB_;
    bool goalOk = passable(gx, gy, layer);
    j.goalOk = goalOk;
    if (!goalOk && blockedGoalNearest && inside(gx, gy)) {
        // goal inside a structure / obstacle (attacking a building, walking up to it): aim at the free cell around
        // it nearest to the start instead of letting A* search the whole reachable area for the closest cell.
        // Opt-in (rules / map movement.blockedGoals: "nearest"): the classic search picks other cells.
        int best = -1, bestD = INT32_MAX;
        for (int r = 1; r <= 6 && best < 0; ++r)
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    if (std::abs(dx) != r && std::abs(dy) != r) continue;
                    const int x = gx + dx, y = gy + dy;
                    if (!passable(x, y, layer)) continue;
                    const int ddx = std::abs(x - sx), ddy = std::abs(y - sy);
                    const int d = 10 * (ddx + ddy) - 6 * std::min(ddx, ddy);
                    if (d < bestD) { bestD = d; best = index(x, y); }
                }
        if (best >= 0) {
            const bool ok = findPath(from, cellCenter(best % w, best / w), layer, out, maxNodes, clear, j.soft);
            (void)ok;
            return true;   // as before: the goal itself is not reachable
        }
    }
    if (sx == gx && sy == gy) { out.push_back(to); j.found = true; return true; }
    if (goalOk && lineWalkable(sx, sy, gx, gy, layer)) { out.push_back(to); j.found = true; return true; }

    // navigation mesh (opt-in): any-angle path through merged rectangles; what it can't answer goes to the grid search
    hybridNoRoute_ = false;
    if (pathMode != kPathGrid && goalOk && !pathSoft_) {
        const bool ok = pathMode == kPathHybrid ? hybridPath(from, to, sx, sy, gx, gy, layer, maxNodes, clear, out)
                                                : navPath(from, to, sx, sy, layer, maxNodes, clear, out);
        if (ok) { ++navStats[0]; j.found = true; return true; }
        ++navStats[1];
        out.clear();
    }

    // long trips on big maps: HPA* route refined with A* (plain A* would run out of nodes)
    if (bigMap() && goalOk && !hybridNoRoute_ && std::max(std::abs(gx - sx), std::abs(gy - sy)) > 2 * HpaGraph::kC) {
        std::vector<int> cells;
        const bool routed = hpaPath(sx, sy, gx, gy, layer, cells);
        ++hpaStats[routed ? 0 : 1];
        if (routed) { finishPath(j, cells, true); return true; }
    }
    // plain A*: resumable (stepPath)
    j.q.begin(*j.scratch, size_t(w * h), index(sx, sy), index(gx, gy), maxNodes, [&](int c) {
        const uint32_t dx = uint32_t(std::abs(c % w - gx)), dy = uint32_t(std::abs(c / w - gy));
        return 10 * (dx + dy) - 6 * std::min(dx, dy);
    });
    return false;
}

bool MapGrid::stepPath(MapPathJob& j, size_t budget) {
    if (j.q.done()) return true;
    struct Timed { MapGrid& g; int64_t t0; ~Timed() { if (g.clockNs) g.pathNs += g.clockNs() - t0; } } timed{*this, clockNs ? clockNs() : 0};
    pathClear_ = j.pathClear; pathSoft_ = j.pathSoft; pathEndA_ = j.endA; pathEndB_ = j.endB;
    struct Reset { MapGrid* g; ~Reset() { g->pathClear_ = 0; g->pathSoft_ = false; g->pathEndA_ = g->pathEndB_ = -1; } } reset{this};
    const int gx = j.gx, gy = j.gy;
    const uint8_t layer = j.layer;
    auto heur = [&](int c) {
        const uint32_t dx = uint32_t(std::abs(c % w - gx)), dy = uint32_t(std::abs(c / w - gy));
        return 10 * (dx + dy) - 6 * std::min(dx, dy); // octile, 10/14 costs
    };
    if (!j.q.step(budget, heur, [&](int cur, auto&& relax) { flatSteps(cur, layer, relax); })) return false;
    std::vector<int> cells;
    const bool found = j.q.result(cells);
    finishPath(j, cells, found);
    return true;
}

// string pulling: keep only cells needed for line of sight (end cells / clearance / soft of the search set)
void MapGrid::finishPath(MapPathJob& j, const std::vector<int>& cells, bool found) {
    const uint8_t layer = j.layer;
    std::vector<int> pts;
    const size_t window = bigMap() ? 48 : cells.size(); // bounded look-ahead keeps long paths O(n)
    for (size_t k : nav::stringPullIndices(cells.size(), window, [&](size_t i, size_t k2) {
             return lineWalkable(cells[i] % w, cells[i] / w, cells[k2] % w, cells[k2] / w, layer); }))
        pts.push_back(cells[k]);
    auto& out = j.out;
    for (size_t k = 0; k < pts.size(); ++k) {
        bool last = k + 1 == pts.size();
        if (last && found && j.goalOk) out.push_back(j.to);
        else out.push_back(cellCenter(pts[k] % w, pts[k] / w));
    }
    if (out.empty()) out.push_back(found && j.goalOk ? j.to : cellCenter(j.sx, j.sy));
    j.found = found;
}

nav::CellStepTable MapGrid::pathStepTable(const MapPathJob& j) {
    pathClear_ = j.pathClear; pathSoft_ = j.pathSoft; pathEndA_ = j.endA; pathEndB_ = j.endB;
    struct Reset { MapGrid* g; ~Reset() { g->pathClear_ = 0; g->pathSoft_ = false; g->pathEndA_ = g->pathEndB_ = -1; } } reset{this};
    return nav::bakeCellSteps(size_t(w * h), [&](int cur, auto&& relax) { flatSteps(cur, j.layer, relax); });
}

void MapGrid::finishPathCells(MapPathJob& j, const std::vector<int>& cells, bool found) {
    pathClear_ = j.pathClear; pathSoft_ = j.pathSoft; pathEndA_ = j.endA; pathEndB_ = j.endB;
    struct Reset { MapGrid* g; ~Reset() { g->pathClear_ = 0; g->pathSoft_ = false; g->pathEndA_ = g->pathEndB_ = -1; } } reset{this};
    j.out.clear();
    finishPath(j, cells, found);
}

bool MapGrid::astarCells(int sx, int sy, int gx, int gy, uint8_t layer, int maxNodes, std::vector<int>& cells) {
    // NAV cellAStar (CellGridSearch.h) with this grid's step rules: octile heuristic, no corner cutting, clearance
    // and soft-cell surcharges.
    auto heur = [&](int c) {
        const uint32_t dx = uint32_t(std::abs(c % w - gx)), dy = uint32_t(std::abs(c / w - gy));
        return 10 * (dx + dy) - 6 * std::min(dx, dy); // octile, 10/14 costs
    };
    return nav::cellAStar(cellSearch_, size_t(w * h), index(sx, sy), index(gx, gy), maxNodes, heur,
                          [&](int cur, auto&& relax) { flatSteps(cur, layer, relax); }, cells);
}

int RoadGraph::nodeOf(Entity e) const {
    for (size_t i = 0; i < nodes.size(); ++i) if (nodes[i] == e) return int(i);
    return -1;
}

std::vector<uint16_t> RoadGraph::path(World& w, int from, int to) const {
    std::vector<uint16_t> out;
    const size_t n = nodes.size();
    if (from < 0 || to < 0 || size_t(from) >= n || size_t(to) >= n) return out;
    std::vector<Real> dist(n, Real::fromInt(int64_t(1) << 30));
    std::vector<int> prev(n, -1);
    std::vector<char> done(n, 0);
    dist[size_t(from)] = Real{};
    // SPATIUM best-first search: settles nodes in (distance, index) order, as the former selection loop did.
    using QE = std::pair<int64_t, int>;
    nav::SearchFrontier<QE> open;
    open.push({0, from});
    nav::runBestFirstSearch(open, [&](const QE& e) {
        const int u = e.second;
        if (done[size_t(u)] || e.first != q16(dist[size_t(u)])) return nav::SearchStep::Skip;
        if (e.first >= (int64_t(1) << 46)) return nav::SearchStep::Stop;   // as far as the former loop looked
        done[size_t(u)] = 1;
        return u == to ? nav::SearchStep::Stop : nav::SearchStep::Expand;
    }, [&](const QE& e, auto&) {
        const int u = e.second;
        auto* tu = w.tryGet<Transform>(nodes[size_t(u)]);
        if (!tu) return;
        for (uint16_t v : adj[size_t(u)]) {
            auto* tv = w.tryGet<Transform>(nodes[v]);
            if (!tv) continue;
            Real d = dist[size_t(u)] + (tv->pos - tu->pos).length();
            if (d < dist[v]) { dist[v] = d; prev[v] = u; open.push({q16(d), int(v)}); }
        }
    });
    if (prev[size_t(to)] < 0 && from != to) return out;
    for (int c = to; c != from; c = prev[size_t(c)]) out.push_back(uint16_t(c));
    std::reverse(out.begin(), out.end());
    return out;
}

void SpatialHash::reset(int worldW, int worldH, int cellSize) {
    if (surf) {
        resetBuckets(size_t(surf->bucketCount()));
        return;
    }
    resetPlanar(worldW, worldH, cellSize);
}

void SpatialHash::insert(Entity e, Vec3 p) {
    if (surf) {
        insertBucket(size_t(surf->bucketOf(p)), e);
        return;
    }
    insertPlanar(e, p.x.floorInt(), p.z.floorInt());
}

} // namespace aiverse::game

// ---- navigation mesh (engine/nav) over the grid of one path layer ----
namespace aiverse::game {
namespace {
struct GridNavSource final {
    const MapGrid& g;
    uint8_t layer;
    GridNavSource(const MapGrid& grid, uint8_t l) : g(grid), layer(l) {}
    void spans(int32_t x, int32_t z, std::vector<nav::Span>& out) const {
        if (g.passable(x, z, layer)) out.push_back({});
    }
    bool link(int32_t x0, int32_t z0, uint32_t, int32_t x1, int32_t z1, uint32_t) const {
        return g.canStep(x0, z0, x1, z1, layer) && g.canStep(x1, z1, x0, z0, layer);   // cliffs / ramps, both ways
    }
};
}

nav::Mesh& MapGrid::navFor(uint8_t layer) {
    NavLayer* n = nullptr;
    for (auto& l : nav_) if (l.layer == layer) n = &l;
    const GridNavSource src(*this, layer);
    if (!n) {
        nav_.push_back({layer, {}});
        n = &nav_.back();
        nav::Config c;
        c.width = w; c.depth = h;
        c.tile = pathMode == kPathHybrid ? HpaGraph::kC : 32;   // hybrid: tiles = HPA* clusters
        if (pathMode == kPathHybrid) c.maxRectRatio = hybridMazeRatio;
        n->mesh.build(src, c);
    } else if (n->mesh.dirty()) n->mesh.refresh(src);
    return n->mesh;
}

const nav::Mesh* MapGrid::navMeshFor(uint8_t layer) {
    if (pathMode == kPathGrid || surf || w <= 0 || h <= 0) return nullptr;
    return &navFor(layer);
}

bool MapGrid::navPath(Vec3 from, Vec3 to, int sx, int sy, uint8_t layer, int maxNodes, int clear, std::vector<Vec3>& out) {
    const nav::Mesh& m = navFor(layer);
    nav::Query q;
    q.margin = Real::fromRatio(1, 2) * int64_t(1 + clear);   // keep bodies off wall corners (cells of clearance)
    q.yTolerance = Real::fromInt(1 << 20);                    // one surface per cell: heights don't matter
    q.maxVisits = size_t(std::max(1, maxNodes));
    Vec3 a = cellX(from.x) == sx && cellY(from.z) == sy ? from : cellCenter(sx, sy);   // start moved off a blocked cell
    a.y = Real{};
    Vec3 b = to;
    b.y = Real{};
    std::vector<Vec3> pts;
    if (!m.findPath(a, b, q, pts)) return false;
    for (size_t i = 1; i + 1 < pts.size(); ++i) out.push_back({pts[i].x, Real{}, pts[i].z});
    out.push_back(to);
    return true;
}

// Hybrid (deprecated name): the NAV composite planner over the HPA* clusters. Each cluster is a region: open clusters
// answer legs with the navigation mesh (grid A* when the mesh can't), maze clusters with grid A*. Regions are joined at
// the HPA* border entrances (shared with flow fields); legs between entrances are cached per (layer, clearance) and
// dropped for clusters the HPA* refresh rebuilds and their neighbours. The joined route is string-pulled with the grid
// line test (look-ahead 48). No route on the abstract graph = unreachable: the grid search then only finds the
// closest reachable cell.
bool MapGrid::hybridPath(Vec3 from, Vec3 to, int sx, int sy, int gx, int gy, uint8_t layer, int maxNodes, int clear, std::vector<Vec3>& out) {
    (void)gx; (void)gy; (void)maxNodes;
    const nav::Mesh& m = navFor(layer);
    HpaGraph& G = hpaFor(layer);
    const std::vector<uint8_t> wasDirty = G.dirty;
    const bool anyDirty = G.anyDirty;
    hpaRefresh(G);
    HybridLayer* H = nullptr;
    for (auto& l : hybrid_) if (l.layer == layer && l.clear == clear) H = &l;
    if (!H) { hybrid_.push_back({layer, clear, {}}); H = &hybrid_.back(); }
    else if (anyDirty)
        for (int c = 0; c < G.cw * G.ch; ++c) {
            if (!wasDirty[size_t(c)]) continue;
            const int cx = c % G.cw, cy = c / G.cw;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if (cx + dx >= 0 && cy + dy >= 0 && cx + dx < G.cw && cy + dy < G.ch) H->legs.markDirty(uint32_t((cy + dy) * G.cw + cx + dx));
        }
    const int k = HpaGraph::kC;
    nav::Query q;
    q.margin = Real::fromRatio(1, 2) * int64_t(1 + clear);
    q.yTolerance = Real::fromInt(1 << 20);
    q.maxVisits = size_t(k * k);   // a leg stays in (or next to) one cluster
    auto gridLeg = [&](Vec2 a, Vec2 b, nav::CompositeLeg& leg) {
        // legs are cached: they must not depend on this query's own end cells
        const int ea = pathEndA_, eb = pathEndB_;
        pathEndA_ = pathEndB_ = -1;
        std::vector<int> seg;
        const bool ok = astarCells(cellX(a.x), cellY(a.y), cellX(b.x), cellY(b.y), layer, 4 * k * k, seg);
        pathEndA_ = ea; pathEndB_ = eb;
        if (!ok || seg.empty()) return false;
        leg.points.assign(1, a);
        for (size_t j = 1; j + 1 < seg.size(); ++j) { const Vec3 c = cellCenter(seg[j] % w, seg[j] / w); leg.points.push_back(c.xz()); }
        leg.points.push_back(b);
        return true;
    };
    enum : uint32_t { Open, Maze };
    auto solve = [&](uint32_t kind, Vec2 a, Vec2 b, uint32_t, nav::CompositeLeg& leg) {
        if (kind == Maze) return gridLeg(a, b, leg);
        std::vector<Vec3> pts;
        if (m.findPath({a.x, Real{}, a.y}, {b.x, Real{}, b.y}, q, pts) && !pts.empty()) {
            leg.points.assign(1, a);
            for (size_t j = 1; j + 1 < pts.size(); ++j) leg.points.push_back(pts[j].xz());
            leg.points.push_back(b);
            return true;
        }
        return gridLeg(a, b, leg);
    };
    std::vector<uint32_t> regions(size_t(G.cw * G.ch));
    for (int c = 0; c < G.cw * G.ch; ++c) regions[size_t(c)] = m.coarseAt((c % G.cw) * k, (c / G.cw) * k) ? Maze : Open;
    auto clusterOf = [&](int cell) { return uint32_t(((cell / w) / k) * G.cw + (cell % w) / k); };
    std::vector<nav::CompositeTransition> ts;
    for (int c = 0; c < G.cw * G.ch; ++c)
        for (const auto* side : {&G.eastT[size_t(c)], &G.southT[size_t(c)]})
            for (const auto& [a, b] : *side)
                ts.push_back({clusterOf(a), clusterOf(b), cellCenter(a % w, a / w).xz(), cellCenter(b % w, b / w).xz(), 0});
    nav::CompositePlanner planner;
    planner.useCache(&H->legs);
    planner.build(std::move(regions), [&](Vec2 p) {
        const int x = cellX(p.x), y = cellY(p.y);
        return inside(x, y) ? clusterOf(index(x, y)) : nav::kCompositeNone;
    }, std::move(solve), std::move(ts));
    nav::CompositeQuery cq;
    cq.legBudget = uint32_t(4 * k * k);
    cq.maxVisits = 1u << 20;
    cq.lineOfSight = [&](Vec2 a, Vec2 b) { return lineWalkable(cellX(a.x), cellY(a.y), cellX(b.x), cellY(b.y), layer); };
    Vec3 a3 = cellX(from.x) == sx && cellY(from.z) == sy ? from : cellCenter(sx, sy);
    const nav::CompositePath path = planner.findPath(a3.xz(), to.xz(), cq);
    if (!path.reached) { hybridNoRoute_ = path.abstractUnreachable; return false; }
    for (size_t j = 1; j < path.points.size(); ++j) out.push_back(j + 1 == path.points.size() ? to : Vec3{path.points[j].x, Real{}, path.points[j].y});
    if (out.empty()) out.push_back(to);
    return true;
}

} // namespace aiverse::game
