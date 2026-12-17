// Detail-resolution terrain editing (brush kernels: engine/world/TerrainBrush.h, shared with LivePatch terrain) (docs/terrain.md "Detail surface"): the map's visual detail
// heightmap terrain.detail ((w*k+1) x (h*k+1) samples, k per cell) and its splat weights. Sculpt brushes
// work at sample resolution with soft falloff (raise / lower / smooth / flatten / noise / set / erode /
// stamp), material painting writes splat weights per sample, 16-bit PNG import / export at detail
// resolution. On heightfield maps the simulation corners follow the detail (sampled at the corners),
// so units stand on what is drawn; on cliff-level maps the simulation is untouched (map_validate
// reports where the visual surface leaves the simulated one).
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include "TerrainOps.h"
#include "engine/view/game/GameGroundCoverConfig.h"
#include "FieldOps.h"
#include "engine/view/game/GameTerrainDetail.h"
#include "engine/view/game/GameTerrainSurface.h"
#include "engine/world/TerrainBrush.h"

namespace aiverse::editor {

namespace {
Json str(const std::string& s) { return Json::string(s); }
game::MapGrid gridOfDoc(const MapData& d) {
    game::MapGrid g;
    g.init(d.w, d.h);
    for (int i = 0; i < d.w * d.h; ++i) {
        g.flags[size_t(i)] = game::cellFlagsFromChar(d.cells[size_t(i)]);
        g.level[size_t(i)] = d.levels[size_t(i)];
        g.height[size_t(i)] = d.heights[size_t(i)];
    }
    if (d.corners.size() == size_t((d.w + 1) * (d.h + 1))) g.corner = d.corners;
    return g;
}
// visual terrain block of the project (rules then game.json, game.json wins per key)
Json visualTerrain(const Workspace& ws) {
    Json t = ws.project.rulesJson["terrain"].isObject() ? ws.project.rulesJson["terrain"] : Json::object();
    if (ws.project.manifest["terrain"].isObject()) for (auto& [k, v] : ws.project.manifest["terrain"].members()) t.set(k, v);
    return t;
}
float f16(int16_t v) { return float(v) / 16.0f; }
} // namespace

// Creates the detail layer from the surface the player sees now (classic or smooth style).
bool ensureDetail(Workspace& ws, int scale) {
    MapData& d = ws.map.data;
    const size_t n = size_t(d.w * scale + 1) * size_t(d.h * scale + 1);
    if (d.detailScale > 0 && d.detail.size() == size_t(d.w * d.detailScale + 1) * size_t(d.h * d.detailScale + 1)) return false;
    const Json vt = visualTerrain(ws);
    const bool smooth = vt.getStr("style") == "smooth";
    game::MapGrid g = gridOfDoc(d);
    const float lh = float(ws.project.rules.levelHeight.toDouble());
    game::terrain::DetailSurface ds;
    ds.init(d.w, d.h, scale);
    game::terrain::DetailParams p;
    p.scale = scale;
    if (const Json& dl = vt["detailLook"]; dl.isObject()) {
        p.bevel = float(dl["bevel"].toDouble(p.bevel)); p.wobble = float(dl["wobble"].toDouble(p.wobble)); p.noise = float(dl["roughness"].toDouble(p.noise));
    }
    if (!smooth) { p.bevel = 0.12f; p.wobble = 0; p.noise = 0; }   // classic look: keep the cliffs, only sample them
    if (g.hasCorners()) game::terrain::synthCorners(g, p, ds); else game::terrain::synthLevels(g, lh, false, p, ds);
    d.detailScale = scale;
    d.detail = game::terrain::detailToInt16(ds);
    d.detail.resize(n);
    return true;
}

// Heightfield maps: the simulation corners take the detail height at each corner.
static void syncCorners(MapData& d, int x0, int y0, int x1, int y1) {
    if (d.corners.size() != size_t((d.w + 1) * (d.h + 1)) || d.detailScale <= 0) return;
    const int k = d.detailScale, SW = d.w * k + 1;
    for (int Y = std::max(0, y0); Y <= std::min(d.h, y1); ++Y)
        for (int X = std::max(0, x0); X <= std::min(d.w, x1); ++X)
            d.corners[size_t(Y * (d.w + 1) + X)] = d.detail[size_t(Y * k) * size_t(SW) + size_t(X * k)];
}

namespace tb = world::terrain_brush;
static tb::Op brushOp(Sculpt s) { return tb::Op(uint8_t(s)); }   // same order (static_assert below)
static_assert(uint8_t(Sculpt::Stamp) == uint8_t(tb::Op::Stamp) && uint8_t(Sculpt::Erode) == uint8_t(tb::Op::Erode) &&
              uint8_t(Sculpt::Smooth) == uint8_t(tb::Op::Smooth) && uint8_t(Sculpt::Set) == uint8_t(tb::Op::Set));
static tb::HeightGrid heightGrid(MapData& d) { return {d.detail.data(), d.w * d.detailScale + 1, d.h * d.detailScale + 1, d.detailScale}; }

// splat weights per sample: initialised from the cell kinds (visual terrain.cells) the first time
static void ensureSplat(Workspace& ws) {
    MapData& d = ws.map.data;
    const int k = d.detailScale, SW = d.w * k + 1, SH = d.h * k + 1;
    if (d.detailSplat.size() == size_t(SW) * size_t(SH) * 4) return;
    const Json vt = visualTerrain(ws);
    std::vector<std::string> ids;
    for (auto& l : vt["layers"].items()) ids.push_back(l.getStr("id"));
    auto layerOf = [&](const char* kind) {
        const Json& c = vt["cells"][kind];
        const std::string id = c.isString() ? c.str() : c.getStr("layer");
        for (size_t i = 0; i < ids.size(); ++i) if (ids[i] == id) return int(i);
        return 0;
    };
    const std::vector<uint8_t> painted = materialLayer(d);
    d.detailSplat.assign(size_t(SW) * size_t(SH) * 4, 0);
    for (int j = 0; j < SH; ++j)
        for (int i = 0; i < SW; ++i) {
            const int cx = std::min(i / k, d.w - 1), cy = std::min(j / k, d.h - 1);
            const size_t ci = d.idx(cx, cy);
            const uint8_t f = game::cellFlagsFromChar(d.cells[ci]);
            const char* kind = !(f & game::kCellGround) && (f & game::kCellWater) ? "lakebed" : !(f & game::kCellGround) ? "blocked"
                             : (f & game::kCellRock) ? "rock" : (f & game::kCellRamp) ? "ramp" : (f & game::kCellWater) ? "shallows"
                             : (f & game::kCellNoBuild) ? "sand" : "grass";
            int l = ci < painted.size() && painted[ci] < 4 ? painted[ci] : layerOf(kind);
            d.detailSplat[(size_t(j) * size_t(SW) + size_t(i)) * 4 + size_t(std::clamp(l, 0, 3))] = 255;
        }
}

static void paintSplat(MapData& d, float x, float z, float radius, int layer, float strength, float hardness) {
    tb::paintSplat({d.detailSplat.data(), d.w * d.detailScale + 1, d.h * d.detailScale + 1, d.detailScale}, x, z, radius, layer, strength, hardness);
}
void registerTerrainDetailOps(Workspace& ws) {
    Workspace* w = &ws;
    auto needMap = [w] { if (w->project.dir.empty()) throw std::runtime_error("no game is open: call open_game first"); };
    auto add = [&ws](const char* name, const char* desc, const char* sch, Workspace::OpFn fn) { ws.registerOp({name, desc, Json::parse(sch), std::move(fn)}); };

    add("terrain_detail",
        "The map's visual detail heightmap (terrain.detail: k samples per cell, sub-cell relief; docs/terrain.md). action: "
        "'info' (scale, size, min/max, deviation from the simulation surface), 'create' (scale 1/2/4/8, from the surface drawn now: "
        "smooth style = organic cliffs / bicubic relief), 'remove'. Sculpting with terrain_sculpt {detail:true} creates it on demand. "
        "Visual only; on heightfield maps the corners follow it. Undoable.",
        R"({"properties": {"action": {"type": "string", "enum": ["info", "create", "remove"]}, "scale": {"type": "integer"}}, "required": ["action"]})",
        [w, needMap](const Json& p) {
            needMap();
            MapData& d = w->map.data;
            const std::string a = p.getStr("action");
            Json r = Json::object();
            if (a == "create") {
                const int k = std::clamp(int(p.getInt("scale", 4)), 1, 8);
                w->map.beginEdit();
                d.detail.clear(); d.detailSplat.clear(); d.detailScale = 0;
                ensureDetail(*w, k);
                w->map.touched();
                w->note({Change::Map, 0, 0, d.w - 1, d.h - 1, -1, "Детальный рельеф"});
                r.set("summary", str("Детальный рельеф x" + std::to_string(k)));
            } else if (a == "remove") {
                w->map.beginEdit();
                d.detail.clear(); d.detailSplat.clear(); d.detailScale = 0; d.detailFile.clear();
                w->map.touched();
                r.set("summary", str("Детальный рельеф удалён"));
            }
            r.set("ok", Json::fromBool(true));
            r.set("scale", Json::number(int64_t(d.detailScale)));
            if (d.detailScale > 0 && !d.detail.empty()) {
                const auto [mn, mx] = std::minmax_element(d.detail.begin(), d.detail.end());
                r.set("samples", Json::number(int64_t(d.detail.size())));
                r.set("min", Json::number(double(f16(*mn)), 2)); r.set("max", Json::number(double(f16(*mx)), 2));
                r.set("splat", Json::fromBool(!d.detailSplat.empty()));
                const DetailDeviation dv = detailDeviation(*w, 0.5f);
                r.set("maxDeviation", Json::number(double(dv.maxDev), 2)); r.set("cellsOver", Json::number(int64_t(dv.cellsOver)));
            }
            return r;
        });

    // Season bindings are project settings. Keep the existing set_manifest
    // transaction and history, including on projects with split rules files.
    auto season = [w, needMap]() {
        needMap();
        const Json& rules = w->project.rulesJson["terrain"];
        const Json& game = w->project.manifest["terrain"];
        Json result = Json::object();
        for (const char* key : {"cover", "water"}) {
            const Json& base = rules[key];
            const Json& over = game[key];
            Json value = base.isObject() ? base : Json::object();
            if (base.isString()) value.set("mode", base);
            if (over.isString()) value.set("mode", over);
            if (over.isObject()) for (const auto& [name, item] : over.members()) {
                if (name == "ice" && item.isObject()) {
                    for (const auto& [k, v] : item.members()) value.member("ice").set(k, v);
                } else value.set(name, item);
            }
            result.set(key, value);
        }
        Json available = Json::array();
        for (const auto& def : mapFieldDefs(w->project.rules, w->map))
            if (!def.perPlayer) available.push(str(def.id));
        result.set("fields", available);
        result.set("ok", Json::fromBool(true));
        return result;
    };
    add("terrain_season_get", "Read snow, ice and water settings plus shared fields on the current map.",
        R"({"properties":{}})", [season](const Json&) { return season(); });
    add("terrain_season_set",
        "Bind seasonal cover to shared map fields. Amount uses the field directly. PHYSIS uses it as a threshold. "
        "Flood max limits NEREID rise in metres. Model snow is the mean PHYSIS snowpack at which scenery models wear a "
        "full snow coat (0 = bare models). Only supplied settings change.",
        R"({"additionalProperties":false,"minProperties":1,"properties":{
          "snowField":{"type":"string","description":"Shared snow field ID. Empty unbinds it."},
          "snowMode":{"type":"string","enum":["amount","physis"]},
          "snowLift":{"type":"number","minimum":0,"maximum":2},
          "iceField":{"type":"string","description":"Shared ice field ID. Empty unbinds it."},
          "iceMode":{"type":"string","enum":["amount","physis"]},
          "floodMax":{"type":"number","minimum":0,"maximum":10},
          "modelSnow":{"type":"number","minimum":0,"maximum":100}
        }})", [w, season](const Json& p) {
            const Json current = season();
            if (!p.isObject() || !p.size()) throw std::runtime_error("Specify at least one season setting");
            Json terrain = w->project.manifest["terrain"];
            if (terrain.isNull()) terrain = Json::object();
            if (!terrain.isObject()) throw std::runtime_error("terrain must be an object");
            for (const auto& [key, v] : p.members()) {
                if (key == "modelSnow") {
                    if (!v.isNumber() || !(v.toDouble() >= 0 && v.toDouble() <= 100))
                        throw std::runtime_error(key + " outside the supported range");
                    terrain.member("cover").set("models", v);
                    continue;
                }
                if (key == "floodMax" || key == "snowLift") {
                    const double hi = key == "floodMax" ? 10 : 2;
                    if (!v.isNumber() || !(v.toDouble() >= 0 && v.toDouble() <= hi))
                        throw std::runtime_error(key + " outside the supported range");
                    if (key == "floodMax") {
                        if (terrain["water"].isString()) {
                            Json mode = terrain["water"];
                            terrain.set("water", Json::object());
                            terrain.member("water").set("mode", mode);
                        }
                        terrain.member("water").set("floodMax", v);
                    } else terrain.member("cover").set("lift", v);
                    continue;
                }
                const bool ice = key == "iceField" || key == "iceMode";
                if (!v.isString() || (!ice && key != "snowField" && key != "snowMode"))
                    throw std::runtime_error("Invalid season setting: " + key);
                Json& cover = terrain.member("cover");
                Json& layer = ice ? cover.member("ice") : cover;
                if (key == "snowField" || key == "iceField") {
                    const auto& fields = current["fields"].items();
                    if (!v.str().empty() && std::none_of(fields.begin(), fields.end(),
                        [&](const Json& field) { return field.str() == v.str(); }))
                        throw std::runtime_error("Unknown shared field: " + v.str());
                    layer.set("field", v);
                } else {
                    if (v.str() != "amount" && v.str() != "physis")
                        throw std::runtime_error("Choose amount or physis");
                    layer.set("level", v);
                }
            }
            Json request = Json::object();
            request.set("path", str("terrain"));
            request.set("value", terrain);
            const Json saved = w->call("set_manifest", request);
            if (saved.has("error") || !saved.getBool("ok", true)) return saved;
            return season();
        });

    add("terrain_layer_tiling",
        "Tiling of the visual terrain.layers textures (game.json / rules.json, game.json wins). stochastic=true samples the layer "
        "through the shared sub-tile stochastic lattice (engine/render/StochasticTileSampling.h): sediment, gravel and sand maps "
        "lose their visible tile period at every distance; contrast is kept. High ground-texture tier only (Medium/Low keep one "
        "fetch per layer for mobile). Omit layer to list. Saved immediately; undoable through project history.",
        R"({"properties": {"layer": {"type": "integer"}, "stochastic": {"type": "boolean"}}})",
        [w, needMap](const Json& p) {
            needMap();
            const bool inManifest = w->project.manifest["terrain"]["layers"].isArray();
            if (p.has("layer")) {
                const Json layers = visualTerrain(*w)["layers"];
                const int count = layers.isArray() ? int(layers.items().size()) : 0;
                const int layer = int(p.getInt("layer", -1));
                if (layer < 0 || layer >= std::min(count, 4)) throw std::runtime_error("layer must index terrain.layers (0..3)");
                if (!p.has("stochastic")) throw std::runtime_error("stochastic (boolean) is required with layer");
                Json q = Json::object();
                q.set("path", str("terrain.layers[" + std::to_string(layer) + "].stochastic"));
                q.set("value", Json::fromBool(p.getBool("stochastic", false)));
                const Json applied = w->call(inManifest ? "set_manifest" : "rules_set", q);
                if (!applied.getBool("ok", true)) return applied;
            }
            Json r = Json::object(), list = Json::array();
            const Json layers = visualTerrain(*w)["layers"];
            if (layers.isArray()) for (auto& l : layers.items()) {
                Json e = Json::object();
                e.set("id", str(l.getStr("id")));
                e.set("stochastic", Json::fromBool(l.getBool("stochastic", false)));
                list.push(e);
            }
            r.set("ok", Json::fromBool(true));
            r.set("source", str(inManifest ? "game.json" : "rules.json"));
            r.set("layers", list);
            return r;
        });

    add("terrain_ground_cover",
        "Ground cover of the visual terrain (game.json / rules.json terrain.groundCover, docs/game-format.md § Ground cover): small "
        "models (undergrowth, moss, litter) scattered around the camera by terrain layer, presentation only. Omit cover to read the "
        "block and its parse warnings; cover = the whole block ({radius, chunk, seed, kinds: [{id, model, perCell: {layerId: n}, scale, "
        "maxSlope, sink, castShadow}]}) or null to remove. Saved immediately; undoable through project history.",
        R"({"properties": {"cover": {"type": ["object", "null"]}}})",
        [w, needMap](const Json& p) {
            needMap();
            const bool inManifest = w->project.manifest["terrain"].isObject() || !w->project.rulesJson["terrain"]["groundCover"].isObject();
            if (p.has("cover")) {
                Json q = Json::object();
                q.set("path", str("terrain.groundCover"));
                q.set("value", p["cover"]);
                const Json applied = w->call(inManifest ? "set_manifest" : "rules_set", q);
                if (!applied.getBool("ok", true)) return applied;
            }
            const Json cover = visualTerrain(*w)["groundCover"];
            std::vector<std::string> warnings;
            const game::GroundCoverConfig c = game::parseGroundCover(cover, &warnings);
            Json r = Json::object(), kinds = Json::array(), warn = Json::array();
            for (const auto& k : c.kinds) {
                Json e = Json::object();
                e.set("id", str(k.id));
                e.set("models", Json::number(int64_t(k.models.size())));
                Json per = Json::object();
                for (size_t i = 0; i < k.layerIds.size(); ++i) per.set(k.layerIds[i], Json::number(double(k.perCell[i]), 3));
                e.set("perCell", per);
                kinds.push(e);
            }
            for (auto& m : warnings) warn.push(str(m));
            r.set("ok", Json::fromBool(true));
            r.set("source", str(inManifest ? "game.json" : "rules.json"));
            r.set("cover", cover);
            r.set("kinds", kinds);
            r.set("warnings", warn);
            return r;
        });

    add("terrain_paint_material",
        "Paint a terrain material layer (index 0..3 of the visual terrain.layers) at detail resolution: soft brush at x, y (world units, "
        "fractions allowed), radius in world units, strength 0..1, hardness 0..1; 'points' for a stroke. Creates the detail layer (scale 4) "
        "when missing. Visual only. Undoable.",
        R"({"properties": {"layer": {"type": "integer"}, "x": {"type": "number"}, "y": {"type": "number"}, "radius": {"type": "number"},
            "strength": {"type": "number"}, "hardness": {"type": "number"}, "points": {"type": "array", "items": {"type": "array", "items": {"type": "number"}}}},
            "required": ["layer"]})",
        [w, needMap](const Json& p) {
            needMap();
            const int layer = std::clamp(int(p.getInt("layer", 0)), 0, 3);
            std::vector<std::pair<float, float>> pts;
            if (p["points"].isArray()) for (auto& q : p["points"].items()) pts.push_back({float(q[0].toDouble()), float(q[1].toDouble())});
            else { if (!p.has("x") || !p.has("y")) throw std::runtime_error("expected x, y (or points)"); pts.push_back({float(p["x"].toDouble()), float(p["y"].toDouble())}); }
            w->map.beginEdit();
            ensureDetail(*w, 4);
            ensureSplat(*w);
            const float rad = float(p["radius"].toDouble(2));
            for (auto [x, z] : pts) paintSplat(w->map.data, x, z, rad, layer, float(p["strength"].toDouble(1)), float(p["hardness"].toDouble(0.3)));
            w->map.touched();
            const auto [x0, z0] = pts.front();
            w->note({Change::Cells, int(x0 - rad), int(z0 - rad), int(x0 + rad), int(z0 + rad), -1, "Материал (детально)"});
            Json r = Json::object();
            r.set("ok", Json::fromBool(true));
            r.set("summary", str("Материал земли (детально): слой " + std::to_string(layer)));
            return r;
        });
}

