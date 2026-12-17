// Grid fields: setup, kernels, emitters, per-cell effects, hooks for vision / pathing / speed, hashing and saves.
// See GridFields.h for the state / config split and the determinism contract.
#include "GridFields.h"
#include "Systems.h"
#include "../core/Archive.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::game {

using namespace detail;

namespace {
constexpr int kDx[8] = {1, -1, 0, 0, 1, -1, 1, -1};
constexpr int kDy[8] = {0, 0, 1, -1, 1, 1, -1, -1};
constexpr size_t kMaxCrossings = 4096;

// rows of characters from a map key that is either an array of strings or {"rows": [...]}
const Json& rowsOf(const Json& j) { return j.isObject() ? j["rows"] : j; }
char rowChar(const Json& rows, int x, int y, char def) {
    if (!rows.isArray() || y < 0 || size_t(y) >= rows.size()) return def;
    const std::string s = rows[size_t(y)].str();
    return x >= 0 && size_t(x) < s.size() ? s[size_t(x)] : def;
}
} // namespace

namespace {
GridFieldsData& dataOf(const World& w) {
    static GridFieldsData kNone;   // no fields: every query sees zero fields (never written: writers check the store)
    const GridFieldsConfig* c = w.resourceConst<GridFieldsConfig>();
    return c && c->data ? *c->data : kNone;
}
GridFieldsScratch& scratchOf(const World& w) {
    static GridFieldsScratch kNone;
    const GridFieldsConfig* c = w.resourceConst<GridFieldsConfig>();
    return c && c->scratch ? *c->scratch : kNone;
}
} // namespace

const GridFieldsData* gridFieldsData(const World& w) {
    const GridFieldsConfig* c = w.resourceConst<GridFieldsConfig>();
    return c && c->data ? c->data.get() : nullptr;
}
uint64_t gridFieldCellsVisited(const World& w) { return scratchOf(w).cellsVisited; }
int gridFieldAddHook(World& w, int field, int32_t value, bool fall) {
    const GridFieldsConfig* c = w.resourceConst<GridFieldsConfig>();
    if (!c || !c->data) return -1;
    GridFieldsData& D = *c->data;
    if (field < 0 || size_t(field) >= D.defs.size()) return -1;
    D.hooks.push_back({int16_t(field), value, fall});
    D.hooksOf[size_t(field)].push_back(int(D.hooks.size() - 1));
    return int(D.hooks.size() - 1);
}
void gridFieldSetSpreadScale(World& w, int field, Real scale) {
    const GridFieldsConfig* c = w.resourceConst<GridFieldsConfig>();
    if (!c || !c->data || field < 0) return;
    auto& sc = c->data->spreadScale;
    if (sc.size() <= size_t(field)) sc.resize(size_t(field) + 1, 65536);
    sc[size_t(field)] = int64_t((fxClamp(scale, Real{}, Real::fromInt(1)) * Real::fromInt(65536)).floorInt());   // scale 0..1 as a Q16 fraction
}

static int32_t fieldClamp(const GridFieldDef& d, int64_t v);
static void fieldInitStore(Simulation& sim);
static int32_t fieldCellMax(const GridFieldStore::Field& f, size_t cell);
static void fieldUpdateBlock(Simulation& sim, GameCore& m, int fi, GridFieldStore::Field& f, size_t cell);
static void fieldPut(Simulation& sim, GameCore& m, int fi, GridFieldStore::Field& f, size_t i, int32_t nv);
static void fieldWorkChunks(GridFieldsScratch& S, const GridFieldStore::Field& f, bool ring);
static void fieldDecay(GridFieldStore::Field& f, const GridFieldDef& d, const FieldKernelDef& k, int fi, Simulation& sim, GameCore& m);
static void fieldDiffuse(GridFieldStore::Field& f, const GridFieldDef& d, const FieldKernelDef& k, int fi, Simulation& sim, GameCore& m);
static bool fieldFuelOk(Simulation& sim, int fi, const FieldKernelDef& k, size_t kIndex, size_t cell, int32_t& fuelValue);
static void fieldSpread(GridFieldStore::Field& f, const GridFieldDef& d, const FieldKernelDef& k, int fi, Simulation& sim, GameCore& m);
static void fieldFlow(GridFieldStore::Field& f, const GridFieldDef& d, const FieldKernelDef& k, int fi, Simulation& sim, GameCore& m);
static void fieldConsume(GridFieldStore::Field& f, const GridFieldDef& d, const FieldKernelDef& k, int fi, Simulation& sim, GameCore& m);
static void fieldRunKernel(Simulation& sim, GameCore& m, int fi, const FieldKernelDef& k);
static void fieldEmit(Simulation& sim, GameCore& m);
static int32_t fieldValueFor(const GridFieldStore::Field& f, const GridFieldDef& d, const FieldEffectDef& e, size_t cell, uint8_t owner, Simulation& sim, const GameCore& m);
static void fieldEffects(Simulation& sim, GameCore& m);

int gridFieldFind(const GridFieldsData& D, const std::string& id) {
    for (size_t i = 0; i < D.defs.size(); ++i) if (D.defs[i].id == id) return int(i);
    return -1;
}

GridFieldStore* gridFieldStore(Simulation& sim) { return sim.world().resource<GridFieldStore>(); }

int gridFieldLayers(const GridFieldsData& D, int field) {
    return field >= 0 && size_t(field) < D.layerCount.size() ? D.layerCount[size_t(field)] : 0;
}

int gridFieldLayerFor(const GridFieldsData& D, int field, uint8_t owner) {
    if (field < 0 || size_t(field) >= D.defs.size()) return -1;
    if (!D.defs[size_t(field)].perPlayer) return 0;
    return owner >= 1 && int(owner) < gridFieldLayers(D, field) ? int(owner) : -1;
}

