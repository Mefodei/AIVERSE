// Grid fields at run time (data: GridFieldData.h, reference: docs/fields.md).
//
// State: the GridFieldStore world resource (present only in games with fields, so other games keep their
// checksums and saves): per field one int32 per cell and layer, a per-chunk count of cells that differ from the
// default ("live" chunks: kernels only visit live chunks and their neighbours, so an idle field costs nothing),
// the cells whose movement blocking is applied to MapGrid::blocked, and per-chunk hashes that are recomputed
// only for chunks written since the last checksum. Rollback copies the resource like any other.
//
// Config: the GridFieldsConfig world resource (set only in games with fields; read-only after setup except Lua
// hook registration while scripts load and spread scales set at setup): definitions with resolved indices, static
// fuel masks (terrain / materials), ground heights for flow, emitters per type, Lua threshold hooks. It holds the
// data and the kernels' scratch buffers through shared pointers, so world snapshots copy two pointers. Every kernel is integer-only, visits chunks in index order and cells in row-major order,
// reads the previous values and writes a scratch copy (double buffer); random spread uses sim.rng() in that
// fixed order.
#pragma once
#include <cstdint>
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "GridFieldData.h"
#include "../core/ECS.h"
#include "../core/Fixed.h"

namespace aiverse { class Simulation; class Hasher; class Archive; }

namespace aiverse::game {

class GameCore;
struct MapGrid;
struct EffectDef;
struct EffectCtx;

constexpr int kFieldChunk = 16;   // field cells per chunk side

struct GridFieldStore {
    struct Field {
        int w = 0, h = 0, layers = 1, cw = 0, ch = 0;
        std::vector<int32_t> v;          // layers * w * h, row-major per layer
        std::vector<uint16_t> live;      // per chunk: cells (all layers) != default
        std::vector<uint8_t> blockOn;    // per cell: movement blocking applied (fields with a blockMove effect)
        std::vector<uint64_t> chunkHash; // derived: hash of the chunk's values (valid unless hashDirty)
        std::vector<uint8_t> hashDirty;
        uint32_t version = 0;            // presentation: bumps on every change
        size_t cells() const { return size_t(w) * size_t(h); }
        int chunkOf(int x, int y) const { return (y / kFieldChunk) * cw + x / kFieldChunk; }
    };
    std::vector<Field> fields;
    struct Crossing { uint16_t hook = 0; uint8_t layer = 0; int32_t cell = 0, value = 0; };
    std::vector<Crossing> crossings;     // threshold crossings of this tick (consumed by the scripts phase)
    uint32_t crossTick = 0;
};

struct GridFieldHook { int16_t field = -1; int32_t value = 0; bool fall = false; };   // Lua on_field_threshold

struct GridFieldEmitter { FieldEmitDef def; };
struct GridFieldsData {
    std::vector<GridFieldDef> defs;
    std::vector<std::vector<GridFieldEmitter>> emitters;   // per unit type
    std::vector<uint32_t> emitPeriods;                     // distinct periods (sorted)
    std::vector<std::vector<std::vector<uint8_t>>> fuelMask;   // [field][kernel]: static fuel per cell (empty: none)
    std::vector<std::vector<int64_t>> ground;              // [field]: terrain height in field units (flow kernels only)
    std::vector<int> layerCount;                           // [field]: layers (1, or player slots + 1)
    std::vector<int> blockEffect;                          // [field]: index of the blockMove effect, -1 none
    std::vector<GridFieldHook> hooks;
    std::vector<int64_t> spreadScale;                      // [field]: Q16 chance scale of spread kernels (default 1)
    std::vector<std::vector<int>> hooksOf;                 // [field] -> hook indices
    bool blocksVision = false, hasSpeed = false;
    int mapW = 0, mapH = 0;
};
struct GridFieldsScratch {   // not state
    std::vector<int32_t> tmp;
    std::vector<int64_t> flowDelta;
    std::vector<int32_t> work;
    std::vector<uint8_t> mark, tagMask;
    uint64_t cellsVisited = 0;   // perf diagnostics (tests / bench): kernel cells visited since setup
};
struct GridFieldsConfig { std::shared_ptr<GridFieldsData> data; std::shared_ptr<GridFieldsScratch> scratch; };

const GridFieldsData* gridFieldsData(const World& w);   // null: the game has no grid fields
int gridFieldFind(const GridFieldsData& D, const std::string& id);
// setup: after setupMap (grid, players) - defs from rules + map, initial values, emitters
void setupGridFields(Simulation& sim, GameCore& m, const Json& map);
void tickGridFields(Simulation& sim, GameCore& m);          // the "gridfields" system
void hashGridFields(Simulation& sim, Hasher& h);
void ioGridFields(Simulation& sim, Archive& a);             // save states (after Save.cpp's own data)
int gridFieldAddHook(World& w, int field, int32_t value, bool fall);   // Lua registration (while scripts load)
// spread kernels of `field` succeed with chance x scale (0..1; setup only, e.g. rain over a grass fire). Not state:
// set from the match data by every peer before the first tick.
void gridFieldSetSpreadScale(World& w, int field, Real scale);
uint64_t gridFieldCellsVisited(const World& w);

// ---- cell access (field cells; layer 0 for plain fields, the player slot for per-player fields)
GridFieldStore* gridFieldStore(Simulation& sim);
bool gridFieldCellOf(const GridFieldsData& D, int field, Real x, Real z, int& cx, int& cz);   // world -> field cell (false: outside)
Vec3 gridFieldCenterOf(const GridFieldsData& D, int field, int cx, int cz);
int32_t gridFieldGet(Simulation& sim, int field, int cx, int cz, int layer = 0);
// set / add / max one cell (clamped); returns true when the value changed
bool gridFieldWrite(Simulation& sim, GameCore& m, int field, int cx, int cz, int layer, int32_t v, int mode);   // mode 0 set, 1 add, 2 max
// disc of world radius around (x, z) (radius 0: the one cell); returns cells changed
int gridFieldFillCircle(Simulation& sim, GameCore& m, int field, Real x, Real z, Real radius, int layer, int32_t v, int mode);
int gridFieldFillRect(Simulation& sim, GameCore& m, int field, int cx0, int cz0, int cx1, int cz1, int layer, int32_t v, int mode);
int gridFieldLayerFor(const GridFieldsData& D, int field, uint8_t owner);   // -1: no layer for this owner
int gridFieldLayers(const GridFieldsData& D, int field);

// ---- hooks into other systems
Real gridFieldSpeedMul(Simulation& sim, const GameCore& m, Vec3 pos, uint8_t owner);   // multiplier of speed effects at pos
// vision: occluders over the map cells / reveal cells to players
void gridFieldVisionBlockers(Simulation& sim, const std::function<void(int x, int y, int64_t h)>& raise);   // h: 1/64 units
void gridFieldReveal(Simulation& sim, const std::function<void(uint8_t, size_t)>& see);
void gridFieldApplyEffect(Simulation& sim, GameCore& m, const EffectDef& e, const EffectCtx& ctx);   // EffectKind::Field

} // namespace aiverse::game