// ------------------------------------------------------------------ helpers used by TerrainOps / validate

void paintDetailMaterial(Workspace& ws, float x, float z, float radius, int layer, float strength, float hardness) {
    ensureDetail(ws, 4);
    ensureSplat(ws);
    paintSplat(ws.map.data, x, z, radius, std::clamp(layer, 0, 3), strength, hardness);
    ws.map.touched();
}

bool detailSculpt(Workspace& ws, Sculpt op, const std::vector<std::pair<float, float>>& pts, float radius, float strength, float hardness,
                  uint32_t seed, const std::string& stampName, float angle, int& x0, int& y0, int& x1, int& y1, std::string* err) {
    MapData& d = ws.map.data;
    ensureDetail(ws, 4);
    std::vector<float> stamp;
    if (op == Sculpt::Stamp) {
        if (stampName.empty() || tb::builtinStampName(stampName)) {
            stamp = tb::builtinStamp(stampName.empty() ? "rocks" : stampName, seed);
        } else { // grayscale PNG in the game folder
            std::vector<int16_t> v;
            if (!readHeightPng(ws.project.dir + "/" + stampName, 64, 64, 65535.0f / 16.0f, 0, v, err)) return false;
            stamp.resize(v.size());
            for (size_t i = 0; i < v.size(); ++i) stamp[i] = float(uint16_t(v[i])) / 65535.0f;
        }
    }
    const tb::Stamp image{stamp.data(), stamp.empty() ? 0 : tb::kBuiltinStampSize, stamp.empty() ? 0 : tb::kBuiltinStampSize};
    const int k = d.detailScale;
    int i0 = 1 << 30, j0 = 1 << 30, i1 = -1, j1 = -1;
    for (auto [x, z] : pts) {
        tb::Dab dab;
        dab.op = brushOp(op); dab.x = x; dab.z = z; dab.radius = radius; dab.strength = strength; dab.hardness = hardness;
        dab.seed = seed; dab.angle = angle;
        const tb::Rect r = tb::applyDab(heightGrid(d), dab, &image);
        if (r.empty()) continue;
        i0 = std::min(i0, r.i0); j0 = std::min(j0, r.j0); i1 = std::max(i1, r.i1); j1 = std::max(j1, r.j1);
    }
    if (i1 < 0) { x0 = y0 = 0; x1 = y1 = -1; return true; }
    x0 = i0 / k; y0 = j0 / k; x1 = (i1 + k - 1) / k; y1 = (j1 + k - 1) / k;
    syncCorners(d, x0, y0, x1, y1);
    ws.map.touched();
    return true;
}