static int32_t fieldClamp(const GridFieldDef& d, int64_t v) { return int32_t(std::clamp<int64_t>(v, d.min, d.max)); }

// ================================================================= setup

void setupGridFields(Simulation& sim, GameCore& m, const Json& map) {
    sim.world().eraseResource<GridFieldsConfig>();
    auto data = std::make_shared<GridFieldsData>();
    GridFieldsData& D = *data;
    D.defs = m.rules().gridFields;
    applyMapGridFields(D.defs, map, m.rules());
    if (D.defs.empty()) return;
    sim.world().setResource<GridFieldsConfig>(GridFieldsConfig{std::move(data), std::make_shared<GridFieldsScratch>()});
    GameState& gs = m.state(sim);
    const MapGrid& g = gs.grid;
    D.mapW = g.w; D.mapH = g.h;
    const size_t nf = D.defs.size();
    D.layerCount.assign(nf, 1);
    for (size_t i = 0; i < nf; ++i) if (D.defs[i].perPlayer) D.layerCount[i] = int(sideEconomySlots(sim.world()));
    D.blockEffect.assign(nf, -1);
    D.hooksOf.assign(nf, {});
    for (size_t i = 0; i < nf; ++i)
        for (size_t e = 0; e < D.defs[i].effects.size(); ++e) {
            const FieldEffectKind k = D.defs[i].effects[e].kind;
            if (k == FieldEffectKind::BlockMove && D.blockEffect[i] < 0) D.blockEffect[i] = int(e);
            if (k == FieldEffectKind::BlockVision) D.blocksVision = true;
            if (k == FieldEffectKind::Speed) D.hasSpeed = true;
        }
    // emitters per type (rules fields only: their indices don't move when a map adds fields)
    const Rules& R = m.rules();
    D.emitters.assign(R.types.size(), {});
    for (size_t t = 0; t < R.types.size(); ++t)
        for (auto& e : R.types[t].fieldEmit) {
            D.emitters[t].push_back({e});
            if (std::find(D.emitPeriods.begin(), D.emitPeriods.end(), e.period) == D.emitPeriods.end()) D.emitPeriods.push_back(e.period);
        }
    std::sort(D.emitPeriods.begin(), D.emitPeriods.end());
    // static fuel masks (terrain characters / material layers) and ground heights for flow
    const Json& terrRows = map["terrain"]["rows"];
    const Json& matRows = rowsOf(map["terrainMaterial"]);
    D.fuelMask.assign(nf, {});
    D.ground.assign(nf, {});
    for (size_t fi = 0; fi < nf; ++fi) {
        const GridFieldDef& d = D.defs[fi];
        const int res = d.resolution, fw = (D.mapW + res - 1) / res, fh = (D.mapH + res - 1) / res;
        D.fuelMask[fi].assign(d.kernels.size(), {});
        for (size_t k = 0; k < d.kernels.size(); ++k) {
            const FieldFuelDef& fu = d.kernels[k].fuel;
            if (fu.materials.empty() && fu.terrain.empty()) continue;
            auto& mask = D.fuelMask[fi][k];
            mask.assign(size_t(fw) * size_t(fh), 0);
            for (int y = 0; y < fh; ++y)
                for (int x = 0; x < fw; ++x) {
                    const int mx = std::min(D.mapW - 1, x * res + res / 2), my = std::min(D.mapH - 1, y * res + res / 2);
                    bool ok = false;
                    if (!fu.terrain.empty()) ok = fu.terrain.find(rowChar(terrRows, mx, my, '.')) != std::string::npos;
                    if (!ok && !fu.materials.empty()) {
                        const char c = rowChar(matRows, mx, my, ' ');
                        ok = c >= '0' && c <= '9' && std::find(fu.materials.begin(), fu.materials.end(), uint8_t(c - '0')) != fu.materials.end();
                    }
                    mask[size_t(y * fw + x)] = ok;
                }
        }
        for (auto& k : d.kernels) {
            if (k.kind != FieldKernelKind::Flow || !D.ground[fi].empty()) continue;
            D.ground[fi].assign(size_t(fw) * size_t(fh), 0);
            for (int y = 0; y < fh; ++y)
                for (int x = 0; x < fw; ++x) {
                    const Real wx = Real::fromInt(x * res) + Real::fromRatio(res, 2), wz = Real::fromInt(y * res) + Real::fromRatio(res, 2);
                    const int mx = std::min(D.mapW - 1, x * res), my = std::min(D.mapH - 1, y * res);
                    const Real hgt = g.hf ? g.surfaceHeight(wx, wz) : R.levelHeight * g.levelAt(mx, my);
                    D.ground[fi][size_t(y * fw + x)] = (q16(hgt) * k.unitsPerHeight) >> kQ16FracBits;
                }
        }
    }
    fieldInitStore(sim);
    GridFieldStore& st = *gridFieldStore(sim);
    // initial values (map "gridFields".<id>: "values" RLE, "fill" rects / circles), written through fieldPut()
    for (size_t fi = 0; fi < nf; ++fi) {
        if (!D.defs[fi].initial.isObject()) continue;
        GridFieldStore::Field& f = st.fields[fi];
        std::vector<int32_t> vals;
        std::string err;
        if (!buildInitialField(D.defs[fi], D.mapW, D.mapH, f.layers, vals, &err)) throw std::runtime_error(err);
        for (size_t i = 0; i < vals.size(); ++i) if (vals[i] != f.v[i]) fieldPut(sim, m, int(fi), f, i, vals[i]);
    }
    st.crossings.clear();
}

