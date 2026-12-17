// terrain.groundCover configuration and placement (docs/game-format.md § Ground cover): header-only, no GPU, shared by the
// view (GameGroundCover.h) and the editor's terrain_ground_cover tool.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include "../../data/Json.h"

namespace aiverse::game {

struct GroundCoverKind {
    std::string id;
    std::vector<std::string> models;          // one picked per placement
    std::vector<std::string> layerIds;        // terrain.layers ids this kind grows on ...
    std::vector<float> perCell;               // ... and the expected placements per cell on each
    float scaleMin = 1, scaleMax = 1;
    float maxSlope = 0.7f;                    // rise per cell unit; steeper cells get none
    float sink = 0;                           // world units below the ground
    bool castShadow = false;
};

struct GroundCoverConfig {
    float radius = 32;                        // world units around the camera's ground point
    int chunk = 8;                            // cells per chunk side
    uint32_t seed = 1;
    std::vector<GroundCoverKind> kinds;
    bool active() const { return !kinds.empty(); }
};

// One placement, before the ground height: cell-local position, model, yaw, scale.
struct GroundCoverPlacement { float x = 0, z = 0, yaw = 0, scale = 1; int kind = 0, model = 0; };

namespace ground_cover_detail {

inline uint32_t mix(uint32_t h) {
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
    return h;
}
inline uint32_t hashCell(uint32_t seed, int cx, int cz, int kind, int k) {
    return mix(seed ^ mix(uint32_t(cx) * 0x1f1f1f1fu ^ mix(uint32_t(cz) * 0x6593a3b5u ^ mix(uint32_t(kind) * 0x9e3779b9u + uint32_t(k)))));
}
inline float unit(uint32_t& h) { h = mix(h + 0x632be5abu); return float(h >> 8) * (1.0f / 16777216.0f); }
inline float number(const Json& j, float def, float lo, float hi) {
    if (!j.isNumber()) return def;
    const double v = j.toDouble(def);
    return std::isfinite(v) ? float(std::clamp(v, double(lo), double(hi))) : def;
}

} // namespace ground_cover_detail

// Parses terrain.groundCover; problems go to `warnings` (unknown keys, bad numbers), the rest still applies.
inline GroundCoverConfig parseGroundCover(const Json& j, std::vector<std::string>* warnings = nullptr) {
    using namespace ground_cover_detail;
    GroundCoverConfig c;
    if (!j.isObject()) return c;
    auto warn = [&](const std::string& w) { if (warnings) warnings->push_back("terrain.groundCover: " + w); };
    for (const auto& [k, v] : j.members())
        if (k != "radius" && k != "chunk" && k != "seed" && k != "kinds") warn("unknown key '" + k + "'");
    c.radius = number(j["radius"], c.radius, 4, 256);
    c.chunk = int(number(j["chunk"], float(c.chunk), 2, 64));
    c.seed = uint32_t(std::max<int64_t>(0, j["seed"].integer(c.seed)));
    for (const auto& kj : j["kinds"].items()) {
        if (!kj.isObject()) { warn("a kind must be an object"); continue; }
        GroundCoverKind k;
        k.id = kj.getStr("id", "kind" + std::to_string(c.kinds.size()));
        if (kj["model"].isString()) k.models.push_back(kj["model"].str());
        for (const auto& m : kj["model"].items()) if (m.isString()) k.models.push_back(m.str());
        if (k.models.empty()) { warn("kind '" + k.id + "' has no model"); continue; }
        for (const auto& [layer, n] : kj["perCell"].members()) {
            const float v = number(n, -1, 0, 64);
            if (v < 0) { warn("kind '" + k.id + "': perCell." + layer + " must be a number 0..64"); continue; }
            k.layerIds.push_back(layer); k.perCell.push_back(v);
        }
        if (k.layerIds.empty()) { warn("kind '" + k.id + "' has no perCell layers"); continue; }
        if (kj["scale"].isArray() && kj["scale"].size() >= 2) {
            k.scaleMin = number(kj["scale"][0], 1, 0.01f, 100); k.scaleMax = std::max(k.scaleMin, number(kj["scale"][1], 1, 0.01f, 100));
        } else if (kj["scale"].isNumber()) k.scaleMin = k.scaleMax = number(kj["scale"], 1, 0.01f, 100);
        k.maxSlope = number(kj["maxSlope"], k.maxSlope, 0, 100);
        k.sink = number(kj["sink"], 0, -10, 10);
        k.castShadow = kj.getBool("castShadow", false);
        c.kinds.push_back(std::move(k));
    }
    return c;
}

// Placements of one cell for one kind (pure, deterministic): the expected count `perCell` becomes floor + a hashed
// remainder, positions / yaw / scale / model from the same hash. Exposed for tests and tools.
inline void groundCoverCell(const GroundCoverConfig& cfg, int kind, float perCell, int cx, int cz, std::vector<GroundCoverPlacement>& out) {
    using namespace ground_cover_detail;
    if (kind < 0 || size_t(kind) >= cfg.kinds.size() || !(perCell > 0)) return;
    const auto& k = cfg.kinds[size_t(kind)];
    uint32_t h = hashCell(cfg.seed, cx, cz, kind, 0);
    const int whole = int(perCell);
    const int count = whole + (unit(h) < perCell - float(whole) ? 1 : 0);
    for (int i = 0; i < count; ++i) {
        uint32_t p = hashCell(cfg.seed, cx, cz, kind, i + 1);
        GroundCoverPlacement g;
        g.kind = kind;
        g.x = unit(p); g.z = unit(p);
        g.yaw = unit(p) * 6.2831853f;
        g.scale = k.scaleMin + (k.scaleMax - k.scaleMin) * unit(p);
        g.model = int(unit(p) * float(k.models.size())) % int(k.models.size());
        out.push_back(g);
    }
}

} // namespace aiverse::game