DetailDeviation detailDeviation(const Workspace& ws, float threshold) { return detailDeviation(ws.map.data, ws.project.rules, threshold); }

DetailDeviation detailDeviation(const MapData& d, const game::Rules& rules, float threshold) {
    DetailDeviation out;
    if (d.detailScale <= 0 || d.detail.empty()) return out;
    game::MapGrid g = gridOfDoc(d);
    const float lh = float(rules.levelHeight.toDouble());
    game::terrain::DetailSurface ds;
    game::terrain::detailFromInt16(d.w, d.h, d.detailScale, d.detail, ds);
    const bool hf = rules.terrain.heightfield() && g.hasCorners();
    for (int y = 0; y < d.h; ++y)
        for (int x = 0; x < d.w; ++x) {
            const uint8_t f = g.flags[d.idx(x, y)];
            if (!(f & game::kCellGround)) continue;    // units never stand on water / blocked cells
            // simulation ground at the cell centre: bilinear corners (heightfield) or the cliff level
            const float cx = float(x) + 0.5f, cz = float(y) + 0.5f;
            const float sim = hf ? float(g.surfaceHeight(Real::fromRatio(2 * x + 1, 2), Real::fromRatio(2 * y + 1, 2)).toDouble())
                                 : game::terrain::levelsSurface(g, lh, cx, cz);
            const float dev = std::fabs(ds.sample(cx, cz) - sim);
            out.maxDev = std::max(out.maxDev, dev);
            if (dev > threshold) { if (out.cellsOver++ == 0) { out.x = x; out.y = y; } }
        }
    return out;
}

} // namespace aiverse::editor