static void fieldInitStore(Simulation& sim) {
    GridFieldsData& D = dataOf(sim.world());
    GridFieldStore& st = sim.world().setResource<GridFieldStore>();
    st.fields.assign(D.defs.size(), {});
    for (size_t fi = 0; fi < D.defs.size(); ++fi) {
        const GridFieldDef& d = D.defs[fi];
        GridFieldStore::Field& f = st.fields[fi];
        f.w = (D.mapW + d.resolution - 1) / d.resolution;
        f.h = (D.mapH + d.resolution - 1) / d.resolution;
        f.layers = D.layerCount[fi];
        f.cw = (f.w + kFieldChunk - 1) / kFieldChunk;
        f.ch = (f.h + kFieldChunk - 1) / kFieldChunk;
        f.v.assign(size_t(f.layers) * f.cells(), d.def);
        f.live.assign(size_t(f.cw * f.ch), 0);
        f.chunkHash.assign(size_t(f.cw * f.ch), 0);
        f.hashDirty.assign(size_t(f.cw * f.ch), 1);
        if (D.blockEffect[fi] >= 0) f.blockOn.assign(f.cells(), 0);
    }
}

// ================================================================= cell writes

static int32_t fieldCellMax(const GridFieldStore::Field& f, size_t cell) {
    int32_t best = f.v[cell];
    for (int l = 1; l < f.layers; ++l) best = std::max(best, f.v[size_t(l) * f.cells() + cell]);
    return best;
}

static void fieldUpdateBlock(Simulation& sim, GameCore& m, int fi, GridFieldStore::Field& f, size_t cell) {
    GridFieldsData& D = dataOf(sim.world());
    const int32_t above = D.defs[size_t(fi)].effects[size_t(D.blockEffect[size_t(fi)])].above;
    const uint8_t on = fieldCellMax(f, cell) >= above;
    if (on == f.blockOn[cell]) return;
    f.blockOn[cell] = on;
    const int res = D.defs[size_t(fi)].resolution, x = int(cell % size_t(f.w)) * res, y = int(cell / size_t(f.w)) * res;
    m.state(sim).grid.block(x, y, std::min(res, D.mapW - x), std::min(res, D.mapH - y), on ? 1 : -1);
}

static void fieldPut(Simulation& sim, GameCore& m, int fi, GridFieldStore::Field& f, size_t i, int32_t nv) {
    GridFieldsData& D = dataOf(sim.world());
    const int32_t old = f.v[i];
    if (old == nv) return;
    const GridFieldDef& d = D.defs[size_t(fi)];
    const size_t cell = i % f.cells();
    const int x = int(cell % size_t(f.w)), y = int(cell / size_t(f.w));
    const size_t ch = size_t(f.chunkOf(x, y));
    if ((old != d.def) != (nv != d.def)) f.live[ch] = uint16_t(f.live[ch] + (nv != d.def ? 1 : -1));
    f.v[i] = nv;
    f.hashDirty[ch] = 1;
    ++f.version;
    if (D.blockEffect[size_t(fi)] >= 0) fieldUpdateBlock(sim, m, fi, f, cell);
    for (int hk : D.hooksOf[size_t(fi)]) {
        const GridFieldHook& h = D.hooks[size_t(hk)];
        const bool hit = h.fall ? (old >= h.value && nv < h.value) : (old < h.value && nv >= h.value);
        if (!hit) continue;
        GridFieldStore& st = *gridFieldStore(sim);
        if (st.crossings.size() < kMaxCrossings) st.crossings.push_back({uint16_t(hk), uint8_t(i / f.cells()), int32_t(cell), nv});
    }
}

bool gridFieldCellOf(const GridFieldsData& D, int field, Real x, Real z, int& cx, int& cz) {
    if (field < 0 || size_t(field) >= D.defs.size()) return false;
    const int res = D.defs[size_t(field)].resolution;
    const int64_t mx = x.floorInt(), mz = z.floorInt();
    cx = int(mx >= 0 ? mx / res : -1); cz = int(mz >= 0 ? mz / res : -1);
    const int fw = (D.mapW + res - 1) / res, fh = (D.mapH + res - 1) / res;
    return mx >= 0 && mz >= 0 && cx < fw && cz < fh;
}

Vec3 gridFieldCenterOf(const GridFieldsData& D, int field, int cx, int cz) {
    const int res = field >= 0 && size_t(field) < D.defs.size() ? D.defs[size_t(field)].resolution : 1;
    return {Real::fromInt(cx * res) + Real::fromRatio(res, 2), Real{}, Real::fromInt(cz * res) + Real::fromRatio(res, 2)};
}

int32_t gridFieldGet(Simulation& sim, int field, int cx, int cz, int layer) {
    GridFieldsData& D = dataOf(sim.world());
    const GridFieldStore* st = gridFieldStore(sim);
    if (!st || field < 0 || size_t(field) >= st->fields.size()) return 0;
    const auto& f = st->fields[size_t(field)];
    if (cx < 0 || cz < 0 || cx >= f.w || cz >= f.h || layer < 0 || layer >= f.layers) return D.defs[size_t(field)].def;
    return f.v[size_t(layer) * f.cells() + size_t(cz * f.w + cx)];
}

bool gridFieldWrite(Simulation& sim, GameCore& m, int field, int cx, int cz, int layer, int32_t v, int mode) {
    GridFieldsData& D = dataOf(sim.world());
    GridFieldStore* st = gridFieldStore(sim);
    if (!st || field < 0 || size_t(field) >= st->fields.size()) return false;
    auto& f = st->fields[size_t(field)];
    if (cx < 0 || cz < 0 || cx >= f.w || cz >= f.h || layer < 0 || layer >= f.layers) return false;
    const size_t i = size_t(layer) * f.cells() + size_t(cz * f.w + cx);
    const int32_t old = f.v[i];
    const int64_t nv = mode == 1 ? int64_t(old) + v : mode == 2 ? std::max<int64_t>(old, v) : v;
    fieldPut(sim, m, field, f, i, fieldClamp(D.defs[size_t(field)], nv));
    return f.v[i] != old;
}

