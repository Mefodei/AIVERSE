// Terrain editor (4.1.0): the "Vegetation & objects" brush. terrain_scatter puts objects of one or more types inside
// a brush disc with a density, a minimum spacing, slope and height rules and random yaw / scale (map entity
// components.Transform), or erases them. Placement rules: engine/world/TerrainScatter.h (deterministic per seed).
// Works with any object type: trees, bushes, rocks made by the modeling generators, props, resources.
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include "TerrainOps.h"
#include "engine/view/game/GameTerrainSurface.h"
#include "engine/world/TerrainScatter.h"

namespace aiverse::editor {

namespace {
Json str(const std::string& s) { return Json::string(s); }

// Ground height the player sees at (x, z), world units: detail heightmap, else corners, else cliff levels.
float groundHeight(const MapData& d, float levelHeight, float x, float z) {
    auto bilinear = [&](const std::vector<int16_t>& v, int sw, int sh, float fx, float fz) {
        fx = std::clamp(fx, 0.0f, float(sw - 1)); fz = std::clamp(fz, 0.0f, float(sh - 1));
        const int i = std::min(int(fx), sw - 2 < 0 ? 0 : sw - 2), j = std::min(int(fz), sh - 2 < 0 ? 0 : sh - 2);
        const float tx = fx - float(i), tz = fz - float(j);
        auto at = [&](int a, int b) { return float(v[size_t(std::min(b, sh - 1)) * size_t(sw) + size_t(std::min(a, sw - 1))]) / 16.0f; };
        return (at(i, j) * (1 - tx) + at(i + 1, j) * tx) * (1 - tz) + (at(i, j + 1) * (1 - tx) + at(i + 1, j + 1) * tx) * tz;
    };
    if (d.detailScale > 0 && d.detail.size() == size_t(d.w * d.detailScale + 1) * size_t(d.h * d.detailScale + 1))
        return bilinear(d.detail, d.w * d.detailScale + 1, d.h * d.detailScale + 1, x * float(d.detailScale), z * float(d.detailScale));
    if (d.corners.size() == size_t((d.w + 1) * (d.h + 1))) return bilinear(d.corners, d.w + 1, d.h + 1, x, z);
    const int cx = std::clamp(int(std::floor(x)), 0, std::max(0, d.w - 1)), cz = std::clamp(int(std::floor(z)), 0, std::max(0, d.h - 1));
    if (d.levels.empty()) return 0;
    return float(d.levels[d.idx(cx, cz)]) * levelHeight;
}
} // namespace

void registerTerrainScatterOps(Workspace& ws) {
    Workspace* w = &ws;
    ws.registerOp({"terrain_scatter",
        "Vegetation & objects brush (terrain editor): scatter objects of 'types' (one is picked per object, deterministic by seed) "
        "inside a brush disc x, z, radius (world units) with 'density' objects per 100 square units, 'spacing' minimum distance "
        "(also to objects already there), 'maxSlope' degrees, 'minHeight'/'maxHeight' ground band, random yaw and scale between "
        "'scaleMin' and 'scaleMax' (map entity components.Transform). mode 'erase' removes objects of 'types' (all types when "
        "empty) inside the disc. Flat maps. One undo step per call; Studio strokes group their dabs into one step.",
        Json::parse(R"({"properties":{"x":{"type":"number"},"z":{"type":"number"},"radius":{"type":"number","minimum":0.25,"maximum":256},
          "types":{"type":"array","items":{"type":"string"}},"type":{"type":"string"},"owner":{"type":"integer"},
          "mode":{"type":"string","enum":["add","erase"]},"density":{"type":"number","minimum":0,"maximum":400},
          "spacing":{"type":"number","minimum":0,"maximum":100},"maxSlope":{"type":"number","minimum":0,"maximum":90},
          "minHeight":{"type":"number"},"maxHeight":{"type":"number"},"scaleMin":{"type":"number","minimum":0.01,"maximum":100},
          "scaleMax":{"type":"number","minimum":0.01,"maximum":100},"randomYaw":{"type":"boolean"},"seed":{"type":"integer","minimum":0}},
          "required":["x","z","radius"]})"),
        [w](const Json& p) -> Json {
            if (w->project.dir.empty()) throw std::runtime_error("no game is open: call open_game first");
            MapData& d = w->map.data;
            if (d.planet() || d.worldSpace) throw std::runtime_error("terrain_scatter works on flat maps");
            const float x = float(p["x"].toDouble()), z = float(p["z"].toDouble());
            const float radius = std::clamp(float(p["radius"].toDouble(4)), 0.25f, 256.0f);
            if (!std::isfinite(x) || !std::isfinite(z) || std::abs(x) > 1e6f || std::abs(z) > 1e6f) throw std::runtime_error("x, z out of range");
            std::vector<std::string> types;
            if (p["types"].isArray()) for (const auto& t : p["types"].items()) if (t.isString() && !t.str().empty()) types.push_back(t.str());
            if (p.has("type") && !p.getStr("type").empty()) types.push_back(p.getStr("type"));
            if (types.size() > 32) throw std::runtime_error("at most 32 types");
            for (const auto& t : types)
                if (w->project.rules.findType(t) < 0) throw std::runtime_error("unknown type '" + t + "' (see rules_list)");
            const std::string mode = p.getStr("mode", "add");
            const float r2 = radius * radius;
            Json out = Json::object();
            if (mode == "erase") {
                int removed = 0;
                std::vector<int> kill;
                for (int i = int(d.entities.size()) - 1; i >= 0; --i) {
                    const auto& e = d.entities[size_t(i)];
                    if ((e.x - x) * (e.x - x) + (e.z - z) * (e.z - z) > r2) continue;
                    if (!types.empty() && std::find(types.begin(), types.end(), e.type) == types.end()) continue;
                    kill.push_back(i);
                }
                if (!kill.empty()) {
                    w->map.beginEdit();
                    for (int i : kill) {   // descending: indices stay valid; roads re-indexed like entity_delete
                        d.removeRoadEndpoint(i);
                        d.entities.erase(d.entities.begin() + i);
                        ++removed;
                    }
                    w->map.touched();
                    w->note({Change::Map, int(x - radius), int(z - radius), int(x + radius), int(z + radius), -1, "Стёрто объектов: " + std::to_string(removed)});
                }
                out.set("ok", Json::fromBool(true));
                out.set("removed", Json::number(int64_t(removed)));
                out.set("summary", str("Erased " + std::to_string(removed) + " objects"));
                return out;
            }
            if (mode != "add") throw std::runtime_error("mode is add or erase");
            if (types.empty()) throw std::runtime_error("types: choose at least one object type");
            namespace ts = world::terrain_scatter;
            ts::Settings s;
            s.x = x; s.z = z; s.radius = radius;
            s.densityPer100 = std::clamp(float(p["density"].toDouble(8)), 0.0f, 400.0f);
            s.minSpacing = std::clamp(float(p["spacing"].toDouble(1.5)), 0.0f, 100.0f);
            s.maxSlopeDeg = std::clamp(float(p["maxSlope"].toDouble(35)), 0.0f, 90.0f);
            if (p.has("minHeight")) s.minHeight = float(p["minHeight"].toDouble());
            if (p.has("maxHeight")) s.maxHeight = float(p["maxHeight"].toDouble());
            s.scaleMin = std::clamp(float(p["scaleMin"].toDouble(0.85)), 0.01f, 100.0f);
            s.scaleMax = std::clamp(float(p["scaleMax"].toDouble(1.15)), 0.01f, 100.0f);
            s.randomYaw = p.getBool("randomYaw", true);
            s.seed = uint32_t(std::clamp<double>(p["seed"].toDouble(1), 0, 4294967295.0));
            const float lh = float(w->project.rules.levelHeight.toDouble());
            std::vector<std::pair<float, float>> existing;
            const float reach = (radius + s.minSpacing) * (radius + s.minSpacing);
            for (const auto& e : d.entities)
                if ((e.x - x) * (e.x - x) + (e.z - z) * (e.z - z) <= reach) existing.emplace_back(e.x, e.z);
            const auto placed = ts::scatter(s, [&](float px, float pz) {
                if (px < 0 || pz < 0 || px > float(d.w) || pz > float(d.h)) return std::nanf("");   // off the map: rejected by the band test
                return groundHeight(d, lh, px, pz);
            }, existing);
            const int owner = int(p.getInt("owner", 0));
            Json list = Json::array();
            if (!placed.empty()) {
                w->map.beginEdit();
                uint32_t pick = s.seed * 2654435761u;
                for (const auto& pl : placed) {
                    pick = pick * 1664525u + 1013904223u;
                    DocEntity e;
                    e.type = types[size_t((pick >> 8) % uint32_t(types.size()))];
                    e.owner = owner;
                    e.x = pl.x; e.z = pl.z;
                    Json tf = Json::object();
                    if (pl.yawDeg != 0) tf.set("yaw", Json::number(double(pl.yawDeg), 1));
                    if (std::abs(pl.scale - 1.0f) > 1e-4f) tf.set("scale", Json::number(double(pl.scale), 3));
                    if (tf.size()) { Json comps = Json::object(); comps.set("Transform", std::move(tf)); e.extra.set("components", std::move(comps)); }
                    d.entities.push_back(e);
                    Json o = Json::object();
                    o.set("type", str(e.type)); o.set("x", Json::number(double(e.x), 2)); o.set("z", Json::number(double(e.z), 2));
                    list.push(std::move(o));
                }
                w->map.touched();
                w->note({Change::Map, int(x - radius), int(z - radius), int(x + radius), int(z + radius), -1, "Разбросано объектов: " + std::to_string(placed.size())});
            }
            out.set("ok", Json::fromBool(true));
            out.set("placed", Json::number(int64_t(placed.size())));
            if (list.size() <= 64) out.set("objects", std::move(list));
            out.set("summary", str("Scattered " + std::to_string(placed.size()) + " objects"));
            return out;
        }});
}

} // namespace aiverse::editor