int gridFieldFillRect(Simulation& sim, GameCore& m, int field, int cx0, int cz0, int cx1, int cz1, int layer, int32_t v, int mode) {
    GridFieldStore* st = gridFieldStore(sim);
    if (!st || field < 0 || size_t(field) >= st->fields.size()) return 0;
    const auto& f = st->fields[size_t(field)];
    if (cx0 > cx1) std::swap(cx0, cx1);
    if (cz0 > cz1) std::swap(cz0, cz1);
    cx0 = std::max(cx0, 0); cz0 = std::max(cz0, 0); cx1 = std::min(cx1, f.w - 1); cz1 = std::min(cz1, f.h - 1);
    int n = 0;
    for (int z = cz0; z <= cz1; ++z)
        for (int x = cx0; x <= cx1; ++x) n += gridFieldWrite(sim, m, field, x, z, layer, v, mode);
    return n;
}

int gridFieldFillCircle(Simulation& sim, GameCore& m, int field, Real x, Real z, Real radius, int layer, int32_t v, int mode) {
    GridFieldsData& D = dataOf(sim.world());
    int cx, cz;
    if (field < 0 || size_t(field) >= D.defs.size()) return 0;
    if (radius <= Real{}) return gridFieldCellOf(D, field, x, z, cx, cz) ? int(gridFieldWrite(sim, m, field, cx, cz, layer, v, mode)) : 0;
    const int res = D.defs[size_t(field)].resolution;
    const int x0 = int((x - radius).floorInt()) / res - 1, x1 = int((x + radius).floorInt()) / res + 1;
    const int z0 = int((z - radius).floorInt()) / res - 1, z1 = int((z + radius).floorInt()) / res + 1;
    const Real r2 = radius * radius;
    int n = 0;
    for (int iz = std::max(0, z0); iz <= z1; ++iz)
        for (int ix = std::max(0, x0); ix <= x1; ++ix) {
            const Vec3 c = gridFieldCenterOf(D, field, ix, iz);
            const Real dx = c.x - x, dz = c.z - z;
            if (dx * dx + dz * dz <= r2) n += gridFieldWrite(sim, m, field, ix, iz, layer, v, mode);
        }
    return n;
}

// ================================================================= kernels

static void fieldWorkChunks(GridFieldsScratch& S, const GridFieldStore::Field& f, bool ring) {
    const size_t nc = size_t(f.cw * f.ch);
    if (S.mark.size() < nc) S.mark.assign(nc, 0);
    S.work.clear();
    bool any = false;
    for (size_t c = 0; c < nc; ++c) {
        if (!f.live[c]) continue;
        any = true;
        if (!ring) { S.mark[c] = 1; continue; }
        const int x = int(c) % f.cw, y = int(c) / f.cw;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const int nx = x + dx, ny = y + dy;
                if (nx >= 0 && ny >= 0 && nx < f.cw && ny < f.ch) S.mark[size_t(ny * f.cw + nx)] = 1;
            }
    }
    if (!any) return;
    for (size_t c = 0; c < nc; ++c) if (S.mark[c]) { S.work.push_back(int32_t(c)); S.mark[c] = 0; }
}

// Calls fn(cell) for every cell of the work chunks in chunk order, row-major inside a chunk.
template <class Fn> static void forWork(const GridFieldStore::Field& f, const std::vector<int32_t>& work, Fn&& fn) {
    for (int32_t c : work) {
        const int x0 = (c % f.cw) * kFieldChunk, y0 = (c / f.cw) * kFieldChunk;
        const int x1 = std::min(f.w, x0 + kFieldChunk), y1 = std::min(f.h, y0 + kFieldChunk);
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) fn(size_t(y * f.w + x), x, y);
    }
}

static void fieldDecay(GridFieldStore::Field& f, const GridFieldDef& d, const FieldKernelDef& k, int fi, Simulation& sim, GameCore& m) {
    GridFieldsScratch& S = scratchOf(sim.world());
    fieldWorkChunks(S, f, false);
    for (int l = 0; l < f.layers; ++l) {
        const size_t base = size_t(l) * f.cells();
        forWork(f, S.work, [&](size_t c, int, int) {
            const int64_t v = f.v[base + c];
            if (v == d.def) return;
            int64_t nv = v;
            if (k.percent) nv -= (nv - d.def) * k.percent / 65536;
            if (k.amount) nv = nv > d.def ? std::max<int64_t>(d.def, nv - k.amount) : std::min<int64_t>(d.def, nv + k.amount);
            fieldPut(sim, m, fi, f, base + c, fieldClamp(d, nv));
        });
        S.cellsVisited += uint64_t(S.work.size()) * kFieldChunk * kFieldChunk;
    }
}

static void fieldDiffuse(GridFieldStore::Field& f, const GridFieldDef& d, const FieldKernelDef& k, int fi, Simulation& sim, GameCore& m) {
    GridFieldsScratch& S = scratchOf(sim.world());
    fieldWorkChunks(S, f, true);
    if (S.work.empty()) return;
    if (S.tmp.size() < f.cells()) S.tmp.resize(f.cells());
    const int nb = k.eight ? 8 : 4;
    for (int l = 0; l < f.layers; ++l) {
        const size_t base = size_t(l) * f.cells();
        const int32_t* v = f.v.data() + base;
        forWork(f, S.work, [&](size_t c, int x, int y) {
            int64_t sum = 0; int n = 0;
            for (int q = 0; q < nb; ++q) {
                const int nx = x + kDx[q], ny = y + kDy[q];
                if (nx < 0 || ny < 0 || nx >= f.w || ny >= f.h) continue;   // edges: no flux out of the map
                sum += v[ny * f.w + nx]; ++n;
            }
            const int64_t self = v[c];
            S.tmp[c] = n ? fieldClamp(d, self + (sum / n - self) * k.rate / 65536) : int32_t(self);
        });
        forWork(f, S.work, [&](size_t c, int, int) { fieldPut(sim, m, fi, f, base + c, S.tmp[c]); });
        S.cellsVisited += uint64_t(S.work.size()) * kFieldChunk * kFieldChunk;
    }
}

static bool fieldFuelOk(Simulation& sim, int fi, const FieldKernelDef& k, size_t kIndex, size_t cell, int32_t& fuelValue) {
    GridFieldsData& D = dataOf(sim.world());
    GridFieldsScratch& S = scratchOf(sim.world());
    fuelValue = 0;
    const FieldFuelDef& fu = k.fuel;
    if (!fu.any()) return true;
    bool ok = false;
    if (fu.field >= 0) {
        const auto& ff = gridFieldStore(sim)->fields[size_t(fu.field)];
        fuelValue = ff.v[cell];
        ok = fuelValue >= fu.fieldMin;
    }
    if (!ok && !D.fuelMask[size_t(fi)][kIndex].empty()) ok = D.fuelMask[size_t(fi)][kIndex][cell] != 0;
    if (!ok && fu.tags) ok = S.tagMask[cell] != 0;
    return ok;
}

static void fieldSpread(GridFieldStore::Field& f, const GridFieldDef& d, const FieldKernelDef& k, int fi, Simulation& sim, GameCore& m) {
    GridFieldsData& D = dataOf(sim.world());
    GridFieldsScratch& S = scratchOf(sim.world());
    fieldWorkChunks(S, f, false);
    if (S.work.empty()) return;
    const size_t kIndex = size_t(&k - d.kernels.data());
    if (k.fuel.tags) {   // cells with a unit of the fuel tags (trees), this run
        S.tagMask.assign(f.cells(), 0);
        const Rules& R = m.rules();
        sim.world().each<Unit, Transform>([&](Entity, Unit& u, Transform& t) {
            if (u.hp <= Real{} || !(R.types[u.type].tags & k.fuel.tags)) return;
            int cx, cz;
            if (gridFieldCellOf(D, fi, t.pos.x, t.pos.z, cx, cz)) S.tagMask[size_t(cz * f.w + cx)] = 1;
        });
    }
    const int nb = k.eight ? 8 : 4;
    // spread chance scale (map environment: rain lowers the grass fire spread)
    const int64_t scale = size_t(fi) < D.spreadScale.size() ? D.spreadScale[size_t(fi)] : 65536;
    const bool random = k.chance > 0 || k.fuelChance > 0 || scale < 65536;
    std::vector<std::pair<size_t, int32_t>> ignite;
    for (int l = 0; l < f.layers; ++l) {
        const size_t base = size_t(l) * f.cells();
        ignite.clear();
        forWork(f, S.work, [&](size_t c, int x, int y) {
            if (f.v[base + c] < k.above) return;
            for (int q = 0; q < nb; ++q) {
                const int nx = x + kDx[q], ny = y + kDy[q];
                if (nx < 0 || ny < 0 || nx >= f.w || ny >= f.h) continue;
                const size_t n = size_t(ny * f.w + nx);
                if (f.v[base + n] >= k.below) continue;
                int32_t fuel = 0;
                if (!fieldFuelOk(sim, fi, k, kIndex, n, fuel)) continue;
                if (random) {
                    int64_t p = (k.chance > 0 || k.fuelChance > 0) ? std::min<int64_t>(65536, k.chance + int64_t(k.fuelChance) * fuel) : 65536;
                    p = p * scale >> 16;
                    if (int64_t(sim.rng().below(65536)) >= p) continue;
                }
                ignite.push_back({n, k.set});
            }
        });
        for (auto& [n, v] : ignite) fieldPut(sim, m, fi, f, base + n, fieldClamp(d, std::max(f.v[base + n], v)));
        S.cellsVisited += uint64_t(S.work.size()) * kFieldChunk * kFieldChunk;
    }
}

static void fieldFlow(GridFieldStore::Field& f, const GridFieldDef& d, const FieldKernelDef& k, int fi, Simulation& sim, GameCore& m) {
    GridFieldsData& D = dataOf(sim.world());
    GridFieldsScratch& S = scratchOf(sim.world());
    fieldWorkChunks(S, f, true);
    if (S.work.empty()) return;
    if (S.tmp.size() < f.cells()) S.tmp.resize(f.cells());
    const std::vector<int64_t>& gr = D.ground[size_t(fi)];
    const int nb = k.eight ? 8 : 4;
    if (S.flowDelta.size() < f.cells()) S.flowDelta.assign(f.cells(), 0);
    const int32_t* v = f.v.data();
    forWork(f, S.work, [&](size_t c, int, int) { S.flowDelta[c] = 0; });
    forWork(f, S.work, [&](size_t c, int x, int y) {
        const int64_t depth = v[c];
        if (depth <= k.minDepth) return;
        const int64_t H = gr[c] + depth;
        int64_t dk[8] = {}, D = 0, maxD = 0;
        for (int q = 0; q < nb; ++q) {
            const int nx = x + kDx[q], ny = y + kDy[q];
            if (nx < 0 || ny < 0 || nx >= f.w || ny >= f.h) continue;
            const size_t n = size_t(ny * f.w + nx);
            const int64_t diff = H - (gr[n] + v[n]);
            if (diff > 0) { dk[q] = diff; D += diff; maxD = std::max(maxD, diff); }
        }
        if (D <= 0) return;
        const int64_t out = std::min(depth - k.minDepth, maxD / 2) * k.rate / 65536;
        if (out <= 0) return;
        int64_t sent = 0;
        for (int q = 0; q < nb; ++q) {
            if (!dk[q]) continue;
            const int64_t part = out * dk[q] / D;
            if (part <= 0) continue;
            S.flowDelta[size_t((y + kDy[q]) * f.w + x + kDx[q])] += part;
            sent += part;
        }
        S.flowDelta[c] -= sent;
    });
    forWork(f, S.work, [&](size_t c, int, int) { if (S.flowDelta[c]) fieldPut(sim, m, fi, f, c, fieldClamp(d, int64_t(v[c]) + S.flowDelta[c])); });
    S.cellsVisited += uint64_t(S.work.size()) * kFieldChunk * kFieldChunk;
}

static void fieldConsume(GridFieldStore::Field& f, const GridFieldDef& d, const FieldKernelDef& k, int fi, Simulation& sim, GameCore& m) {
    GridFieldsData& D = dataOf(sim.world());
    GridFieldsScratch& S = scratchOf(sim.world());
    (void)d;
    fieldWorkChunks(S, f, false);
    if (S.work.empty() || k.fuelField < 0) return;
    GridFieldStore::Field& ff = gridFieldStore(sim)->fields[size_t(k.fuelField)];
    const GridFieldDef& fd = D.defs[size_t(k.fuelField)];
    forWork(f, S.work, [&](size_t c, int, int) {
        if (f.v[c] < k.above) return;
        const int64_t nfv = int64_t(ff.v[c]) - k.amount;
        fieldPut(sim, m, k.fuelField, ff, c, fieldClamp(fd, nfv));
        if (nfv <= 0) fieldPut(sim, m, fi, f, c, k.out);
    });
    S.cellsVisited += uint64_t(S.work.size()) * kFieldChunk * kFieldChunk;
}

static void fieldRunKernel(Simulation& sim, GameCore& m, int fi, const FieldKernelDef& k) {
    GridFieldsData& D = dataOf(sim.world());
    GridFieldStore::Field& f = gridFieldStore(sim)->fields[size_t(fi)];
    const GridFieldDef& d = D.defs[size_t(fi)];
    switch (k.kind) {
    case FieldKernelKind::Decay: fieldDecay(f, d, k, fi, sim, m); break;
    case FieldKernelKind::Diffuse: fieldDiffuse(f, d, k, fi, sim, m); break;
    case FieldKernelKind::Spread: fieldSpread(f, d, k, fi, sim, m); break;
    case FieldKernelKind::Flow: fieldFlow(f, d, k, fi, sim, m); break;
    case FieldKernelKind::Consume: fieldConsume(f, d, k, fi, sim, m); break;
    }
}

// ================================================================= emitters and effects

static void fieldEmit(Simulation& sim, GameCore& m) {
    GridFieldsData& D = dataOf(sim.world());
    const uint32_t tick = sim.tick();
    for (uint32_t p : D.emitPeriods) {
        if (tick % p != 0) continue;
        sim.world().each<Unit, Owner, Transform>([&](Entity, Unit& u, Owner& o, Transform& t) {
            if (u.type >= D.emitters.size() || D.emitters[u.type].empty() || u.hp <= Real{} || (u.flags & kUnitOffMap)) return;
            for (const GridFieldEmitter& em : D.emitters[u.type]) {
                if (em.def.period != p || ((u.flags & kUnitUnderConstruction) && !em.def.whileBuilding)) continue;
                const int layer = gridFieldLayerFor(D, em.def.field, o.player);
                if (layer < 0) continue;
                const int mode = em.def.mode == 0 ? 1 : em.def.mode == 1 ? 2 : 0;
                gridFieldFillCircle(sim, m, em.def.field, t.pos.x, t.pos.z, em.def.radius, layer, em.def.amount, mode);
            }
        });
    }
}

static int32_t fieldValueFor(const GridFieldStore::Field& f, const GridFieldDef& d, const FieldEffectDef& e, size_t cell, uint8_t owner, Simulation& sim, const GameCore& m) {
    if (!d.perPlayer) return f.v[cell];
    if (e.who == FieldWho::Own) return owner >= 1 && int(owner) < f.layers ? f.v[size_t(owner) * f.cells() + cell] : d.def;
    int32_t best = INT32_MIN;
    for (int l = 1; l < f.layers; ++l) {
        if (e.who == FieldWho::Enemies && !m.hostile(sim, uint8_t(l), owner)) continue;
        best = std::max(best, f.v[size_t(l) * f.cells() + cell]);
    }
    return best == INT32_MIN ? d.def : best;
}

namespace {
bool anyLive(const GridFieldStore::Field& f) { for (auto c : f.live) if (c) return true; return false; }
bool unitMatches(const FieldEffectDef& e, const UnitType& t) {
    if (t.structure ? !e.structures : !e.units) return false;
    if (e.tags && !(t.tags & e.tags)) return false;
    return !(t.tags & e.notTags);
}
} // namespace

static void fieldEffects(Simulation& sim, GameCore& m) {
    GridFieldsData& D = dataOf(sim.world());
    const uint32_t tick = sim.tick();
    GridFieldStore& st = *gridFieldStore(sim);
    World& w = sim.world();
    const Rules& R = m.rules();
    struct Hit { Entity e; uint8_t owner; size_t eff; int32_t value; };
    std::vector<Hit> hits;
    for (size_t fi = 0; fi < D.defs.size(); ++fi) {
        const GridFieldDef& d = D.defs[fi];
        const GridFieldStore::Field& f = st.fields[fi];
        for (size_t ei = 0; ei < d.effects.size(); ++ei) {
            const FieldEffectDef& e = d.effects[ei];
            if (e.kind != FieldEffectKind::Damage && e.kind != FieldEffectKind::Status && e.kind != FieldEffectKind::Yield) continue;
            if (tick % e.period != 0) continue;
            const bool idle = !anyLive(f) && d.def < e.above;
            if (idle) continue;
            const Real perRun = e.perSecond * int64_t(e.period) / int64_t(sim.tickRate());
            if (e.kind == FieldEffectKind::Yield && d.perPlayer) {   // per owned cell
                for (int l = 1; l < f.layers; ++l) {
                    int64_t sum = 0;
                    const size_t base = size_t(l) * f.cells();
                    for (size_t c = 0; c < f.cells(); ++c)
                        if (f.v[base + c] >= e.above) sum += e.scaled && e.above > 0 ? f.v[base + c] : std::max<int32_t>(1, e.above);
                    if (sum && e.above > 0) m.addResource(sim, uint8_t(l), uint16_t(e.resource), perRun * sum / e.above);
                    else if (sum) m.addResource(sim, uint8_t(l), uint16_t(e.resource), perRun * sum);
                }
                continue;
            }
            hits.clear();
            w.each<Unit, Owner, Transform>([&](Entity ent, Unit& u, Owner& o, Transform& t) {
                if (u.hp <= Real{} || (u.flags & kUnitOffMap) || !unitMatches(e, R.types[u.type])) return;
                int cx, cz;
                if (!gridFieldCellOf(D, int(fi), t.pos.x, t.pos.z, cx, cz)) return;
                const int32_t v = fieldValueFor(f, d, e, size_t(cz * f.w + cx), o.player, sim, m);
                if (v >= e.above) hits.push_back({ent, o.player, ei, v});
            });
            for (const Hit& h : hits) {
                if (!w.alive(h.e) || !w.has<Unit>(h.e)) continue;
                const Real scale = e.scaled && e.above > 0 ? Real::fromInt(h.value) / e.above : Real::fromInt(1);
                switch (e.kind) {
                case FieldEffectKind::Damage:
                    if (w.get<Unit>(h.e).hp > Real{}) m.dealDamage(sim, h.e, perRun * scale, e.damageType, kNullEntity, 0);
                    break;
                case FieldEffectKind::Status: {
                    EffectCtx ctx;
                    ctx.point = w.get<Transform>(h.e).pos;
                    const Real dur = e.seconds > Real{} ? e.seconds : Real::fromInt(int64_t(e.period) * 2) / int64_t(sim.tickRate());
                    m.addStatus(sim, h.e, e.status, dur, ctx);
                    break;
                }
                case FieldEffectKind::Yield:
                    if (h.owner >= 1 && h.owner < sideEconomySlots(w)) m.addResource(sim, h.owner, uint16_t(e.resource), perRun * scale);
                    break;
                default: break;
                }
            }
        }
    }
}

void tickGridFields(Simulation& sim, GameCore& m) {
    GridFieldsData& D = dataOf(sim.world());
    if (D.defs.empty()) return;
    fieldEmit(sim, m);
    const uint32_t tick = sim.tick();
    for (size_t fi = 0; fi < D.defs.size(); ++fi)
        for (const FieldKernelDef& k : D.defs[fi].kernels)
            if (tick >= k.phase && (tick - k.phase) % k.period == 0) fieldRunKernel(sim, m, int(fi), k);
    fieldEffects(sim, m);
}

Real gridFieldSpeedMul(Simulation& sim, const GameCore& m, Vec3 pos, uint8_t owner) {
    GridFieldsData& D = dataOf(sim.world());
    Real mul = Real::fromInt(1);
    const GridFieldStore* st = gridFieldStore(sim);
    if (!st) return mul;
    for (size_t fi = 0; fi < D.defs.size(); ++fi)
        for (const FieldEffectDef& e : D.defs[fi].effects) {
            if (e.kind != FieldEffectKind::Speed) continue;
            int cx, cz;
            if (!gridFieldCellOf(D, int(fi), pos.x, pos.z, cx, cz)) continue;
            const auto& f = st->fields[fi];
            if (fieldValueFor(f, D.defs[fi], e, size_t(cz * f.w + cx), owner, sim, m) >= e.above) mul = mul * e.mul;
        }
    return mul;
}

void gridFieldVisionBlockers(Simulation& sim, const std::function<void(int, int, int64_t)>& raise) {
    GridFieldsData& D = dataOf(sim.world());
    const GridFieldStore* st = gridFieldStore(sim);
    if (!st) return;
    for (size_t fi = 0; fi < D.defs.size(); ++fi)
        for (const FieldEffectDef& e : D.defs[fi].effects) {
            if (e.kind != FieldEffectKind::BlockVision) continue;
            const auto& f = st->fields[fi];
            const int res = D.defs[fi].resolution;
            const int64_t hgt = (q16(e.height) * 64) >> kQ16FracBits;
            const bool all = D.defs[fi].def >= e.above;
            for (int c = 0; c < f.cw * f.ch; ++c) {
                if (!all && !f.live[size_t(c)]) continue;
                const int x0 = (c % f.cw) * kFieldChunk, y0 = (c / f.cw) * kFieldChunk;
                for (int y = y0; y < std::min(f.h, y0 + kFieldChunk); ++y)
                    for (int x = x0; x < std::min(f.w, x0 + kFieldChunk); ++x) {
                        if (fieldCellMax(f, size_t(y * f.w + x)) < e.above) continue;
                        for (int my = y * res; my < std::min(D.mapH, y * res + res); ++my)
                            for (int mx = x * res; mx < std::min(D.mapW, x * res + res); ++mx) raise(mx, my, hgt);
                    }
            }
        }
}

void gridFieldReveal(Simulation& sim, const std::function<void(uint8_t, size_t)>& see) {
    GridFieldsData& D = dataOf(sim.world());
    const GridFieldStore* st = gridFieldStore(sim);
    if (!st) return;
    const int np = int(sideEconomySlots(sim.world()));
    for (size_t fi = 0; fi < D.defs.size(); ++fi)
        for (const FieldEffectDef& e : D.defs[fi].effects) {
            if (e.kind != FieldEffectKind::Reveal) continue;
            const auto& f = st->fields[fi];
            const int res = D.defs[fi].resolution;
            for (int c = 0; c < f.cw * f.ch; ++c) {
                if (!f.live[size_t(c)] && D.defs[fi].def < e.above) continue;
                const int x0 = (c % f.cw) * kFieldChunk, y0 = (c / f.cw) * kFieldChunk;
                for (int y = y0; y < std::min(f.h, y0 + kFieldChunk); ++y)
                    for (int x = x0; x < std::min(f.w, x0 + kFieldChunk); ++x) {
                        const size_t cell = size_t(y * f.w + x);
                        for (int l = 0; l < f.layers; ++l) {
                            if (f.v[size_t(l) * f.cells() + cell] < e.above) continue;
                            const bool toAll = e.all || !D.defs[fi].perPlayer;
                            for (int my = y * res; my < std::min(D.mapH, y * res + res); ++my)
                                for (int mx = x * res; mx < std::min(D.mapW, x * res + res); ++mx) {
                                    const size_t i = size_t(my * D.mapW + mx);
                                    if (toAll) for (int p = 1; p < np; ++p) see(uint8_t(p), i);
                                    else if (l >= 1) see(uint8_t(l), i);
                                }
                            if (toAll) break;
                        }
                    }
            }
        }
}

void gridFieldApplyEffect(Simulation& sim, GameCore& m, const EffectDef& e, const EffectCtx& ctx) {
    GridFieldsData& D = dataOf(sim.world());
    if (e.field < 0 || size_t(e.field) >= D.defs.size()) return;
    World& w = sim.world();
    Vec3 at = ctx.point;
    if (w.alive(ctx.target) && w.has<Transform>(ctx.target)) at = w.get<Transform>(ctx.target).pos;
    const int layer = gridFieldLayerFor(D, e.field, ctx.owner);
    if (layer < 0) return;
    const int32_t v = D.defs[size_t(e.field)].raw(e.fieldAmount * ctx.scale);
    const int mode = e.fieldOp == 0 ? 1 : e.fieldOp == 1 ? 0 : 2;
    gridFieldFillCircle(sim, m, e.field, at.x, at.z, e.radius, layer, v, mode);
}

// ================================================================= hashing and saves

void hashGridFields(Simulation& sim, Hasher& h) {
    GridFieldStore* st = gridFieldStore(sim);
    if (!st) return;
    h.u32(uint32_t(st->fields.size()));
    for (auto& f : st->fields) {
        for (int c = 0; c < f.cw * f.ch; ++c) {
            if (f.hashDirty[size_t(c)]) {
                Hasher ch;
                const int x0 = (c % f.cw) * kFieldChunk, y0 = (c / f.cw) * kFieldChunk;
                for (int l = 0; l < f.layers; ++l)
                    for (int y = y0; y < std::min(f.h, y0 + kFieldChunk); ++y)
                        ch.bytes(&f.v[size_t(l) * f.cells() + size_t(y * f.w + x0)], size_t(std::min(kFieldChunk, f.w - x0)) * sizeof(int32_t));
                const_cast<GridFieldStore::Field&>(f).chunkHash[size_t(c)] = ch.value();
                const_cast<GridFieldStore::Field&>(f).hashDirty[size_t(c)] = 0;
            }
            h.u64(f.chunkHash[size_t(c)]);
        }
    }
    h.u32(uint32_t(st->crossings.size()));
    for (auto& c : st->crossings) { h.u32(c.hook); h.u32(c.layer); h.i32(c.cell); h.i32(c.value); }
}

namespace {
// run-length encoding of int32 cells (most cells repeat their neighbour)
void ioRun(Archive& a, std::vector<int32_t>& v, size_t expect) {
    uint32_t n = uint32_t(v.size());
    io(a, n);
    if (a.writing()) {
        size_t i = 0;
        while (i < v.size()) {
            size_t j = i + 1;
            while (j < v.size() && v[j] == v[i]) ++j;
            uint32_t run = uint32_t(j - i);
            int32_t val = v[i];
            io(a, run); io(a, val);
            i = j;
        }
        return;
    }
    if (n != expect) { a.fail(); return; }
    size_t i = 0;
    while (i < n && a.ok()) {
        uint32_t run = 0; int32_t val = 0;
        io(a, run); io(a, val);
        if (run == 0 || i + run > n) { a.fail(); return; }
        std::fill(v.begin() + ptrdiff_t(i), v.begin() + ptrdiff_t(i + run), val);
        i += run;
    }
}
} // namespace

void ioGridFields(Simulation& sim, Archive& a) {
    GridFieldsData& D = dataOf(sim.world());
    GridFieldStore* st = gridFieldStore(sim);
    if (!st) return;
    uint32_t nf = uint32_t(st->fields.size());
    aiverse::io(a, nf);
    if (!a.writing() && nf != st->fields.size()) { a.fail(); return; }
    for (size_t fi = 0; fi < st->fields.size() && a.ok(); ++fi) {
        auto& f = st->fields[fi];
        ioRun(a, f.v, f.v.size());
        std::vector<int32_t> blk(f.blockOn.begin(), f.blockOn.end());
        ioRun(a, blk, f.blockOn.size());
        if (!a.writing()) {
            for (size_t i = 0; i < f.blockOn.size(); ++i) f.blockOn[i] = uint8_t(blk[i] != 0);
            std::fill(f.live.begin(), f.live.end(), uint16_t(0));
            for (size_t i = 0; i < f.v.size(); ++i)
                if (f.v[i] != D.defs[fi].def) { const size_t c = i % f.cells(); ++f.live[size_t(f.chunkOf(int(c % size_t(f.w)), int(c / size_t(f.w))))]; }
            std::fill(f.hashDirty.begin(), f.hashDirty.end(), uint8_t(1));
            ++f.version;
        }
    }
    uint32_t nc = a.count(st->crossings.size(), 14);
    if (!a.writing()) st->crossings.assign(nc, {});
    for (auto& c : st->crossings) { aiverse::io(a, c.hook); aiverse::io(a, c.layer); aiverse::io(a, c.cell); aiverse::io(a, c.value); }
}

} // namespace aiverse::game
